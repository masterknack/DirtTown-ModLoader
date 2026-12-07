"""Configuration, runtime directory, state persistence, locking, profiles, and session logging."""
import ctypes
import hashlib
import json
import logging
import os
import re
import tempfile
import tomllib
from contextlib import contextmanager
from datetime import datetime
from pathlib import Path

LOG = logging.getLogger('modloader')
VERSION = '0.8.13-dev5'
MOD_DIR = 'modloader'
RUNTIME_DIR = '.runtime'
CONFIG_FILE = 'config.toml'
LEGACY_LOAD_ORDER_FILE = 'load-order.toml'
STATE_FILE = '.state.json'
LEGACY_ARCHIVE_BASELINE = 'game-archive.json'
BACKUP = 'data.pack.original'
STAGED = 'data.pack.staged'
STATE = 'recovery-state.json'
SESSION_FILE = 'session.json'
LEGACY_SESSION = 'modloader-session.json'
LAST_LOG_FILE = 'last.log'
LOCK_FILE = 'modloader.lock'
LEGACY_BACKUP = 'data.pack.modloader-original'
LEGACY_STAGED = 'data.pack.modloader-staged'
LEGACY_STATE = 'data.pack.modloader-state.json'
LEGACY_LOCK = 'modloader.lock'
PROFILE_DIR = 'profiles'
REPORT_DIR = 'reports'
REPORT_NAME = 'mod-report-latest.json'
DEFAULT_RESTART_DELAY = 2.0
SUPPORTED_HOOK_GAME_SHA256 = 'd8fddd701778b9c4e19ffeedc68243d49bac983c87e6900cc6d14f6997c0e898'
FULL_GAME_27140130_SHA256 = '2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee'
FULL_GAME_27184849_SHA256 = '7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140'
MOD_ID_PATTERN = re.compile(r'[A-Za-z0-9][A-Za-z0-9._-]{0,63}\Z')
_UNSET = object()

_FILE_ATTRIBUTE_HIDDEN = 0x02


def _hide_windows_path(path):
    """Mark internal files/directories hidden on Windows (best-effort)."""
    if os.name != 'nt':
        return
    try:
        kernel32 = ctypes.windll.kernel32
        attrs = kernel32.GetFileAttributesW(str(path))
        if attrs != 0xFFFFFFFF and not (attrs & _FILE_ATTRIBUTE_HIDDEN):
            kernel32.SetFileAttributesW(str(path), attrs | _FILE_ATTRIBUTE_HIDDEN)
    except Exception:
        pass


def validate_archive_path(name):
    from pathlib import PurePosixPath
    p = PurePosixPath(name)
    b = name.encode('utf-8')
    forbidden = ('\\', ':', '\x00', '<', '>', '"', '|', '?', '*')
    reserved = {'CON', 'PRN', 'AUX', 'NUL', *(f'COM{i}' for i in range(1, 10)), *(f'LPT{i}' for i in range(1, 10))}
    if (not b or len(b) > 65535 or p.is_absolute() or p.as_posix() != name or name == '.' or '..' in p.parts
            or any(ord(c) < 32 or c in forbidden for c in name)
            or any(part.endswith((' ', '.')) or part.split('.')[0].upper() in reserved for part in name.split('/'))):
        raise ValueError('Invalid archive path: ' + name)
    return b


def mod_dir(root):
    path = Path(root) / MOD_DIR
    if path.is_symlink():
        raise ValueError('modloader directory must not be a symlink')
    path.mkdir(exist_ok=True)
    return path


def _safe_dir(path):
    if path.is_symlink():
        raise ValueError(f'ModLoader directory must not be a symlink: {path}')
    path.mkdir(exist_ok=True)
    return path


