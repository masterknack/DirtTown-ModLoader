"""Opt-in updates from the project's published GitHub release assets."""

import hashlib
import json
import logging
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.request
import uuid
import zipfile
from pathlib import Path

from .config import VERSION, has_recovery_artifacts, lock, mod_dir
from .monitor import matching_process_state


LOG = logging.getLogger('modloader')
REPO = 'masterknack/DirtTown-ModLoader'
ASSET_PREFIX = f'https://github.com/{REPO}/releases/download/'
FILES = ('modloader/dt_hook.dll', 'modloader_dt.exe')
ASSET_LIMIT = 64 * 1024 * 1024
TOKEN = re.compile(r'[0-9a-f]{32}')


def _update_dir(root):
    work = mod_dir(root) / '.updates'
    if work.resolve() != work:
        raise ValueError('Unsafe update directory')
    return work


def _write_json(path, value):
    with tempfile.NamedTemporaryFile(mode='w', encoding='utf-8', dir=path.parent, delete=False) as handle:
        temp = Path(handle.name)
    try:
        with temp.open('w', encoding='utf-8') as handle:
            json.dump(value, handle)
            handle.flush()
            os.fsync(handle.fileno())
        os.replace(temp, path)
    finally:
        temp.unlink(missing_ok=True)


def read_settings(root):
    path = _update_dir(root) / 'settings.json'
    if not path.exists():
        return {'automatic': False, 'channel': 'stable'}
    settings = json.loads(path.read_text(encoding='utf-8'))
    if type(settings.get('automatic')) is not bool or settings.get('channel') not in {'stable', 'dev'}:
        raise ValueError('Invalid update settings')
    return settings


def save_settings(root, *, automatic=None, channel=None):
    settings = read_settings(root)
    if automatic is not None:
        settings['automatic'] = automatic
    if channel is not None:
        settings['channel'] = channel
    work = _update_dir(root)
    work.mkdir(exist_ok=True)
    _write_json(work / 'settings.json', settings)
    return settings


def show_previous_result(root):
    path = _update_dir(root) / 'result.json'
    if not path.is_file():
        return
    result = json.loads(path.read_text(encoding='utf-8'))
    if result['state'] == 'installed':
        LOG.info('Installed ModLoader %s', result['version'])
    else:
        LOG.warning('ModLoader update failed: %s', result['message'])
    stage = path.parent / result['stage']
    if not stage.exists():
        path.unlink()
        return
    stage = _stage_dir(path.parent, result['stage'])
    try:
        shutil.rmtree(stage)
    except OSError:
        return
    path.unlink()


def _version(version):
    match = re.fullmatch(r'v?(\d+)\.(\d+)\.(\d+)(?:-dev(\d+))?', version, re.ASCII)
    if match is None:
        return None
    major, minor, patch, dev = match.groups()
    return (int(major), int(minor), int(patch), dev is None, int(dev or 0))


def select_release(releases, channel, current=VERSION):
    options = []
    for release in releases:
        tag = release['tag_name']
        version = _version(tag)
        if not version or version <= _version(current) or release['draft']:
            continue
        if channel == 'stable' and (release['prerelease'] or not version[3]):
            continue
        name = f'DirtTown-ModLoader-{tag}-win64.zip'
        url = f'{ASSET_PREFIX}{tag}/{name}'
        for asset in release['assets']:
            digest = asset.get('digest') or ''
            if (asset['name'] == name and asset['browser_download_url'] == url and
                    asset['state'] == 'uploaded' and 0 < asset['size'] <= ASSET_LIMIT and
                    re.fullmatch(r'sha256:[a-f0-9]{64}', digest)):
                options.append((version, tag, url, asset['size'], digest[7:]))
    return max(options, default=None)


def _open(url):
    return urllib.request.urlopen(urllib.request.Request(url, headers={
        'User-Agent': f'DirtTown-ModLoader/{VERSION}',
    }), timeout=8)


def check_release(channel):
    with _open(f'https://api.github.com/repos/{REPO}/releases?per_page=30') as response:
        releases = json.loads(response.read(4 * 1024 * 1024))
    return select_release(releases, channel)


def _sha(path):
    with path.open('rb') as handle:
        return hashlib.file_digest(handle, 'sha256').hexdigest()


