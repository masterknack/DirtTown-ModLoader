import hashlib
import os
import subprocess
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest.mock import patch

from scripts.extract_release_notes import release_notes
from scripts.verify_release import (
    PAINT_EXAMPLE_ENTRIES,
    REQUIRED_ENTRIES_BY_PROFILE,
    REQUIRED_ENTRIES_SINCE_0_8_10,
    TRAINER_EXAMPLE_ENTRIES,
    stage_tracked_sdk,
    verify_release_bundle,
)


class ReleaseNotesTests(unittest.TestCase):
    def test_extracts_only_the_dated_version_entry(self):
        changelog = (
            "# Changelog\n\n"
            "## [Unreleased]\n\n"
            "## [0.8.3] - 2026-12-02\n\n"
            "### Added\n\n- New feature.\n\n"
            "## [0.8.2] - 2026-12-02\n\n- Older change.\n"
        )
        self.assertEqual(
            release_notes(changelog, "0.8.3"),
            "### Added\n\n- New feature.\n",
        )

    def test_rejects_unreleased_or_missing_entry(self):
        with self.assertRaisesRegex(ValueError, "Unreleased"):
            release_notes("## [0.8.3] - Unreleased\n\n- Draft\n", "0.8.3")

    def test_rejects_invalid_calendar_date(self):
        with self.assertRaises(ValueError):
            release_notes("## [0.8.3] - 2026-02-30\n\n- Change\n", "0.8.3")

    def test_rejects_duplicate_version_entry(self):
        changelog = (
            "## [0.8.3] - 2026-12-02\n\n- First\n\n"
            "## [0.8.3] - 2026-12-02\n\n- Duplicate\n"
        )
        with self.assertRaisesRegex(ValueError, "exactly one"):
            release_notes(changelog, "0.8.3")

    def test_rejects_empty_version_entry(self):
        with self.assertRaisesRegex(ValueError, "empty"):
            release_notes("## [0.8.3] - 2026-12-02\n\n## [0.8.2] - 2026-12-02\n", "0.8.3")