def runtime_dir(root, create=False):
    """Return the hidden modloader/.runtime directory for transient session IPC."""
    work = mod_dir(root) if create else (Path(root) / MOD_DIR)
    if work.is_symlink():
        raise ValueError('modloader directory must not be a symlink')
    folder = work / RUNTIME_DIR
    if folder.is_symlink():
        raise ValueError(f'Runtime directory must not be a symlink: {folder}')
    if folder.exists() and not folder.is_dir():
        raise ValueError(f'Runtime path must be a directory: {folder}')
    if create:
        folder.mkdir(exist_ok=True)
        _hide_windows_path(folder)
    return folder


def _remove_runtime_tree(path):
    """Safely remove a regular directory tree inside modloader/.runtime/, refusing symlinks."""
    if path.is_symlink():
        raise ValueError(f'Symlink found inside runtime directory: {path}')
    if path.is_file():
        path.unlink()
        return
    if path.is_dir():
        for child in list(path.iterdir()):
            _remove_runtime_tree(child)
        path.rmdir()


def cleanup_runtime_dir(root):
    """Remove transient IPC files and staged zip-mods inside modloader/.runtime/."""
    folder = Path(root) / MOD_DIR / RUNTIME_DIR
    if folder.is_symlink():
        raise ValueError(f'Runtime directory must not be a symlink: {folder}')
    if not folder.exists():
        return
    if not folder.is_dir():
        raise ValueError(f'Runtime path must be a directory: {folder}')
    for entry in list(folder.iterdir()):
        if entry.is_symlink():
            raise ValueError(f'Symlink found inside runtime directory: {entry}')
        if entry.is_file():
            try:
                entry.unlink()
            except OSError as error:
                LOG.warning('Could not remove transient file %s: %s', entry.name, error)
        elif entry.is_dir() and entry.name == 'zip-mods':
            try:
                _remove_runtime_tree(entry)
            except OSError as error:
                LOG.warning('Could not remove transient directory %s: %s', entry.name, error)
    try:
        folder.rmdir()
    except OSError:
        pass


def _unique_path(directory, name):
    path = directory / name
    if not path.exists() and not path.is_symlink():
        return path
    candidate = Path(name)
    for index in range(1, 10000):
        path = directory / f'{candidate.stem}-{index}{candidate.suffix}'
        if not path.exists() and not path.is_symlink():
            return path
    raise RuntimeError(f'Could not create a unique archive name in {directory}')


def _atomic_write(path, payload, hidden=False):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    if path.is_symlink():
        raise ValueError(f'Refusing to replace a symlink: {path}')
    if path.exists() and not path.is_file():
        raise ValueError(f'Output must be a regular file: {path}')
    descriptor, temporary = tempfile.mkstemp(prefix=f'.{path.name}-', suffix='.tmp', dir=path.parent)
    try:
        with os.fdopen(descriptor, 'wb') as stream:
            stream.write(payload)
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(temporary, path)
        if hidden:
            _hide_windows_path(path)
    except BaseException:
        try:
            os.unlink(temporary)
        except OSError:
            pass
        raise


def _log_archive_path(logs, timestamp):
    day = _safe_dir(logs / timestamp.strftime('%Y-%m-%d'))
    stem = timestamp.strftime('%H-%M-%S-%f')
    return _unique_path(day, f'{stem}.log')


def _demote_latest_logs(logs):
    for path in sorted(logs.rglob('*.latest.log')):
        if path.is_symlink():
            raise ValueError(f'Log file must not be a symlink: {path}')
        if not path.is_file():
            continue
        target = _unique_path(path.parent, path.name[:-len('.latest.log')] + '.log')
        os.replace(path, target)


def _prune_logs(logs, keep=None, limit=5):
    files = []
    for path in logs.rglob('*.log'):
        if path.is_symlink():
            raise ValueError(f'Log file must not be a symlink: {path}')
        if path.is_file():
            files.append(path)
    files.sort(key=lambda path: (path.stat().st_mtime_ns, str(path)), reverse=True)
    files = [path for path in files if path != keep]
    keep_count = limit - 1 if keep is not None else limit
    for path in files[keep_count:]:
        path.unlink()