def _copy_atomic(source, target):
    with tempfile.NamedTemporaryFile(dir=target.parent, delete=False) as handle:
        temp = Path(handle.name)
        try:
            with source.open('rb') as contents:
                shutil.copyfileobj(contents, handle)
            handle.flush()
            os.fsync(handle.fileno())
            handle.close()
            os.replace(temp, target)
        finally:
            handle.close()
            temp.unlink(missing_ok=True)


def _target_paths(root):
    paths = [root / name for name in FILES]
    for path in paths:
        if not path.is_file() or path.is_symlink() or path.resolve() != path:
            raise ValueError('Update requires an existing ModLoader installation with regular files')
    return paths


def _stage_assets(stage, release):
    _, tag, url, length, digest = release
    archive = stage / 'release.zip'
    with _open(url) as response, archive.open('xb') as output:
        remaining = length
        while chunk := response.read(64 * 1024):
            remaining -= len(chunk)
            if remaining < 0:
                raise ValueError('Release download exceeds declared size')
            output.write(chunk)
    if remaining != 0 or _sha(archive) != digest:
        raise ValueError('Release ZIP failed SHA-256 or size verification')

    with zipfile.ZipFile(archive) as package:
        entries = [item.filename.replace('\\', '/') for item in package.infolist()]
        for i, member in enumerate(FILES):
            if entries.count(member) != 1:
                raise ValueError(f'Release ZIP must contain one {member}')
            info = package.infolist()[entries.index(member)]
            if not 2 <= info.file_size <= ASSET_LIMIT:
                raise ValueError(f'Unexpected file size in release: {member}')
            with package.open(info) as source, (stage / f'new-{i}').open('xb') as output:
                if source.read(2) != b'MZ':
                    raise ValueError(f'Expected a Windows executable: {member}')
                output.write(b'MZ')
                shutil.copyfileobj(source, output)
    archive.unlink()
    return tag


def _stage_dir(work, token):
    if not TOKEN.fullmatch(token):
        raise ValueError('Invalid update stage identifier')
    stage = work / token
    if stage.resolve() != stage or not stage.is_dir():
        raise ValueError('Update staging directory unavailable')
    return stage


def recover_pending_update(root):
    """Run under the launcher lock. Recover an interrupted pair of file replacements."""
    work = _update_dir(root)
    journal = work / 'pending.json'
    if not journal.exists():
        return
    pending = json.loads(journal.read_text(encoding='utf-8'))
    stage = _stage_dir(work, pending['stage'])
    targets = _target_paths(root)
    digests = [_sha(path) for path in targets]
    if digests != pending['new']:
        for i, path in enumerate(targets):
            if digests[i] == pending['old'][i]:
                continue
            backup = stage / f'old-{i}'
            if _sha(backup) != pending['old'][i]:
                raise ValueError('ModLoader update backup failed verification')
            _copy_atomic(backup, path)
        LOG.warning('Restored previous ModLoader files after an interrupted update')
    journal.unlink()


def queue_update(root, *, automatic=False, relaunch_args=None):
    settings = read_settings(root)
    if automatic and not settings['automatic']:
        return None
    if not getattr(sys, 'frozen', False) or Path(sys.executable).resolve() != root / 'modloader_dt.exe':
        if not automatic:
            raise ValueError('Run the installed modloader_dt.exe to apply an update')
        return None
    targets = _target_paths(root)
    found = check_release(settings['channel'])
    if found is None:
        LOG.info('No newer ModLoader release on the %s channel', settings['channel'])
        return None
    work = _update_dir(root)
    work.mkdir(exist_ok=True)
    stage = work / uuid.uuid4().hex
    stage.mkdir()
    try:
        tag = _stage_assets(stage, found)
        payload = {
            'tag': tag, 'channel': settings['channel'], 'automatic': automatic,
            'files': [_sha(stage / f'new-{i}') for i in range(len(FILES))],
            'previous': [_sha(path) for path in targets],
        }
        if relaunch_args is not None:
            payload['relaunch_args'] = [str(arg) for arg in relaunch_args]
        _write_json(stage / 'release.json', payload)
        helper = stage / 'update-worker.exe'
        shutil.copyfile(sys.executable, helper)
        env = os.environ.copy()
        env['PYINSTALLER_RESET_ENVIRONMENT'] = '1'
        subprocess.Popen([str(helper), '--game-dir', str(root), '--apply-staged-update', stage.name],
                         cwd=root, env=env, creationflags=subprocess.CREATE_NO_WINDOW)
    except Exception:
        shutil.rmtree(stage)
        raise
    if relaunch_args is not None:
        LOG.info('Verified ModLoader %s. Applying update and launching Dirt Town...', tag)
    else:
        LOG.info('Verified ModLoader %s. Installation starts after this launcher closes.', tag)
    return tag


