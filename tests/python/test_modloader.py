import hashlib
import json
import os
import subprocess
import sys
import tempfile
import time
import tomllib
import unittest
import zipfile
import zlib
from pathlib import Path
from unittest.mock import patch

ML = Path(__file__).resolve().parents[2]
SRC = ML / 'src'
if str(SRC) not in sys.path:
    sys.path.insert(0, str(SRC))

import loader as modloader
from loader import (
    archive as loader_archive,
    bridge as hook_bridge,
    cli as loader_cli,
    config as loader_config,
    monitor,
    session as loader_session,
)
unpack_digp = loader_archive


class ArchiveTests(unittest.TestCase):
    def test_tracking_hashes_are_for_decoded_bytes_in_the_prepared_archive(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source = root / 'source'
            source.mkdir()
            original = b'base resource'
            replacement = b'actual mod payload\x00\xff'
            (source / 'asset.bin').write_bytes(original)
            loader_archive.pack_directory(source, root / 'data.pack')
            mod = root / 'replacement.bin'
            mod.write_bytes(replacement)
            modloader.build(root, root / 'prepared.pack', {'asset.bin': ('TestMod', mod)})

            hashes = modloader.archive_resource_hashes(root / 'prepared.pack', {'asset.bin'})

            self.assertEqual(hashes, {'asset.bin': hashlib.sha256(replacement).hexdigest()})

    def test_tracking_hashes_reject_missing_archive_entries(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source = root / 'source'
            source.mkdir()
            (source / 'asset.bin').write_bytes(b'base')
            loader_archive.pack_directory(source, root / 'data.pack')

            with self.assertRaisesRegex(RuntimeError, 'missing tracked override'):
                modloader.archive_resource_hashes(root / 'data.pack', {'missing.bin'})

    def test_activated_archive_verifies_exact_archive_and_mod_resource_hashes(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source = root / 'source'
            source.mkdir()
            (source / 'asset.bin').write_bytes(b'base')
            loader_archive.pack_directory(source, root / 'data.pack')
            replacement = root / 'replacement.bin'
            replacement.write_bytes(b'mod payload')
            modloader.build(root, root / 'active.pack', {'asset.bin': ('TestMod', replacement)})
            expected_resource = hashlib.sha256(b'mod payload').hexdigest()

            verified = modloader.verify_activated_archive(
                root / 'active.pack', modloader.digest(root / 'active.pack'),
                {'asset.bin': expected_resource},
            )

            self.assertEqual(verified, {'asset.bin': expected_resource})
            with self.assertRaisesRegex(RuntimeError, 'hash differs'):
                modloader.verify_activated_archive(
                    root / 'active.pack', '0' * 64, {'asset.bin': expected_resource},
                )

    def test_packer_creates_missing_output_parent(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source = root / 'source'
            source.mkdir()
            (source / 'asset.bin').write_bytes(b'asset')
            output = root / 'new' / 'nested' / 'data.pack'

            loader_archive.pack_directory(source, output)

            self.assertTrue(output.is_file())

    def test_streamed_directory_round_trip_across_chunk_boundaries(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source = root / 'source'
            source.mkdir()
            # Both compressed and raw payloads cross the 1 MiB streaming boundary.
            payload = os.urandom(1_500_123)
            (source / 'vehicle.toml').write_bytes(payload)
            (source / 'texture.png').write_bytes(payload)
            archive = root / 'data.pack'

            loader_archive.pack_directory(source, archive)
            with archive.open('rb') as stream:
                records = list(unpack_digp.entries(stream))
                for name, flag, pos, plain, stored in records:
                    data = b''.join(unpack_digp.payload_chunks(
                        stream, flag, pos, plain, stored, chunk_size=65_537,
                    ))
                    self.assertEqual(len(data), plain)
                    self.assertEqual(data, (source / name).read_bytes())

    def test_archive_paths_reject_windows_devices_and_invalid_chars(self):
        for name in ('textures/bad?.png', 'CON.txt', 'models/trailing./x', 'a\\b'):
            with self.subTest(name=name), self.assertRaises(ValueError):
                loader_archive.validate(name)

    def test_mod_overlay_streams_large_replacement(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source = root / 'source'
            source.mkdir()
            (source / 'asset.bin').write_bytes(b'original')
            loader_archive.pack_directory(source, root / 'data.pack')
            replacement = root / 'replacement.bin'
            replacement_data = os.urandom(1_300_019)
            replacement.write_bytes(replacement_data)

            modloader.build(root, root / 'modded.pack', {'asset.bin': ('TestMod', replacement)})

            with (root / 'modded.pack').open('rb') as stream:
                record = list(unpack_digp.entries(stream))[0]
                _, flag, pos, plain, stored = record
                stream.seek(pos)
                payload = unpack_digp.decode(stream.read(stored), pos)
            self.assertEqual(flag, 1)
            self.assertEqual(zlib.decompress(payload, -15), replacement_data)
            self.assertEqual(plain, len(replacement_data))


class RecoveryTests(unittest.TestCase):
    def make_recovery_state(self, root, current):
        original = b'original archive'
        (root / 'data.pack.modloader-original').write_bytes(original)
        (root / 'data.pack').write_bytes(current)
        (root / 'data.pack.modloader-state.json').write_text(json.dumps({
            'original': hashlib.sha256(original).hexdigest(),
            'staged': hashlib.sha256(b'modded archive').hexdigest(),
        }), encoding='utf-8')
        (root / 'data.pack.modloader-staged').write_bytes(b'partial stage')

    def test_recover_restores_verified_backup_and_cleans_artifacts(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            self.make_recovery_state(root, b'modded archive')
            modloader.recover(root)
            self.assertEqual((root / 'data.pack').read_bytes(), b'original archive')
            self.assertFalse((root / 'data.pack.modloader-original').exists())
            self.assertFalse((root / 'data.pack.modloader-state.json').exists())
            self.assertFalse((root / 'data.pack.modloader-staged').exists())

    def test_recover_preserves_external_change(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            self.make_recovery_state(root, b'changed outside loader')
            with self.assertRaisesRegex(RuntimeError, 'changed externally'):
                modloader.recover(root)
            self.assertEqual((root / 'data.pack').read_bytes(), b'changed outside loader')
            self.assertEqual((root / 'data.pack.modloader-original').read_bytes(), b'original archive')

    def test_launch_refuses_an_already_running_game(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'dirttown.exe').touch()
            with patch.object(loader_archive, 'matching_process_state', return_value=([1234], [])):
                with self.assertRaisesRegex(RuntimeError, 'already running'):
                    modloader.ensure_game_stopped(root)

    def test_launch_refuses_an_unobservable_same_name_process(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'dirttown.exe').touch()
            with patch.object(loader_archive, 'matching_process_state', return_value=([], [4321])):
                with self.assertRaisesRegex(RuntimeError, 'Cannot confirm'):
                    modloader.ensure_game_stopped(root)

    def test_steam_app_id_is_read_from_local_manifest(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory) / 'steamapps' / 'common' / 'Dirt Town Demo'
            manifest_dir = root.parent.parent
            manifest_dir.mkdir(parents=True)
            (manifest_dir / 'appmanifest_5471710.acf').write_text(
                '"AppState" {\n\t"appid" "5471710"\n\t"name" "Dirt Town Demo"\n\t"installdir" "Dirt Town Demo"\n}',
                encoding='utf-8',
            )
            self.assertEqual(modloader.find_steam_app_id(root), '5471710')

    def test_failed_steam_request_preserves_recovery_files(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'dirttown.exe').touch()
            source = root / 'source'
            (source / 'machines').mkdir(parents=True)
            (source / 'machines' / 'truck.toml').write_text('value = 1\n', encoding='utf-8')
            loader_archive.pack_directory(source, root / 'data.pack')
            override = root / 'mods' / 'BetterTruck' / 'machines' / 'truck.toml'
            override.parent.mkdir(parents=True)
            override.write_text('value = 2\n', encoding='utf-8')

            with patch.object(loader_session, 'find_steam_app_id', return_value='5471710'), patch.object(
                loader_session, 'ensure_game_stopped', return_value=None,
            ), patch.object(loader_session, 'snapshot', return_value={}), patch.object(
                loader_session, 'start_steam', side_effect=OSError('Steam launch request failed'),
            ):
                with self.assertRaisesRegex(OSError, 'Steam launch request failed'):
                    modloader.launch(root)

            self.assertTrue((root / 'data.pack').exists())
            self.assertTrue((root / 'modloader' / modloader.BACKUP).exists())
            self.assertTrue((root / 'modloader' / modloader.STATE).exists())

    def test_dynamic_overlay_launch_leaves_data_pack_untouched_and_skips_archive_build(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'dirttown.exe').touch()
            source = root / 'base'
            (source / 'machines').mkdir(parents=True)
            (source / 'machines' / 'truck.toml').write_text('value = 1\n', encoding='utf-8')
            loader_archive.pack_directory(source, root / 'data.pack')
            original_bytes = (root / 'data.pack').read_bytes()
            original_stat = (root / 'data.pack').stat()
            override = root / 'mods' / 'BetterTruck' / 'machines' / 'truck.toml'
            override.parent.mkdir(parents=True)
            override.write_text('value = 2\n', encoding='utf-8')
            dll = root / 'modloader' / hook_bridge.HOOK_DLL
            dll.parent.mkdir()
            dll.touch()
            log_path = root / 'modloader' / 'logs' / 'session.latest.log'
            log_path.parent.mkdir()
            log_path.touch()

            with patch.object(loader_session, 'find_steam_app_id', return_value='5471710'), \
                    patch.object(loader_session, 'ensure_game_stopped'), \
                    patch.object(loader_session, 'matching_process_state', return_value=([], [])), \
                    patch.object(loader_session, 'snapshot', return_value={}), \
                    patch.object(loader_session, 'start_steam') as start_steam, \
                    patch.object(loader_session, 'supervise', return_value=0), \
                    patch.object(loader_session, 'build', side_effect=AssertionError('archive build was called')):
                result = modloader.launch_dynamic(
                    root, startup_timeout=0.1, log_path=str(log_path))

            after_stat = (root / 'data.pack').stat()
            self.assertEqual(result, 0)
            start_steam.assert_called_once_with('5471710')
            self.assertEqual((root / 'data.pack').read_bytes(), original_bytes)
            self.assertEqual((after_stat.st_size, after_stat.st_mtime_ns, after_stat.st_ino),
                             (original_stat.st_size, original_stat.st_mtime_ns, original_stat.st_ino))
            self.assertFalse((root / 'modloader' / modloader.BACKUP).exists())
            self.assertFalse((root / 'modloader' / modloader.STATE).exists())
            self.assertFalse((root / 'modloader' / '.runtime').exists())

    def test_dynamic_overlay_enables_native_menu_by_default_and_avoids_redundant_archive_hashing(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'dirttown.exe').touch()
            source = root / 'base'
            (source / 'machines').mkdir(parents=True)
            (source / 'machines' / 'truck.toml').write_text('value = 1\n', encoding='utf-8')
            loader_archive.pack_directory(source, root / 'data.pack')
            override = root / 'mods' / 'BetterTruck' / 'machines' / 'truck.toml'
            override.parent.mkdir(parents=True)
            override.write_text('value = 2\n', encoding='utf-8')
            dll = root / 'modloader' / hook_bridge.HOOK_DLL
            dll.parent.mkdir()
            dll.touch()
            log_path = root / 'modloader' / 'logs' / 'session.latest.log'
            log_path.parent.mkdir()
            log_path.touch()

            seen_native_menu = []
            real_write_active_mods = hook_bridge.write_active_mods

            def spy_write_active_mods(*args, **kwargs):
                seen_native_menu.append(kwargs.get('native_menu'))
                return real_write_active_mods(*args, **kwargs)

            real_fingerprint = modloader.archive_fingerprint
            fingerprint_calls = 0

            def spy_fingerprint(*args, **kwargs):
                nonlocal fingerprint_calls
                fingerprint_calls += 1
                return real_fingerprint(*args, **kwargs)

            with patch.object(loader_session, 'find_steam_app_id', return_value='5471710'), \
                    patch.object(loader_session, 'ensure_game_stopped'), \
                    patch.object(loader_session, 'matching_process_state', return_value=([], [])), \
                    patch.object(loader_session, 'snapshot', return_value={}), \
                    patch.object(loader_session, 'start_steam'), \
                    patch.object(loader_session, 'supervise', return_value=0), \
                    patch.object(loader_session, 'write_active_mods', side_effect=spy_write_active_mods), \
                    patch.object(loader_session, 'archive_fingerprint', side_effect=spy_fingerprint):
                result = modloader.launch_dynamic(root, startup_timeout=0.1, log_path=str(log_path))

            self.assertEqual(result, 0)
            self.assertEqual(seen_native_menu, [True])
            self.assertEqual(fingerprint_calls, 1)

    def test_archive_launch_enables_native_menu_by_default_with_safe_fallback_when_dll_missing(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'dirttown.exe').touch()
            source = root / 'base'
            (source / 'machines').mkdir(parents=True)
            (source / 'machines' / 'truck.toml').write_text('value = 1\n', encoding='utf-8')
            loader_archive.pack_directory(source, root / 'data.pack')
            override = root / 'mods' / 'BetterTruck' / 'machines' / 'truck.toml'
            override.parent.mkdir(parents=True)
            override.write_text('value = 2\n', encoding='utf-8')
            log_path = root / 'modloader' / 'logs' / 'session.latest.log'
            log_path.parent.mkdir(parents=True)
            log_path.touch()

            with patch.object(loader_session, 'find_steam_app_id', return_value='5471710'), \
                    patch.object(loader_session, 'ensure_game_stopped'), \
                    patch.object(loader_session, 'matching_process_state', return_value=([], [])), \
                    patch.object(loader_session, 'snapshot', return_value={}), \
                    patch.object(loader_session, 'start_steam') as start_steam, \
                    patch.object(loader_session, 'supervise', return_value=0):
                result = modloader.launch(root, startup_timeout=0.1, log_path=str(log_path))

            self.assertEqual(result, 0)
            start_steam.assert_called_once_with('5471710')

    def test_dynamic_overlay_cancels_if_source_changes_after_activation(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'dirttown.exe').touch()
            source = root / 'base'
            (source / 'machines').mkdir(parents=True)
            (source / 'machines' / 'truck.toml').write_text('value = 1\n', encoding='utf-8')
            loader_archive.pack_directory(source, root / 'data.pack')
            original_bytes = (root / 'data.pack').read_bytes()
            override = root / 'mods' / 'BetterTruck' / 'machines' / 'truck.toml'
            override.parent.mkdir(parents=True)
            override.write_text('value = 2\n', encoding='utf-8')

            def mutate_source_after_activation(*_args, **_kwargs):
                override.write_text('value = 3\n', encoding='utf-8')
                return None, None

            with patch.object(loader_session, 'find_steam_app_id', return_value='5471710'), \
                    patch.object(loader_session, 'ensure_game_stopped'), \
                    patch.object(loader_session, 'snapshot', return_value={}), \
                    patch.object(loader_session, '_prepare_mod_list_hook',
                                 side_effect=mutate_source_after_activation), \
                    patch.object(loader_session, 'start_steam') as start_steam, \
                    patch.object(loader_session, 'build',
                                 side_effect=AssertionError('archive build was called')):
                with self.assertRaisesRegex(RuntimeError, 'source changed after activation'):
                    modloader.launch_dynamic(root, startup_timeout=0.1)

            start_steam.assert_not_called()
            self.assertEqual((root / 'data.pack').read_bytes(), original_bytes)
            self.assertFalse((root / 'modloader' / '.runtime').exists())

    def test_launch_refuses_to_start_when_activated_mod_resource_differs(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'dirttown.exe').touch()
            source = root / 'source'
            (source / 'machines').mkdir(parents=True)
            (source / 'machines' / 'truck.toml').write_text('value = 1\n', encoding='utf-8')
            loader_archive.pack_directory(source, root / 'data.pack')
            original_pack = (root / 'data.pack').read_bytes()
            override = root / 'mods' / 'BetterTruck' / 'machines' / 'truck.toml'
            override.parent.mkdir(parents=True)
            override.write_text('value = 2\n', encoding='utf-8')
            real_hashes = modloader.archive_resource_hashes
            calls = 0

            def tampered_activation_hashes(archive, wanted):
                nonlocal calls
                calls += 1
                hashes = real_hashes(archive, wanted)
                if calls == 2:
                    return {name: '0' * 64 for name in hashes}
                return hashes

            with patch.object(loader_session, 'find_steam_app_id', return_value='5471710'), patch.object(
                loader_session, 'ensure_game_stopped', return_value=None,
            ), patch.object(loader_session, 'snapshot', return_value={}), patch.object(
                loader_session, 'archive_resource_hashes', side_effect=tampered_activation_hashes,
            ), patch.object(
                loader_archive, 'archive_resource_hashes', side_effect=tampered_activation_hashes,
            ), patch.object(loader_session, 'start_steam') as start_steam:
                with self.assertRaisesRegex(RuntimeError, 'unexpected mod resource content'):
                    modloader.launch(root)

            start_steam.assert_not_called()
            self.assertEqual(calls, 2)
            self.assertEqual((root / 'data.pack').read_bytes(), original_pack)
            self.assertFalse((root / 'modloader' / modloader.BACKUP).exists())
            self.assertFalse((root / 'modloader' / modloader.STATE).exists())


class ModValidationTests(unittest.TestCase):
    def test_stable_mod_id_is_used_in_session_identity(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            override = root / 'mods' / 'BetterTruck' / 'machines' / 'truck.toml'
            override.parent.mkdir(parents=True)
            override.write_text('value = 1\n', encoding='utf-8')
            (override.parents[1] / 'mod.toml').write_text(
                '[mod]\nid = "better-truck"\nenabled = true\npriority = 100\n', encoding='utf-8')

            overlay, identities = modloader.mods(
                root, {'machines/truck.toml'}, include_mod_ids=True)

            self.assertEqual(identities, {'BetterTruck': 'better-truck'})
            self.assertEqual(overlay['machines/truck.toml'][0], 'BetterTruck')

    def test_duplicate_stable_mod_ids_are_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for name, resource in (('One', 'a.toml'), ('Two', 'b.toml')):
                mod = root / 'mods' / name
                mod.mkdir(parents=True)
                (mod / 'mod.toml').write_text('[mod]\nid = "same-id"\n', encoding='utf-8')
                (mod / resource).write_text('value = 1\n', encoding='utf-8')

            with self.assertRaisesRegex(ValueError, 'Duplicate mod id'):
                modloader.mods(root, {'a.toml', 'b.toml'})

    def test_invalid_stable_mod_id_is_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            manifest = root / 'mods' / 'BadId' / 'mod.toml'
            manifest.parent.mkdir(parents=True)
            manifest.write_text('[mod]\nid = "../bad"\n', encoding='utf-8')

            with self.assertRaisesRegex(ValueError, 'Invalid mod id'):
                modloader.mods(root, set())

    def test_uppercase_toml_override_is_syntax_checked(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            override = root / 'mods' / 'Broken' / 'machines' / 'truck.TOML'
            override.parent.mkdir(parents=True)
            override.write_text('broken = [', encoding='utf-8')

            with self.assertRaises(ValueError):
                modloader.mods(root, {'machines/truck.TOML'})

    def test_manifest_enabled_must_be_a_boolean(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            manifest = root / 'mods' / 'BadManifest' / 'mod.toml'
            manifest.parent.mkdir(parents=True)
            manifest.write_text('[mod]\nenabled = "false"\n', encoding='utf-8')

            with self.assertRaisesRegex(ValueError, 'expected true or false'):
                modloader.mods(root, set())


class ModManagementTests(unittest.TestCase):
    def test_enable_and_disable_commands_preserve_other_manifest_settings(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            manifest = root / 'mods' / 'BetterTruck' / 'mod.toml'
            manifest.parent.mkdir(parents=True)
            manifest.write_text(
                '# Keep this note\n[mod]\nid = "better-truck"\npriority = 120\nenabled = false # temporarily off\n\n[author]\nname = "John Doe"\n',
                encoding='utf-8',
            )

            modloader.set_mod_enabled(root, 'BetterTruck', True)
            self.assertIn('enabled = true # temporarily off', manifest.read_text(encoding='utf-8'))
            modloader.set_mod_enabled(root, 'BetterTruck', False)
            updated = manifest.read_text(encoding='utf-8')
            self.assertIn('priority = 120', updated)
            self.assertIn('[author]\nname = "John Doe"', updated)
            self.assertIn('enabled = false # temporarily off', updated)

    def test_enable_command_creates_manifest_for_existing_mod(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'mods' / 'NewMod').mkdir(parents=True)

            modloader.set_mod_enabled(root, 'NewMod', True)

            self.assertEqual(tomllib.loads((root / 'mods' / 'NewMod' / 'mod.toml').read_text())['mod']['enabled'], True)

    def test_profile_command_creates_valid_profile_for_existing_folders(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'mods' / 'BetterTruck').mkdir(parents=True)
            (root / 'mods' / 'BetterDozer').mkdir()

            path = modloader.create_profile(root, 'TestSet', ['BetterTruck', 'betterdozer'])

            self.assertEqual(path, root / 'modloader' / 'profiles' / 'TestSet.toml')
            self.assertEqual(modloader.read_profile(root, 'TestSet'), {'bettertruck', 'betterdozer'})

    def test_profile_command_rejects_missing_or_duplicate_mods_without_partial_file(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'mods' / 'BetterTruck').mkdir(parents=True)

            with self.assertRaisesRegex(FileNotFoundError, 'not found'):
                modloader.create_profile(root, 'Missing', ['NoSuchMod'])
            with self.assertRaisesRegex(ValueError, 'Duplicate mod'):
                modloader.create_profile(root, 'Duplicate', ['BetterTruck', 'bettertruck'])
            self.assertFalse((root / 'modloader' / 'profiles' / 'Missing.toml').exists())
            self.assertFalse((root / 'modloader' / 'profiles' / 'Duplicate.toml').exists())

    def test_central_load_order_overrides_mod_toml_priority_and_enabled_state(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            mod_a = root / 'mods' / 'ModA'
            mod_b = root / 'mods' / 'ModB'
            mod_c = root / 'mods' / 'ModC'
            for mod, prio, enabled in ((mod_a, 500, True), (mod_b, 1, False), (mod_c, 10, True)):
                (mod / 'machines').mkdir(parents=True)
                (mod / 'mod.toml').write_text(
                    f'[mod]\nid = "{mod.name.lower()}"\nenabled = {str(enabled).lower()}\npriority = {prio}\n',
                    encoding='utf-8')
                (mod / 'machines' / 'truck.toml').write_text(f'owner = "{mod.name}"\n', encoding='utf-8')
            # Invalid TOML in a mod that will be disabled via load-order.toml must not block launch.
            (mod_c / 'machines' / 'broken.toml').write_text('broken = [', encoding='utf-8')

            modloader.save_load_order(root, [
                {'name': 'ModB', 'enabled': True},
                {'name': 'ModA', 'enabled': True},
                {'name': 'ModC', 'enabled': False},
                {'name': 'DeletedMod', 'enabled': True},
            ])

            overlay, rows, conflicts = modloader.analyze_mods(
                root, {'machines/truck.toml', 'machines/broken.toml'})

            self.assertEqual(overlay['machines/truck.toml'][0], 'ModB')
            self.assertEqual([row['name'] for row in rows], ['ModB', 'ModA', 'ModC'])
            self.assertEqual([row['status'] for row in rows], ['active', 'active', 'disabled'])
            self.assertEqual(conflicts[0]['winner'], 'ModB')
            self.assertEqual(conflicts[0]['losers'], ['ModA'])
            # Disabled ModC still exposes its valid archive resource paths and flags its broken TOML.
            self.assertEqual(rows[2]['files'], ['machines/truck.toml'])
            self.assertIn('Invalid TOML in machines/broken.toml', rows[2]['validation_error'])

            # CLI set_mod_enabled stays synchronized with modloader/load-order.toml.
            modloader.set_mod_enabled(root, 'ModB', False)
            updated_order = modloader.read_load_order(root)
            self.assertEqual(updated_order[0], {'name': 'ModB', 'enabled': False})

    def test_mod_metadata_and_rollback_on_failed_apply_and_restart(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'dirttown.exe').touch()
            source = root / 'base'
            (source / 'machines').mkdir(parents=True)
            (source / 'machines' / 'truck.toml').write_text('owner = "vanilla"\n', encoding='utf-8')
            loader_archive.pack_directory(source, root / 'data.pack')
            good = root / 'mods' / 'GoodMod'
            (good / 'machines').mkdir(parents=True)
            (good / 'mod.toml').write_text(
                '[mod]\nid = "good-mod"\nname = "Good Mod"\nversion = "2.1"\n'
                'author = "John Doe"\ndescription = "Clean override"\nenabled = true\n',
                encoding='utf-8')
            (good / 'machines' / 'truck.toml').write_text('owner = "good"\n', encoding='utf-8')
            bad = root / 'mods' / 'BadMod'
            (bad / 'machines').mkdir(parents=True)
            (bad / 'mod.toml').write_text('[mod]\nid = "bad-mod"\nenabled = false\n', encoding='utf-8')
            (bad / 'machines' / 'truck.toml').write_text('broken = [', encoding='utf-8')
            modloader.save_load_order(root, [
                {'name': 'GoodMod', 'enabled': True},
                {'name': 'BadMod', 'enabled': False},
            ], overlay_mode='ARCHIVE')
            log_path = root / 'modloader' / 'logs' / 'session.latest.log'
            log_path.parent.mkdir(parents=True)
            log_path.touch()

            overlay, rows, _conflicts = modloader.analyze_mods(root, {'machines/truck.toml'})
            self.assertEqual(overlay['machines/truck.toml'][0], 'GoodMod')
            self.assertEqual(rows[0]['display_name'], 'Good Mod')
            self.assertEqual(rows[0]['version'], '2.1')
            self.assertEqual(rows[0]['author'], 'John Doe')
            self.assertEqual(rows[0]['description'], 'Clean override')
            self.assertIn('Invalid TOML', rows[1]['validation_error'])

            def fake_supervise(*_args, **_kwargs):
                runtime = root / 'modloader' / '.runtime'
                manifest = hook_bridge.read_active_mods_manifest(runtime / hook_bridge.MANIFEST_NAME)
                hex_text = lambda s: s.encode('utf-8').hex().upper()
                (runtime / 'pending-config.4242.tsv').write_text('\n'.join([
                    hook_bridge.PENDING_CONFIG_MAGIC,
                    f'SESSION\t{manifest["session_id"]}',
                    'PID\t4242',
                    'ACTION\tAPPLY_AND_RESTART',
                    'MODE\tARCHIVE',
                    f'MOD\t{hex_text("GoodMod")}\t1',
                    f'MOD\t{hex_text("BadMod")}\t1',
                ]) + '\n', encoding='ascii')
                return 0

            with patch.object(loader_session, 'find_steam_app_id', return_value='5471710'), \
                    patch.object(loader_session, 'ensure_game_stopped'), \
                    patch.object(loader_session, 'matching_process_state', return_value=([], [])), \
                    patch.object(loader_session, 'snapshot', return_value={}), \
                    patch.object(loader_session, 'start_steam'), \
                    patch.object(loader_session, 'supervise', side_effect=fake_supervise):
                result = modloader.launch(
                    root, startup_timeout=0.1, log_path=str(log_path), restart_delay=0)

            self.assertEqual(result, 1)
            self.assertEqual(modloader.read_load_order(root), [
                {'name': 'GoodMod', 'enabled': True},
                {'name': 'BadMod', 'enabled': False},
            ])

    def test_colored_cli_formatter_and_default_mode_fallback(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'dirttown.exe').write_bytes(b'unverified build')
            self.assertEqual(modloader._resolve_default_overlay_mode(root), 'ARCHIVE')
            self.assertEqual(modloader._resolve_default_overlay_mode(root, 'DYNAMIC'), 'DYNAMIC')

        import logging
        record = logging.LogRecord(
            'modloader', logging.INFO, __file__, 1,
            '#1 Mod: BetterTruck | active | READ_OK | config.toml', (), None)
        plain = modloader.ColorLogFormatter(use_color=False).format(record)
        colored = modloader.ColorLogFormatter(use_color=True).format(record)
        self.assertNotIn('\x1b[', plain)
        self.assertIn('\x1b[', colored)
        self.assertIn('READ_OK', colored)
        with patch.dict(os.environ, {'NO_COLOR': '1'}, clear=False):
            self.assertFalse(loader_cli._should_use_color(sys.stdout))
        self.assertFalse(loader_cli._should_use_color(sys.stdout, no_color=True))

    def test_active_profile_persists_in_load_order_and_falls_back_if_missing(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'mods' / 'ModA').mkdir(parents=True)
            modloader.create_profile(root, 'VanillaPlus', ['ModA'])
            modloader.save_load_order(
                root, [{'name': 'ModA', 'enabled': True}],
                overlay_mode='DYNAMIC', active_profile='VanillaPlus')

            cfg = modloader.read_load_order_config(root)
            self.assertEqual(cfg['active_profile'], 'VanillaPlus')
            self.assertEqual(modloader._resolve_default_profile(root), 'VanillaPlus')
            self.assertEqual(modloader._resolve_default_profile(root, 'Explicit'), 'Explicit')

            # Clearing active_profile sets it back to None.
            modloader.save_load_order(root, [{'name': 'ModA', 'enabled': True}], active_profile='')
            self.assertIsNone(modloader.read_load_order_config(root)['active_profile'])

            # Missing saved profile safely falls back to None instead of failing launch.
            modloader.save_load_order(root, [{'name': 'ModA', 'enabled': True}], active_profile='DeletedProfile')
            self.assertIsNone(modloader._resolve_default_profile(root))

    def test_set_order_cli_promotes_selected_mods_and_preserves_enabled_flags(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for name in ('ModA', 'ModB', 'ModC'):
                (root / 'mods' / name).mkdir(parents=True)
            modloader.save_load_order(root, [
                {'name': 'ModA', 'enabled': True},
                {'name': 'ModB', 'enabled': False},
                {'name': 'ModC', 'enabled': True},
            ])

            modloader.set_load_order_cli(root, ['ModC', 'ModB'])
            self.assertEqual(modloader.read_load_order(root), [
                {'name': 'ModC', 'enabled': True},
                {'name': 'ModB', 'enabled': False},
                {'name': 'ModA', 'enabled': True},
            ])

    def test_install_mod_zip_extracts_valid_packages_and_rejects_unsafe_ones(self):
        import zipfile
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source = root / 'base'
            (source / 'machines').mkdir(parents=True)
            (source / 'machines' / 'truck.toml').write_text('value = 1\n', encoding='utf-8')
            loader_archive.pack_directory(source, root / 'data.pack')
            modloader.save_load_order(root, [])

            wrapped_zip = root / 'wrapped.zip'
            with zipfile.ZipFile(wrapped_zip, 'w') as zf:
                zf.writestr('BetterTruck/mod.toml', '[mod]\nid = "better-truck"\nenabled = true\n')
                zf.writestr('BetterTruck/machines/truck.toml', 'value = 2\n')
            dest = modloader.install_mod_zip(root, wrapped_zip)
            self.assertEqual(dest, root / 'mods' / 'BetterTruck')
            self.assertTrue((dest / 'machines' / 'truck.toml').is_file())
            self.assertEqual(modloader.read_load_order(root), [{'name': 'BetterTruck', 'enabled': True}])

            # Duplicate install is refused cleanly.
            with self.assertRaises(FileExistsError):
                modloader.install_mod_zip(root, wrapped_zip)

            # Flat ZIP derives mod folder name from archive stem.
            flat_zip = root / 'FlatMod.zip'
            with zipfile.ZipFile(flat_zip, 'w') as zf:
                zf.writestr('machines/truck.toml', 'value = 3\n')
            flat_dest = modloader.install_mod_zip(root, flat_zip)
            self.assertEqual(flat_dest, root / 'mods' / 'FlatMod')

            # Reject path traversal and unknown archive resource without leaving leftovers.
            bad_traversal = root / 'evil.zip'
            with zipfile.ZipFile(bad_traversal, 'w') as zf:
                zf.writestr('../escape.txt', 'nope')
            with self.assertRaisesRegex(ValueError, 'traversal'):
                modloader.install_mod_zip(root, bad_traversal)

            bad_resource = root / 'unknown.zip'
            with zipfile.ZipFile(bad_resource, 'w') as zf:
                zf.writestr('UnknownMod/not_in_pack.toml', 'x = 1\n')
            with self.assertRaisesRegex(ValueError, 'unknown resource'):
                modloader.install_mod_zip(root, bad_resource)
            self.assertFalse((root / 'mods' / 'UnknownMod').exists())

    def test_mod_report_includes_v6_load_order_and_conflicts_and_dynamic_restart_skips_archive_recheck(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'dirttown.exe').touch()
            source = root / 'base'
            (source / 'machines').mkdir(parents=True)
            (source / 'machines' / 'truck.toml').write_text('owner = "vanilla"\n', encoding='utf-8')
            loader_archive.pack_directory(source, root / 'data.pack')
            for name in ('ModA', 'ModB'):
                mod = root / 'mods' / name
                (mod / 'machines').mkdir(parents=True)
                (mod / 'machines' / 'truck.toml').write_text(f'owner = "{name}"\n', encoding='utf-8')
            dll = root / 'modloader' / hook_bridge.HOOK_DLL
            dll.parent.mkdir(parents=True)
            dll.touch()
            log_path = root / 'modloader' / 'logs' / 'session.latest.log'
            log_path.parent.mkdir(parents=True)
            log_path.touch()

            archive_check_calls = 0
            real_archive_check = modloader.archive_check

            def spy_archive_check(path, destination=None):
                nonlocal archive_check_calls
                archive_check_calls += 1
                return real_archive_check(path, destination)

            reports_seen = []

            def fake_supervise(*_args, **_kwargs):
                runtime = root / 'modloader' / '.runtime'
                manifest = hook_bridge.read_active_mods_manifest(runtime / hook_bridge.MANIFEST_NAME)
                reports_seen.append(modloader.collect_mod_report(root))
                if len(reports_seen) == 1:
                    hex_text = lambda s: s.encode('utf-8').hex().upper()
                    (runtime / 'pending-config.4242.tsv').write_text('\n'.join([
                        hook_bridge.PENDING_CONFIG_MAGIC,
                        f'SESSION\t{manifest["session_id"]}',
                        'PID\t4242',
                        'ACTION\tAPPLY_AND_RESTART',
                        'MODE\tDYNAMIC',
                        f'MOD\t{hex_text("ModA")}\t1',
                        f'MOD\t{hex_text("ModB")}\t1',
                    ]) + '\n', encoding='ascii')
                return 0

            with patch.object(loader_session, 'find_steam_app_id', return_value='5471710'), \
                    patch.object(loader_session, 'ensure_game_stopped'), \
                    patch.object(loader_session, 'matching_process_state', return_value=([], [])), \
                    patch.object(loader_session, 'snapshot', return_value={}), \
                    patch.object(loader_session, 'start_steam'), \
                    patch.object(loader_session, 'supervise', side_effect=fake_supervise), \
                    patch.object(loader_session, 'archive_check', side_effect=spy_archive_check):
                result = modloader.launch_dynamic(
                    root, startup_timeout=0.1, log_path=str(log_path), restart_delay=0)

            self.assertEqual(result, 0)
            self.assertEqual(archive_check_calls, 1)
            self.assertEqual(len(reports_seen), 2)
            second_report = reports_seen[1]
            self.assertEqual([row['name'] for row in second_report['load_order']], ['ModA', 'ModB'])
            self.assertEqual(second_report['conflicts'], [{
                'resource': 'machines/truck.toml', 'winner': 'ModA', 'losers': ['ModB'],
            }])

    def test_apply_and_restart_rebuilds_archive_and_relaunches_with_new_load_order(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'dirttown.exe').touch()
            source = root / 'base'
            (source / 'machines').mkdir(parents=True)
            (source / 'machines' / 'truck.toml').write_text('owner = "vanilla"\n', encoding='utf-8')
            loader_archive.pack_directory(source, root / 'data.pack')
            for name, prio in (('ModA', 100), ('ModB', 10)):
                mod = root / 'mods' / name
                (mod / 'machines').mkdir(parents=True)
                (mod / 'mod.toml').write_text(
                    f'[mod]\nid = "{name.lower()}"\nenabled = true\npriority = {prio}\n',
                    encoding='utf-8')
                (mod / 'machines' / 'truck.toml').write_text(f'owner = "{name}"\n', encoding='utf-8')
            log_path = root / 'modloader' / 'logs' / 'session.latest.log'
            log_path.parent.mkdir(parents=True)
            log_path.touch()

            winners_seen = []

            def fake_supervise(*_args, **_kwargs):
                runtime = root / 'modloader' / '.runtime'
                manifest = hook_bridge.read_active_mods_manifest(runtime / hook_bridge.MANIFEST_NAME)
                winners_seen.append(manifest['resources']['machines/truck.toml'][0])
                if len(winners_seen) == 1:
                    hex_text = lambda s: s.encode('utf-8').hex().upper()
                    (runtime / 'pending-config.4242.tsv').write_text('\n'.join([
                        hook_bridge.PENDING_CONFIG_MAGIC,
                        f'SESSION\t{manifest["session_id"]}',
                        'PID\t4242',
                        'ACTION\tAPPLY_AND_RESTART',
                        f'MOD\t{hex_text("ModB")}\t1',
                        f'MOD\t{hex_text("ModA")}\t1',
                    ]) + '\n', encoding='ascii')
                return 0

            with patch.object(loader_session, 'find_steam_app_id', return_value='5471710'), \
                    patch.object(loader_session, 'ensure_game_stopped'), \
                    patch.object(loader_session, 'matching_process_state', return_value=([], [])), \
                    patch.object(loader_session, 'snapshot', return_value={}), \
                    patch.object(loader_session, 'start_steam') as start_steam, \
                    patch.object(loader_session, 'supervise', side_effect=fake_supervise):
                result = modloader.launch(
                    root, startup_timeout=0.1, log_path=str(log_path), restart_delay=0)

            self.assertEqual(result, 0)
            self.assertEqual(winners_seen, ['ModA', 'ModB'])
            self.assertEqual(start_steam.call_count, 2)
            self.assertEqual(modloader.read_load_order(root), [
                {'name': 'ModB', 'enabled': True},
                {'name': 'ModA', 'enabled': True},
            ])
            self.assertFalse((root / 'modloader' / '.runtime').exists())

    def test_save_only_pending_config_updates_load_order_without_restarting(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'dirttown.exe').touch()
            source = root / 'base'
            (source / 'machines').mkdir(parents=True)
            (source / 'machines' / 'truck.toml').write_text('owner = "vanilla"\n', encoding='utf-8')
            loader_archive.pack_directory(source, root / 'data.pack')
            override = root / 'mods' / 'ModA' / 'machines' / 'truck.toml'
            override.parent.mkdir(parents=True)
            override.write_text('owner = "ModA"\n', encoding='utf-8')
            dll = root / 'modloader' / hook_bridge.HOOK_DLL
            dll.parent.mkdir()
            dll.touch()
            log_path = root / 'modloader' / 'logs' / 'session.latest.log'
            log_path.parent.mkdir()
            log_path.touch()

            def fake_supervise(*_args, **_kwargs):
                runtime = root / 'modloader' / '.runtime'
                manifest = hook_bridge.read_active_mods_manifest(runtime / hook_bridge.MANIFEST_NAME)
                hex_text = lambda s: s.encode('utf-8').hex().upper()
                (runtime / 'pending-config.5151.tsv').write_text('\n'.join([
                    hook_bridge.PENDING_CONFIG_MAGIC,
                    f'SESSION\t{manifest["session_id"]}',
                    'PID\t5151',
                    'ACTION\tSAVE',
                    'DEBUG\t1',
                    f'MOD\t{hex_text("ModA")}\t0',
                ]) + '\n', encoding='ascii')
                return 0

            with patch.object(loader_session, 'find_steam_app_id', return_value='5471710'), \
                    patch.object(loader_session, 'ensure_game_stopped'), \
                    patch.object(loader_session, 'matching_process_state', return_value=([], [])), \
                    patch.object(loader_session, 'snapshot', return_value={}), \
                    patch.object(loader_session, 'start_steam') as start_steam, \
                    patch.object(loader_session, 'supervise', side_effect=fake_supervise):
                result = modloader.launch_dynamic(
                    root, startup_timeout=0.1, log_path=str(log_path), restart_delay=0)

            self.assertEqual(result, 0)
            start_steam.assert_called_once_with('5471710')
            cfg = modloader.read_config(root)
            self.assertEqual(cfg['mods'], [{'name': 'ModA', 'enabled': False}])
            self.assertIs(cfg['debug'], True)
            self.assertFalse((root / 'modloader' / '.runtime').exists())


class ModReportTests(unittest.TestCase):
    def _prepare_live_report(self, root, parser_error=False, dynamic=False):
        source = root / 'base'
        source.mkdir()
        (source / 'asset.bin').write_bytes(b'original')
        loader_archive.pack_directory(source, root / 'data.pack')
        mod_file = root / 'mods' / 'BetterTruck' / 'asset.bin'
        mod_file.parent.mkdir(parents=True)
        mod_file.write_bytes(b'modded')
        overlay = {'asset.bin': ('BetterTruck', mod_file)}
        mod_id = 'better-truck'
        if dynamic:
            resource_hash = modloader.digest(mod_file)
        else:
            modloader.build(root, root / 'prepared.pack', overlay)
            os.replace(root / 'prepared.pack', root / 'data.pack')
            resource_hash = modloader.archive_resource_hashes(root / 'data.pack', {'asset.bin'})['asset.bin']
        archive_hash = modloader.digest(root / 'data.pack')
        session_id = 'a' * 32
        manifest = hook_bridge.write_active_mods(
            root, overlay, root / 'session.log', session_id=session_id,
            mod_ids={'BetterTruck': mod_id}, file_hashes={'asset.bin': resource_hash},
            archive_hash=archive_hash, overlay_mode='DYNAMIC' if dynamic else 'ARCHIVE')
        hook_path = manifest.parent / 'hook-status.4242.tsv'
        hook_path.write_text(
            f'{hook_bridge.HOOK_STATUS_MAGIC}\nSESSION\t{session_id}\nPID\t4242\nSTATE\tREADY\n'
            f'VERSION\t{hook_bridge.HOOK_VERSION}\nRESOURCE_API\tACTIVE\n',
            encoding='ascii')
        api_path = manifest.parent / 'resource-api.4242.tsv'
        hex_text = lambda value: value.encode('utf-8').hex().upper()
        api_path.write_text('\n'.join([
            hook_bridge.RESOURCE_API_MAGIC,
            f'SESSION\t{session_id}', 'PID\t4242', 'STATE\tACTIVE',
            f'ARCHIVE\t{archive_hash}', f'GAME\t{"b" * 64}',
            'HOOK_CALLS\t7', 'MOD_RESOURCE_CALLS\t1', 'PARSER_HOOK\tACTIVE',
            f'MODE\t{"DYNAMIC" if dynamic else "ARCHIVE"}', 'EVENTS_DROPPED\t0',
            'SUMMARY\t1\t0\t0\t1\t1\t0',
            f'MOD\t{hex_text(mod_id)}\t{hex_text("BetterTruck")}\t1\t0\t0\t1\t1',
            f'FILE\t{hex_text("asset.bin")}\t{hex_text(mod_id)}\t{hex_text("BetterTruck")}\t'
            f'{resource_hash}\tREAD_OK\t1\t1\t0',
        ]) + '\n', encoding='ascii')
        if dynamic:
            with api_path.open('a', encoding='ascii') as stream:
                stream.write(
                    f'EVENT\t1\t10\tRESOURCE_OPEN\t{hex_text("asset.bin")}\t{hex_text(mod_id)}\t'
                    f'{hex_text("BetterTruck")}\tOVERRIDDEN\tMOD\t6\t\n')
        if parser_error:
            with api_path.open('a', encoding='ascii') as stream:
                stream.write(
                    f'PARSER_ERROR\t{hex_text("asset.bin")}\t{hex_text(mod_id)}\t'
                    f'{hex_text("BetterTruck")}\t{hex_text("fatal: asset.bin: invalid model data")}\t1\n')
        return manifest, hook_path, api_path

    def test_report_combines_archive_hook_and_resource_evidence_and_exports_json(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            self._prepare_live_report(root)

            report = modloader.collect_mod_report(root, pid=4242)
            output = modloader.show_mod_report(root, pid=4242, output_path='exported-report.json')

            self.assertTrue(report['session']['archive_matches_current'])
            self.assertTrue(report['session']['hook_ready'])
            self.assertEqual(report['mods'][0]['resources'][0]['read_state'], 'READ_OK')
            self.assertEqual(report['mods'][0]['resources'][0]['archive_presence_now'], 'VERIFIED_PRESENT')
            self.assertEqual(report['mods'][0]['resources'][0]['parser_state'], 'NO_ERROR_REPORTED')
            self.assertTrue((root / 'modloader' / 'reports' / modloader.REPORT_NAME).is_file())
            self.assertTrue((root / 'exported-report.json').is_file())
            self.assertEqual(output, 0)

    def test_saved_report_remains_exportable_after_session_files_are_removed(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            manifest, hook_path, api_path = self._prepare_live_report(root)
            report = modloader.collect_mod_report(root, pid=4242)
            modloader._save_final_mod_report(root, manifest, debug=True)
            manifest.unlink()
            hook_path.unlink()
            api_path.unlink()

            saved = modloader.collect_mod_report(root)

            self.assertEqual(saved['session']['session_id'], report['session']['session_id'])
            self.assertEqual(saved['mods'][0]['resources'][0]['read_state'], 'READ_OK')

    def test_report_shows_parser_error_with_resource_and_owning_mod(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            self._prepare_live_report(root, parser_error=True)

            report = modloader.collect_mod_report(root, pid=4242)

            mod = report['mods'][0]
            resource = mod['resources'][0]
            self.assertEqual(mod['name'], 'BetterTruck')
            self.assertEqual(resource['path'], 'asset.bin')
            self.assertEqual(resource['parser_state'], 'ERROR_REPORTED')
            self.assertIn('fatal: asset.bin: invalid model data', resource['parser_errors'][0]['message'])

    def test_dynamic_report_identifies_source_file_and_mod_event_without_claiming_pack_presence(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            self._prepare_live_report(root, dynamic=True)

            report = modloader.collect_mod_report(root, pid=4242)

        mod = report['mods'][0]
        resource = mod['resources'][0]
        self.assertEqual(report['session']['overlay_mode'], 'DYNAMIC')
        self.assertTrue(report['session']['archive_matches_current'])
        self.assertEqual(mod['active_overrides'], 1)
        self.assertEqual(mod['archive_verified_overrides'], 0)
        self.assertEqual(resource['archive_presence_now'], 'NOT_PACKED')
        self.assertEqual(resource['source_file'], 'BetterTruck/asset.bin')
        self.assertEqual(report['session']['events'][0]['source'], 'MOD')


class RuntimeArtifactTests(unittest.TestCase):
    def test_log_rotation_keeps_five_files_and_one_latest_marker(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            logs = root / 'modloader' / 'logs'
            base_time = time.time_ns() - 10_000_000_000
            for index in range(6):
                day = logs / f'2025-01-{index + 1:02d}'
                day.mkdir(parents=True)
                suffix = '.latest.log' if index == 5 else '.log'
                path = day / f'12-00-00-{index:06d}{suffix}'
                path.write_text(f'old log {index}', encoding='utf-8')
                os.utime(path, ns=(base_time + index, base_time + index))

            handler = modloader.setup_log_file(root, debug=True)
            handler.close()
            files = list(logs.rglob('*.log'))

            self.assertLessEqual(len(files), 5)
            self.assertEqual(sum(path.name.endswith('.latest.log') for path in files), 1)

    def test_legacy_runtime_files_are_migrated_and_cleaned(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'modloader.log').write_text('old log', encoding='utf-8')
            (root / 'modloader-session.json').write_text('{"status":"exited"}', encoding='utf-8')
            (root / 'modloader.lock').write_bytes(b'0')

            with modloader.lock(root):
                modloader.migrate_legacy_session(root)
                handler = modloader.setup_log_file(root, debug=True)
                handler.close()

            self.assertFalse((root / 'modloader.log').exists())
            self.assertFalse((root / 'modloader-session.json').exists())
            self.assertFalse((root / 'modloader.lock').exists())
            self.assertFalse((root / 'modloader' / 'modloader.lock').exists())
            self.assertTrue(any(path.read_text(encoding='utf-8') == 'old log' for path in (root / 'modloader' / 'logs').rglob('*.log')))

    def test_v083_config_state_migration_and_debug_logging_cleanup(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            work = root / 'modloader'
            work.mkdir()
            (work / 'load-order.toml').write_text(
                '[load_order]\nversion = 1\noverlay_mode = "DYNAMIC"\n\n[[mods]]\nname = "ModA"\nenabled = true\n',
                encoding='utf-8',
            )
            modloader.migrate_legacy_config(root)
            self.assertTrue((work / 'config.toml').is_file())
            self.assertFalse((work / 'load-order.toml').exists())
            cfg = modloader.read_config(root)
            self.assertEqual(cfg['overlay_mode'], 'DYNAMIC')
            self.assertIs(cfg['debug'], False)
            self.assertEqual(cfg['mods'], [{'name': 'ModA', 'enabled': True}])

            (root / 'data.pack').write_bytes(b'fake pack bytes')
            fp = modloader.archive_fingerprint(root)
            (work / 'game-archive.json').write_text(
                json.dumps({'schema': 1, **fp, 'recorded_at': '2026-12-02T00:00:00+00:00'}),
                encoding='utf-8',
            )
            status, _cur, _exp = modloader.archive_baseline_status(root)
            self.assertEqual(status, 'match')
            self.assertTrue((work / '.state.json').is_file())
            self.assertFalse((work / 'game-archive.json').exists())

            import logging
            logger = logging.getLogger('modloader')
            h_clean = modloader.setup_log_file(root, debug=False)
            logger.addHandler(h_clean)
            logger.info('clean info line')
            modloader.finalize_log_file(h_clean)
            self.assertFalse((work / 'last.log').exists())

            h_warn = modloader.setup_log_file(root, debug=False)
            logger.addHandler(h_warn)
            logger.warning('something went wrong')
            modloader.finalize_log_file(h_warn)
            self.assertTrue((work / 'last.log').is_file())
            self.assertIn('something went wrong', (work / 'last.log').read_text(encoding='utf-8'))

            manifest_dir = modloader.runtime_dir(root, create=True)
            manifest = hook_bridge.write_active_mods(
                root, {}, work / 'last.log', session_id='a' * 32,
                mod_ids={}, file_hashes={}, archive_hash=fp['sha256'])
            modloader._save_final_mod_report(root, manifest, debug=False, had_issues=False)
            self.assertFalse((work / 'reports' / modloader.REPORT_NAME).exists())
            modloader._save_final_mod_report(root, manifest, debug=True, had_issues=False)
            self.assertTrue((work / 'reports' / modloader.REPORT_NAME).is_file())
            modloader.cleanup_runtime_dir(root)
            self.assertFalse(manifest_dir.exists())

    def test_v084_lua_script_discovery_zip_install_and_dynamic_manifest_hashing(self):
        import zipfile
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'dirttown.exe').touch()
            source = root / 'base'
            (source / 'machines').mkdir(parents=True)
            (source / 'machines' / 'truck.toml').write_text('mass = 1000\n', encoding='utf-8')
            loader_archive.pack_directory(source, root / 'data.pack')

            # Pure-Lua mod ZIP installs cleanly without needing full data.pack overrides.
            zip_path = root / 'LuaPatchMod.zip'
            lua_code = 'dt.on_resource("machines/truck.toml", function(ctx) return ctx.text end)\n'
            with zipfile.ZipFile(zip_path, 'w') as zf:
                zf.writestr('LuaPatchMod/mod.toml', '[mod]\nid = "lua-patch"\nauthor = "John Doe"\n')
                zf.writestr('LuaPatchMod/scripts/init.lua', lua_code)
            installed = modloader.install_mod_zip(root, zip_path)
            self.assertTrue((installed / 'scripts' / 'init.lua').is_file())

            overlay, rows, conflicts = modloader.analyze_mods(root, {'machines/truck.toml'})
            self.assertEqual(overlay, {})
            self.assertEqual(conflicts, [])
            self.assertEqual(len(rows), 1)
            self.assertEqual(rows[0]['scripts'], ['scripts/init.lua'])
            self.assertEqual(rows[0]['status'], 'active')

            dll = root / 'modloader' / hook_bridge.HOOK_DLL
            dll.parent.mkdir(parents=True, exist_ok=True)
            dll.touch()
            log_path = root / 'modloader' / 'last.log'
            log_path.touch()

            seen_scripts = []

            def fake_supervise(*_args, **_kwargs):
                manifest = hook_bridge.read_active_mods_manifest(
                    root / 'modloader' / '.runtime' / hook_bridge.MANIFEST_NAME)
                seen_scripts.extend(manifest['scripts'])
                return 0

            with patch.object(loader_session, 'find_steam_app_id', return_value='5471710'), \
                    patch.object(loader_session, 'ensure_game_stopped'), \
                    patch.object(loader_session, 'matching_process_state', return_value=([], [])), \
                    patch.object(loader_session, 'snapshot', return_value={}), \
                    patch.object(loader_session, 'start_steam'), \
                    patch.object(loader_session, 'supervise', side_effect=fake_supervise):
                rc = modloader.launch_dynamic(root, startup_timeout=0.1, log_path=str(log_path))

            self.assertEqual(rc, 0)
            self.assertEqual(len(seen_scripts), 1)
            self.assertEqual(seen_scripts[0]['mod_id'], 'lua-patch')
            self.assertEqual(seen_scripts[0]['source_path'], 'LuaPatchMod/scripts/init.lua')
            self.assertEqual(seen_scripts[0]['sha256'], hashlib.sha256(lua_code.encode('utf-8')).hexdigest())


class PackCommandTests(unittest.TestCase):
    def prepare(self, root):
        data = root / 'data'
        data.mkdir()
        (data / 'asset.txt').write_text('from unpacked data', encoding='utf-8')
        # The legacy nested output must not be packed as a game resource.
        (data / 'data.pack').write_bytes(b'legacy nested pack')

    def resource_names(self, archive):
        with archive.open('rb') as stream:
            return [record[0] for record in unpack_digp.entries(stream)]

    def test_pack_replaces_root_archive_and_saves_data_old(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            self.prepare(root)
            old = root / 'data.pack'
            loader_archive.pack_directory(root / 'data', old)
            previous = old.read_bytes()

            modloader.pack_game_data(root)

            self.assertEqual((root / 'data.old').read_bytes(), previous)
            self.assertEqual(self.resource_names(root / 'data.pack'), ['asset.txt'])
            self.assertFalse((root / 'data' / 'data.pack').samefile(root / 'data.pack'))

    def test_pack_no_backup_replaces_root_archive_without_creating_data_old(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            self.prepare(root)
            old = root / 'data.pack'
            old.write_bytes(b'previous pack')

            modloader.pack_game_data(root, no_backup=True)

            self.assertFalse((root / 'data.old').exists())
            self.assertEqual(self.resource_names(root / 'data.pack'), ['asset.txt'])

    def test_pack_refuses_to_overwrite_an_existing_data_old(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            self.prepare(root)
            (root / 'data.pack').write_bytes(b'previous pack')
            (root / 'data.old').write_bytes(b'keep my old backup')

            with self.assertRaisesRegex(FileExistsError, 'data.old already exists'):
                modloader.pack_game_data(root)

            self.assertEqual((root / 'data.pack').read_bytes(), b'previous pack')
            self.assertEqual((root / 'data.old').read_bytes(), b'keep my old backup')

    def test_pack_refuses_to_start_when_game_is_running(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            original = root / 'data.pack'
            original.write_bytes(b'leave unchanged')
            with patch.object(loader_archive, 'ensure_game_stopped', side_effect=RuntimeError('game is running')):
                with self.assertRaisesRegex(RuntimeError, 'game is running'):
                    modloader.pack_game_data(root)
            self.assertEqual(original.read_bytes(), b'leave unchanged')

    def test_pack_rechecks_game_before_final_archive_replacement(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            self.prepare(root)
            loader_archive.pack_directory(root / 'data', root / 'data.pack')
            previous = (root / 'data.pack').read_bytes()
            checks = [None, None, None, RuntimeError('game started during packing')]

            with patch.object(loader_archive, 'ensure_game_stopped', side_effect=checks) as guard:
                with self.assertRaisesRegex(RuntimeError, 'game started during packing'):
                    modloader.pack_game_data(root)

            self.assertEqual(guard.call_count, 4)
            self.assertEqual((root / 'data.pack').read_bytes(), previous)
            self.assertFalse((root / 'data.old').exists())


@unittest.skipUnless(os.name == 'nt', 'Windows process tree tracking')
class ProcessTreeTests(unittest.TestCase):
    def test_supervisor_waits_for_child_after_launcher_exits(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'mods').mkdir()
            wrapper = "import subprocess,sys,time; subprocess.Popen([sys.executable,'-c','import time; time.sleep(1.5)']); time.sleep(0.2)"
            process = subprocess.Popen([sys.executable, '-c', wrapper], cwd=root)
            started = time.monotonic()
            result = monitor.supervise(process, root, {}, interval=0.2, heartbeat=60)
            elapsed = time.monotonic() - started
            self.assertEqual(result, 0)
            self.assertGreaterEqual(elapsed, 1.2)
            report = json.loads((root / 'modloader' / '.runtime' / 'session.json').read_text(encoding='utf-8'))
            self.assertEqual(report['status'], 'exited')

    def test_startup_timeout_tracks_game_launched_outside_launcher_tree(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'mods').mkdir()
            launcher = subprocess.Popen([sys.executable, '-c', 'pass'], cwd=root)
            game = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(0.7)'], cwd=root)
            with patch.object(monitor, 'matching_process_state', side_effect=lambda _: ([game.pid], []) if game.poll() is None else ([], [])):
                started = time.monotonic()
                result = monitor.supervise(
                    launcher, root, {}, interval=0.1, heartbeat=60,
                    game_executable=Path('steam-launched-game.exe'), startup_timeout=2,
                )
            self.assertEqual(result, 0)
            self.assertGreaterEqual(time.monotonic() - started, 0.5)
            report = json.loads((root / 'modloader' / '.runtime' / 'session.json').read_text(encoding='utf-8'))
            self.assertEqual(report['game_pid'], game.pid)
            self.assertEqual(report['status'], 'exited')

    def test_startup_timeout_reports_when_steam_never_starts_game(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'mods').mkdir()
            with patch.object(monitor, 'matching_process_state', return_value=([], [])):
                result = monitor.supervise(
                    None, root, {}, interval=0.1, heartbeat=60,
                    game_executable=Path('missing-game.exe'), startup_timeout=0.2,
                )
            self.assertEqual(result, 1)
            report = json.loads((root / 'modloader' / '.runtime' / 'session.json').read_text(encoding='utf-8'))
            self.assertEqual(report['status'], 'startup_timeout')


class ProcessUncertaintyTests(unittest.TestCase):
    def test_exited_parent_pid_is_not_used_to_adopt_unrelated_processes(self):
        class ProcessKernel:
            def __init__(self):
                self.opened = []

            def OpenProcess(self, access, inherit, pid):
                self.opened.append(pid)
                return pid

            def WaitForSingleObject(self, handle, milliseconds):
                return 0 if handle == 1 else 0x00000102

            def GetExitCodeProcess(self, handle, output):
                output._obj.value = 0
                return True

            def CloseHandle(self, handle):
                pass

        tree = monitor.ProcessTree()
        kernel = ProcessKernel()
        tree.kernel32 = kernel
        tree.roots.add(1)
        tree.observed.add(1)
        with patch.object(monitor, '_windows_processes', return_value={
            1: (0, 'parent.exe'), 2: (1, 'known-child.exe'),
        }):
            self.assertEqual(tree.active(False), [2])
        self.assertNotIn(1, tree.observed)

        with patch.object(monitor, '_windows_processes', return_value={
            2: (1, 'known-child.exe'),
            3: (1, 'unrelated-process.exe'),
            4: (2, 'known-grandchild.exe'),
        }):
            self.assertEqual(tree.active(False), [2, 4])
        self.assertNotIn(3, kernel.opened)

    def test_process_tree_requests_rights_needed_to_read_exit_code(self):
        class SignaledKernel:
            def __init__(self):
                self.access = None

            def OpenProcess(self, access, inherit, pid):
                self.access = access
                return 77

            def WaitForSingleObject(self, handle, milliseconds):
                return 0  # WAIT_OBJECT_0

            def GetExitCodeProcess(self, handle, output):
                output._obj.value = 0
                return True

            def CloseHandle(self, handle):
                pass

        tree = monitor.ProcessTree()
        kernel = SignaledKernel()
        tree.kernel32 = kernel
        tree.observed.add(4242)
        with patch.object(monitor, '_windows_processes', return_value={4242: (1, 'dirttown.exe')}):
            self.assertEqual(tree.active(False), [])

        self.assertEqual(kernel.access & monitor.SYNCHRONIZE, monitor.SYNCHRONIZE)
        self.assertEqual(kernel.access & monitor.PROCESS_QUERY_LIMITED_INFORMATION,
                         monitor.PROCESS_QUERY_LIMITED_INFORMATION)
        self.assertEqual(tree.exit_codes, {4242: 0})
        self.assertNotIn(4242, tree.unknown)

    def test_exit_code_query_failure_keeps_session_state_uncertain(self):
        class UnreadableExitCodeKernel:
            def OpenProcess(self, access, inherit, pid):
                return 77

            def WaitForSingleObject(self, handle, milliseconds):
                return 0  # WAIT_OBJECT_0

            def GetExitCodeProcess(self, handle, output):
                return False

            def CloseHandle(self, handle):
                pass

        tree = monitor.ProcessTree()
        tree.kernel32 = UnreadableExitCodeKernel()
        tree.observed.add(4242)
        with patch.object(monitor, '_windows_processes', return_value={4242: (1, 'dirttown.exe')}):
            self.assertEqual(tree.active(False), [])

        self.assertEqual(tree.unknown, {4242})
        self.assertIn(4242, tree.handles)

    def test_process_tree_keeps_openprocess_failure_as_unknown(self):
        class DeniedKernel:
            def OpenProcess(self, access, inherit, pid):
                return None

        tree = monitor.ProcessTree()
        tree.kernel32 = DeniedKernel()
        tree.observed.add(1234)
        with patch.object(monitor, '_windows_processes', return_value={1234: (1, 'dirttown.exe')}):
            self.assertEqual(tree.active(False), [])
        self.assertEqual(tree.unknown, {1234})

    def test_wait_failure_does_not_drop_a_live_process_handle(self):
        class FailedWaitKernel:
            def WaitForSingleObject(self, handle, milliseconds):
                return 0xFFFFFFFF  # WAIT_FAILED

        tree = monitor.ProcessTree()
        tree.kernel32 = FailedWaitKernel()
        handle = object()
        tree.handles[1234] = handle
        tree.observed.add(1234)
        with patch.object(monitor, '_windows_processes', return_value={1234: (1, 'dirttown.exe')}):
            self.assertEqual(tree.active(False), [])
        self.assertEqual(tree.unknown, {1234})
        self.assertIs(tree.handles[1234], handle)

    def test_process_path_lookup_failure_is_reported_as_unknown(self):
        with patch.object(monitor, '_windows_processes', return_value={1234: (1, 'dirttown.exe')}), patch.object(
            monitor, '_image_path', return_value=None,
        ):
            matching, unknown = monitor.matching_process_state(Path('G:/game/dirttown.exe'))

        self.assertEqual(matching, [])
        self.assertEqual(unknown, [1234])

    def test_unobservable_game_process_is_not_reported_as_success(self):
        class UncertainTree:
            def __init__(self, root_pid=None):
                self.exit_codes = {}
                self.unknown = set()
                self.calls = 0

            def add_root(self, pid):
                pass

            def active(self, root_running):
                self.calls += 1
                self.unknown = {1234} if self.calls == 1 else set()
                return []

            def close(self):
                pass

        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            with patch.object(monitor, 'ProcessTree', UncertainTree), patch.object(
                monitor, 'matching_process_state', return_value=([1234], []),
            ):
                result = monitor.supervise(
                    None, root, {}, interval=0.1, heartbeat=60,
                    game_executable=Path('game.exe'), startup_timeout=2,
                )

            report = json.loads((root / 'modloader' / '.runtime' / 'session.json').read_text(encoding='utf-8'))
            self.assertEqual(result, 1)
            self.assertEqual(report['status'], 'nonzero_exit')
            self.assertFalse(report['exit_code_observed'])

    def test_root_mod_docs_are_ignored_in_folders_and_zip_installs(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            # Create a tiny valid data.pack containing machines/truck.toml
            data_dir = root / 'data' / 'machines'
            data_dir.mkdir(parents=True)
            (data_dir / 'truck.toml').write_text('[drive]\nmax_speed = 28\n', encoding='utf-8')
            loader_archive.pack_directory(root / 'data', root / 'data.pack')
            names = {'machines/truck.toml'}

            # Active + disabled mods with root README.md and LICENSE should pass cleanly.
            mod_a = root / 'mods' / 'DocActive'
            (mod_a / 'scripts').mkdir(parents=True)
            (mod_a / 'mod.toml').write_text('[mod]\nenabled = true\n', encoding='utf-8')
            (mod_a / 'README.md').write_text('# Docs\n', encoding='utf-8')
            (mod_a / 'LICENSE').write_text('MIT\n', encoding='utf-8')
            (mod_a / 'scripts' / 'init.lua').write_text('dt.log("hi")\n', encoding='utf-8')

            mod_b = root / 'mods' / 'DocDisabled'
            (mod_b / 'scripts').mkdir(parents=True)
            (mod_b / 'mod.toml').write_text('[mod]\nenabled = false\n', encoding='utf-8')
            (mod_b / 'README.md').write_text('# Disabled Docs\n', encoding='utf-8')
            (mod_b / 'scripts' / 'init.lua').write_text('dt.log("off")\n', encoding='utf-8')

            _overlay, rows, _conflicts, *_ = modloader.analyze_mods(root, names)
            by_name = {row['name']: row for row in rows}
            self.assertEqual(by_name['DocActive']['validation_error'], '')
            self.assertEqual(by_name['DocActive']['scripts'], ['scripts/init.lua'])
            self.assertEqual(by_name['DocDisabled']['validation_error'], '')

            # ZIP install with root README.md + LICENSE must succeed and preserve them.
            zip_path = root / 'ZipDocMod.zip'
            with zipfile.ZipFile(zip_path, 'w') as zf:
                zf.writestr('ZipDocMod/mod.toml', '[mod]\nid = "zip-doc"\nenabled = true\n')
                zf.writestr('ZipDocMod/README.md', '# Hello\n')
                zf.writestr('ZipDocMod/LICENSE.txt', 'MIT\n')
                zf.writestr('ZipDocMod/scripts/init.lua', 'dt.log("zip")\n')
            installed = modloader.install_mod_zip(root, zip_path)
            self.assertTrue((installed / 'README.md').is_file())
            self.assertTrue((installed / 'scripts' / 'init.lua').is_file())

            # Nested README.md (not at mod root) must still be rejected as an unknown resource.
            bad_zip = root / 'BadNested.zip'
            with zipfile.ZipFile(bad_zip, 'w') as zf:
                zf.writestr('BadNested/mod.toml', '[mod]\nenabled = true\n')
                zf.writestr('BadNested/sub/README.md', 'nope\n')
                zf.writestr('BadNested/scripts/init.lua', 'dt.log("x")\n')
            with self.assertRaisesRegex(ValueError, 'unknown resource'):
                modloader.install_mod_zip(root, bad_zip)

    def test_v085_cli_highlight_semver_and_hook_tags(self):
        colored = modloader.highlight_cli_text('DirtTown ModLoader v0.8.5-dev6 [lua:turbo] [lua] [dt_hook]')
        self.assertIn('\x1b[96mv0.8.5-dev6\x1b[0m', colored)
        self.assertIn('\x1b[96m[lua:turbo]\x1b[0m', colored)
        self.assertIn('\x1b[96m[lua]\x1b[0m', colored)
        self.assertIn('\x1b[96m[dt_hook]\x1b[0m', colored)

    @unittest.skipUnless(os.name == 'nt', 'Windows Job Object and console guard are Windows-only')
    def test_v085_job_object_and_console_close_shutdown(self):
        import subprocess
        import sys
        import threading
        from loader import monitor as loader_monitor

        # 1. Closing GameJobObject terminates an assigned process automatically.
        child = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(30)'])
        job = loader_monitor.GameJobObject()
        try:
            self.assertIsNotNone(job.handle)
            kernel32 = loader_monitor._win32_kernel32()
            access = (loader_monitor.PROCESS_SET_QUOTA | loader_monitor.PROCESS_TERMINATE |
                      loader_monitor.SYNCHRONIZE | loader_monitor.PROCESS_QUERY_LIMITED_INFORMATION)
            proc_handle = kernel32.OpenProcess(access, False, child.pid)
            self.assertTrue(proc_handle)
            try:
                self.assertTrue(job.assign(child.pid, proc_handle))
            finally:
                kernel32.CloseHandle(proc_handle)
            job.close()
            child.wait(timeout=3.0)
            self.assertIsNotNone(child.poll())
        finally:
            job.close()
            if child.poll() is None:
                child.kill()
                child.wait(timeout=2.0)

        # 2. supervise() shuts down the tracked process promptly when shutdown_event fires.
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'data.pack').write_bytes(b'pack')
            child2 = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(30)'])
            shutdown_event = threading.Event()
            timer = threading.Timer(0.25, shutdown_event.set)
            timer.start()
            try:
                rc = loader_monitor.supervise(
                    child2, root, {}, interval=2.0, heartbeat=30.0,
                    shutdown_event=shutdown_event)
            finally:
                timer.cancel()
                if child2.poll() is None:
                    child2.kill()
                    child2.wait(timeout=2.0)
            self.assertEqual(rc, 130)
            self.assertIsNotNone(child2.poll())
            session_json = json.loads((modloader.runtime_dir(root) / modloader.SESSION_FILE).read_text(encoding='utf-8'))
            self.assertEqual(session_json['status'], 'console_closed')

        # 3. ConsoleCloseGuard holds CTRL_CLOSE_EVENT until mark_cleanup_done() is called.
        guard = loader_monitor.ConsoleCloseGuard(cleanup_wait_timeout=2.0)
        released = threading.Event()

        def trigger_close():
            guard._on_ctrl(loader_monitor.CTRL_CLOSE_EVENT)
            released.set()

        t = threading.Thread(target=trigger_close, daemon=True)
        t.start()
        self.assertTrue(guard.shutdown_event.wait(timeout=1.0))
        self.assertFalse(released.is_set())
        guard.mark_cleanup_done()
        self.assertTrue(released.wait(timeout=1.0))

    def test_read_recent_game_fatal_extracts_latest_error_and_ignores_stale(self):
        with tempfile.TemporaryDirectory() as tmp:
            log_dir = Path(tmp) / 'Dirt Town' / '392383542' / 'log'
            log_dir.mkdir(parents=True, exist_ok=True)
            stale = log_dir / 'run.old.log'
            stale.write_text('fatal: old stale crash\n', encoding='utf-8')
            old_ts = time.time() - 300.0
            os.utime(stale, (old_ts, old_ts))

            self.assertIsNone(monitor._read_recent_game_fatal(time.time(), appdata_root=tmp))

            fresh = log_dir / 'run.new.log'
            fresh.write_text(
                'main menu\nfatal: createBuffer(8192) failed (0x887A0006)\n',
                encoding='utf-8',
            )
            now_ts = time.time()
            os.utime(fresh, (now_ts, now_ts))
            found = monitor._read_recent_game_fatal(now_ts - 1.0, appdata_root=tmp)
            self.assertIsNotNone(found)
            self.assertEqual(Path(found[0]).name, 'run.new.log')
            self.assertIn('0x887A0006', found[1])


if __name__ == '__main__':
    unittest.main()