class SessionFileHandler(logging.FileHandler):
    """FileHandler that tracks whether any warning or error occurred during the session."""
    def __init__(self, filename, mode='a', encoding='utf-8', ephemeral=False):
        super().__init__(filename, mode=mode, encoding=encoding)
        self.ephemeral = bool(ephemeral)
        self.had_issues = False

    def emit(self, record):
        if record.levelno >= logging.WARNING:
            self.had_issues = True
        super().emit(record)


def setup_log_file(root, debug=False):
    """Create the session log handler: rotated logs in debug mode, or transient last.log otherwise."""
    work = mod_dir(root)
    if not debug:
        last_log = work / LAST_LOG_FILE
        if last_log.is_symlink():
            raise ValueError(f'Log file must not be a symlink: {last_log}')
        if last_log.exists() and not last_log.is_file():
            raise ValueError(f'Log path must be a regular file: {last_log}')
        handler = SessionFileHandler(last_log, mode='w', encoding='utf-8', ephemeral=True)
        handler.setFormatter(logging.Formatter('%(asctime)s [%(levelname)s] %(message)s'))
        return handler

    logs = _safe_dir(work / 'logs')
    for directory in logs.rglob('*'):
        if directory.is_symlink():
            raise ValueError(f'Log directory must not be a symlink: {directory}')
    _demote_latest_logs(logs)

    legacy = Path(root) / 'modloader.log'
    if legacy.is_symlink():
        raise ValueError('Legacy modloader.log must be a regular file')
    if legacy.exists():
        if not legacy.is_file():
            raise ValueError('Legacy modloader.log must be a regular file')
        stamp = datetime.fromtimestamp(legacy.stat().st_mtime)
        os.replace(legacy, _log_archive_path(logs, stamp))

    now = datetime.now()
    day = _safe_dir(logs / now.strftime('%Y-%m-%d'))
    stem = now.strftime('%H-%M-%S-%f')
    latest = day / f'{stem}.latest.log'
    suffix = 1
    while latest.exists():
        latest = day / f'{stem}-{suffix}.latest.log'
        suffix += 1
    _prune_logs(logs, latest)
    handler = SessionFileHandler(latest, mode='a', encoding='utf-8', ephemeral=False)
    handler.setFormatter(logging.Formatter('%(asctime)s [%(levelname)s] %(message)s'))
    return handler


def finalize_log_file(handler, keep=False):
    """Close session log handler and remove transient last.log when session exited cleanly."""
    if handler is None:
        return
    path = Path(handler.baseFilename)
    ephemeral = getattr(handler, 'ephemeral', False)
    had_issues = getattr(handler, 'had_issues', False)
    LOG.removeHandler(handler)
    handler.close()
    if ephemeral and not had_issues and not keep:
        try:
            if path.is_file() and not path.is_symlink():
                path.unlink()
        except OSError:
            pass


def migrate_legacy_session(root):
    """Clean up legacy session files from older ModLoader versions."""
    work = mod_dir(root)
    for legacy in (Path(root) / LEGACY_SESSION, work / LEGACY_SESSION):
        if legacy.is_symlink():
            raise ValueError(f'Legacy session report must be a regular file: {legacy}')
        if legacy.exists():
            if not legacy.is_file():
                raise ValueError(f'Legacy session report must be a regular file: {legacy}')
            try:
                legacy.unlink()
            except OSError:
                pass


def recovery_paths(root, legacy=False):
    root = Path(root)
    if legacy:
        return root / 'data.pack', root / LEGACY_BACKUP, root / LEGACY_STAGED, root / LEGACY_STATE
    work = mod_dir(root)
    return root / 'data.pack', work / BACKUP, work / STAGED, work / STATE


def has_recovery_artifacts(root):
    new = recovery_paths(root)
    legacy = recovery_paths(root, legacy=True)
    new_found = any(path.exists() or path.is_symlink() for path in new[1:])
    legacy_found = any(path.exists() or path.is_symlink() for path in legacy[1:])
    if new_found and legacy_found:
        raise RuntimeError('Recovery files exist in both root and modloader/; inspect them before continuing')
    return new_found or legacy_found


