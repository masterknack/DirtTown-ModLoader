#!/usr/bin/env python3
"""Read visible Steam branch metadata; no login credentials, downloads or writes to game.
Python 3.11+, stdlib. Exit 0: parsed current public, 2: unknown/error.
State records observations only, never compatibility or entitlement.
"""
from __future__ import annotations
import argparse
import datetime as dt
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import time

APP_ID = '5275590'
BRANCHES = ('public', 'staging')
TOKEN = re.compile(r'"((?:\\.|[^"\\])*)"|([{}])|([^\s{}"]+)')
HEADER = re.compile(r'^\s*"' + APP_ID + r'"\s*\{', re.M)
STEAM_ERROR = re.compile(r'^\s*(?:ERROR!|FAILED\s*\(|Login Failure|ERROR:).*', re.I | re.M)
MAX_CAPTURE_AGE = 600


def is_steam_id(value):
    return isinstance(value, str) and value.isascii() and value.isdecimal()


def parse_keyvalues_object(raw: str, start: int) -> dict:
    """Parse a KeyValues object starting at its opening brace."""
    # Consume only the first balanced object; ignore trailing console messages.
    tokens = TOKEN.finditer(raw, start)

    def next_token():
        match = next(tokens, None)
        if match is None:
            raise ValueError('Truncated KeyValues object')
        if match[2] is not None:
            return match[2], True
        if match[1] is not None:
            return match[1], False
        return match[3], False

    def obj(depth=0):
        if depth > 80:
            raise ValueError('Excessive nesting')
        out = {}
        while True:
            key, brace = next_token()
            if brace and key == '}':
                return out
            if brace:
                raise ValueError('Expected key')
            value, is_brace = next_token()
            if is_brace:
                if value != '{':
                    raise ValueError('Expected value')
                value = obj(depth + 1)
            if key in out:
                raise ValueError('Duplicate KeyValues key')
            out[key] = value

    if next_token() != ('{', True):
        raise ValueError('Invalid KeyValues root')
    return obj()


def parse_app_info(raw: str) -> dict:
    # SteamCMD adds console/log lines before and after the app's KeyValues object.
    candidates = list(HEADER.finditer(raw))
    if len(candidates) != 1:
        raise ValueError(f'Expected exactly one app {APP_ID} KeyValues object; found {len(candidates)}')
    start = raw.index('{', candidates[0].start(), candidates[0].end())
    data = parse_keyvalues_object(raw, start)
    depots = data.get('depots')
    if not isinstance(depots, dict) or not isinstance(depots.get('branches'), dict):
        raise ValueError('No readable depot/branch metadata')
    branches = depots['branches']
    visible = {}
    for name in BRANCHES:
        branch = branches.get(name)
        if not isinstance(branch, dict):
            continue
        build = branch.get('buildid')
        if not is_steam_id(build):
            continue
        manifests = {}
        windows_depots = []
        for depot_id, depot in depots.items():
            if not is_steam_id(depot_id) or not isinstance(depot, dict):
                continue
            branch_manifests = depot.get('manifests', {})
            if not isinstance(branch_manifests, dict):
                continue
            manifest = branch_manifests.get(name)
            if isinstance(manifest, dict):
                manifest = manifest.get('gid')
            if not is_steam_id(manifest):
                continue
            manifests[depot_id] = manifest
            config = depot.get('config')
            os_list = config.get('oslist') if isinstance(config, dict) else None
            if isinstance(os_list, str) and 'windows' in {os.strip().lower() for os in os_list.split(',')}:
                windows_depots.append(depot_id)
        updated = branch.get('timeupdated')
        password_required = branch.get('pwdrequired')
        visible[name] = {'build_id': build, 'manifests': manifests, 'windows_depots': sorted(windows_depots),
                         'time_updated': updated if is_steam_id(updated) else None,
                         'password_required_hint': password_required if password_required in ('0', '1') else None}
    if 'public' not in visible:
        raise ValueError('Public build not readable; no reliable comparison')
    return visible


def load_state(path: Path) -> dict:
    if not path.exists():
        return {'schema': 1, 'app_id': APP_ID, 'last_visible': {}}
    old = json.loads(path.read_text(encoding='utf-8'))
    if (not isinstance(old, dict) or old.get('schema') != 1 or
            old.get('app_id') != APP_ID or not isinstance(old.get('last_visible'), dict)):
        raise ValueError('Invalid state schema or app ID; preserve file and inspect')
    for name, value in old['last_visible'].items():
        if (name not in BRANCHES or not isinstance(value, dict) or
                not is_steam_id(value.get('build_id')) or
                not isinstance(value.get('manifests'), dict) or
                not all(is_steam_id(depot) and is_steam_id(manifest)
                        for depot, manifest in value['manifests'].items())):
            raise ValueError('Invalid previous observation')
    return old


