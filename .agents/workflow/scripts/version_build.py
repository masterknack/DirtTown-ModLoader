#!/usr/bin/env python3
"""Local Codex version build gate. Builds and optionally installs verified artifacts. Never launches, commits or publishes."""
from __future__ import annotations
import argparse
from datetime import datetime, timezone
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import time
import uuid

if __package__ in (None, ""):
    sys.path.insert(0, str(Path(__file__).resolve().parent))

from local_deployment import FILES, install, safe_path, validate_game
from build_artifacts import PRODUCTION, require_unused, retain
from loader.pe_scan import probe_game_executable

ROOT = Path(__file__).resolve().parents[3]
MONITOR = Path(__file__).with_name('steam_build_monitor.py')


def run(args, root, capture=False):
    return subprocess.run(args, cwd=root, check=True, text=True,
                          stdout=subprocess.PIPE if capture else None).stdout


def git(root, *args):
    return run(['git', *args], root, True).strip()


def primary_checkout(root):
    # Git lists the main checkout first, including when invoked from a linked worktree.
    entry = git(root, 'worktree', 'list', '--porcelain', '-z').split('\0', 1)[0]
    if not entry.startswith('worktree '):
        raise ValueError('Could not locate the primary Git checkout')
    return safe_path(Path(entry.removeprefix('worktree '))).resolve(strict=True)


def require_ignored(root, path):
    if subprocess.run(['git', 'check-ignore', '-q', '--', str(path)], cwd=root).returncode:
        raise ValueError(f'Generated path must be ignored and untracked: {path}')


def require_commit(root, expected):
    head = git(root, 'rev-parse', 'HEAD')
    if head.lower() != expected.lower():
        raise ValueError(f'HEAD {head} differs from intended commit {expected}')
    if git(root, 'status', '--porcelain', '--untracked-files=all'):
        raise ValueError('Working tree/index is not clean. Commit scoped changes or use a clean committed worktree; never discard user changes.')
    return head


def source_version(root):
    version = r'(\d+\.\d+\.\d+(?:-dev[1-9]\d*)?)'
    values = []
    for path, pattern in [('src/loader/config.py', rf"^VERSION\s*=\s*'{version}'"),
                          ('src/hook/state.hpp', rf'^#define\s+MODLOADER_VERSION\s+"{version}"')]:
        matches = re.findall(pattern, (root / path).read_text(encoding='utf-8-sig'), re.M)
        if len(matches) != 1:
            raise ValueError(f'Expected one stable or DEV version in {path}')
        values.append(matches[0])
    if values[0] != values[1]:
        raise ValueError('Source versions do not match')
    return values[0]


def fingerprint(summary):
    if summary.get('status') != 'observed':
        raise ValueError('Steam observation not reliable')
    branches = summary['branches']
    public = branches.get('public', {}).get('current')
    if not public:
        raise ValueError('No current public metadata')
    data = {}
    for branch in ('public', 'staging'):
        current = branches.get(branch, {}).get('current')
        data[branch] = (None if current is None else
                        {'build_id': current['build_id'], 'manifests': current['manifests']})
    return hashlib.sha256(json.dumps(data, sort_keys=True, separators=(',', ':')).encode()).hexdigest()