def digest(path):
    with Path(path).open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def archive_fingerprint(root):
    archive = Path(root) / 'data.pack'
    if archive.is_symlink():
        raise ValueError('Refusing to inspect a symlink at data.pack')
    if not archive.is_file():
        raise FileNotFoundError(archive)
    before = archive.stat()
    fingerprint = {'sha256': digest(archive), 'size': before.st_size}
    after = archive.stat()
    if (before.st_size, before.st_mtime_ns, before.st_ino) != (after.st_size, after.st_mtime_ns, after.st_ino):
        raise RuntimeError('data.pack changed while its fingerprint was being calculated')
    return fingerprint


def _archive_baseline_path(root):
    work = mod_dir(root)
    path = work / STATE_FILE
    legacy = work / LEGACY_ARCHIVE_BASELINE
    if path.is_symlink():
        raise ValueError(f'Archive state file must not be a symlink: {path}')
    if legacy.is_symlink():
        raise ValueError(f'Archive baseline must not be a symlink: {legacy}')
    if not path.exists() and legacy.exists():
        if not legacy.is_file():
            raise ValueError(f'Archive baseline must be a regular file: {legacy}')
        os.replace(legacy, path)
        _hide_windows_path(path)
    return path


def save_archive_baseline(root, fingerprint=None):
    path = _archive_baseline_path(root)
    fingerprint = fingerprint or archive_fingerprint(root)
    state = {'schema': 1, **fingerprint, 'recorded_at': datetime.now().astimezone().isoformat(timespec='seconds')}
    _atomic_write(path, (json.dumps(state, indent=2) + '\n').encode('utf-8'), hidden=True)
    legacy = mod_dir(root) / LEGACY_ARCHIVE_BASELINE
    if legacy.exists() and not legacy.is_symlink() and legacy.is_file():
        try:
            legacy.unlink()
        except OSError:
            pass
    return fingerprint


def archive_baseline_status(root, initialize=False, current=None):
    current = current or archive_fingerprint(root)
    path = _archive_baseline_path(root)
    if not path.exists():
        if initialize:
            save_archive_baseline(root, current)
            return 'initialized', current, None
        return 'unknown', current, None
    if not path.is_file():
        raise ValueError(f'Archive baseline must be a regular file: {path}')
    try:
        saved = json.loads(path.read_text(encoding='utf-8'))
        if (type(saved.get('schema')) is not int or saved['schema'] != 1
                or not isinstance(saved.get('sha256'), str)
                or not re.fullmatch(r'[0-9a-f]{64}', saved.get('sha256', ''))
                or type(saved.get('size')) is not int or saved['size'] < 0):
            raise ValueError('unsupported or invalid fields')
    except (OSError, json.JSONDecodeError, AttributeError, ValueError) as e:
        raise RuntimeError(f'Invalid archive baseline at {path}; validate data.pack and run --accept-game-update') from e
    expected = {'sha256': saved['sha256'], 'size': saved['size']}
    return ('match' if current == expected else 'changed'), current, expected


def warn_archive_baseline(root, initialize=False, current=None):
    status, current, expected = archive_baseline_status(root, initialize, current=current)
    if status == 'initialized':
        LOG.info('Recorded data.pack baseline (%s)', current['sha256'][:12])
    elif status == 'changed':
        if initialize and not has_recovery_artifacts(root):
            save_archive_baseline(root, current)
            LOG.info('Detected updated game archive (data.pack %s -> %s); baseline refreshed.',
                     expected['sha256'][:12], current['sha256'][:12])
            return 'updated'
        if has_recovery_artifacts(root):
            LOG.warning('data.pack differs from accepted baseline (SHA-256 %s -> %s) with recovery artifacts present; run --recover first.',
                        expected['sha256'][:12], current['sha256'][:12])
        else:
            LOG.info('data.pack updated since recorded baseline (SHA-256 %s -> %s).',
                     expected['sha256'][:12], current['sha256'][:12])
    return status


