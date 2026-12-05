import importlib.util
from pathlib import Path
import subprocess
import tempfile
import unittest

spec = importlib.util.spec_from_file_location('version_build', Path(__file__).resolve().parents[1] / 'scripts/version_build.py')
m = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m)

class VersionBuildTests(unittest.TestCase):
    def test_commands_dev(self):
        cmds = m.commands('pwsh', Path('build.ps1'), '0.8.11-dev2', Path('dist'))
        self.assertEqual(len(cmds), 1)
        self.assertIn('dev', cmds[0]); self.assertNotIn('-Package', cmds[0]); self.assertNotIn('-InstallToGame', cmds[0])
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
    def test_source_version(self):
        with tempfile.TemporaryDirectory() as d:
            r=Path(d); (r/'src/loader').mkdir(parents=True);(r/'src/hook').mkdir()
            (r/'src/loader/config.py').write_text("VERSION = '0.8.11-dev2'\n")
            (r/'src/hook/state.hpp').write_text('#define MODLOADER_VERSION "0.8.11-dev2"\n')
            self.assertEqual(m.source_version(r),'0.8.11-dev2')
            (r/'src/hook/state.hpp').write_text('#define MODLOADER_VERSION "0.8.11"\n')
            with self.assertRaises(ValueError): m.source_version(r)
