from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import local_deployment as deployment


class LocalDeploymentTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        base = Path(temp.name)
        steam = base / "steamapps"
        self.root = steam / "common" / "Dirt Town"
        self.root.mkdir(parents=True)
        self.output = base / "dist"
        self.receipt = base / "backup"
        for name in ("dirttown.exe", "data.pack", "mods/user.zip",
                     "modloader/config.toml", *deployment.FILES):
            path = self.root / name
            path.parent.mkdir(exist_ok=True)
            path.write_bytes(b"old")
        for name in deployment.FILES:
            path = self.output / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(b"new")
        (steam / "appmanifest_5275590.acf").write_text(
            '"AppState" { "appid" "5275590" "installdir" "Dirt Town" "StateFlags" "4" '
            '"buildid" "123" "InstalledDepots" { "5275592" { "manifest" "456" } } }',
            encoding="utf-8",
        )
        self.args = dict(branch="public", build_id="123", depots={"5275592": "456"},
                         game_sha=deployment.file_hash(self.root / "dirttown.exe"),
                         archive_sha=deployment.file_hash(self.root / "data.pack"),
                         build={"sha256": {name: deployment.file_hash(self.output / name)
                                           for name in deployment.FILES}})

    def test_roundtrip_preserves_config_and_mods(self):
        with patch.object(deployment, "require_stopped"):
            record = deployment.install(self.output, self.root, self.receipt, **self.args)
            for name in deployment.FILES:
                self.assertEqual((self.root / name).read_bytes(), b"new")
            deployment.rollback(record)
            for name in (*deployment.FILES, "mods/user.zip", "modloader/config.toml"):
                self.assertEqual((self.root / name).read_bytes(), b"old")

    def test_refuses_wrong_depot_wrong_hash_and_running_game(self):
        for overrides in ({"depots": {"5275592": "999"}}, {"branch": "staging"},
                          {"game_sha": "0" * 64}, {"build": {"sha256": {}}}):
            with self.assertRaises(ValueError):
                deployment.install(self.output, self.root, self.receipt, **(self.args | overrides))
        with patch.object(deployment.subprocess, "check_output",
                          return_value='"dirttown.exe","123","Console","1","123 K"\n'):
            with self.assertRaisesRegex(ValueError, "Close Dirt Town"):
                deployment.install(self.output, self.root, self.receipt, **self.args)
        self.assertFalse(self.receipt.exists())
        self.assertEqual((self.root / deployment.FILES[0]).read_bytes(), b"old")

    def test_partial_install_rolls_back(self):
        replace = deployment.copy_verified

        def fail_second_install(source, target, digest):
            if source == self.output / deployment.FILES[1]:
                raise OSError("simulated replace failure")
            return replace(source, target, digest)

        with patch.object(deployment, "require_stopped"), patch.object(
            deployment, "copy_verified", side_effect=fail_second_install
        ):
            with self.assertRaisesRegex(OSError, "simulated"):
                deployment.install(self.output, self.root, self.receipt, **self.args)
        for name in deployment.FILES:
            self.assertEqual((self.root / name).read_bytes(), b"old")

    def test_rollback_refuses_changed_file(self):
        with patch.object(deployment, "require_stopped"):
            record = deployment.install(self.output, self.root, self.receipt, **self.args)
            (self.root / deployment.FILES[1]).write_bytes(b"updated separately")
            with self.assertRaisesRegex(ValueError, "changed file"):
                deployment.rollback(record)
        self.assertEqual((self.root / deployment.FILES[0]).read_bytes(), b"new")
