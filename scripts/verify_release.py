"""Validate the contents and SHA-256 checksum of a ModLoader release ZIP."""

from __future__ import annotations

import argparse
import hashlib
import hmac
import re
import sys
import zipfile
from pathlib import Path


REQUIRED_ENTRIES = {
    "modloader_dt.exe",
    "modloader/dirt_town_mod_overlay.dll",
    "LICENSE",
    "src/LICENSE",
    "MINHOOK-LICENSE.txt",
    "README.md",
    "CHANGELOG.md",
    "src/modloader.py",
    "src/hook_bridge.py",
    "src/hook/dirt_town_mod_overlay.cpp",
    "src/tools/README.md",
}


def verify_release_bundle(archive_path: Path, checksum_path: Path | None = None) -> str:
    archive_path = Path(archive_path)
    checksum_path = Path(checksum_path or f"{archive_path}.sha256")

    try:
        with zipfile.ZipFile(archive_path) as bundle:
            names = [entry.filename for entry in bundle.infolist()]
            if len(names) != len(set(names)):
                raise ValueError("Release ZIP contains duplicate paths.")
            damaged = bundle.testzip()
            if damaged is not None:
                raise ValueError(f"Release ZIP contains a damaged entry: {damaged}")
    except (OSError, zipfile.BadZipFile) as exc:
        raise ValueError(f"Cannot read release ZIP: {exc}") from exc

    missing = sorted(REQUIRED_ENTRIES - set(names))
    if missing:
        raise ValueError(f"Release ZIP is missing required entries: {', '.join(missing)}")

    try:
        fields = checksum_path.read_text(encoding="ascii").split()
    except (OSError, UnicodeError) as exc:
        raise ValueError(f"Cannot read release checksum: {exc}") from exc
    if (len(fields) != 2 or not re.fullmatch(r"[0-9a-fA-F]{64}", fields[0])
            or fields[1] != archive_path.name):
        raise ValueError("Release checksum file must contain the ZIP SHA-256 and its filename.")

    digest = hashlib.sha256()
    with archive_path.open("rb") as source:
        for chunk in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(chunk)
    actual = digest.hexdigest()
    if not hmac.compare_digest(fields[0].lower(), actual):
        raise ValueError("Release ZIP does not match its SHA-256 checksum.")
    return actual


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("--checksum", type=Path)
    args = parser.parse_args()
    try:
        digest = verify_release_bundle(args.archive, args.checksum)
    except (OSError, ValueError) as exc:
        print(f"release verification failed: {exc}", file=sys.stderr)
        return 2
    print(f"Release ZIP verified: {args.archive.name} (SHA-256 {digest})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
