import hashlib
import tempfile
import unittest
import zipfile
from pathlib import Path

from scripts.extract_release_notes import release_notes
from scripts.verify_release import REQUIRED_ENTRIES_BY_PROFILE, verify_release_bundle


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
