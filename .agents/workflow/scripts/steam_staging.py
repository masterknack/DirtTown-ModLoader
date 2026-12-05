#!/usr/bin/env python3
"""Download the visible Windows staging depot with a remembered SteamCMD login."""
from __future__ import annotations

import argparse
import datetime as dt
import json
from pathlib import Path
import re
import subprocess
import sys

from local_deployment import file_hash, safe_path, validate_game
from loader.pe_scan import probe_game_executable
from steam_build_monitor import APP_ID, atomic_write, compare, load_state, query_anonymous

ROOT = Path(__file__).resolve().parents[3]
CLIENT_DIR = Path('.codex/cache/steamcmd')
COMPLETE = re.compile(r'^Depot download complete\s*:\s*"([^"\r\n]+)"\s*\(manifest\s+([0-9]+)\)', re.M)


def protected_client(root: Path) -> Path:
    tracked = subprocess.check_output(['git', 'ls-files', '-z', '--', CLIENT_DIR.as_posix()], cwd=root)
    if tracked:
        raise ValueError('SteamCMD directory contains staged or tracked paths')
    protected = subprocess.run(
        ['git', 'check-ignore', '-q', '--', (CLIENT_DIR / 'steamcmd.exe').as_posix()], cwd=root
    )
    if protected.returncode != 0:
        raise ValueError('SteamCMD directory must be protected by Git ignore rules')
    return safe_path(root / CLIENT_DIR / 'steamcmd.exe').resolve(strict=True)


def download_depot(exe: Path, account: str, depot: str, manifest: str, timeout: int) -> Path:
    command = [str(exe), '+@ShutdownOnFailedCommand', '1', '+@NoPromptForPassword', '1',
               '+login', account, '+download_depot', APP_ID, depot, manifest, '+quit']
    result = subprocess.run(command, cwd=exe.parent, stdin=subprocess.DEVNULL,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            timeout=timeout, check=False)
    output = result.stdout.decode('utf-8', errors='replace')
    matches = COMPLETE.findall(output)
    if result.returncode or len(matches) != 1 or matches[0][1] != manifest:
        if re.search(r'No subscription|missing license', output, re.I):
            raise ValueError('Steam denied access to the depot (No subscription)')
        if re.search(r'Failed downloading \d+ manifests? \(No connection\)', output, re.I):
            raise ValueError('SteamCMD could not retrieve the requested manifest (No connection)')
        if re.search(r'Manifest unavailable', output, re.I):
            raise ValueError('SteamCMD reported that the requested manifest is unavailable')
        if re.search(r'Login Failure|Invalid Password|Not Logged On|Enter (?:your )?password|'
                     r'Enter (?:your )?Steam Guard code|No password was supplied', output, re.I):
            raise ValueError('SteamCMD could not use the remembered login; renew it manually')
        raise ValueError('SteamCMD did not confirm the requested depot manifest')

    expected = safe_path(exe.parent / f'steamapps/content/app_{APP_ID}/depot_{depot}').resolve(strict=True)
    reported_path = Path(matches[0][0])
    if not reported_path.is_absolute():
        raise ValueError('SteamCMD did not report an absolute depot path')
    reported = safe_path(reported_path).resolve(strict=True)
    if reported != expected or not reported.is_dir():
        raise ValueError('SteamCMD reported a location outside the expected isolated depot path')
    return reported


def acquire(root: Path, account: str, timeout: int) -> dict:
    exe = protected_client(root)
    state = safe_path(root / '.codex/state/steam-builds.json')
    visible = query_anonymous(exe, min(timeout, 120))
    observed = dt.datetime.now(dt.timezone.utc).isoformat(timespec='seconds')
    _, updated = compare(visible, load_state(state), observed, 'steamcmd_anonymous')
    atomic_write(state, updated)
    staging = visible.get('staging', {})
    depots = staging.get('windows_depots', [])
    if len(depots) != 1:
        raise ValueError('Expected exactly one visible Windows staging depot')
    depot, = depots
    manifest = staging['manifests'][depot]
    build = staging['build_id']

    downloaded = download_depot(exe, account, depot, manifest, timeout)
    game_sha = file_hash(downloaded / 'dirttown.exe')
    archive_sha = file_hash(downloaded / 'data.pack')
    receipt = {'root': str(downloaded), 'build_id': build, 'depots': {depot: manifest},
               'game_sha256': game_sha, 'archive_sha256': archive_sha}
    validate_game(downloaded, 'staging', build, game_sha, archive_sha, receipt['depots'], receipt)
    receipt_path = safe_path(root / f'.codex/state/staging-{build}-{manifest}.json')
    atomic_write(receipt_path, receipt)
    return {'status': 'downloaded', 'receipt': str(receipt_path), **receipt,
            'compatibility_probe': probe_game_executable(downloaded / 'dirttown.exe')}


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--account', required=True, help='Steam account name with a saved login')
    parser.add_argument('--timeout', type=int, default=1800, help='Download timeout in seconds')
    args = parser.parse_args(argv)
    if not re.fullmatch(r'[A-Za-z0-9_]{2,64}', args.account) or args.account.lower() == 'anonymous':
        parser.error('Supply a Steam account name')
    if args.timeout <= 0:
        parser.error('Timeout must be positive')
    try:
        print(json.dumps(acquire(ROOT, args.account, args.timeout)))
    except subprocess.TimeoutExpired:
        print('Staging download stopped: SteamCMD exceeded its timeout.', file=sys.stderr)
        return 2
    except (OSError, ValueError, subprocess.SubprocessError) as exc:
        # Do not echo SteamCMD output, exceptions containing argv, or login files.
        reason = str(exc) if type(exc) is ValueError else 'Local SteamCMD, Git, or file verification failed.'
        print(f'Staging download stopped: {reason}', file=sys.stderr)
        return 2
    return 0


if __name__ == '__main__':
    sys.exit(main())
