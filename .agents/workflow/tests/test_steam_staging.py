import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
import steam_staging as staging


class SteamStagingTests(unittest.TestCase):
    def test_remembered_login_and_exact_manifest(self):
        with tempfile.TemporaryDirectory() as directory:
            client = Path(directory).resolve() / 'steamcmd.exe'
            target = client.parent / 'steamapps/content/app_5275590/depot_5275592'
            target.mkdir(parents=True)
            output = f'Depot download complete : "{target}" (manifest 98765)\n'
            with patch.object(staging.subprocess, 'run',
                              return_value=subprocess.CompletedProcess([], 0, stdout=output.encode())) as run:
                self.assertEqual(staging.download_depot(client, 'fixture_user', '5275592', '98765', 30), target)
            self.assertEqual(run.call_args.args[0], [
                str(client), '+@ShutdownOnFailedCommand', '1', '+@NoPromptForPassword', '1',
                '+login', 'fixture_user', '+download_depot', '5275590', '5275592', '98765', '+quit',
            ])
            self.assertEqual(run.call_args.kwargs['stdin'], subprocess.DEVNULL)
            self.assertEqual(run.call_args.kwargs['cwd'], client.parent)

    def test_refuses_wrong_manifest_even_when_depot_files_exist(self):
        with tempfile.TemporaryDirectory() as directory:
            client = Path(directory).resolve() / 'steamcmd.exe'
            target = client.parent / 'steamapps/content/app_5275590/depot_5275592'
            target.mkdir(parents=True)
            (target / 'dirttown.exe').touch()
            output = f'Depot download complete : "{target}" (manifest 98764)'
            with patch.object(staging.subprocess, 'run',
                              return_value=subprocess.CompletedProcess([], 0, stdout=output.encode())):
                with self.assertRaisesRegex(ValueError, 'did not confirm'):
                    staging.download_depot(client, 'fixture_user', '5275592', '98765', 30)

    def test_manifest_error_does_not_expose_console_or_misreport_login_failure(self):
        output = (b'Using cached credentials. unrelated account details\n'
                  b'@NoPromptForPassword = "1"\n'
                  b'Depot download failed : Failed downloading 1 manifests (No connection)')
        with patch.object(staging.subprocess, 'run',
                          return_value=subprocess.CompletedProcess([], 14, stdout=output)):
            with self.assertRaisesRegex(ValueError, r'requested manifest \(No connection\)') as err:
                staging.download_depot(Path('steamcmd.exe'), 'fixture_user', '5275592', '98765', 30)
        self.assertNotIn('unrelated account details', str(err.exception))

    def test_refuses_tracked_client_files(self):
        with patch.object(staging.subprocess, 'check_output', return_value=b'tracked-path\0'):
            with self.assertRaisesRegex(ValueError, 'staged or tracked'):
                staging.protected_client(Path.cwd())