@contextmanager
def lock(root):
    work = mod_dir(root)
    current_path = work / LOCK_FILE
    legacy_path = Path(root) / LEGACY_LOCK
    if current_path.is_symlink():
        raise ValueError('modloader/modloader.lock must not be a symlink')
    if legacy_path.is_symlink():
        raise ValueError('Legacy modloader.lock must not be a symlink')
    files = []
    legacy_locked = False
    current_locked = False

    def acquire(path):
        f = path.open('a+b')
        files.append(f)
        f.seek(0, 2)
        if f.tell() == 0:
            f.write(b'0')
            f.flush()
        f.seek(0)
        if os.name == 'nt':
            import msvcrt
            msvcrt.locking(f.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl
            fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)
        return f

    try:
        if legacy_path.exists():
            if legacy_path.is_symlink():
                raise ValueError('Legacy modloader.lock must not be a symlink')
            acquire(legacy_path)
            legacy_locked = True
        acquire(current_path)
        current_locked = True
        yield
    finally:
        for f in reversed(files):
            f.close()
        if current_locked:
            try:
                if current_path.is_file() and not current_path.is_symlink():
                    current_path.unlink()
            except OSError:
                pass
        if legacy_locked and legacy_path.exists():
            try:
                if legacy_path.is_file() and not legacy_path.is_symlink():
                    legacy_path.unlink()
            except OSError as e:
                LOG.warning('Could not remove legacy lock file: %s', e)


def _profile_folder(root, create=False):
    folder = (mod_dir(root) if create else Path(root) / MOD_DIR) / PROFILE_DIR
    if folder.is_symlink():
        raise ValueError(f'Profile directory must not be a symlink: {folder}')
    if folder.exists() and not folder.is_dir():
        raise ValueError(f'Profile path must be a directory: {folder}')
    if create:
        folder.mkdir(exist_ok=True)
    return folder


def _profile_name(name):
    if not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_-]{0,63}', name or ''):
        raise ValueError('Profile names must start with a letter or number and contain only letters, numbers, _ or - (max 64 characters)')
    return name


def read_profile(root, name):
    name = _profile_name(name)
    folder = _profile_folder(root)
    if not folder.is_dir():
        raise FileNotFoundError(f'Profile not found: {name}; expected modloader/profiles/{name}.toml')
    matches = []
    for path in folder.iterdir():
        if path.is_symlink():
            raise ValueError(f'Symlink in profile directory: {path}')
        if path.is_file() and path.suffix.lower() == '.toml' and path.stem.casefold() == name.casefold():
            matches.append(path)
    if len(matches) != 1:
        raise FileNotFoundError(f'Profile not found or ambiguous: {name}; expected one modloader/profiles/{name}.toml')
    document = tomllib.loads(matches[0].read_text(encoding='utf-8-sig'))
    config = document.get('profile')
    if not isinstance(config, dict):
        raise ValueError(f'Invalid [profile] table: {matches[0]}')
    selected = config.get('mods')
    if not isinstance(selected, list) or any(not isinstance(item, str) or not item for item in selected):
        raise ValueError(f'Profile {name} must define mods as an array of non-empty mod folder names')
    folded = set()
    for item in selected:
        validate_archive_path(item)
        if '/' in item or item in {'.', '..'}:
            raise ValueError(f'Invalid mod folder name in profile {name}: {item}')
        if item.casefold() in folded:
            raise ValueError(f'Duplicate mod in profile {name}: {item}')
        folded.add(item.casefold())
    return folded


