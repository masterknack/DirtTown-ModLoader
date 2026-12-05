import hashlib
import io
import json
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest.mock import patch

from loader import updates


class UpdateTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve()
        self.work = updates._update_dir(self.root)
        self.work.mkdir()
        self.stage = self.work / ('1' * 32)
        self.stage.mkdir()
        self.paths = [self.root / name for name in updates.FILES]
        self.originals = [b'MZold DLL', b'MZold launcher']
        self.replacements = [b'MZnew DLL', b'MZnew launcher']
        for path, content in zip(self.paths, self.originals, strict=True):
            path.write_bytes(content)
        for index, content in enumerate(self.replacements):
            (self.stage / f'new-{index}').write_bytes(content)
        self.manifest = {
            'tag': 'v0.8.10', 'channel': 'stable', 'automatic': False,
            'files': [hashlib.sha256(data).hexdigest() for data in self.replacements],
            'previous': [hashlib.sha256(data).hexdigest() for data in self.originals],
        }
        self.write_manifest()

    def write_manifest(self):
        (self.stage / 'release.json').write_text(json.dumps(self.manifest), encoding='utf-8')

    def test_channels_and_disabled_default(self):
        def release(tag, prerelease):
            name = f'DirtTown-ModLoader-{tag}-win64.zip'
            return {'tag_name': tag, 'draft': False, 'prerelease': prerelease, 'assets': [{
                'name': name, 'browser_download_url': f'{updates.ASSET_PREFIX}{tag}/{name}',
                'size': 100, 'state': 'uploaded', 'digest': f'sha256:{"b" * 64}',
            }]}

        releases = [release('v0.8.11-dev2', True), release('v0.8.10', False)]
        self.assertEqual(updates.select_release(releases, 'stable', '0.8.10-dev6')[1], 'v0.8.10')
        self.assertEqual(updates.select_release(releases, 'dev', '0.8.10-dev6')[1], 'v0.8.11-dev2')
        with patch.object(updates, 'check_release') as network:
            updates.queue_update(self.root, automatic=True)
            network.assert_not_called()

    def test_only_allowlisted_paths_are_installed(self):
        other = self.root / 'data.pack'
        other.write_bytes(b'game data')
        self.assertEqual(updates._install_stage(self.root, self.stage), 'v0.8.10')
        self.assertEqual([path.read_bytes() for path in self.paths], self.replacements)
        self.assertEqual(other.read_bytes(), b'game data')
        self.assertFalse((self.work / 'pending.json').exists())

    def test_failure_after_first_replacement_rolls_back(self):
        real_copy = updates._copy_atomic

        def copy(source, target):
            if source.name == 'new-1':
                raise PermissionError('launcher locked')
            real_copy(source, target)

        with patch.object(updates, '_copy_atomic', side_effect=copy):
            with self.assertRaises(PermissionError):
                updates._install_stage(self.root, self.stage)
        self.assertEqual([path.read_bytes() for path in self.paths], self.originals)
        self.assertFalse((self.work / 'pending.json').exists())

    def test_hash_mismatch_and_changed_consent_leave_files_untouched(self):
        self.manifest['automatic'] = True
        self.write_manifest()
        with self.assertRaisesRegex(ValueError, 'settings changed'):
            updates._install_stage(self.root, self.stage)
        updates.save_settings(self.root, automatic=True)
        (self.stage / 'new-1').write_bytes(b'MZcorrupted launcher')
        with self.assertRaisesRegex(ValueError, 'failed verification'):
            updates._install_stage(self.root, self.stage)
        self.assertEqual([path.read_bytes() for path in self.paths], self.originals)

    def test_fetch_checks_digest_before_extracting_files(self):
        stage = self.work / ('2' * 32)
        stage.mkdir()
        buffer = io.BytesIO()
        with zipfile.ZipFile(buffer, 'w') as bundle:
            for name, data in zip(updates.FILES, self.replacements, strict=True):
                bundle.writestr(name, data)
            bundle.writestr('../../data.pack', b'ignored')
        data = buffer.getvalue()
        url = f'{updates.ASSET_PREFIX}v0.8.10/bundle.zip'
        with patch.object(updates, '_open', return_value=io.BytesIO(data)):
            self.assertEqual(updates._stage_assets(stage, (None, 'v0.8.10', url, len(data), hashlib.sha256(data).hexdigest())),
                             'v0.8.10')
        self.assertEqual(sorted(path.name for path in stage.iterdir()), ['new-0', 'new-1'])
        with patch.object(updates, '_open', return_value=io.BytesIO(data)):
            with self.assertRaisesRegex(ValueError, 'SHA-256'):
                updates._stage_assets(stage, (None, 'v0.8.10', url, len(data), '0' * 64))


if __name__ == '__main__':
    unittest.main()
