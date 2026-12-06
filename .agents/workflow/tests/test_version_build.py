import importlib.util
import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
from unittest.mock import patch
from zipfile import ZipFile

spec = importlib.util.spec_from_file_location('version_build', Path(__file__).resolve().parents[1] / 'scripts/version_build.py')
m = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m)

from build_artifacts import MANIFEST, PRODUCTION, SUMS, packages, retain, verify_retained
from local_deployment import FILES, file_hash
from verify_release import REQUIRED_ENTRIES_BY_PROFILE

class VersionBuildTests(unittest.TestCase):
    def test_commands_dev(self):
        cmds = m.commands('pwsh', Path('build.ps1'), '0.8.11-dev2', Path('dist'))
        self.assertEqual(len(cmds), 1)
        self.assertIn('dev', cmds[0]); self.assertIn('-Package', cmds[0]); self.assertNotIn('-InstallToGame', cmds[0])
    def test_commands_stable(self):
        cmds = m.commands('pwsh', Path('build.ps1'), '0.8.11', Path('dist'))
        self.assertEqual([x[x.index('-Profile')+1] for x in cmds], ['release-win64', 'sdk', 'sdk-examples'])
        self.assertTrue(all('-Package' in x and '-InstallToGame' not in x for x in cmds))
    def test_fingerprint(self):
        d = {'status':'observed','branches':{'public':{'current':{'build_id':'1','manifests':{'2':'3'}}},'staging':{'status':'not_visible'}}}
        a = m.fingerprint(d); d['observed_at']='later'; self.assertEqual(a,m.fingerprint(d))
        d['branches']['staging']['current']={'build_id':'2','manifests':{}}
        self.assertNotEqual(a,m.fingerprint(d))
        d['branches']['public']['current']['manifests']['2']='4'; self.assertNotEqual(a,m.fingerprint(d))
    def test_unknown(self):
        with self.assertRaises(ValueError): m.fingerprint({'status':'unknown'})
    def test_git_guard(self):
        with tempfile.TemporaryDirectory() as d:
            r=Path(d)
            def g(*a): return subprocess.check_output(['git',*a],cwd=r,text=True,stderr=subprocess.DEVNULL).strip()
            g('init'); g('config','user.email','test@example.invalid');g('config','user.name','Test')
            (r/'a').write_text('a');g('add','a');g('commit','-m','test'); head=g('rev-parse','HEAD')
            self.assertEqual(m.require_commit(r,head),head)
            with self.assertRaises(ValueError): m.require_commit(r,'0'*40)
            (r/'a').write_text('b')
            with self.assertRaises(ValueError): m.require_commit(r,head)

    def test_primary_checkout_from_linked_worktree(self):
        with tempfile.TemporaryDirectory() as d:
            main, linked = Path(d) / 'main checkout', Path(d) / 'linked checkout'
            main.mkdir()
            def g(*args):
                subprocess.run(['git', *args], cwd=main, check=True, capture_output=True)
            g('init')
            g('-c', 'user.email=test@example.invalid', '-c', 'user.name=Test',
              'commit', '--allow-empty', '-m', 'test')
            g('worktree', 'add', '--detach', str(linked))
            self.assertEqual(m.primary_checkout(main), main.resolve())
            self.assertEqual(m.primary_checkout(linked), main.resolve())
    def test_source_version(self):
        with tempfile.TemporaryDirectory() as d:
            r=Path(d); (r/'src/loader').mkdir(parents=True);(r/'src/hook').mkdir()
            (r/'src/loader/config.py').write_text("VERSION = '0.8.11-dev2'\n")
            (r/'src/hook/state.hpp').write_text('#define MODLOADER_VERSION "0.8.11-dev2"\n')
            self.assertEqual(m.source_version(r),'0.8.11-dev2')
            (r/'src/hook/state.hpp').write_text('#define MODLOADER_VERSION "0.8.11"\n')
            with self.assertRaises(ValueError): m.source_version(r)


class ArtifactRetentionTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        root = Path(self.tmp.name)
        self.stage = root / 'staging'
        (self.stage / 'modloader').mkdir(parents=True)
        self.dist = root / 'dist'
        self.dist.mkdir()
        self.version = '0.8.11-dev4'
        self.commit = '1' * 40
        self.metadata = {
            'version': self.version, 'commit': self.commit,
            'built_at': '2026-12-06T09:00:00+00:00', 'production': PRODUCTION,
            'game': {'branch': 'public', 'build_id': '27140130'},
            'tests': {'native_cpp_lua': {'status': 'passed', 'exit_code': 0}},
            'provenance': {'kind': 'local_build'},
        }
        self.target = self.dist / f'v{self.version}'
        for name in FILES:
            (self.stage / name).write_bytes(name.encode())
        self.write_zip()

    def write_zip(self, different_binary=False):
        archive = self.stage / packages(self.version)['release-win64']
        with ZipFile(archive, 'w') as bundle:
            for name in REQUIRED_ENTRIES_BY_PROFILE['release-win64']:
                contents = 'changed' if different_binary and name == FILES[0] else name
                bundle.writestr(name, contents)
        archive.with_suffix('.zip.sha256').write_text(f'{file_hash(archive)}  {archive.name}\n')

    def test_missing_dev_archive_is_never_retained(self):
        (self.stage / packages(self.version)['release-win64']).unlink()
        with self.assertRaises(FileNotFoundError):
            retain(self.stage, self.target, self.metadata)
        self.assertFalse(self.target.exists())

    def test_stable_requires_both_sdk_archives(self):
        self.version = self.metadata['version'] = '0.8.9'
        self.target = self.dist / f'v{self.version}'
        (self.stage / 'release-notes.md').write_text('Release notes')
        self.write_zip()
        for profile in ('sdk-examples', 'sdk'):
            with self.subTest(profile=profile):
                archive = self.stage / packages(self.version)[profile]
                with self.assertRaisesRegex(FileNotFoundError, archive.name):
                    retain(self.stage, self.target, self.metadata)
                self.assertFalse(self.target.exists())
                with ZipFile(archive, 'w') as bundle:
                    for name in REQUIRED_ENTRIES_BY_PROFILE[profile]:
                        bundle.writestr(name, name)
                archive.with_suffix('.zip.sha256').write_text(f'{file_hash(archive)}  {archive.name}\n')
        for leftover in self.stage.glob('*-dev4-*'):
            leftover.unlink()
        retain(self.stage, self.target, self.metadata)
        self.assertTrue((self.target / MANIFEST).is_file())

    def test_zip_must_contain_the_same_installation_bytes_as_dist(self):
        self.write_zip(different_binary=True)
        with self.assertRaisesRegex(ValueError, 'differs from its ZIP entry'):
            retain(self.stage, self.target, self.metadata)
        self.assertFalse(self.target.exists())

    def test_retained_build_rejects_missing_or_tampered_files(self):
        retain(self.stage, self.target, self.metadata)
        self.assertFalse(self.stage.exists())
        sums = self.target / SUMS
        original = sums.read_bytes()
        sums.unlink()
        with self.assertRaisesRegex(ValueError, 'Missing'):
            verify_retained(self.target, self.version, self.commit)
        sums.write_bytes(original)
        (self.target / FILES[1]).write_bytes(b'tampered')
        with self.assertRaisesRegex(ValueError, 'SHA-256'):
            verify_retained(self.target, self.version, self.commit)

    def test_wrong_commit_and_existing_destination_are_rejected(self):
        retain(self.stage, self.target, self.metadata)
        with self.assertRaisesRegex(ValueError, 'metadata mismatch'):
            verify_retained(self.target, self.version, '2' * 40)
        original = (self.target / MANIFEST).read_bytes()
        self.assertEqual(json.loads(original)['commit'], self.commit)
        with self.assertRaisesRegex(ValueError, 'already exists'):
            retain(self.stage, self.target, self.metadata)
        self.assertEqual((self.target / MANIFEST).read_bytes(), original)

    def run_deployment_gate(self):
        primary = self.dist.parent
        worktree = primary / 'linked'
        builder = worktree / 'scripts/build.ps1'
        builder.parent.mkdir(parents=True)
        builder.touch()
        observed = {
            'status': 'observed', 'observed_at': '2026-12-06T09:00:00+00:00',
            'branches': {'public': {'current': {
                'build_id': '27140130', 'manifests': {'5275592': '1'}, 'windows_depots': ['5275592'],
            }}},
        }

        def fake_build(command, root):
            if '-OutputRoot' in command:
                self.assertEqual(root, worktree)
                out = Path(command[command.index('-OutputRoot') + 1])
                self.assertTrue(out.is_relative_to(primary / '.codex/cache/version-builds'))
                shutil.copytree(self.stage, out / self.target.name)

        def check_install(source, game, receipt, **kwargs):
            self.assertEqual(source, self.target)
            verified = verify_retained(source, self.version, self.commit)
            self.assertEqual(kwargs['build']['sha256'], {name: verified['sha256'][name] for name in FILES})
            return receipt

        game = primary / 'game'
        with (patch.multiple(m, ROOT=worktree, require_commit=lambda *_: self.commit,
                             primary_checkout=lambda _: primary, source_version=lambda _: self.version,
                             require_ignored=lambda *_: None, validate_game=lambda *_: game,
                             probe_game_executable=lambda _: {'overlay_supported': True}, run=fake_build),
              patch.object(m.shutil, 'which', return_value='pwsh'),
              patch.object(m.subprocess, 'run', return_value=subprocess.CompletedProcess(
                  [], 0, stdout=json.dumps(observed))),
              patch.object(m, 'install', side_effect=check_install) as install):
            status = m.main(['--expected-commit', self.commit, '--steamcmd', 'steamcmd',
                             '--reviewed-steam-fingerprint', m.fingerprint(observed),
                             '--game-root', str(game)])
        return status, install.call_count

    def test_deployment_reads_verified_primary_dist(self):
        self.assertEqual(self.run_deployment_gate(), (0, 1))

    def test_incomplete_staging_never_calls_install(self):
        (self.stage / FILES[1]).unlink()
        self.assertEqual(self.run_deployment_gate(), (2, 0))
        self.assertFalse(self.target.exists())