def list_profiles(root):
    folder = _profile_folder(root)
    if not folder.is_dir():
        LOG.info('No profiles found. Create TOML files in modloader/profiles/.')
        return []
    result = []
    for path in sorted(folder.iterdir()):
        if path.is_symlink():
            raise ValueError(f'Symlink in profile directory: {path}')
        if path.is_file() and path.suffix.lower() == '.toml':
            selected = read_profile(root, path.stem)
            result.append((path.stem, len(selected)))
    if not result:
        LOG.info('No profiles found. Create TOML files in modloader/profiles/.')
    for name, count in result:
        LOG.info('Profile: %s (%d selected mods)', name, count)
    return result


def _load_available_profiles(root):
    """Load valid named profiles from modloader/profiles/ for in-game switching."""
    try:
        folder = _profile_folder(root)
    except ValueError:
        return {}
    if not folder.is_dir():
        return {}
    profiles = {}
    for path in sorted(folder.iterdir()):
        if path.is_symlink() or not path.is_file() or path.suffix.lower() != '.toml':
            continue
        try:
            document = tomllib.loads(path.read_text(encoding='utf-8-sig'))
            config = document.get('profile')
            if not isinstance(config, dict):
                continue
            selected = config.get('mods')
            if not isinstance(selected, list):
                continue
            read_profile(root, path.stem)
            profiles[path.stem] = [str(item) for item in selected]
        except Exception:
            continue
    return profiles


def config_path(root):
    return mod_dir(root) / CONFIG_FILE


def _active_config_file(root):
    """Return existing config.toml or legacy load-order.toml path, or None."""
    folder = Path(root) / MOD_DIR
    if folder.is_symlink():
        raise ValueError('modloader directory must not be a symlink')
    primary = folder / CONFIG_FILE
    legacy = folder / LEGACY_LOAD_ORDER_FILE
    if primary.is_symlink():
        raise ValueError(f'Config file must not be a symlink: {primary}')
    if legacy.is_symlink():
        raise ValueError(f'Legacy load order file must not be a symlink: {legacy}')
    if primary.exists():
        return primary
    if legacy.exists():
        return legacy
    return None


def read_config(root):
    """Read central modloader/config.toml (or auto-read legacy load-order.toml)."""
    path = _active_config_file(root)
    if path is None:
        return None
    if not path.is_file():
        raise ValueError(f'Config path must be a regular file: {path}')
    if path.stat().st_size > 1024 * 1024:
        raise ValueError(f'Config file exceeds 1 MiB: {path}')
    document = tomllib.loads(path.read_text(encoding='utf-8-sig'))
    header = document.get('modloader') if 'modloader' in document else document.get('load_order')
    if not isinstance(header, dict) or type(header.get('version')) is not int or header.get('version') != 1:
        raise ValueError(f'Invalid [modloader] header in {path}; expected version = 1')
    overlay_mode = header.get('overlay_mode')
    if overlay_mode is not None and overlay_mode not in {'ARCHIVE', 'DYNAMIC'}:
        raise ValueError(f'Invalid overlay_mode in {path}; expected ARCHIVE or DYNAMIC')
    active_profile = header.get('active_profile')
    if active_profile is not None:
        if not isinstance(active_profile, str):
            raise ValueError(f'Invalid active_profile in {path}; expected a string')
        active_profile = _profile_name(active_profile) if active_profile else None
    debug = header.get('debug', False)
    if type(debug) is not bool:
        raise ValueError(f'Invalid debug value in {path}; expected true or false')
    crash_reporting = header.get('crash_reporting')
    if crash_reporting is not None and type(crash_reporting) is not bool:
        raise ValueError(f'Invalid crash_reporting value in {path}; expected true or false')
    last_seen_version = header.get('last_seen_version')
    if last_seen_version is not None:
        if (not isinstance(last_seen_version, str) or len(last_seen_version) > 48 or
                any(ord(ch) < 32 for ch in last_seen_version)):
            raise ValueError(f'Invalid last_seen_version in {path}; expected a short version string')
        last_seen_version = last_seen_version.strip() or None
    raw_mods = document.get('mods', [])
    if not isinstance(raw_mods, list):
        raise ValueError(f'Invalid [[mods]] table list in {path}')
    entries_list = []
    seen = set()
    for item in raw_mods:
        if not isinstance(item, dict):
            raise ValueError(f'Each [[mods]] entry in {path} must be a table')
        name = item.get('name')
        enabled = item.get('enabled')
        if not isinstance(name, str) or not name or '/' in name or '\\' in name or ':' in name or name in {'.', '..'}:
            raise ValueError(f'Invalid mod folder name in {path}: {name!r}')
        validate_archive_path(name)
        if type(enabled) is not bool:
            raise ValueError(f'Invalid enabled value for {name} in {path}; expected true or false')
        folded = name.casefold()
        if folded in seen:
            raise ValueError(f'Duplicate mod entry in {path}: {name}')
        seen.add(folded)
        entries_list.append({'name': name, 'enabled': enabled})
    return {
        'mods': entries_list,
        'overlay_mode': overlay_mode,
        'active_profile': active_profile,
        'debug': debug,
        'crash_reporting': crash_reporting,
        'last_seen_version': last_seen_version,
        'source': path.name,
    }