def run_prelaunch_auto_update(root, relaunch_args=None):
    """Check and stage an automatic ModLoader update before starting the game.

    Returns True when an update was staged and the launcher should exit so the
    worker can swap binaries and relaunch automatically.
    """
    if os.environ.get('DT_MODLOADER_UPDATED') == '1':
        return False
    if has_recovery_artifacts(root):
        return False
    try:
        settings = read_settings(root)
        if not settings['automatic']:
            return False
        args = [] if relaunch_args is None else list(relaunch_args)
        return queue_update(root, automatic=True, relaunch_args=args) is not None
    except (OSError, ValueError, KeyError) as exc:
        LOG.warning('Pre-launch automatic update check skipped: %s', exc)
        return False


def _install_stage(root, stage):
    work = _update_dir(root)
    manifest = json.loads((stage / 'release.json').read_text(encoding='utf-8'))
    settings = read_settings(root)
    if manifest['channel'] != settings['channel'] or (manifest['automatic'] and not settings['automatic']):
        raise ValueError('Update settings changed after staging')
    targets = _target_paths(root)
    if [_sha(path) for path in targets] != manifest['previous']:
        raise ValueError('ModLoader files changed after staging; check for an update again')
    staged = [stage / f'new-{i}' for i in range(len(FILES))]
    digests = [_sha(path) for path in staged]
    if digests != manifest['files']:
        raise ValueError('Staged ModLoader files failed verification')
    for i, path in enumerate(targets):
        _copy_atomic(path, stage / f'old-{i}')
    _write_json(work / 'pending.json', {
        'stage': stage.name, 'new': digests,
        'old': [_sha(stage / f'old-{i}') for i in range(len(FILES))],
    })
    try:
        for source, target in zip(staged, targets, strict=True):
            _copy_atomic(source, target)
    finally:
        recover_pending_update(root)
    return manifest['tag']


def run_worker(root, token):
    work = _update_dir(root)
    stage = _stage_dir(work, token)
    if not getattr(sys, 'frozen', False) or Path(sys.executable).resolve() != stage / 'update-worker.exe':
        raise ValueError('Invalid updater invocation')
    try:
        deadline = time.monotonic() + 30
        while any(matching_process_state(root / 'modloader_dt.exe')):
            if time.monotonic() >= deadline:
                raise ValueError('ModLoader remained open; update cancelled')
            time.sleep(0.25)
        with lock(root):
            if any(matching_process_state(root / 'dirttown.exe')) or has_recovery_artifacts(root):
                raise ValueError('Dirt Town is still running or an archive session needs recovery')
            recover_pending_update(root)
            manifest = json.loads((stage / 'release.json').read_text(encoding='utf-8'))
            tag = _install_stage(root, stage)
        _write_json(work / 'result.json', {'state': 'installed', 'version': tag, 'stage': token})
        relaunch_args = manifest.get('relaunch_args')
        if isinstance(relaunch_args, list) and all(isinstance(x, str) for x in relaunch_args):
            launcher_exe = root / 'modloader_dt.exe'
            if launcher_exe.is_file() and not launcher_exe.is_symlink():
                env = os.environ.copy()
                env['PYINSTALLER_RESET_ENVIRONMENT'] = '1'
                env['DT_MODLOADER_UPDATED'] = '1'
                subprocess.Popen([str(launcher_exe), *relaunch_args], cwd=root, env=env)
        return 0
    except (OSError, ValueError, KeyError) as exc:
        _write_json(work / 'result.json', {'state': 'error', 'message': str(exc), 'stage': token})
        return 1
