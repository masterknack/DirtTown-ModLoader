import hashlib
import tempfile
import unittest
import zipfile
from pathlib import Path

from scripts.extract_release_notes import release_notes
from scripts.verify_release import REQUIRED_ENTRIES, verify_release_bundle


class ReleaseNotesTests(unittest.TestCase):
    def test_extracts_only_the_dated_version_entry(self):
        changelog = (
            "# Changelog\n\n"
            "## [Unreleased]\n\n"
            "## [0.8.0] - 2026-11-30\n\n"
            "### Added\n\n- New feature.\n\n"
            "## [0.7.2] - 2026-11-29\n\n- Older change.\n"
        )
        self.assertEqual(
            release_notes(changelog, "0.8.0"),
            "### Added\n\n- New feature.\n",
        )

    def test_rejects_unreleased_or_missing_entry(self):
        with self.assertRaisesRegex(ValueError, "Unreleased"):
            release_notes("## [0.8.0] - Unreleased\n\n- Draft\n", "0.8.0")

    def test_rejects_invalid_calendar_date(self):
        with self.assertRaises(ValueError):
            release_notes("## [0.8.0] - 2026-02-30\n\n- Change\n", "0.8.0")

    def test_rejects_duplicate_version_entry(self):
        changelog = (
            "## [0.8.0] - 2026-11-30\n\n- First\n\n"
            "## [0.8.0] - 2026-11-30\n\n- Duplicate\n"
        )
        with self.assertRaisesRegex(ValueError, "exactly one"):
            release_notes(changelog, "0.8.0")

    def test_rejects_empty_version_entry(self):
        with self.assertRaisesRegex(ValueError, "empty"):
            release_notes("## [0.8.0] - 2026-11-30\n\n## [0.7.2] - 2026-11-29\n", "0.8.0")


class ReleaseBundleTests(unittest.TestCase):
    def make_bundle(self, directory, entries=None):
        directory = Path(directory)
        archive_path = directory / "DirtTown-ModLoader-v0.8.0.zip"
        entries = entries if entries is not None else REQUIRED_ENTRIES
        with zipfile.ZipFile(archive_path, "w", compression=zipfile.ZIP_DEFLATED) as archive:
            for entry in entries:
                archive.writestr(entry, b"release fixture")
        digest = hashlib.sha256(archive_path.read_bytes()).hexdigest()
        checksum_path = Path(f"{archive_path}.sha256")
        checksum_path.write_text(f"{digest}  {archive_path.name}\n", encoding="ascii")
        return archive_path, checksum_path, digest

    def test_checks_required_entries_zip_integrity_and_checksum(self):
        with tempfile.TemporaryDirectory() as directory:
            archive_path, checksum_path, digest = self.make_bundle(directory)
            self.assertEqual(verify_release_bundle(archive_path, checksum_path), digest)

    def test_rejects_missing_release_entry(self):
        with tempfile.TemporaryDirectory() as directory:
            archive_path, checksum_path, _ = self.make_bundle(
                directory, REQUIRED_ENTRIES - {"modloader/dirt_town_mod_overlay.dll"})
            with self.assertRaisesRegex(ValueError, "missing required entries"):
                verify_release_bundle(archive_path, checksum_path)

    def test_rejects_release_without_project_license(self):
        with tempfile.TemporaryDirectory() as directory:
            archive_path, checksum_path, _ = self.make_bundle(
                directory, REQUIRED_ENTRIES - {"LICENSE"})
            with self.assertRaisesRegex(ValueError, "LICENSE"):
                verify_release_bundle(archive_path, checksum_path)

    def test_rejects_source_snapshot_without_project_license(self):
        with tempfile.TemporaryDirectory() as directory:
            archive_path, checksum_path, _ = self.make_bundle(
                directory, REQUIRED_ENTRIES - {"src/LICENSE"})
            with self.assertRaisesRegex(ValueError, "src/LICENSE"):
                verify_release_bundle(archive_path, checksum_path)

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
