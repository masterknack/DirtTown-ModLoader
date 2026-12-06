import contextlib
import importlib.util
import io
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest import mock

script = Path(__file__).resolve().parents[1] / 'scripts' / 'steam_build_monitor.py'
spec = importlib.util.spec_from_file_location('steam_build_monitor', script)
m = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m)


def fixture(public='27140130', staging='27166976', manifest='123456'):
    st = '' if staging is None else f'"staging" {{ "buildid" "{staging}" "timeupdated" "1760000010" }}'
    sm = '' if staging is None else '"staging" { "gid" "98765" }'
    return f'''SteamCMD output
"5275590"
{{
 "common" {{ "name" "Dirt Town" }}
 "depots" {{
 "5275591" {{ "config" {{ "oslist" "macos" }} "manifests" {{ {sm} }} }}
 "5275592" {{ "config" {{ "oslist" "windows" }} "manifests" {{ "public" {{ "gid" "{manifest}" }} {sm} }} }}
 "branches" {{ "public" {{ "buildid" "{public}" }} {st} }}
 }}
}}
quit'''


class MonitorTests(unittest.TestCase):
    def test_both_branches(self):
        data = m.parse_app_info(fixture())
        self.assertEqual(data['public']['build_id'], '27140130')
        self.assertEqual(data['staging']['build_id'], '27166976')
        self.assertEqual(data['staging']['manifests'], {'5275591': '98765', '5275592': '98765'})
        self.assertEqual(data['staging']['windows_depots'], ['5275592'])

    def test_compare(self):
        blank = {'last_visible': {}}
        a, state = m.compare(m.parse_app_info(fixture()), blank, 't1', 'fixture')
        self.assertEqual(a['branches']['staging']['status'], 'baseline')
        b, state = m.compare(m.parse_app_info(fixture(staging='27166977')), state, 't2', 'fixture')
        self.assertEqual(b['branches']['staging']['status'], 'build_changed')
        self.assertEqual(b['branches']['public']['status'], 'unchanged_visible_metadata')
        c, state = m.compare(m.parse_app_info(fixture(staging=None)), state, 't3', 'fixture')
        self.assertEqual(c['branches']['staging']['status'], 'not_visible')
        self.assertEqual(state['last_visible']['staging']['build_id'], '27166977')
        d, _ = m.compare(m.parse_app_info(fixture(staging='27166977', manifest='999')), state, 't4', 'fixture')
        self.assertEqual(d['branches']['public']['status'], 'manifest_or_visibility_changed')
        self.assertEqual(d['branches']['public']['changed_manifests'], {'5275592': {'previous': '123456', 'current': '999'}})

    def test_staging_plan_only_changed_windows_manifest(self):
        data = m.parse_app_info(fixture())
        self.assertEqual(m.staging_plan(data), [{
            'depot': '5275592',
            'manifest': '98765',
            'steam_console_command': 'download_depot 5275590 5275592 98765',
            'steamcmd_default_output': 'steamapps/content/app_5275590/depot_5275592',
        }])
        self.assertEqual(m.staging_plan(m.parse_app_info(fixture(manifest='98765'))), [])
        self.assertEqual(m.staging_plan(m.parse_app_info(fixture(staging=None))), [])

    def test_invalid(self):
        for bad in ('No app info', fixture().replace('"5275590"', '"1"'), fixture().split('"branches"')[0], fixture(public='bad'), fixture()+'\n'+fixture()):
            with self.subTest(bad=bad[:40]), self.assertRaises(ValueError):
                m.parse_app_info(bad)

    def test_cli_preserves_cache_on_failure(self):
        with tempfile.TemporaryDirectory() as temp:
            capture = Path(temp)/'capture.txt'
            state = Path(temp)/'state.json'
            capture.write_text(fixture(), encoding='utf-8')
            args = ['--input', str(capture), '--state', str(state)]
            with contextlib.redirect_stdout(io.StringIO()) as out:
                self.assertEqual(m.main(args), 0)
            self.assertEqual(json.loads(out.getvalue())['status'], 'observed')
            prior = state.read_bytes()
            capture.write_text('broken', encoding='utf-8')
            with contextlib.redirect_stdout(io.StringIO()) as out:
                self.assertEqual(m.main(args), 2)
            self.assertEqual(json.loads(out.getvalue())['status'], 'unknown')
            self.assertEqual(state.read_bytes(), prior)

    def test_corrupt_state_not_overwritten(self):
        with tempfile.TemporaryDirectory() as temp:
            capture = Path(temp)/'capture.txt'
            state = Path(temp)/'state.json'
            capture.write_text(fixture(), encoding='utf-8')
            state.write_text('broken', encoding='utf-8')
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(m.main(['--input', str(capture), '--state', str(state)]), 2)
            self.assertEqual(state.read_text(), 'broken')

    def test_stale_capture_and_steam_rejection_preserve_cache(self):
        with tempfile.TemporaryDirectory() as temp:
            capture = Path(temp)/'capture.txt'
            state = Path(temp)/'state.json'
            args = ['--input', str(capture), '--state', str(state)]
            capture.write_text(fixture(), encoding='utf-8')
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(m.main(args), 0)
            saved_state = state.read_bytes()
            os.utime(capture, (0, 0))
            with contextlib.redirect_stdout(io.StringIO()) as out:
                self.assertEqual(m.main(args), 2)
            self.assertIn('freshly captured', json.loads(out.getvalue())['error'])
            capture.write_text(fixture() + '\nERROR: unrelated account details', encoding='utf-8')
            with contextlib.redirect_stdout(io.StringIO()) as out:
                self.assertEqual(m.main(args), 2)
            self.assertNotIn('unrelated account details', out.getvalue())
            self.assertEqual(state.read_bytes(), saved_state)

    def test_steamcmd_metadata_only_runs_from_client_directory(self):
        with tempfile.TemporaryDirectory() as temp:
            client = Path(temp)/'steamcmd.exe'
            state = Path(temp)/'state.json'
            client.touch()
            result = m.subprocess.CompletedProcess([], 0, stdout=fixture().encode())
            with mock.patch.object(m.subprocess, 'run', return_value=result) as run:
                with contextlib.redirect_stdout(io.StringIO()):
                    self.assertEqual(m.main(['--steamcmd', str(client), '--state', str(state)]), 0)
            self.assertEqual(run.call_args.args[0],
                             [str(client.resolve()), '+login', 'anonymous', '+app_info_update', '1',
                              '+app_info_print', '5275590', '+quit'])
            self.assertEqual(run.call_args.kwargs['cwd'], client.resolve().parent)


if __name__ == '__main__':
    unittest.main()