def read_load_order_config(root):
    return read_config(root)


def read_load_order(root):
    config = read_config(root)
    return config['mods'] if config is not None else None


def _snapshot_config_bytes(root):
    path = _active_config_file(root)
    if path is None or path.is_symlink() or not path.is_file():
        return None
    return path.read_bytes()


def _restore_config_bytes(root, previous_bytes):
    path = config_path(root)
    if previous_bytes is None:
        if path.exists() and not path.is_symlink() and path.is_file():
            path.unlink()
    else:
        _atomic_write(path, previous_bytes)


def save_config(root, entries_list, overlay_mode=None, active_profile=_UNSET,
                debug=_UNSET, crash_reporting=_UNSET, last_seen_version=_UNSET):
    """Atomically write central modloader/config.toml (highest priority first) and migrate legacy load-order.toml."""
    if overlay_mode is not None and overlay_mode not in {'ARCHIVE', 'DYNAMIC'}:
        raise ValueError('overlay_mode must be ARCHIVE or DYNAMIC')
    if active_profile is not _UNSET and active_profile not in (None, ''):
        if not isinstance(active_profile, str):
            raise ValueError('active_profile must be a string or None')
        active_profile = _profile_name(active_profile)
    if debug is not _UNSET and type(debug) is not bool:
        raise ValueError('debug must be a boolean')
    if crash_reporting is not _UNSET and crash_reporting is not None and type(crash_reporting) is not bool:
        raise ValueError('crash_reporting must be a boolean or None')
    if last_seen_version is not _UNSET and last_seen_version not in (None, ''):
        if (not isinstance(last_seen_version, str) or len(last_seen_version) > 48 or
                any(ord(ch) < 32 for ch in last_seen_version)):
            raise ValueError('last_seen_version must be a short printable string or None')
    existing = None
    if (overlay_mode is None or active_profile is _UNSET or debug is _UNSET or
            crash_reporting is _UNSET or last_seen_version is _UNSET):
        try:
            existing = read_config(root)
        except (OSError, ValueError):
            existing = None
    if overlay_mode is None and existing is not None:
        overlay_mode = existing.get('overlay_mode')
    if active_profile is _UNSET:
        active_profile = existing.get('active_profile') if existing is not None else None
    elif active_profile == '':
        active_profile = None
    if debug is _UNSET:
        debug = existing.get('debug', False) if existing is not None else False
    if crash_reporting is _UNSET:
        crash_reporting = existing.get('crash_reporting') if existing is not None else None
    if last_seen_version is _UNSET:
        last_seen_version = existing.get('last_seen_version') if existing is not None else None
    elif last_seen_version == '':
        last_seen_version = None
    normalized = []
    seen = set()
    for item in entries_list:
        if not isinstance(item, dict):
            raise ValueError('Load order entries must be dictionaries')
        name = item.get('name')
        enabled = item.get('enabled')
        if not isinstance(name, str) or not name or '/' in name or '\\' in name or ':' in name or name in {'.', '..'}:
            raise ValueError(f'Invalid mod folder name in load order: {name!r}')
        validate_archive_path(name)
        if type(enabled) is not bool:
            raise ValueError(f'Invalid enabled value for {name} in load order; expected true or false')
        folded = name.casefold()
        if folded in seen:
            raise ValueError(f'Duplicate mod in load order: {name}')
        seen.add(folded)
        normalized.append({'name': name, 'enabled': enabled})
    lines = [
        '# DirtTown ModLoader configuration',
        '# Mods are listed from highest priority (wins conflicts) to lowest priority.',
        '[modloader]',
        'version = 1',
    ]
    if overlay_mode in {'ARCHIVE', 'DYNAMIC'}:
        lines.append(f'overlay_mode = {json.dumps(overlay_mode)}')
    if active_profile:
        lines.append(f'active_profile = {json.dumps(active_profile)}')
    lines.append(f'debug = {"true" if debug else "false"}')
    if crash_reporting is not None:
        lines.append(f'crash_reporting = {"true" if crash_reporting else "false"}')
    if last_seen_version:
        lines.append(f'last_seen_version = {json.dumps(last_seen_version)}')
    for entry in normalized:
        lines.extend([
            '',
            '[[mods]]',
            f'name = {json.dumps(entry["name"], ensure_ascii=False)}',
            f'enabled = {"true" if entry["enabled"] else "false"}',
        ])
    text = '\n'.join(lines) + '\n'
    tomllib.loads(text)
    destination = config_path(root)
    _atomic_write(destination, text.encode('utf-8'))
    legacy = mod_dir(root) / LEGACY_LOAD_ORDER_FILE
    if legacy.exists() and not legacy.is_symlink() and legacy.is_file():
        try:
            legacy.unlink()
        except OSError:
            pass
    return destination


