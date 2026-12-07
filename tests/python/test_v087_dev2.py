"""Tests for v0.8.7-dev2: direct .zip mod loading, preflight TOML validation, and Sentry telemetry."""
import os
import tempfile
import unittest
import zipfile
from pathlib import Path

from loader.archive import build, entries, pack_directory
from loader.bridge import ResourceApiWatcher, read_active_mods_manifest, read_onboarding_choice, write_active_mods
from loader.config import VERSION, cleanup_runtime_dir, digest, read_config, save_config
from loader.mods import (
    analyze_mods,
    create_profile,
    set_load_order_cli,
    set_mod_enabled,
    stage_zip_mods_for_dynamic,
)
from loader.onboarding import compute_onboarding_payload, get_release_highlights
from loader.session import _collect_active_scripts, _dynamic_overlay_hashes, _make_telemetry_choice_handler
from loader.telemetry import (
    _before_send,
    add_telemetry_breadcrumb,
    capture_exception,
    capture_hook_error,
    disable_telemetry,
    init_telemetry,
    is_telemetry_active,
    reset_telemetry_for_tests,
)
from loader.toml_validator import (
    validate_mod_manifest_toml,
    validate_resource_toml_against_vanilla,
)


def _create_fake_game(root):
    root = Path(root)
    src_data = root / '_vanilla_src'
    (src_data / 'machines').mkdir(parents=True)
    (src_data / 'machines' / 'truck.toml').write_text(
        '[body]\ncolor = [0.8, 0.2, 0.1]\n\n[drive]\nmax_speed = 18.0\nengine_torque = 4500\nfour_wheel = true\n',
        encoding='utf-8',
    )
    (src_data / 'audio.toml').write_text('master_volume = 0.8\n', encoding='utf-8')
    pack_directory(src_data, root / 'data.pack', force=True)
    (root / 'mods').mkdir(exist_ok=True)
    return {'machines/truck.toml', 'audio.toml'}


