import tempfile
import threading
import time
import unittest
import hashlib
from pathlib import Path
from unittest.mock import patch

import hook_bridge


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
            self.assertEqual(rows[3], f'LOG\t{str(log_path.resolve()).encode("utf-8").hex().upper()}')
            self.assertEqual(rows[4:7], [
                'MOD\t6265747465722D646F7A65722D6964\t426574746572446F7A6572\t1',
                'MOD\t6265747465722D747275636B2D6964\t426574746572547275636B\t2',
                'MOD\t656D7074792D746573742D6D6F642D6964\t456D707479546573744D6F64\t0',
            ])
            self.assertEqual(rows[7:], [
                'FILE\t6D616368696E65732F646F7A65722E746F6D6C\t6265747465722D646F7A65722D6964\t'
                '426574746572446F7A6572\t' + file_hashes['machines/dozer.toml'],
                'FILE\t6D616368696E65732F747275636B2E746F6D6C\t6265747465722D747275636B2D6964\t'
                '426574746572547275636B\t' + file_hashes['machines/truck.toml'],
                'FILE\t75692F6C6F676F2E706E67\t6265747465722D747275636B2D6964\t'
                '426574746572547275636B\t' + file_hashes['ui/logo.png'],
            ])
            parsed = hook_bridge.read_active_mods_manifest(manifest)
            self.assertEqual(parsed['session_id'], session_id)
            self.assertEqual(parsed['archive_sha256'], 'a' * 64)
            self.assertEqual(parsed['mods']['BetterTruck'], 'better-truck-id')
            self.assertEqual(parsed['resources']['machines/truck.toml'],
                             ('BetterTruck', 'better-truck-id', file_hashes['machines/truck.toml']))

            legacy_status_path = manifest.parent / 'runtime-status.4242.tsv'
            legacy_status_path.write_text('obsolete', encoding='ascii')
            api_status_path = hook_bridge.resource_api_status_path(
                manifest.parent / hook_bridge.RESOURCE_API_NAME, 4242)
            api_status_path.write_text('test', encoding='ascii')
            hook_bridge.remove_active_mods(manifest)
            self.assertFalse(manifest.exists())
            self.assertFalse(legacy_status_path.exists())
            self.assertFalse(api_status_path.exists())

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
            self.assertEqual(rows[4:], [
                'MOD\t6265747465722D646F7A65722D6964\t426574746572446F7A6572\t0',
                'MOD\t6265747465722D747275636B2D6964\t426574746572547275636B\t0',
            ])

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

    def _write_status(self, path, *, bad_attempts=False):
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
        path.write_text('\n'.join(lines) + '\n', encoding='ascii')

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


class HookWatcherTests(unittest.TestCase):
    def test_watcher_injects_once_for_a_detected_game_process(self):
        injected = threading.Event()
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            executable = root / 'dirttown.exe'
            executable.touch()
            dll = root / hook_bridge.HOOK_DLL
            dll.touch()
            with patch('hook_bridge.matching_process_state', return_value=([1234], [])), \
                    patch('hook_bridge.inject_overlay', side_effect=lambda *args: (injected.set() or 0x1234)) as inject:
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
            with patch('hook_bridge.matching_process_state', return_value=([1234], [])), \
                    patch('hook_bridge.inject_overlay') as inject:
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

            with patch('hook_bridge.matching_process_state', return_value=([1111, 2222], [])):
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


if __name__ == '__main__':
    unittest.main()