def compare(visible: dict, old: dict, observed: str, source: str) -> tuple[dict, dict]:
    previous = old['last_visible']
    last = dict(previous)
    results = {}
    for name in BRANCHES:
        before, now = previous.get(name), visible.get(name)
        if now is None:
            results[name] = {'status': 'not_visible', 'last_visible': before}
            continue
        if before is None:
            status = 'baseline'
        elif now['build_id'] != before['build_id']:
            status = 'build_changed'
        elif now['manifests'] != before['manifests']:
            status = 'manifest_or_visibility_changed'
        else:
            status = 'unchanged_visible_metadata'
        before_manifests = before['manifests'] if before else {}
        changed_manifests = {
            depot: {'previous': before_manifests.get(depot), 'current': now['manifests'].get(depot)}
            for depot in sorted(before_manifests.keys() | now['manifests'].keys())
            if before_manifests.get(depot) != now['manifests'].get(depot)
        }
        results[name] = {'status': status, 'current': now,
                         'previous_build_id': before.get('build_id') if before else None,
                         'changed_manifests': changed_manifests}
        last[name] = dict(now, observed_at=observed, source=source)
    summary = {'status': 'observed', 'app_id': APP_ID, 'observed_at': observed,
               'source': source, 'branches': results, 'staging_download': staging_plan(visible),
               'note': 'Visible metadata only; not download access or verified compatibility.'}
    state = {'schema': 1, 'app_id': APP_ID, 'last_visible': last,
             'last_check': {'observed_at': observed, 'source': source,
                            'visible_branches': sorted(visible)}}
    return summary, state


def staging_plan(visible: dict) -> list:
    staging = visible.get('staging')
    if staging is None:
        return []
    return [
        {
            'depot': depot,
            'manifest': staging['manifests'][depot],
            'steam_console_command': f"download_depot {APP_ID} {depot} {staging['manifests'][depot]}",
            'steamcmd_default_output': f'steamapps/content/app_{APP_ID}/depot_{depot}',
        }
        for depot in staging['windows_depots']
        if staging['manifests'][depot] != visible.get('public', {}).get('manifests', {}).get(depot)
    ]


def atomic_write(path: Path, data: dict):
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = None
    try:
        with tempfile.NamedTemporaryFile(mode='w', encoding='utf-8', dir=path.parent,
                                         prefix=path.name + '.', delete=False) as handle:
            tmp = Path(handle.name)
            json.dump(data, handle, indent=2, ensure_ascii=False)
            handle.write('\n')
        tmp.replace(path)
    finally:
        if tmp is not None and tmp.exists():
            tmp.unlink()


def query_anonymous(exe: Path, timeout: int) -> dict:
    result = subprocess.run([str(exe), '+login', 'anonymous',
                             '+app_info_update', '1', '+app_info_print', APP_ID,
                             '+quit'], cwd=exe.parent, stdin=subprocess.DEVNULL,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            timeout=timeout, check=False)
    if result.returncode:
        raise ValueError(f'SteamCMD exited {result.returncode}')
    raw = result.stdout.decode('utf-8', errors='replace')
    if STEAM_ERROR.search(raw):
        raise ValueError('Steam reported a metadata error')
    return parse_app_info(raw)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    src = parser.add_mutually_exclusive_group(required=True)
    src.add_argument('--steamcmd', help='Path to steamcmd executable; anonymous metadata only')
    src.add_argument('--input', type=Path, help='Fresh anonymous app_info_print capture')
    parser.add_argument('--state', type=Path, required=True, help='Ignored local JSON state path')
    parser.add_argument('--timeout', type=int, default=120)
    args = parser.parse_args(argv)
    try:
        if args.timeout <= 0:
            raise ValueError('Timeout must be positive')
        if args.input is not None:
            if args.input.resolve() == args.state.resolve():
                raise ValueError('Input and state must be different files')
            age = time.time() - args.input.stat().st_mtime
            if not 0 <= age <= MAX_CAPTURE_AGE:
                raise ValueError('Use a freshly captured Steam response (file age <= 10 min); age is not proof of server freshness')
            raw = args.input.read_text(encoding='utf-8-sig', errors='replace')
            source = 'caller_supplied_capture'
            if STEAM_ERROR.search(raw):
                raise ValueError('Steam reported a metadata error')
            visible = parse_app_info(raw)
        else:
            exe = Path(shutil.which(args.steamcmd) or args.steamcmd).resolve(strict=True)
            visible = query_anonymous(exe, args.timeout)
            source = 'steamcmd_anonymous'
        old = load_state(args.state)
        observed = dt.datetime.now(dt.timezone.utc).isoformat(timespec='seconds')
        summary, state = compare(visible, old, observed, source)
        atomic_write(args.state, state)
        print(json.dumps(summary, ensure_ascii=False, separators=(',', ':')))
        return 0
    except (OSError, ValueError, subprocess.SubprocessError, RecursionError) as exc:
        # Avoid dumping raw SteamCMD output (could include account data).
        print(json.dumps({'status': 'unknown', 'app_id': APP_ID,
                          'error': str(exc), 'note': 'No current observation confirmed; previous state not updated.'}, ensure_ascii=False))
        return 2


if __name__ == '__main__':
    sys.exit(main())