def commands(shell, builder, version, output):
    base = [shell, '-NoProfile', '-NonInteractive', '-File', str(builder)]
    if '-dev' in version:
        return [base + ['-Profile', 'dev', '-Package', '-OutputRoot', str(output)]]
    return [base + ['-Profile', profile, '-Package', '-Tag', 'v' + version,
                    '-OutputRoot', str(output)]
            for profile in ('release-win64', 'sdk', 'sdk-examples')]


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--expected-commit', required=True, help='Full intended local Git HEAD')
    parser.add_argument('--check-only', action='store_true', help='Observe Steam, return fingerprint; no build')
    parser.add_argument('--reviewed-steam-fingerprint', help='Exact current metadata fingerprint after agent review; not proof of compatibility')
    destination = parser.add_mutually_exclusive_group()
    destination.add_argument('--game-root', type=Path, help='Reviewed local game directory for automatic deployment')
    destination.add_argument('--build-only', action='store_true', help='Build and verify without deploying')
    parser.add_argument('--branch', choices=('public', 'staging'), default='public')
    parser.add_argument('--game-sha256', help='Reviewed dirttown.exe SHA-256')
    parser.add_argument('--archive-sha256', help='Reviewed data.pack SHA-256')
    parser.add_argument('--staging-receipt', type=Path, help='Local record of the authorized isolated staging download')
    src = parser.add_mutually_exclusive_group(required=True)
    src.add_argument('--steamcmd')
    src.add_argument('--input', type=Path, help='Fresh authorized Steam metadata capture (not live query)')
    args = parser.parse_args(argv)
    try:
        commit = require_commit(ROOT, args.expected_commit)
        version = source_version(ROOT)
        primary = primary_checkout(ROOT)
        state = safe_path(primary / '.codex/state/steam-builds.json')
        require_ignored(primary, state)
        monitor_args = [sys.executable, str(MONITOR), '--state', str(state)]
        if args.input:
            capture = args.input.resolve(strict=True)
            age = time.time() - capture.stat().st_mtime
            if not 0 <= age <= 600:
                raise ValueError('Use a freshly captured Steam response (file age <= 10 min); age is not proof of server freshness')
            monitor_args += ['--input', str(capture)]
        else:
            monitor_args += ['--steamcmd', args.steamcmd]
        result = subprocess.run(monitor_args, cwd=ROOT, text=True, stdout=subprocess.PIPE)
        print(result.stdout.strip(), flush=True)
        if result.returncode:
            raise ValueError('Steam check failed; no version build started')
        observed = json.loads(result.stdout)
        digest = fingerprint(observed)
        print(json.dumps({'version': version, 'steam_fingerprint': digest}), flush=True)
        if args.check_only:
            return 0
        if digest != args.reviewed_steam_fingerprint:
            raise ValueError('Review current Steam public/staging metadata and compatibility first; supply matching reviewed fingerprint. No build started.')
        if not (args.build_only or args.game_root):
            raise ValueError('Specify --game-root for deployment or --build-only for audit')
        branch_data = observed['branches'].get(args.branch, {}).get('current')
        if not branch_data:
            raise ValueError(f'No verified Steam observation for {args.branch}')
        build_id = branch_data['build_id']
        depots = {depot: branch_data['manifests'][depot] for depot in branch_data['windows_depots']}
        if args.game_root:
            staging_receipt = (json.loads(safe_path(args.staging_receipt.absolute()).read_text(encoding='utf-8'))
                               if args.staging_receipt else None)
            game_root = validate_game(args.game_root, args.branch, build_id, args.game_sha256,
                                      args.archive_sha256, depots, staging_receipt)
            if not probe_game_executable(game_root / 'dirttown.exe')['overlay_supported']:
                raise ValueError('Reviewed game executable failed the production compatibility probe')
        dist = safe_path(primary / 'dist')
        version_root = dist / ('v' + version)
        require_unused(version_root)
        require_ignored(primary, version_root / 'modloader_dt.exe')
        staging = safe_path(primary / '.codex/cache/version-builds')
        require_ignored(primary, staging)
        staging.mkdir(parents=True, exist_ok=True)
        dist.mkdir(exist_ok=True)
        builder = ROOT / 'scripts/build.ps1'
        shell = shutil.which('pwsh') or shutil.which('powershell.exe')
        if not shell or not builder.is_file():
            raise ValueError('PowerShell or scripts/build.ps1 unavailable')
        tests = {}
        with tempfile.TemporaryDirectory(prefix='build-', dir=staging) as temporary:
            output = Path(temporary)
            for test_dir in ('tests/python', '.agents/workflow/tests'):
                run([sys.executable, '-m', 'unittest', 'discover', '-s', test_dir], ROOT)
                tests[test_dir] = {'status': 'passed', 'exit_code': 0}
            for command in commands(shell, builder, version, output):
                require_commit(ROOT, commit)
                run(command, ROOT)
            require_commit(ROOT, commit)
            tests.update({
                'native_cpp_lua': {'status': 'passed', 'exit_code': 0},
                'launcher_help': {'status': 'passed', 'exit_code': 0},
                'package_verification': {'status': 'passed', 'exit_code': 0},
                'in_game': {'status': 'not_run'},
            })
            game = {'branch': args.branch, 'build_id': build_id, 'windows_depots': depots}
            if args.game_root:
                tests['game_compatibility_probe'] = {'status': 'passed'}
                game.update(game_sha256=args.game_sha256, archive_sha256=args.archive_sha256)
            metadata = {
                'commit': commit, 'version': version,
                'built_at': datetime.now(timezone.utc).isoformat(timespec='seconds'),
                'production': PRODUCTION, 'provenance': {'kind': 'local_build'},
                'game': game,
                'steam_fingerprint': digest, 'steam_observed_at': observed['observed_at'],
                'tests': tests,
            }
            build = retain(output / version_root.name, version_root, metadata)
        print(json.dumps({'status': 'build_completed', 'output': str(version_root), **build}), flush=True)
        if args.game_root:
            receipt_dir = safe_path(state.parent / 'deployments' / uuid.uuid4().hex)
            receipt = install(version_root, game_root, receipt_dir, branch=args.branch,
                              build_id=build_id, game_sha=args.game_sha256,
                              archive_sha=args.archive_sha256, depots=depots,
                              build=build | {'artifact_directory': str(version_root),
                                             'sha256': {name: build['sha256'][name] for name in FILES}},
                              staging_receipt=staging_receipt)
            print(json.dumps({'status': 'installed', 'receipt': str(receipt)}), flush=True)
        return 0
    except (OSError, ValueError, KeyError, RuntimeError, subprocess.SubprocessError) as exc:
        print(f'Version build blocked/failed: {exc}', file=sys.stderr)
        return 2


if __name__ == '__main__':
    sys.exit(main())