def migrate_legacy_config(root):
    """Migrate legacy modloader/load-order.toml into modloader/config.toml if needed."""
    work = Path(root) / MOD_DIR
    if work.is_symlink() or not work.is_dir():
        return
    primary = work / CONFIG_FILE
    legacy = work / LEGACY_LOAD_ORDER_FILE
    if primary.exists() or not legacy.is_file() or legacy.is_symlink():
        return
    cfg = read_config(root)
    if cfg is not None:
        save_config(
            root, cfg['mods'],
            overlay_mode=cfg.get('overlay_mode'),
            active_profile=cfg.get('active_profile'),
            debug=cfg.get('debug', False),
        )
        LOG.info('Migrated legacy load-order.toml to modloader/config.toml')


load_order_path = config_path
save_load_order = save_config
_snapshot_load_order_bytes = _snapshot_config_bytes
_restore_load_order_bytes = _restore_config_bytes


def _resolve_default_profile(root, explicit_profile=None):
    if explicit_profile is not None:
        return explicit_profile
    try:
        cfg = read_config(root)
    except (OSError, ValueError):
        return None
    saved = cfg.get('active_profile') if cfg is not None else None
    if not saved:
        return None
    try:
        read_profile(root, saved)
        return saved
    except (OSError, ValueError) as error:
        LOG.warning('Saved active_profile %r is unavailable (%s); falling back to all mods', saved, error)
        return None


def _resolve_debug_mode(root, explicit_debug=False):
    if explicit_debug:
        return True
    try:
        cfg = read_config(root)
        return bool(cfg.get('debug', False)) if cfg is not None else False
    except (OSError, ValueError):
        return False


def _resolve_crash_reporting(root, disabled_by_cli=False):
    if disabled_by_cli:
        return False
    try:
        cfg = read_config(root)
        return (cfg.get('crash_reporting') is True) if cfg is not None else False
    except (OSError, ValueError):
        return False
