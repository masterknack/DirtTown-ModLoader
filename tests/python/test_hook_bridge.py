import sys
import tempfile
import threading
import time
import unittest
import hashlib
from pathlib import Path
from unittest.mock import patch

SRC = Path(__file__).resolve().parents[2] / 'src'
if str(SRC) not in sys.path:
    sys.path.insert(0, str(SRC))

from loader import bridge as hook_bridge


def wait_until(predicate, timeout=2):
    deadline = time.monotonic() + timeout
    while not predicate() and time.monotonic() < deadline:
        time.sleep(0.01)
    return predicate()


class ActiveModManifestTests(unittest.TestCase):
    def test_manifest_lists_all_active_mods_and_counts_only_effective_winners(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            log_path = root / 'logs' / 'session.latest.log'
            log_path.parent.mkdir()
            log_path.touch()
            payloads = {
                'truck.toml': b'truck = true\n',
                'dozer.toml': b'dozer = true\n',
                'logo.png': b'png bytes',
            }
            for name, payload in payloads.items():
                (root / name).write_bytes(payload)
            overlay = {
                'machines/truck.toml': ('BetterTruck', root / 'truck.toml'),
                'machines/dozer.toml': ('BetterDozer', root / 'dozer.toml'),
                'ui/logo.png': ('BetterTruck', root / 'logo.png'),
            }
            file_hashes = {
                relative: hashlib.sha256(payloads[Path(source).name]).hexdigest()
                for relative, (_owner, source) in overlay.items()
            }
            session_id = '0123456789abcdef0123456789abcdef'

            manifest = hook_bridge.write_active_mods(
                root, overlay, log_path, session_id=session_id,
                mod_ids={
                    'BetterTruck': 'better-truck-id',
                    'BetterDozer': 'better-dozer-id',
                    'EmptyTestMod': 'empty-test-mod-id',
                },
                file_hashes=file_hashes, archive_hash='a' * 64)
            rows = manifest.read_text(encoding='ascii').splitlines()

            self.assertEqual(rows[0], hook_bridge.MANIFEST_MAGIC)
            self.assertEqual(rows[1], f'SESSION\t{session_id}')
            self.assertEqual(rows[2], f'ARCHIVE\t{"a" * 64}')
            self.assertEqual(rows[3], 'MODE\tARCHIVE')
            self.assertEqual(rows[4], f'LOG\t{str(log_path.resolve()).encode("utf-8").hex().upper()}')
            self.assertEqual(rows[5:8], [
                'MOD\t6265747465722D646F7A65722D6964\t426574746572446F7A6572\t1',
                'MOD\t6265747465722D747275636B2D6964\t426574746572547275636B\t2',
                'MOD\t656D7074792D746573742D6D6F642D6964\t456D707479546573744D6F64\t0',
            ])
            self.assertEqual(rows[8:], [
                'FILE\t6D616368696E65732F646F7A65722E746F6D6C\t6265747465722D646F7A65722D6964\t'
                '426574746572446F7A6572\t' + file_hashes['machines/dozer.toml'] + '\t',
                'FILE\t6D616368696E65732F747275636B2E746F6D6C\t6265747465722D747275636B2D6964\t'
                '426574746572547275636B\t' + file_hashes['machines/truck.toml'] + '\t',
                'FILE\t75692F6C6F676F2E706E67\t6265747465722D747275636B2D6964\t'
                '426574746572547275636B\t' + file_hashes['ui/logo.png'] + '\t',
            ])
            parsed = hook_bridge.read_active_mods_manifest(manifest)
            self.assertEqual(parsed['session_id'], session_id)
            self.assertEqual(parsed['archive_sha256'], 'a' * 64)
            self.assertEqual(parsed['mods']['BetterTruck'], 'better-truck-id')
            self.assertEqual(parsed['resources']['machines/truck.toml'],
                             ('BetterTruck', 'better-truck-id', file_hashes['machines/truck.toml']))
            self.assertEqual(parsed['overlay_mode'], 'ARCHIVE')
            self.assertEqual(parsed['source_paths'], {})
            self.assertFalse(parsed['native_menu'])

            legacy_status_path = manifest.parent / 'runtime-status.4242.tsv'
            legacy_status_path.write_text('obsolete', encoding='ascii')
            api_status_path = hook_bridge.resource_api_status_path(
                manifest.parent / hook_bridge.RESOURCE_API_NAME, 4242)
            api_status_path.write_text('test', encoding='ascii')
            hook_bridge.remove_active_mods(manifest)
            self.assertFalse(manifest.exists())
            self.assertFalse(legacy_status_path.exists())
            self.assertFalse(api_status_path.exists())

    def test_native_menu_declaration_is_versioned_and_required_exactly_once(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'mods').mkdir()
            log_path = root / 'session.log'
            log_path.touch()
            manifest = hook_bridge.write_active_mods(root, {}, log_path, archive_hash='a' * 64,
                                                     overlay_mode='DYNAMIC', native_menu=True)
            data = manifest.read_text(encoding='ascii')
            self.assertTrue(data.startswith(hook_bridge.MENU_MANIFEST_MAGIC + '\n'))
            parsed = hook_bridge.read_active_mods_manifest(manifest)
            self.assertTrue(parsed['native_menu'])
            self.assertEqual(parsed['overlay_mode'], 'DYNAMIC')
            row = 'NATIVE_MENU\tMOD_LIST\n'
            for bad in (data.replace(row, ''), data + row, data.replace(row, 'NATIVE_MENU\tOTHER\n'),
                        data.replace(hook_bridge.MENU_MANIFEST_MAGIC, hook_bridge.MANIFEST_MAGIC)):
                with self.subTest(bad=bad), self.assertRaises(ValueError):
                    manifest.write_text(bad, encoding='ascii')
                    hook_bridge.read_active_mods_manifest(manifest)

    def test_empty_overlay_still_tracks_active_mods_with_zero_overrides(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            log_path = root / 'session.log'
            log_path.touch()

            manifest = hook_bridge.write_active_mods(
                root, {}, log_path, mod_ids={
                    'BetterDozer': 'better-dozer-id',
                    'BetterTruck': 'better-truck-id',
                }, archive_hash='b' * 64)

            rows = manifest.read_text(encoding='ascii').splitlines()
            self.assertEqual(rows[5:], [
                'MOD\t6265747465722D646F7A65722D6964\t426574746572446F7A6572\t0',
                'MOD\t6265747465722D747275636B2D6964\t426574746572547275636B\t0',
            ])

    def test_dynamic_manifest_records_a_contained_source_path(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'mods').mkdir()
            log_path = root / 'session.log'
            log_path.touch()
            source = root / 'mods' / 'BetterTruck' / 'machines' / 'truck.toml'
            source.parent.mkdir(parents=True)
            source.write_bytes(b'value = 2\n')
            relative = 'machines/truck.toml'
            digest = hashlib.sha256(source.read_bytes()).hexdigest()
            manifest = hook_bridge.write_active_mods(
                root, {relative: ('BetterTruck', source)}, log_path,
                mod_ids={'BetterTruck': 'better-truck'}, file_hashes={relative: digest},
                archive_hash='d' * 64, overlay_mode='DYNAMIC')

            parsed = hook_bridge.read_active_mods_manifest(manifest)

        self.assertEqual(parsed['overlay_mode'], 'DYNAMIC')
        self.assertEqual(parsed['source_paths'][relative], 'BetterTruck/machines/truck.toml')

    def test_dynamic_manifest_rejects_sources_outside_mods_root(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'mods').mkdir()
            log_path = root / 'session.log'
            log_path.touch()
            outside = root / 'truck.toml'
            outside.write_bytes(b'value = 2\n')
            relative = 'machines/truck.toml'
            digest = hashlib.sha256(outside.read_bytes()).hexdigest()

            with self.assertRaisesRegex(ValueError, 'stay inside'):
                hook_bridge.write_active_mods(
                    root, {relative: ('BetterTruck', outside)}, log_path,
                    file_hashes={relative: digest}, archive_hash='d' * 64,
                    overlay_mode='DYNAMIC')

    def test_manifest_requires_hash_for_every_effective_override(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            log_path = root / 'session.log'
            log_path.touch()
            overlay = {'machines/truck.toml': ('BetterTruck', root / 'truck.toml')}
            with self.assertRaisesRegex(ValueError, 'hash is required'):
                hook_bridge.write_active_mods(root, overlay, log_path, archive_hash='c' * 64)

    def test_hook_ready_requires_matching_session_pid_and_version(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'hook-status.4242.tsv'
            session_id = '0123456789abcdef0123456789abcdef'
            path.write_text(
                f'{hook_bridge.HOOK_STATUS_MAGIC}\nSESSION\t{session_id}\nPID\t4242\n'
                f'STATE\tREADY\nVERSION\t{hook_bridge.HOOK_VERSION}\n'
                'RESOURCE_API\tACTIVE\n', encoding='ascii')
            self.assertTrue(hook_bridge.hook_ready(path, session_id, 4242))
            self.assertFalse(hook_bridge.hook_ready(path, 'f' * 32, 4242))
            self.assertFalse(hook_bridge.hook_ready(path, session_id, 4243))


class ResourceApiStatusTests(unittest.TestCase):
    session_id = '0123456789abcdef0123456789abcdef'
    mod_ids = {
        'BetterTruck': 'better-truck-id',
        'BetterDozer': 'better-dozer-id',
        'EmptyTestMod': 'empty-test-mod-id',
    }
    resources = {
        'machines/truck.toml': ('BetterTruck', 'better-truck-id', '1' * 64),
        'machines/dozer.mesh': ('BetterDozer', 'better-dozer-id', '2' * 64),
        'machines/dozer.walk.toml': ('BetterDozer', 'better-dozer-id', '3' * 64),
    }

    @staticmethod
    def _hex(value):
        return value.encode('utf-8').hex().upper()

    def _write_status(self, path, *, bad_attempts=False, overlay_mode='ARCHIVE',
                      events=(), events_dropped=0):
        truck_attempts = '3' if bad_attempts else '2'
        lines = [
            hook_bridge.RESOURCE_API_MAGIC,
            f'SESSION\t{self.session_id}',
            'PID\t4242',
            'STATE\tACTIVE',
            f'ARCHIVE\t{"a" * 64}',
            f'GAME\t{"b" * 64}',
            'HOOK_CALLS\t900',
            'MOD_RESOURCE_CALLS\t3',
            'PARSER_HOOK\tACTIVE',
            f'MODE\t{overlay_mode}',
            f'EVENTS_DROPPED\t{events_dropped}',
            'SUMMARY\t1\t1\t1\t2\t3\t0',
            f'MOD\t{self._hex(self.mod_ids["BetterDozer"])}\t{self._hex("BetterDozer")}\t0\t1\t1\t1\t2',
            f'MOD\t{self._hex(self.mod_ids["BetterTruck"])}\t{self._hex("BetterTruck")}\t1\t0\t0\t1\t1',
            f'MOD\t{self._hex(self.mod_ids["EmptyTestMod"])}\t{self._hex("EmptyTestMod")}\t0\t0\t0\t0\t0',
            f'FILE\t{self._hex("machines/dozer.mesh")}\t{self._hex("better-dozer-id")}\t'
            f'{self._hex("BetterDozer")}\t{"2" * 64}\tREAD_ERROR\t1\t0\t1',
            f'FILE\t{self._hex("machines/dozer.walk.toml")}\t{self._hex("better-dozer-id")}\t'
            f'{self._hex("BetterDozer")}\t{"3" * 64}\tNOT_ACCESSED\t0\t0\t0',
            f'FILE\t{self._hex("machines/truck.toml")}\t{self._hex("better-truck-id")}\t'
            f'{self._hex("BetterTruck")}\t{"1" * 64}\tREAD_OK\t{truck_attempts}\t2\t0',
        ]
        for event in events:
            sequence, event_type, resource_path, mod_id, mod_name, result, source, byte_count, detail = event
            detail_hex = detail.encode('utf-8').hex().upper() if detail else ''
            lines.append(
                f'EVENT\t{sequence}\t{sequence * 10}\t{event_type}\t{self._hex(resource_path)}\t'
                f'{self._hex(mod_id)}\t{self._hex(mod_name)}\t{result}\t{source}\t{byte_count}\t{detail_hex}')
        path.write_text('\n'.join(lines) + '\n', encoding='ascii')

    def test_native_menu_count_and_availability_match_session(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'resource-api.4242.tsv'
            self._write_status(path)
            legacy = path.read_text(encoding='ascii')
            self.assertIsNone(hook_bridge.read_resource_api_status(path, expected_native_menu=False)['native_menu'])
            with self.assertRaises(ValueError):
                hook_bridge.read_resource_api_status(path, expected_native_menu=True)
            base = legacy.replace(hook_bridge.RESOURCE_API_MAGIC, hook_bridge.MENU_RESOURCE_API_MAGIC, 1)
            for state, presses in (('ACTIVE', 0), ('ACTIVE', 2), ('UNAVAILABLE', 0)):
                path.write_text(base + f'NATIVE_MENU\tmodloader.mod_list\t{state}\t{presses}\n', encoding='ascii')
                status = hook_bridge.read_resource_api_status(path, expected_native_menu=True)
                self.assertEqual(status['native_menu'], {'action': 'modloader.mod_list', 'state': state,
                                                         'presses': presses})
                with self.assertRaises(ValueError):
                    hook_bridge.read_resource_api_status(path, expected_native_menu=False)
            row = 'NATIVE_MENU\tmodloader.mod_list\tACTIVE\t2\n'
            for bad in (base, base + row * 2, base + row.replace('ACTIVE', 'UNAVAILABLE'),
                        base + row.replace('modloader.mod_list', 'other'), legacy + row,
                        base + row.replace('2\n', '-1\n'), base + row.replace('2\n', str(2**64) + '\n'),
                        base.replace('STATE\tACTIVE', 'STATE\tHOOK_FAILED') + row):
                with self.subTest(data=bad), self.assertRaises(ValueError):
                    path.write_text(bad, encoding='ascii')
                    hook_bridge.read_resource_api_status(path)

    def test_resource_api_reports_direct_reads_errors_and_unaccessed_mods(self):
        with tempfile.TemporaryDirectory() as directory:
            status_path = Path(directory) / 'resource-api.4242.tsv'
            self._write_status(status_path)

            status = hook_bridge.read_resource_api_status(
                status_path, session_id=self.session_id, pid=4242,
                expected_archive_hash='a' * 64, expected_mods=self.mod_ids,
                expected_resources=self.resources)

        self.assertEqual(status['state'], 'ACTIVE')
        self.assertEqual(status['hook_calls'], 900)
        self.assertEqual(status['mod_resource_calls'], 3)
        self.assertEqual(status['summary'], {
            'read_ok': 1, 'errors': 1, 'not_accessed': 1, 'observed': 2, 'total': 3,
        })
        self.assertEqual(status['mods'][0]['name'], 'BetterDozer')
        self.assertEqual(status['mods'][2]['name'], 'EmptyTestMod')
        mods = {row['name']: row for row in status['mods']}
        self.assertEqual((mods['BetterDozer']['overrides'], mods['BetterDozer']['errors']), (2, 1))
        self.assertEqual((mods['BetterTruck']['overrides'], mods['BetterTruck']['read_ok']), (1, 1))
        self.assertEqual((mods['EmptyTestMod']['overrides'], mods['EmptyTestMod']['not_accessed']), (0, 0))
        self.assertEqual({row['path']: row['state'] for row in status['resources']}, {
            'machines/dozer.mesh': 'READ_ERROR',
            'machines/dozer.walk.toml': 'NOT_ACCESSED',
            'machines/truck.toml': 'READ_OK',
        })

    def test_unsupported_game_build_reports_modded_resources_as_unaccessed(self):
        with tempfile.TemporaryDirectory() as directory:
            status_path = Path(directory) / 'resource-api.4242.tsv'
            lines = [
                hook_bridge.RESOURCE_API_MAGIC,
                f'SESSION\t{self.session_id}',
                'PID\t4242',
                'STATE\tUNSUPPORTED_BUILD',
                f'ARCHIVE\t{"a" * 64}',
                f'GAME\t{"c" * 64}',
                'HOOK_CALLS\t0',
                'MOD_RESOURCE_CALLS\t0',
                'PARSER_HOOK\tUNSUPPORTED_BUILD',
                'MODE\tARCHIVE',
                'EVENTS_DROPPED\t0',
                'SUMMARY\t0\t0\t3\t0\t3\t0',
                f'MOD\t{self._hex("better-dozer-id")}\t{self._hex("BetterDozer")}\t0\t0\t2\t0\t2',
                f'MOD\t{self._hex("better-truck-id")}\t{self._hex("BetterTruck")}\t0\t0\t1\t0\t1',
                f'MOD\t{self._hex("empty-test-mod-id")}\t{self._hex("EmptyTestMod")}\t0\t0\t0\t0\t0',
            ]
            for path, (mod_name, mod_id, digest) in self.resources.items():
                lines.append(
                    f'FILE\t{self._hex(path)}\t{self._hex(mod_id)}\t{self._hex(mod_name)}\t'
                    f'{digest}\tNOT_ACCESSED\t0\t0\t0'
                )
            status_path.write_text('\n'.join(lines) + '\n', encoding='ascii')

            status = hook_bridge.read_resource_api_status(
                status_path, session_id=self.session_id, pid=4242,
                expected_archive_hash='a' * 64, expected_mods=self.mod_ids,
                expected_resources=self.resources)

        self.assertEqual(status['state'], 'UNSUPPORTED_BUILD')
        self.assertEqual(status['game_sha256'], 'c' * 64)
        self.assertEqual(status['summary'], {
            'read_ok': 0, 'errors': 0, 'not_accessed': 3, 'observed': 0, 'total': 3,
        })
        self.assertTrue(all(row['state'] == 'NOT_ACCESSED' for row in status['resources']))

    def test_resource_api_links_parser_diagnostics_to_the_exact_modded_file(self):
        with tempfile.TemporaryDirectory() as directory:
            status_path = Path(directory) / 'resource-api.4242.tsv'
            self._write_status(status_path)
            text = status_path.read_text(encoding='ascii')
            text += (
                f'PARSER_ERROR\t{self._hex("machines/truck.toml")}\t'
                f'{self._hex("better-truck-id")}\t{self._hex("BetterTruck")}\t'
                f'{self._hex("fatal: machines/truck.toml: invalid wheel setting")}\t2\n'
            )
            status_path.write_text(text, encoding='ascii')

            status = hook_bridge.read_resource_api_status(
                status_path, session_id=self.session_id, pid=4242,
                expected_archive_hash='a' * 64, expected_mods=self.mod_ids,
                expected_resources=self.resources)

        truck = next(row for row in status['resources'] if row['path'] == 'machines/truck.toml')
        self.assertEqual(status['parser_hook_state'], 'ACTIVE')
        self.assertEqual(status['parser_errors'][0]['occurrences'], 2)
        self.assertEqual(truck['parser_errors'][0]['message'], 'fatal: machines/truck.toml: invalid wheel setting')
        self.assertEqual(next(row for row in status['mods'] if row['name'] == 'BetterTruck')['parser_errors'], 2)

    def test_dynamic_resource_events_report_override_and_pack_fallback_sources(self):
        with tempfile.TemporaryDirectory() as directory:
            status_path = Path(directory) / 'resource-api.4242.tsv'
            override_event = (1, 'RESOURCE_OPEN', 'machines/truck.toml', 'better-truck-id',
                              'BetterTruck', 'OVERRIDDEN', 'MOD', 12, '')
            fallback_event = (2, 'RESOURCE_OPEN', 'machines/truck.toml', 'better-truck-id',
                              'BetterTruck', 'FALLBACK', 'PACK_FALLBACK', 24,
                              'override hash changed')
            self._write_status(status_path, overlay_mode='DYNAMIC',
                               events=[override_event, fallback_event], events_dropped=2)

            status = hook_bridge.read_resource_api_status(
                status_path, session_id=self.session_id, pid=4242,
                expected_overlay_mode='DYNAMIC')

        self.assertEqual(status['overlay_mode'], 'DYNAMIC')
        self.assertEqual(status['events_dropped'], 2)
        self.assertEqual([event['result'] for event in status['events']],
                         ['OVERRIDDEN', 'FALLBACK'])
        self.assertEqual([event['source'] for event in status['events']],
                         ['MOD', 'PACK_FALLBACK'])
        self.assertEqual(status['events'][0]['bytes'], 12)
        self.assertEqual(status['events'][1]['detail'], 'override hash changed')

    def test_resource_api_watcher_logs_each_new_event_once(self):
        with tempfile.TemporaryDirectory() as directory:
            status_path = Path(directory) / 'resource-api.4242.tsv'
            event = (1, 'RESOURCE_OPEN', 'machines/truck.toml', 'better-truck-id',
                     'BetterTruck', 'OVERRIDDEN', 'MOD', 12, '')
            self._write_status(status_path, overlay_mode='DYNAMIC', events=[event])
            watcher = hook_bridge.ResourceApiWatcher(
                status_path, 4242, self.session_id, 'a' * 64,
                self.mod_ids, self.resources, expected_overlay_mode='DYNAMIC')
            status = watcher._read()

            with self.assertLogs('modloader', level='INFO') as captured:
                watcher._consume(status)
                watcher._consume(status)

        event_logs = [line for line in captured.output if 'Game mod event:' in line]
        self.assertEqual(len(event_logs), 1)
        self.assertIn('result=OVERRIDDEN source=MOD', event_logs[0])

    def test_resource_api_rejects_parser_error_for_wrong_mod_or_path(self):
        with tempfile.TemporaryDirectory() as directory:
            status_path = Path(directory) / 'resource-api.4242.tsv'
            self._write_status(status_path)
            status_path.write_text(status_path.read_text(encoding='ascii') +
                f'PARSER_ERROR\t{self._hex("machines/dozer.mesh")}\t{self._hex("better-truck-id")}\t'
                f'{self._hex("BetterTruck")}\t{self._hex("fatal: machines/dozer.mesh: invalid model")}\t1\n',
                encoding='ascii')

            with self.assertRaisesRegex(ValueError, 'outside the active manifest'):
                hook_bridge.read_resource_api_status(status_path)

    def test_resource_api_rejects_stale_or_mismatched_sessions_and_archive(self):
        with tempfile.TemporaryDirectory() as directory:
            status_path = Path(directory) / 'resource-api.4242.tsv'
            self._write_status(status_path)

            with self.assertRaisesRegex(ValueError, 'different session'):
                hook_bridge.read_resource_api_status(status_path, session_id='f' * 32)
            with self.assertRaisesRegex(ValueError, 'different process'):
                hook_bridge.read_resource_api_status(status_path, pid=4243)
            with self.assertRaisesRegex(ValueError, 'archive hash'):
                hook_bridge.read_resource_api_status(status_path, expected_archive_hash='c' * 64)
            with self.assertRaisesRegex(ValueError, 'mod rows'):
                hook_bridge.read_resource_api_status(status_path, expected_mods={'Other': 'other-id'})

    def test_resource_api_rejects_inconsistent_attempt_counters(self):
        with tempfile.TemporaryDirectory() as directory:
            status_path = Path(directory) / 'resource-api.4242.tsv'
            self._write_status(status_path, bad_attempts=True)

            with self.assertRaisesRegex(ValueError, 'attempt counts'):
                hook_bridge.read_resource_api_status(status_path)

    def test_v1_resource_api_remains_readable_without_parser_diagnostics(self):
        with tempfile.TemporaryDirectory() as directory:
            status_path = Path(directory) / 'resource-api.4242.tsv'
            self._write_status(status_path)
            lines = [line for line in status_path.read_text(encoding='ascii').splitlines()
                     if not line.startswith(('PARSER_HOOK\t', 'MODE\t', 'EVENTS_DROPPED\t'))]
            lines[0] = hook_bridge.RESOURCE_API_MAGIC_V1
            status_path.write_text('\n'.join(lines) + '\n', encoding='ascii')

            status = hook_bridge.read_resource_api_status(status_path)

        self.assertEqual(status['parser_hook_state'], 'NOT_MONITORED')
        self.assertEqual(status['parser_errors'], [])


class HookWatcherTests(unittest.TestCase):
    def test_watcher_injects_once_for_a_detected_game_process(self):
        injected = threading.Event()
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            executable = root / 'dirttown.exe'
            executable.touch()
            dll = root / hook_bridge.HOOK_DLL
            dll.touch()
            with patch('loader.bridge.matching_process_state', return_value=([1234], [])), \
                    patch('loader.bridge.inject_overlay', side_effect=lambda *args: (injected.set() or 0x1234)) as inject:
                watcher = hook_bridge.HookWatcher(executable, dll, 5).start()
                try:
                    self.assertTrue(injected.wait(2))
                finally:
                    watcher.stop()
                inject.assert_called_once_with(1234, executable.resolve(), dll.resolve())

    def test_missing_hook_dll_does_not_create_synthetic_resource_status(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            executable = root / 'dirttown.exe'
            executable.touch()
            manifest = root / 'modloader' / hook_bridge.MANIFEST_NAME
            manifest.parent.mkdir()
            manifest.touch()
            status_path = manifest.parent / hook_bridge.RESOURCE_API_NAME
            overlay = {
                'machines/dozer.mesh': ('BetterDozer', root / 'dozer.mesh'),
                'machines/truck.toml': ('BetterTruck', root / 'truck.toml'),
            }
            with patch('loader.bridge.matching_process_state', return_value=([1234], [])), \
                    patch('loader.bridge.inject_overlay') as inject:
                watcher = hook_bridge.start_hook_watcher(
                    root, executable, manifest, 5, overlay, status_path,
                    session_id='0123456789abcdef0123456789abcdef',
                    mod_ids={'BetterDozer': 'better-dozer-id', 'BetterTruck': 'better-truck-id'},
                    file_hashes={'machines/dozer.mesh': '1' * 64, 'machines/truck.toml': '2' * 64},
                    archive_hash='a' * 64)
                try:
                    self.assertTrue(wait_until(lambda: 1234 in watcher._resource_api_watchers))
                    self.assertIn(1234, watcher._resource_api_watchers)
                    self.assertFalse(hook_bridge.resource_api_status_path(status_path, 1234).exists())
                finally:
                    watcher.stop()
                inject.assert_not_called()

    def test_each_game_process_gets_an_independent_resource_api_watcher(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            executable = root / 'dirttown.exe'
            executable.touch()
            manifest = root / 'modloader' / hook_bridge.MANIFEST_NAME
            manifest.parent.mkdir()
            manifest.touch()
            base_status = manifest.parent / hook_bridge.RESOURCE_API_NAME
            overlay = {
                'machines/dozer.mesh': ('BetterDozer', root / 'dozer.mesh'),
                'machines/truck.toml': ('BetterTruck', root / 'truck.toml'),
            }

            with patch('loader.bridge.matching_process_state', return_value=([1111, 2222], [])):
                watcher = hook_bridge.HookWatcher(
                    executable, None, 5, overlay, base_status,
                    session_id='0123456789abcdef0123456789abcdef',
                    mod_ids={'BetterDozer': 'better-dozer-id', 'BetterTruck': 'better-truck-id'},
                    file_hashes={'machines/dozer.mesh': '1' * 64, 'machines/truck.toml': '2' * 64},
                    archive_hash='a' * 64).start()
                try:
                    self.assertTrue(wait_until(lambda: set(watcher._resource_api_watchers) == {1111, 2222}))
                    self.assertEqual(set(watcher._resource_api_watchers), {1111, 2222})
                finally:
                    watcher.stop()
                self.assertFalse(hook_bridge.resource_api_status_path(base_status, 1111).exists())
                self.assertFalse(hook_bridge.resource_api_status_path(base_status, 2222).exists())

    def test_inject_overlay_handles_64bit_module_with_zero_low_32bits(self):
        class FakeKernel32:
            def OpenProcess(self, *_args): return 0x100
            def VirtualAllocEx(self, *_args): return 0x2000
            def WriteProcessMemory(self, _proc, _buf, _src, size, written_ptr):
                written_ptr._obj.value = size
                return True
            def CreateRemoteThread(self, *_args): return 0x300
            def WaitForSingleObject(self, *_args): return 0
            def GetExitCodeThread(self, _thread, code_ptr):
                # Simulates 64-bit HMODULE 0x00007FF800000000 truncated to 32-bit DWORD 0.
                code_ptr._obj.value = 0
                return True
            def CloseHandle(self, *_args): return True
            def VirtualFreeEx(self, *_args): return True

        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            exe = root / 'dirttown.exe'
            exe.touch()
            dll = root / hook_bridge.HOOK_DLL
            dll.touch()
            high_handle = 0x00007FF800000000
            with patch('loader.bridge.os.name', 'nt'), \
                    patch('loader.bridge.ctypes.sizeof', return_value=8), \
                    patch('loader.bridge._configure_win32', return_value=(FakeKernel32(), object())), \
                    patch('loader.bridge._process_path', return_value=exe), \
                    patch('loader.bridge._remote_load_library_address', return_value=0x7FF000001000), \
                    patch('loader.bridge._modules', return_value={dll.name.casefold(): high_handle}):
                result = hook_bridge.inject_overlay(4242, exe, dll)

        self.assertEqual(result, high_handle)


class CatalogAndPendingConfigTests(unittest.TestCase):
    def test_v6_manifest_round_trip_preserves_catalog_profile_and_disabled_mods(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'mods' / 'BetterDozer' / 'machines').mkdir(parents=True)
            dozer_src = root / 'mods' / 'BetterDozer' / 'machines' / 'truck.toml'
            dozer_src.write_bytes(b'power = 2\n')
            log_path = root / 'modloader' / 'logs' / 'session.latest.log'
            log_path.parent.mkdir(parents=True)
            log_path.touch()
            file_hash = hashlib.sha256(dozer_src.read_bytes()).hexdigest()
            session_id = '0123456789abcdef0123456789abcdef'
            catalog = [
                {
                    'id': 'better-dozer', 'name': 'BetterDozer',
                    'enabled': True, 'in_profile': True,
                    'priority': 2, 'overrides': 1,
                    'files': ['machines/truck.toml'],
                    'display_name': 'Better Dozer', 'version': '1.2',
                    'author': 'John Doe', 'description': 'Improved blade physics',
                    'validation_error': '',
                },
                {
                    'id': 'better-truck', 'name': 'BetterTruck',
                    'enabled': False, 'in_profile': True,
                    'priority': 1, 'overrides': 0,
                    'files': ['machines/truck.toml', 'machines/extra.toml'],
                    'validation_error': 'Unknown resource: bad/file.toml',
                },
            ]

            manifest = hook_bridge.write_active_mods(
                root,
                {'machines/truck.toml': ('BetterDozer', dozer_src)},
                log_path,
                session_id=session_id,
                mod_ids={'BetterDozer': 'better-dozer'},
                file_hashes={'machines/truck.toml': file_hash},
                archive_hash='a' * 64,
                overlay_mode='DYNAMIC',
                native_menu=True,
                catalog=catalog,
                profile_name='VanillaPlus',
                available_profiles={'VanillaPlus': ['BetterDozer'], 'Full': ['BetterDozer', 'BetterTruck']},
                debug_mode=True,
                scripts=[{
                    'mod_id': 'better-dozer', 'mod_name': 'BetterDozer',
                    'source_path': 'BetterDozer/scripts/init.lua',
                    'sha256': 'd' * 64, 'priority_rank': 0,
                }],
            )
            self.assertEqual(hook_bridge.HOOK_DLL, 'dt_hook.dll')
            self.assertEqual(manifest.parent.name, '.runtime')
            text = manifest.read_text(encoding='ascii')
            self.assertTrue(text.startswith(hook_bridge.MENU_MANAGE_MANIFEST_MAGIC + '\n'))

            parsed = hook_bridge.read_active_mods_manifest(manifest)
            self.assertTrue(parsed['native_menu'])
            self.assertTrue(parsed['debug'])
            self.assertEqual(parsed['scripts'], [{
                'mod_id': 'better-dozer', 'mod_name': 'BetterDozer',
                'source_path': 'BetterDozer/scripts/init.lua',
                'sha256': 'd' * 64, 'priority_rank': 0,
            }])
            self.assertEqual(parsed['profile'], 'VanillaPlus')
            self.assertEqual(len(parsed['catalog']), 2)
            self.assertEqual(parsed['catalog'][0]['name'], 'BetterDozer')
            self.assertEqual(parsed['catalog'][0]['display_name'], 'Better Dozer')
            self.assertEqual(parsed['catalog'][0]['version'], '1.2')
            self.assertEqual(parsed['catalog'][0]['author'], 'John Doe')
            self.assertEqual(parsed['catalog'][0]['description'], 'Improved blade physics')
            self.assertTrue(parsed['catalog'][0]['enabled'])
            self.assertEqual(parsed['catalog'][1]['name'], 'BetterTruck')
            self.assertFalse(parsed['catalog'][1]['enabled'])
            self.assertEqual(parsed['catalog'][1]['validation_error'], 'Unknown resource: bad/file.toml')
            self.assertEqual(parsed['catalog'][1]['files'], ['machines/extra.toml', 'machines/truck.toml'])
            self.assertEqual(parsed['available_profiles'], {
                'Full': ['BetterDozer', 'BetterTruck'],
                'VanillaPlus': ['BetterDozer'],
            })

            # Reject mismatched catalog file counts.
            broken = text.replace('\t2\t0\n', '\t3\t0\n', 1)
            manifest.write_text(broken, encoding='ascii')
            with self.assertRaises(ValueError):
                hook_bridge.read_active_mods_manifest(manifest)

    def test_pending_mod_config_validation_discovery_and_cleanup(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            modloader_dir = root / 'modloader'
            modloader_dir.mkdir()
            manifest = modloader_dir / hook_bridge.MANIFEST_NAME
            manifest.write_text('placeholder', encoding='ascii')
            session_id = '0123456789abcdef0123456789abcdef'
            hex_text = lambda s: s.encode('utf-8').hex().upper()

            pending_path = modloader_dir / 'pending-config.4242.tsv'
            pending_path.write_text('\n'.join([
                hook_bridge.PENDING_CONFIG_MAGIC,
                f'SESSION\t{session_id}',
                'PID\t4242',
                'ACTION\tAPPLY_AND_RESTART',
                'DEBUG\t1',
                f'MOD\t{hex_text("BetterTruck")}\t1',
                f'MOD\t{hex_text("BetterDozer")}\t0',
            ]) + '\n', encoding='ascii')

            parsed = hook_bridge.find_pending_mod_config(modloader_dir, session_id)
            self.assertIsNotNone(parsed)
            self.assertEqual(parsed['pid'], 4242)
            self.assertEqual(parsed['action'], 'APPLY_AND_RESTART')
            self.assertIs(parsed['debug'], True)
            self.assertEqual(parsed['mods'], [
                {'name': 'BetterTruck', 'enabled': True},
                {'name': 'BetterDozer', 'enabled': False},
            ])
            self.assertIsNone(hook_bridge.find_pending_mod_config(modloader_dir, 'f' * 32))

            # Reject invalid action, duplicate mod, and traversal name.
            for bad_body in (
                f'{hook_bridge.PENDING_CONFIG_MAGIC}\nSESSION\t{session_id}\nPID\t4242\nACTION\tDELETE\n',
                f'{hook_bridge.PENDING_CONFIG_MAGIC}\nSESSION\t{session_id}\nPID\t4242\nACTION\tSAVE\n'
                f'MOD\t{hex_text("A")}\t1\nMOD\t{hex_text("a")}\t0\n',
                f'{hook_bridge.PENDING_CONFIG_MAGIC}\nSESSION\t{session_id}\nPID\t4242\nACTION\tSAVE\n'
                f'MOD\t{hex_text("../escape")}\t1\n',
            ):
                bad_path = modloader_dir / 'pending-config.9999.tsv'
                bad_path.write_text(bad_body, encoding='ascii')
                with self.assertRaises(ValueError):
                    hook_bridge.read_pending_mod_config(bad_path, session_id=session_id, pid=9999)

            hook_bridge.remove_active_mods(manifest)
            self.assertFalse(pending_path.exists())
            self.assertFalse((modloader_dir / 'pending-config.9999.tsv').exists())

    def test_v4_no_native_menu_and_v6_catalog_scripts_round_trip(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'mods' / 'LuaMod' / 'scripts').mkdir(parents=True)
            log_path = root / 'modloader' / 'last.log'
            log_path.parent.mkdir(parents=True)
            session_id = '0123456789abcdef0123456789abcdef'
            archive_hash = 'a' * 64
            script_hash = 'b' * 64
            scripts = [{
                'mod_id': 'lua-mod',
                'mod_name': 'LuaMod',
                'source_path': 'LuaMod/scripts/init.lua',
                'sha256': script_hash,
                'priority_rank': 0,
            }]

            # V4 (--no-native-menu) must preserve SCRIPT rows without requiring a V6 catalog.
            manifest_v4 = hook_bridge.write_active_mods(
                root, {}, log_path,
                session_id=session_id, mod_ids={'LuaMod': 'lua-mod'},
                file_hashes={}, archive_hash=archive_hash,
                overlay_mode='DYNAMIC', native_menu=False,
                catalog=None, scripts=scripts,
            )
            parsed_v4 = hook_bridge.read_active_mods_manifest(manifest_v4)
            self.assertEqual(manifest_v4.read_text(encoding='ascii').splitlines()[0], hook_bridge.MANIFEST_MAGIC)
            self.assertFalse(parsed_v4['native_menu'])
            self.assertEqual(parsed_v4['scripts'], scripts)

            # V6 (native menu) must preserve CATALOG_SCRIPT entries for Load Order display.
            catalog = [{
                'id': 'lua-mod', 'name': 'LuaMod', 'enabled': True, 'in_profile': True,
                'priority': 10, 'overrides': 0, 'files': [],
                'scripts': ['scripts/init.lua'],
            }]
            manifest_v6 = hook_bridge.write_active_mods(
                root, {}, log_path,
                session_id=session_id, mod_ids={'LuaMod': 'lua-mod'},
                file_hashes={}, archive_hash=archive_hash,
                overlay_mode='DYNAMIC', native_menu=True,
                catalog=catalog, scripts=scripts,
            )
            parsed_v6 = hook_bridge.read_active_mods_manifest(manifest_v6)
            self.assertEqual(manifest_v6.read_text(encoding='ascii').splitlines()[0], hook_bridge.MENU_MANAGE_MANIFEST_MAGIC)
            self.assertEqual(parsed_v6['catalog'][0]['scripts'], ['scripts/init.lua'])
            self.assertEqual(parsed_v6['scripts'], scripts)

    def test_lua_log_stream_reads_incrementally_filters_session_and_cleans_up(self):
        with tempfile.TemporaryDirectory() as directory:
            runtime_dir = Path(directory) / 'modloader' / '.runtime'
            runtime_dir.mkdir(parents=True)
            manifest = runtime_dir / hook_bridge.MANIFEST_NAME
            manifest.write_text('placeholder', encoding='ascii')
            status_path = runtime_dir / 'resource-api.4242.tsv'
            session_id = '0123456789abcdef0123456789abcdef'
            other_session = 'fedcba9876543210fedcba9876543210'
            hex_text = lambda s: s.encode('utf-8').hex().upper()

            log_stream = hook_bridge.lua_log_path(status_path, 4242)
            self.assertEqual(log_stream, runtime_dir / 'lua-log.4242.tsv')

            # Write valid rows, a wrong-session row, and an incomplete trailing row without newline.
            log_stream.write_text(
                f'{session_id}\tINFO\t{hex_text("lua-turbo-test")}\t{hex_text("LuaTurboTest initialized")}\n'
                f'{other_session}\tERROR\t{hex_text("stale")}\t{hex_text("should be ignored")}\n'
                f'{session_id}\tWARN\t{hex_text("lua-turbo-test")}\t{hex_text("Watch out")}',
                encoding='ascii',
            )
            entries, offset = hook_bridge.read_lua_log_entries(log_stream, 0, session_id=session_id)
            self.assertEqual(entries, [('INFO', 'lua-turbo-test', 'LuaTurboTest initialized')])
            self.assertGreater(offset, 0)

            # Complete the partial line and append ERROR, [lua] summary, and [dt_hook] DEBUG rows.
            with log_stream.open('ab') as handle:
                handle.write(
                    f'\n{session_id}\tERROR\t{hex_text("ui-mod")}\t{hex_text("Panel failed")}\n'
                    f'{session_id}\tINFO\t{hex_text("lua")}\t{hex_text("Lua 5.4 host ready")}\n'
                    f'{session_id}\tDEBUG\t{hex_text("dt_hook")}\t{hex_text("parser hook active")}\n'.encode('ascii')
                )
            entries2, offset2 = hook_bridge.read_lua_log_entries(log_stream, offset, session_id=session_id)
            self.assertEqual(entries2, [
                ('WARN', 'lua-turbo-test', 'Watch out'),
                ('ERROR', 'ui-mod', 'Panel failed'),
                ('INFO', 'lua', 'Lua 5.4 host ready'),
                ('DEBUG', 'dt_hook', 'parser hook active'),
            ])
            self.assertGreater(offset2, offset)

            # ResourceApiWatcher forwards Lua and dt_hook entries with clean prefixes and tracks issues.
            watcher = hook_bridge.ResourceApiWatcher(
                status_path, 4242, session_id, 'a' * 64, {}, {},
                expected_overlay_mode='DYNAMIC', expected_native_menu=True,
            )
            self.assertFalse(watcher.had_runtime_issues)
            with self.assertLogs('modloader', level='DEBUG') as captured:
                watcher._drain_lua_log()
            joined = '\n'.join(captured.output)
            self.assertIn('INFO:modloader:[lua:lua-turbo-test] LuaTurboTest initialized', joined)
            self.assertIn('WARNING:modloader:[lua:lua-turbo-test] Watch out', joined)
            self.assertIn('ERROR:modloader:[lua:ui-mod] Panel failed', joined)
            self.assertIn('INFO:modloader:[lua] Lua 5.4 host ready', joined)
            self.assertNotIn('[lua:lua]', joined)
            self.assertIn('DEBUG:modloader:[dt_hook] parser hook active', joined)
            self.assertNotIn('should be ignored', joined)
            self.assertTrue(watcher.had_runtime_issues)

            # remove_active_mods cleans up lua-log.<PID>.tsv.
            hook_bridge.remove_active_mods(manifest)
            self.assertFalse(log_stream.exists())


if __name__ == '__main__':
    unittest.main()
