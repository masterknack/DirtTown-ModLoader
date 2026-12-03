"""Extract one dated version entry from CHANGELOG.md for a GitHub Release."""

from __future__ import annotations

import argparse
import re
import sys
from datetime import datetime
from pathlib import Path


def release_notes(changelog: str, version: str) -> str:
    heading = re.compile(
        rf"^## \[{re.escape(version)}\] - (\d{{4}}-\d{{2}}-\d{{2}})\s*$",
        re.MULTILINE,
    )
    matches = list(heading.finditer(changelog))
    if len(matches) != 1:
        raise ValueError(
            f"Expected exactly one dated changelog entry for {version}; "
            "Unreleased entries cannot be published."
        )

    match = matches[0]
    datetime.strptime(match.group(1), "%Y-%m-%d")
    next_heading = re.search(r"^## \[", changelog[match.end() :], re.MULTILINE)
    end = match.end() + next_heading.start() if next_heading else len(changelog)
    notes = changelog[match.end() : end].strip()
    if not notes:
        raise ValueError(f"Changelog entry for {version} is empty.")
    return notes + "\n"


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("version", help="Version without the leading v, e.g. 0.8.0")
    parser.add_argument("--changelog", type=Path, default=Path("CHANGELOG.md"))
    parser.add_argument("--output", type=Path, help="Write notes to this file")
    args = parser.parse_args()

    if not re.fullmatch(r"\d+\.\d+\.\d+(?:-[0-9A-Za-z.-]+)?", args.version):
        parser.error("version must use the X.Y.Z or X.Y.Z-prerelease format")

    try:
        notes = release_notes(args.changelog.read_text(encoding="utf-8"), args.version)
        if args.output:
            args.output.parent.mkdir(parents=True, exist_ok=True)
            args.output.write_text(notes, encoding="utf-8", newline="\n")
        else:
            sys.stdout.write(notes)
    except (OSError, UnicodeError, ValueError) as exc:
        print(f"release notes error: {exc}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