class ReleaseBundleTests(unittest.TestCase):
    def make_bundle(self, directory, entries=None, name="DirtTown-ModLoader-v0.8.3-win64.zip", profile="release-win64"):
        directory = Path(directory)
        archive_path = directory / name
        entries = entries if entries is not None else REQUIRED_ENTRIES_BY_PROFILE[profile]
        with zipfile.ZipFile(archive_path, "w", compression=zipfile.ZIP_DEFLATED) as archive:
            for entry in entries:
                archive.writestr(entry, b"release fixture")
        digest = hashlib.sha256(archive_path.read_bytes()).hexdigest()
        checksum_path = Path(f"{archive_path}.sha256")
        checksum_path.write_text(f"{digest}  {archive_path.name}\n", encoding="ascii")
        return archive_path, checksum_path, digest

    def test_checks_win64_required_entries_zip_integrity_and_checksum(self):
        with tempfile.TemporaryDirectory() as directory:
            archive_path, checksum_path, digest = self.make_bundle(directory, profile="release-win64")
            self.assertEqual(verify_release_bundle(archive_path, checksum_path, profile="release-win64"), digest)

    def test_checks_sdk_required_entries_and_checksum(self):
        with tempfile.TemporaryDirectory() as directory:
            archive_path, checksum_path, digest = self.make_bundle(
                directory, name="DirtTown-ModLoader-SDK-v0.8.3.zip", profile="sdk"
            )
            self.assertEqual(verify_release_bundle(archive_path, checksum_path, profile="sdk"), digest)

    def test_requires_cycle_guide_for_0_8_11_and_unified_docs_from_0_8_12(self):
        prefixes = {"sdk": "SDK", "sdk-examples": "SDK-Examples"}
        guide_0811 = "sdk/docs/SDK_0_8_11.md"
        unified = {"sdk/docs/CAPABILITIES_AND_COMPATIBILITY.md", "sdk/templates/README.md"}
        with tempfile.TemporaryDirectory() as directory:
            for profile, prefix in prefixes.items():
                with self.subTest(profile=profile):
                    entries = REQUIRED_ENTRIES_BY_PROFILE[profile] | REQUIRED_ENTRIES_SINCE_0_8_10[profile]
                    if profile == "sdk-examples":
                        entries |= PAINT_EXAMPLE_ENTRIES | TRAINER_EXAMPLE_ENTRIES
                    historical = f"DirtTown-ModLoader-{prefix}-v0.8.11-dev7.zip"
                    archive, checksum, digest = self.make_bundle(directory, entries, historical, profile)
                    self.assertEqual(verify_release_bundle(archive, checksum, profile), digest)
                    name_0811 = f"DirtTown-ModLoader-{prefix}-v0.8.11-dev8.zip"
                    archive, checksum, _ = self.make_bundle(directory, entries, name_0811, profile)
                    with self.assertRaisesRegex(ValueError, guide_0811):
                        verify_release_bundle(archive, checksum, profile)
                    archive, checksum, digest = self.make_bundle(directory, entries | {guide_0811}, name_0811, profile)
                    self.assertEqual(verify_release_bundle(archive, checksum, profile), digest)
                    name_0813 = f"DirtTown-ModLoader-{prefix}-v0.8.13.zip"
                    archive, checksum, _ = self.make_bundle(directory, entries, name_0813, profile)
                    with self.assertRaisesRegex(ValueError, "CAPABILITIES_AND_COMPATIBILITY"):
                        verify_release_bundle(archive, checksum, profile)
                    archive, checksum, digest = self.make_bundle(directory, entries | unified, name_0813, profile)
                    self.assertEqual(verify_release_bundle(archive, checksum, profile), digest)
                    archive, checksum, _ = self.make_bundle(
                        directory, entries | unified | {"sdk/docs/SDK_0_8_13.md"}, name_0813, profile
                    )
                    with self.assertRaisesRegex(ValueError, "deprecated per-version SDK docs"):
                        verify_release_bundle(archive, checksum, profile)

    def test_rejects_local_client_cache_in_release_bundles(self):
        for profile in REQUIRED_ENTRIES_BY_PROFILE:
            with self.subTest(profile=profile), tempfile.TemporaryDirectory() as directory:
                entries = REQUIRED_ENTRIES_BY_PROFILE[profile] | {"folder/.CoDeX/cache/SteamCMD/config/cache.bin"}
                archive_path, checksum_path, _ = self.make_bundle(directory, entries, profile=profile)
                with self.assertRaisesRegex(ValueError, "local Codex or SteamCMD"):
                    verify_release_bundle(archive_path, checksum_path, profile=profile)

    def test_checks_sdk_examples_required_entries_and_checksum(self):
        with tempfile.TemporaryDirectory() as directory:
            archive_path, checksum_path, digest = self.make_bundle(
                directory, name="DirtTown-ModLoader-SDK-Examples-v0.8.3.zip", profile="sdk-examples"
            )
            self.assertEqual(verify_release_bundle(archive_path, checksum_path, profile="sdk-examples"), digest)

    def test_rejects_sdk_containing_examples(self):
        with tempfile.TemporaryDirectory() as directory:
            entries = REQUIRED_ENTRIES_BY_PROFILE["sdk"] | {"sdk/examples/basic_override/mod.toml"}
            archive_path, checksum_path, _ = self.make_bundle(
                directory, entries, name="DirtTown-ModLoader-SDK-v0.8.3.zip", profile="sdk"
            )
            with self.assertRaisesRegex(ValueError, "unexpected entries"):
                verify_release_bundle(archive_path, checksum_path, profile="sdk")

    def test_rejects_missing_hook_dll_entry(self):
        with tempfile.TemporaryDirectory() as directory:
            required = REQUIRED_ENTRIES_BY_PROFILE["release-win64"]
            archive_path, checksum_path, _ = self.make_bundle(
                directory, required - {"modloader/dt_hook.dll"}
            )
            with self.assertRaisesRegex(ValueError, "missing required entries"):
                verify_release_bundle(archive_path, checksum_path, profile="release-win64")

    def test_rejects_release_without_project_license(self):
        with tempfile.TemporaryDirectory() as directory:
            required = REQUIRED_ENTRIES_BY_PROFILE["release-win64"]
            archive_path, checksum_path, _ = self.make_bundle(
                directory, required - {"LICENSE"}
            )
            with self.assertRaisesRegex(ValueError, "LICENSE"):
                verify_release_bundle(archive_path, checksum_path, profile="release-win64")

    def test_rejects_sdk_examples_without_example_manifest(self):
        with tempfile.TemporaryDirectory() as directory:
            required = REQUIRED_ENTRIES_BY_PROFILE["sdk-examples"]
            archive_path, checksum_path, _ = self.make_bundle(
                directory, required - {"sdk/examples/basic_override/mod.toml"},
                name="DirtTown-ModLoader-SDK-Examples-v0.8.3.zip", profile="sdk-examples"
            )
            with self.assertRaisesRegex(ValueError, "basic_override/mod.toml"):
                verify_release_bundle(archive_path, checksum_path, profile="sdk-examples")

    def test_rejects_extra_modloader_files_and_accepts_directory_entry(self):
        with tempfile.TemporaryDirectory() as directory:
            entries = REQUIRED_ENTRIES_BY_PROFILE["release-win64"] | {"modloader/"}
            archive, checksum, digest = self.make_bundle(directory, entries)
            self.assertEqual(verify_release_bundle(archive, checksum), digest)
            archive, checksum, _ = self.make_bundle(directory, entries | {"other.txt"})
            with self.assertRaisesRegex(ValueError, "unexpected entries"):
                verify_release_bundle(archive, checksum)

    def test_rejects_unsafe_and_sensitive_sdk_entries(self):
        for entry in ("../escape", "/absolute", "sdk/a/../../escape", "sdk/C:escape",
                      "sdk/tests/probe.lua", "sdk/.env.local", "sdk/cache/token.pem",
                      "sdk/__pycache__/file.pyc", "sdk/tools/probe.py"):
            with self.subTest(entry=entry), tempfile.TemporaryDirectory() as directory:
                entries = REQUIRED_ENTRIES_BY_PROFILE["sdk"] | {entry}
                archive, checksum, _ = self.make_bundle(directory, entries, profile="sdk")
                with self.assertRaisesRegex(ValueError, "unsafe|sensitive"):
                    verify_release_bundle(archive, checksum, profile="sdk")

    def test_rejects_symlink_and_case_duplicate(self):
        with tempfile.TemporaryDirectory() as directory:
            archive, checksum, _ = self.make_bundle(directory)
            with zipfile.ZipFile(archive, "a") as bundle:
                link = zipfile.ZipInfo("link")
                link.create_system = 3
                link.external_attr = 0o120777 << 16
                bundle.writestr(link, "target")
            with self.assertRaisesRegex(ValueError, "unsafe"):
                verify_release_bundle(archive, checksum)
            entries = REQUIRED_ENTRIES_BY_PROFILE["release-win64"] | {"readme.md"}
            archive, checksum, _ = self.make_bundle(directory, entries)
            with self.assertRaisesRegex(ValueError, "duplicate"):
                verify_release_bundle(archive, checksum)

    @patch.dict(os.environ, {"GIT_CONFIG_COUNT": "0"})
    def test_stages_only_safe_tracked_sdk_files(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory) / "repo"
            root.mkdir()
            subprocess.run(["git", "init", "-q", str(root)], check=True)
            for name in ("sdk/README.md", "sdk/examples/example/mod.toml",
                         "sdk/tests/probe.lua", "sdk/.env.local"):
                path = root / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text("tracked", encoding="utf-8")
            subprocess.run(["git", "-C", str(root), "add", "-f", "sdk"], check=True)
            (root / "sdk" / "untracked.txt").write_text("private", encoding="utf-8")
            stage = Path(directory) / "stage"
            stage_tracked_sdk(str(root), str(stage), False)
            self.assertEqual([p.relative_to(stage).as_posix() for p in stage.rglob("*") if p.is_file()],
                             ["sdk/README.md"])
            stage_examples = Path(directory) / "stage_examples"
            stage_tracked_sdk(str(root), str(stage_examples), True)
            self.assertTrue((stage_examples / "sdk/examples/example/mod.toml").is_file())
            self.assertFalse((stage_examples / "sdk/tests/probe.lua").exists())
            self.assertFalse((stage_examples / "sdk/.env.local").exists())
            self.assertFalse((stage_examples / "sdk/untracked.txt").exists())

    def test_rejects_checksum_mismatch(self):
        with tempfile.TemporaryDirectory() as directory:
            archive_path, checksum_path, _ = self.make_bundle(directory)
            checksum_path.write_text(f"{'0' * 64}  {archive_path.name}\n", encoding="ascii")
            with self.assertRaisesRegex(ValueError, "does not match"):
                verify_release_bundle(archive_path, checksum_path)

    def test_rejects_corrupt_zip(self):
        with tempfile.TemporaryDirectory() as directory:
            archive_path, checksum_path, _ = self.make_bundle(directory)
            archive_path.write_bytes(b"not a ZIP archive")
            with self.assertRaisesRegex(ValueError, "Cannot read release ZIP"):
                verify_release_bundle(archive_path, checksum_path)


if __name__ == "__main__":
    unittest.main()
