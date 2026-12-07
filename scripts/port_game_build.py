#!/usr/bin/env python3
"""Developer porting helper for new Dirt Town Steam builds.

Usage:
  python scripts/port_game_build.py "G:\\Steam\\steamapps\\common\\Dirt Town\\dirttown.exe"
  python scripts/port_game_build.py dirttown.exe --write-profile
  python scripts/port_game_build.py dirttown.exe --json
"""
import argparse
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'src'))

from loader.compat import compat_dir, diagnose_game_build, format_diagnose_report  # noqa: E402


def main(argv=None):
    parser = argparse.ArgumentParser(description='Diagnose and port DirtTown ModLoader to a new dirttown.exe build.')
    parser.add_argument('exe', help='Path to dirttown.exe')
    parser.add_argument('--write-profile', action='store_true',
                        help='Export discovered anchors to <game_dir>/modloader/compat/<sha256>.json')
    parser.add_argument('--output', help='Custom JSON output path for exported compatibility profile')
    parser.add_argument('--json', action='store_true', help='Print machine-readable JSON report')
    args = parser.parse_args(argv)

    exe_path = Path(args.exe).resolve()
    game_root = exe_path.parent
    export_path = None
    if args.output:
        export_path = Path(args.output)
    elif args.write_profile:
        probe = diagnose_game_build(game_root, exe_path=exe_path)
        export_path = compat_dir(game_root, create=True) / f"{probe['sha256']}.json"

    report = diagnose_game_build(game_root, exe_path=exe_path, export_path=export_path)
    if args.json:
        print(json.dumps(report, indent=2))
    else:
        print(format_diagnose_report(report))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