class TestPreflightTomlValidator(unittest.TestCase):
    def test_valid_override_has_no_errors_or_warnings(self):
        vanilla = '[body]\ncolor = [0.8, 0.2, 0.1]\n[drive]\nmax_speed = 18.0\nfour_wheel = true\n'
        mod = '[body]\ncolor = [0.1, 0.9, 0.2]\n[drive]\nmax_speed = 24\nfour_wheel = false\n'
        errs, warns = validate_resource_toml_against_vanilla('machines/truck.toml', mod, vanilla)
        self.assertEqual(errs, [])
        self.assertEqual(warns, [])

    def test_type_mismatch_and_non_finite_are_errors(self):
        vanilla = '[body]\ncolor = [0.8, 0.2, 0.1]\n[drive]\nmax_speed = 18.0\nfour_wheel = true\n'
        bad_type = '[drive]\nmax_speed = "superfast"\n'
        errs, _ = validate_resource_toml_against_vanilla('machines/truck.toml', bad_type, vanilla)
        self.assertTrue(any('type mismatch' in e and 'drive.max_speed' in e for e in errs))

        bad_bool = '[drive]\nfour_wheel = 1\n'
        errs, _ = validate_resource_toml_against_vanilla('machines/truck.toml', bad_bool, vanilla)
        self.assertTrue(any('expected bool' in e for e in errs))

        bad_color = '[body]\ncolor = [0.1, "oops", 0.3]\n'
        errs, _ = validate_resource_toml_against_vanilla('machines/truck.toml', bad_color, vanilla)
        self.assertTrue(any('body.color[1]' in e for e in errs))

        bad_nan = '[drive]\nmax_speed = nan\n'
        errs, _ = validate_resource_toml_against_vanilla('machines/truck.toml', bad_nan, vanilla)
        self.assertTrue(any('Non-finite float' in e for e in errs))

    def test_typo_key_and_vector_length_emit_warnings_with_suggestion(self):
        vanilla = '[body]\ncolor = [0.8, 0.2, 0.1]\n[drive]\nengine_torque = 4500\n'
        typo = '[body]\ncolor = [0.8, 0.2]\n[drive]\nengine_torqe = 6000\n'
        errs, warns = validate_resource_toml_against_vanilla('machines/truck.toml', typo, vanilla)
        self.assertEqual(errs, [])
        self.assertTrue(any("did you mean 'engine_torque'" in w for w in warns))
        self.assertTrue(any('array length mismatch' in w for w in warns))

    def test_manifest_typo_warns(self):
        errs, warns = validate_mod_manifest_toml({'mod': {'id': 'x', 'priorty': 5}}, 'MyMod')
        self.assertEqual(errs, [])
        self.assertTrue(any("did you mean 'priority'" in w for w in warns))

    def test_manifest_compatibility_contract(self):
        doc = {
            'mod': {'id': 'trainer', 'name': 'Trainer', 'version': '1.0.0'},
            'compatibility': {
                'min_loader_version': '0.8.12',
                'max_loader_version': '0.9.99',
                'required_capabilities': ['in_game_ui', 'ui_widgets'],
                'tested_game_builds': ['27140130', '27184849'],
            },
        }
        errs, warns = validate_mod_manifest_toml(doc, 'Trainer', loader_version='0.8.12-dev7')
        self.assertEqual(errs, [])
        self.assertEqual(warns, [])

        # Out-of-range loader warns without hard-rejecting.
        errs_lo, warns_lo = validate_mod_manifest_toml(doc, 'Trainer', loader_version='0.8.11')
        self.assertEqual(errs_lo, [])
        self.assertTrue(any('requires ModLoader >= 0.8.12' in w for w in warns_lo))

        # Invalid semver or inverted bounds return clear errors.
        bad_doc = {'mod': {'id': 'bad'}, 'compatibility': {'min_loader_version': 'not-a-ver'}}
        errs_bad, _ = validate_mod_manifest_toml(bad_doc, 'Bad', loader_version='0.8.12')
        self.assertTrue(any('min_loader_version' in e for e in errs_bad))

        inv_doc = {
            'mod': {'id': 'inv'},
            'compatibility': {'min_loader_version': '0.9.0', 'max_loader_version': '0.8.12'},
        }
        errs_inv, _ = validate_mod_manifest_toml(inv_doc, 'Inv', loader_version='0.8.12')
        self.assertTrue(any('exceeds max_loader_version' in e for e in errs_inv))


