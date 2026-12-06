"""Regression coverage for session-only handling of incompatible replacement mods."""
import hashlib
import io
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest.mock import patch

from loader import archive, cli, config, session


class IncompatibleModLaunchTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.init_root(Path(self.temp.name))

    def init_root(self, root):
        self.root = root
        (self.root / "dirttown.exe").touch()
        self.source = self.root / "vanilla"
        (self.source / "machines").mkdir(parents=True)
        (self.source / "machines" / "truck.mesh").write_bytes(b"vanilla truck")
        self.pack()
        (self.root / "mods").mkdir()
        config.save_config(self.root, [
            {"name": "Bad", "enabled": True},
            {"name": "Good", "enabled": True},
        ], overlay_mode="DYNAMIC")
        self.config_path = self.root / "modloader" / "config.toml"
        self.original_config = self.config_path.read_bytes()

    def pack(self):
        archive.pack_directory(self.source, self.root / "data.pack", force=True)

    def mod(self, name, kind, files):
        files = {
            "mod.toml": f'[mod]\nid = "{name.lower()}"\nenabled = true\n',
            **files,
        }
        if kind == "zip":
            with zipfile.ZipFile(self.root / "mods" / f"{name}.zip", "w") as bundle:
                for path, data in files.items():
                    bundle.writestr(f"{name}/{path}", data)
        else:
            for path, data in files.items():
                target = self.root / "mods" / name / path
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(data.encode() if isinstance(data, str) else data)

    def run_session(self, mode, on_supervise=None):
        captured = {}

        def capture_manifest(*args, **kwargs):
            captured["overlay"] = dict(args[2])
            captured["identities"] = dict(args[6])
            captured["catalog"] = kwargs.get("catalog", [])
            captured["scripts"] = kwargs.get("scripts", [])
            return None, None

        def supervise(*args, **kwargs):
            if on_supervise:
                on_supervise()
            return 0

        launch = session._launch_dynamic_once if mode == "dynamic" else session._launch_archive_once
        with patch.object(session, "ensure_game_stopped"), \
                patch.object(session, "snapshot", return_value={}), \
                patch.object(session, "start_steam") as start, \
                patch.object(session, "supervise", side_effect=supervise), \
                patch.object(session, "_prepare_mod_list_hook", side_effect=capture_manifest), \
                patch.object(session, "_save_final_mod_report"), \
                patch.object(session, "_consume_pending_mod_config", return_value={}), \
                patch.object(session, "_finish_mod_list_hook"):
            result, _ = launch(self.root, 0.01, 1, 0.1, "1234", None,
                               str(self.root / "session.log"), False)
        self.assertEqual(result, 0)
        start.assert_called_once_with("1234")
        return captured

    def test_skip_complete_bad_mod_in_both_modes_and_folder_or_zip(self):
        for mode in ("dynamic", "archive"):
            for bad_kind in ("dir", "zip"):
                with self.subTest(mode=mode, bad_kind=bad_kind), tempfile.TemporaryDirectory() as directory:
                    self.init_root(Path(directory))
                    self.mod("Good", "zip" if bad_kind == "dir" else "dir", {
                        "machines/truck.mesh": b"good replacement",
                        "scripts/init.lua": 'dt.log("good")',
                    })
                    self.mod("Bad", bad_kind, {
                        "machines/truck.mesh": b"must not replace good",
                        "machines/tipper_ht75.mesh": b"incompatible",
                        "scripts/init.lua": 'dt.log("bad")',
                    })
                    original = (self.root / "data.pack").read_bytes()

                    def during_session():
                        if mode == "archive":
                            hashes = archive.archive_resource_hashes(
                                self.root / "data.pack", {"machines/truck.mesh"})
                            self.assertEqual(hashes["machines/truck.mesh"],
                                             hashlib.sha256(b"good replacement").hexdigest())

                    with self.assertLogs("modloader", level="WARNING") as logs:
                        prepared = self.run_session(mode, during_session)
                    self.assertEqual(prepared["overlay"]["machines/truck.mesh"][0], "Good")
                    self.assertNotIn("Bad", prepared["identities"])
                    self.assertIn("Good", prepared["identities"])
                    bad_row = next(row for row in prepared["catalog"] if row["name"] == "Bad")
                    self.assertIn("machines/tipper_ht75.mesh", bad_row.get("validation_error", ""))
                    self.assertFalse(any(s["mod_name"] == "Bad" for s in prepared["scripts"]))
                    if mode == "dynamic":
                        self.assertTrue(any(s["mod_name"] == "Good" for s in prepared["scripts"]))
                    self.assertTrue(any("Bad" in line and "machines/tipper_ht75.mesh" in line
                                        for line in logs.output), logs.output)
                    self.assertEqual((self.root / "data.pack").read_bytes(), original)
                    self.assertEqual(self.config_path.read_bytes(), self.original_config)
                    self.assertFalse((self.root / "modloader" / config.BACKUP).exists())
                    self.assertFalse((self.root / "modloader" / config.STATE).exists())

    def test_flat_zip_with_unknown_directory_never_matches_by_basename(self):
        (self.source / "machines" / "truck.mesh").unlink()
        (self.source / "tipper_ht75.mesh").write_bytes(b"other root asset")
        (self.source / "variants").mkdir()
        (self.source / "variants" / "other.mesh").write_bytes(b"other nested asset")
        self.pack()
        with zipfile.ZipFile(self.root / "mods" / "Bad.zip", "w") as bundle:
            bundle.writestr("machines/tipper_ht75.mesh", b"do not replace root file")
            bundle.writestr("machines/variants/other.mesh", b"do not replace nested file")
        original = (self.root / "data.pack").read_bytes()
        for mode in ("dynamic", "archive"):
            with self.subTest(mode=mode), self.assertLogs("modloader", level="WARNING") as logs:
                prepared = self.run_session(mode)
                self.assertEqual(prepared["overlay"], {})
                self.assertNotIn("Bad", prepared["identities"])
                self.assertTrue(any("machines/tipper_ht75.mesh" in line for line in logs.output))
                bad_row = next(row for row in prepared["catalog"] if row["name"] == "Bad")
                self.assertIn("machines/tipper_ht75.mesh", bad_row.get("validation_error", ""))
                self.assertEqual((self.root / "data.pack").read_bytes(), original)
        self.assertEqual(self.config_path.read_bytes(), self.original_config)

    def test_archive_all_skipped_never_builds_or_swaps(self):
        self.mod("Bad", "dir", {
            "machines/tipper_ht75.mesh": b"missing",
            "scripts/init.lua": 'dt.log("must not run")',
        })
        original_path = self.root / "data.pack"
        original, stat = original_path.read_bytes(), original_path.stat()
        with patch.object(session, "build", side_effect=AssertionError("unexpected build")):
            prepared = self.run_session("archive")
        self.assertEqual(prepared["overlay"], {})
        self.assertNotIn("Bad", prepared["identities"])
        after = original_path.stat()
        self.assertEqual(original_path.read_bytes(), original)
        self.assertEqual((stat.st_mtime_ns, stat.st_ino), (after.st_mtime_ns, after.st_ino))
        self.assertEqual(self.config_path.read_bytes(), self.original_config)

    def test_changed_archive_hash_with_still_valid_paths_keeps_mod(self):
        self.mod("Good", "dir", {"machines/truck.mesh": b"good replacement"})
        config.warn_archive_baseline(self.root, initialize=True)
        (self.source / "machines" / "truck.mesh").write_bytes(b"updated base")
        self.pack()
        for mode in ("dynamic", "archive"):
            with self.subTest(mode=mode):
                prepared = self.run_session(mode)
                self.assertEqual(prepared["overlay"]["machines/truck.mesh"][0], "Good")
                self.assertIn("Good", prepared["identities"])
        self.assertEqual(self.config_path.read_bytes(), self.original_config)

    def test_check_mods_remains_strict_for_folder_and_zip(self):
        for kind in ("dir", "zip"):
            with self.subTest(kind=kind), tempfile.TemporaryDirectory() as directory:
                self.init_root(Path(directory))
                self.mod("Bad", kind, {"machines/tipper_ht75.mesh": b"missing"})
                self.assertNotEqual(cli.main(["--game-dir", str(self.root), "--check-mods", "--no-telemetry"]), 0)

    def test_invalid_archive_aborts_both_modes_without_launch(self):
        self.mod("Bad", "dir", {"machines/tipper_ht75.mesh": b"missing"})
        config.warn_archive_baseline(self.root, initialize=True)
        baseline_path = config._archive_baseline_path(self.root)
        baseline_before = baseline_path.read_bytes()
        original = (self.root / "data.pack").read_bytes()
        with (self.root / "data.pack").open("rb") as stream:
            name, flag, position, plain, stored = next(archive.entries(stream))
        self.assertEqual(name, "machines/truck.mesh")
        self.assertEqual(flag, 1)
        damaged_payload = bytearray(original)
        # Keep the header and index valid while invalidating the DEFLATE payload.
        damaged_payload[position:position + stored] = archive.encode(bytes([255]) * stored, position)
        self.assertEqual(len(damaged_payload), len(original))
        self.assertEqual(list(archive.entries(io.BytesIO(damaged_payload))),
                         list(archive.entries(io.BytesIO(original))))
        for data in (b"not an archive", damaged_payload):
            for mode in ("dynamic", "archive"):
                with self.subTest(mode=mode, header_valid=data != b"not an archive"):
                    (self.root / "data.pack").write_bytes(data)
                    with patch.object(session, "ensure_game_stopped"), \
                            patch.object(session, "start_steam") as start:
                        launch = session._launch_dynamic_once if mode == "dynamic" else session._launch_archive_once
                        with self.assertRaises((ValueError, RuntimeError, EOFError, OSError)):
                            launch(self.root, 0.01, 1, 0.1, "1234", None,
                                   str(self.root / "session.log"), False)
                        start.assert_not_called()
                    self.assertEqual((self.root / "data.pack").read_bytes(), data)
                    self.assertEqual(baseline_path.read_bytes(), baseline_before)
        self.assertEqual(self.config_path.read_bytes(), self.original_config)


if __name__ == "__main__":
    unittest.main()