class TestDirectZipMods(unittest.TestCase):
    def test_direct_zip_mod_archive_and_dynamic_staging(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            names = _create_fake_game(root)
            zip_mod = root / 'mods' / 'FastTruck.zip'
            with zipfile.ZipFile(zip_mod, 'w') as zf:
                zf.writestr('FastTruck/mod.toml', '[mod]\nid = "fast-truck"\npriority = 10\nversion = "1.2"\n')
                zf.writestr(
                    'FastTruck/machines/truck.toml',
                    '[body]\ncolor = [0.1, 0.5, 0.9]\n[drive]\nmax_speed = 32.0\nengine_torque = 7000\nfour_wheel = true\n',
                )
                zf.writestr('FastTruck/scripts/init.lua', 'dt.log("hello from zip")\n')
                zf.writestr('FastTruck/README.md', '# FastTruck\n')

            overlay, rows, conflicts = analyze_mods(root, names)
            self.assertEqual(conflicts, [])
            self.assertEqual(len(rows), 1)
            self.assertEqual(rows[0]['name'], 'FastTruck')
            self.assertEqual(rows[0]['source_type'], 'zip')
            self.assertEqual(rows[0]['scripts'], ['scripts/init.lua'])
            self.assertEqual(rows[0]['overrides'], 1)

            # Archive mode build reads directly from ZipModMember.
            out_pack = root / 'modloader' / 'data.modded.pack'
            build(root, out_pack, overlay=overlay)
            with out_pack.open('rb') as stream:
                built_names = {r[0] for r in entries(stream)}
            self.assertEqual(built_names, names)

            # Dynamic overlay staging extracts into .runtime/zip-mods/ and writes @zip/... manifest paths.
            catalog = [{
                'id': rows[0]['id'],
                'name': rows[0]['name'],
                'source_type': 'zip',
                'source_path': zip_mod,
                'zip_members': rows[0]['zip_members'],
                'enabled': True,
                'in_profile': True,
                'priority': 10,
                'overrides': 1,
                'files': rows[0]['files'],
                'scripts': rows[0]['scripts'],
                'validation_error': '',
            }]
            staged_overlay, zip_script_roots = stage_zip_mods_for_dynamic(root, overlay, catalog)
            self.assertIn('FastTruck', zip_script_roots)
            zip_stage_root = root / 'modloader' / '.runtime' / 'zip-mods'
            file_hashes = _dynamic_overlay_hashes(root, staged_overlay, zip_mods_root=zip_stage_root)
            scripts = _collect_active_scripts(root, catalog, zip_script_roots=zip_script_roots)
            self.assertEqual(len(scripts), 1)
            self.assertEqual(scripts[0]['source_path'], '@zip/FastTruck/scripts/init.lua')

            manifest = write_active_mods(
                root, staged_overlay, root / 'modloader' / 'last.log',
                mod_ids={'FastTruck': 'fast-truck'},
                file_hashes=file_hashes,
                archive_hash=digest(root / 'data.pack'),
                overlay_mode='DYNAMIC',
                native_menu=True,
                catalog=catalog,
                scripts=scripts,
            )
            parsed = read_active_mods_manifest(manifest)
            self.assertEqual(parsed['source_paths']['machines/truck.toml'], '@zip/FastTruck/machines/truck.toml')
            self.assertEqual(parsed['scripts'][0]['source_path'], '@zip/FastTruck/scripts/init.lua')

            # Cleanup removes staged zip-mods cleanly.
            cleanup_runtime_dir(root)
            self.assertFalse(zip_stage_root.exists())

    def test_duplicate_folder_and_zip_rejected(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            names = _create_fake_game(root)
            (root / 'mods' / 'DupMod').mkdir()
            with zipfile.ZipFile(root / 'mods' / 'DupMod.zip', 'w') as zf:
                zf.writestr('audio.toml', 'master_volume = 0.5\n')
            with self.assertRaisesRegex(ValueError, 'both folder and .zip'):
                analyze_mods(root, names)

    def test_zip_mod_enable_disable_order_and_profile(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            names = _create_fake_game(root)
            with zipfile.ZipFile(root / 'mods' / 'ZipAlpha.zip', 'w') as zf:
                zf.writestr('audio.toml', 'master_volume = 0.5\n')
            set_mod_enabled(root, 'ZipAlpha', False)
            cfg = read_config(root)
            self.assertEqual(cfg['mods'], [{'name': 'ZipAlpha', 'enabled': False}])
            _ov, rows, _conf = analyze_mods(root, names)
            self.assertEqual(rows[0]['status'], 'disabled')

            set_mod_enabled(root, 'ZipAlpha', True)
            set_load_order_cli(root, ['ZipAlpha'])
            create_profile(root, 'zip_prof', ['ZipAlpha'])
            _ov, rows, _conf = analyze_mods(root, names, profile='zip_prof')
            self.assertEqual(rows[0]['status'], 'active')

            # Dotted versioned ZIP stems (e.g. FlowerHillMap-1.1.1.zip) must work across CLI ops,
            # while path-traversal or trailing dots remain rejected.
            with zipfile.ZipFile(root / 'mods' / 'FlowerHillMap-1.1.1.zip', 'w') as zf:
                zf.writestr('audio.toml', 'master_volume = 0.7\n')
            set_mod_enabled(root, 'FlowerHillMap-1.1.1', False)
            set_load_order_cli(root, ['FlowerHillMap-1.1.1', 'ZipAlpha'])
            create_profile(root, 'dotted_prof', ['FlowerHillMap-1.1.1'])
            with self.assertRaises(ValueError):
                set_mod_enabled(root, 'Bad..Mod', False)
            with self.assertRaises(ValueError):
                set_mod_enabled(root, 'BadMod.', False)

    def test_preflight_blocks_active_and_flags_inactive_bad_toml(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            names = _create_fake_game(root)
            bad_mod = root / 'mods' / 'BadTypeMod'
            (bad_mod / 'machines').mkdir(parents=True)
            (bad_mod / 'machines' / 'truck.toml').write_text('[drive]\nmax_speed = "broken"\n', encoding='utf-8')
            with self.assertRaisesRegex(ValueError, 'type mismatch'):
                analyze_mods(root, names)

            # When disabled, it shows up in validation_error without raising.
            (bad_mod / 'mod.toml').write_text('[mod]\nenabled = false\n', encoding='utf-8')
            _ov, rows, _conf = analyze_mods(root, names)
            self.assertIn('type mismatch', rows[0]['validation_error'])


class TestSentryTelemetry(unittest.TestCase):
    def tearDown(self):
        reset_telemetry_for_tests()
        os.environ.pop('DT_NO_TELEMETRY', None)

    def test_privacy_scrubber_strips_username_and_host(self):
        event = {
            'server_name': 'MY-PC',
            'user': {'username': 'Alice'},
            'message': r'Failed reading C:\Users\Alice\Games\mod.toml and /home/bob/x',
            'tags': {'server_name': 'MY-PC', 'command': 'launch'},
        }
        cleaned = _before_send(event, None)
        self.assertNotIn('server_name', cleaned)
        self.assertNotIn('user', cleaned)
        self.assertNotIn('server_name', cleaned['tags'])
        self.assertIn(r'C:\Users\<user>\Games\mod.toml', cleaned['message'])
        self.assertIn('/home/<user>/x', cleaned['message'])

    def test_env_opt_out_and_config_persistence(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            save_config(root, [], crash_reporting=False)
            cfg = read_config(root)
            self.assertIs(cfg['crash_reporting'], False)

        os.environ['DT_NO_TELEMETRY'] = '1'
        self.assertFalse(init_telemetry(enabled=True, allow_in_tests=True))
        self.assertFalse(is_telemetry_active())

    def test_mock_transport_captures_exception_and_dedups_hook_errors(self):
        try:
            import sentry_sdk
        except ImportError:
            self.skipTest('sentry-sdk not installed in this Python environment')
        sent = []

        class _CaptureTransport(sentry_sdk.Transport):
            def capture_envelope(self, envelope):
                sent.append(envelope)

        ok = init_telemetry(
            enabled=True,
            allow_in_tests=True,
            transport=_CaptureTransport(),
        )
        self.assertTrue(ok)
        self.assertTrue(is_telemetry_active())
        try:
            _ = 1 / 0
        except ZeroDivisionError as exc:
            capture_exception(exc, command='test')
        capture_hook_error('dt_hook', 'signature mismatch')
        capture_hook_error('dt_hook', 'signature mismatch')  # deduplicated
        capture_hook_error('some-lua-mod', 'user script typo')  # ignored
        add_telemetry_breadcrumb('test', r'Loaded C:\Users\Alice\mod.toml')
        error_envelopes = [e for e in sent if any(item.type == 'event' for item in e.items)]
        self.assertEqual(len(error_envelopes), 2)
        disable_telemetry()
        self.assertFalse(is_telemetry_active())
        session_envelopes = [e for e in sent if any(item.type == 'session' for item in e.items)]
        self.assertGreaterEqual(len(session_envelopes), 1)


class TestNativeOnboardingAndConsent(unittest.TestCase):
    def tearDown(self):
        reset_telemetry_for_tests()
        os.environ.pop('DT_NO_TELEMETRY', None)

    def test_first_run_upgrade_and_repeat_launch_states(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            # 1. First launch (no config.toml): telemetry OFF by default, FIRST_RUN modal requested.
            first = compute_onboarding_payload(root, version='0.8.7-dev3')
            self.assertFalse(first['telemetry_enabled'])
            self.assertEqual(first['mode'], 'FIRST_RUN')
            self.assertTrue(len(first['bullets']) >= 3)

            # 2. With --no-telemetry: modal suppressed, telemetry OFF.
            suppressed = compute_onboarding_payload(root, no_telemetry=True, version='0.8.7-dev3')
            self.assertFalse(suppressed['telemetry_enabled'])
            self.assertIsNone(suppressed['mode'])

            # 3. User clicks Continue with consent=True via in-game IPC handler.
            handler = _make_telemetry_choice_handler(root, no_telemetry=False)
            handler(True, '0.8.7-dev3')
            cfg = read_config(root)
            self.assertIs(cfg['crash_reporting'], True)
            self.assertEqual(cfg['last_seen_version'], '0.8.7-dev3')

            # 4. Repeat launch on same version -> no modal, telemetry ON.
            repeat = compute_onboarding_payload(root, version='0.8.7-dev3')
            self.assertTrue(repeat['telemetry_enabled'])
            self.assertIsNone(repeat['mode'])

            # 5. Upgrade to newer version -> WHATS_NEW modal, keeps consent=True.
            upgrade = compute_onboarding_payload(root, version='0.8.8')
            self.assertTrue(upgrade['telemetry_enabled'])
            self.assertEqual(upgrade['mode'], 'WHATS_NEW')

    def test_0811_release_highlights_and_dev2_override(self):
        stable = get_release_highlights('0.8.11')
        self.assertTrue(any('Trainer' in entry for entry in stable))
        self.assertTrue(any('missing from data.pack' in entry for entry in stable))
        self.assertNotEqual(stable, get_release_highlights('0.8.11-dev2'))
        self.assertEqual(stable, get_release_highlights('0.8.11-dev8'))

    def test_manifest_onboarding_rows_and_choice_ipc_roundtrip(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            _create_fake_game(root)
            onb = compute_onboarding_payload(root, version=VERSION)
            manifest = write_active_mods(
                root, {}, root / 'modloader' / 'last.log',
                session_id='a' * 32,
                mod_ids={},
                file_hashes={},
                archive_hash=digest(root / 'data.pack'),
                overlay_mode='ARCHIVE',
                native_menu=True,
                catalog=[],
                telemetry_enabled=False,
                onboarding=onb,
            )
            parsed = read_active_mods_manifest(manifest)
            self.assertFalse(parsed['telemetry_enabled'])
            self.assertEqual(parsed['onboarding']['mode'], 'FIRST_RUN')
            self.assertEqual(parsed['onboarding']['version'], VERSION)
            self.assertEqual(parsed['onboarding']['bullets'], onb['bullets'])

            choice_file = manifest.parent / 'onboarding-choice.1234.tsv'
            ver_hex = VERSION.encode('utf-8').hex().upper()
            choice_file.write_text(
                f'DIRTTOWN_ONBOARDING_V1\nSESSION\t{"a" * 32}\nPID\t1234\nVERSION\t{ver_hex}\nTELEMETRY\t1\n',
                encoding='ascii',
            )
            choice = read_onboarding_choice(choice_file, 'a' * 32, 1234)
            self.assertEqual(choice, {'telemetry': True, 'version': VERSION})

    def test_apply_restart_drains_consent_before_next_session_and_preserves_override(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            _create_fake_game(root)
            save_config(root, [], crash_reporting=False)
            archive_hash = digest(root / 'data.pack')
            session = 'b' * 32

            def prepare(blocked):
                payload = compute_onboarding_payload(root, no_telemetry=blocked)
                manifest = write_active_mods(
                    root, {}, root / 'modloader' / 'last.log', session_id=session,
                    mod_ids={}, file_hashes={}, archive_hash=archive_hash,
                    native_menu=True, catalog=[], telemetry_enabled=payload['telemetry_enabled'],
                    onboarding=payload,
                )
                return manifest, read_active_mods_manifest(manifest)

            def finish_session(manifest, value, blocked):
                choice = manifest.parent / 'onboarding-choice.1234.tsv'
                choice.write_text(
                    f'DIRTTOWN_ONBOARDING_V1\nSESSION\t{session}\nPID\t1234\n'
                    f'VERSION\t{VERSION.encode().hex()}\nTELEMETRY\t{value}\n', encoding='ascii',
                )
                ResourceApiWatcher(
                    manifest.parent / 'resource-api.1234.tsv', 1234, session, archive_hash, {}, {},
                    on_telemetry_choice=_make_telemetry_choice_handler(root, no_telemetry=blocked),
                ).stop()

            manifest, before = prepare(False)
            self.assertFalse(before['telemetry_enabled'])
            finish_session(manifest, '1', False)
            _, after = prepare(False)
            self.assertTrue(after['telemetry_enabled'])

            manifest, forced = prepare(True)
            self.assertTrue(forced['telemetry_blocked'])
            self.assertFalse(forced['telemetry_enabled'])
            finish_session(manifest, 'KEEP', True)
            self.assertTrue(read_config(root)['crash_reporting'])
            finish_session(manifest, '0', True)
            self.assertTrue(read_config(root)['crash_reporting'])


class TestCompatAndAutoBaseline(unittest.TestCase):
    def test_clean_data_pack_update_refreshes_baseline_without_warning(self):
        from loader.config import archive_baseline_status, warn_archive_baseline
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            _create_fake_game(root)
            self.assertEqual(warn_archive_baseline(root, initialize=True), 'initialized')
            (root / 'data.pack').write_bytes((root / 'data.pack').read_bytes() + b'\x00')
            with self.assertLogs('modloader', level='INFO') as logs:
                st = warn_archive_baseline(root, initialize=True)
            self.assertEqual(st, 'updated')
            self.assertEqual(archive_baseline_status(root)[0], 'match')
            self.assertFalse(any('WARNING' in line for line in logs.output))

    def test_external_compat_profile_validation(self):
        import json
        from loader.compat import load_external_compat_profile, validate_external_compat_profile
        sha = 'a' * 64
        valid = {
            'schema': 1,
            'sha256': sha,
            'label': 'test-build',
            'ui': {
                'menu_button': {'rva': '0x01308B90', 'bytes': '41 57 41 56 41 55 41 54'},
                'esc_menu_branch': {'rva': '0x0125CAC4', 'bytes': 'E8 C7 C0 0A 00 84 C0 74 AA'},
            },
        }
        errs, norm = validate_external_compat_profile(valid, expected_sha256=sha)
        self.assertEqual(errs, [])
        self.assertEqual(norm['ui']['menu_button']['rva'], '0x01308B90')

        bad_errs, bad_norm = validate_external_compat_profile({**valid, 'sha256': 'b' * 64}, expected_sha256=sha)
        self.assertIsNone(bad_norm)
        self.assertTrue(any('mismatch' in e for e in bad_errs))

        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            cdir = root / 'modloader' / 'compat'
            cdir.mkdir(parents=True)
            (cdir / f'{sha}.json').write_text(json.dumps(valid), encoding='utf-8')
            loaded, load_errs = load_external_compat_profile(root, sha)
            self.assertEqual(load_errs, [])
            self.assertIsNotNone(loaded)

    def test_prelaunch_auto_update_respects_flag_and_loop_guard(self):
        from loader import updates
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            self.assertFalse(updates.run_prelaunch_auto_update(root, []))
            updates.save_settings(root, automatic=True, channel='stable')
            old_env = os.environ.get('DT_MODLOADER_UPDATED')
            try:
                os.environ['DT_MODLOADER_UPDATED'] = '1'
                self.assertFalse(updates.run_prelaunch_auto_update(root, []))
            finally:
                if old_env is None:
                    os.environ.pop('DT_MODLOADER_UPDATED', None)
                else:
                    os.environ['DT_MODLOADER_UPDATED'] = old_env


if __name__ == '__main__':
    unittest.main()
