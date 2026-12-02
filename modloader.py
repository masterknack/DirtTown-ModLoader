"""DirtTown ModLoader: resource replacement and Steam session manager. Python 3.11+."""
import shutil, argparse, logging, os, re, struct, tempfile, time, tomllib, sys, hashlib, json, uuid, zipfile
from contextlib import contextmanager
from datetime import datetime, timezone
from pathlib import Path
from pack_digp import encode, validate, write_payload, build as pack_directory
from unpack_digp import entries, decode, payload_chunks
from monitor import DEFAULT_STARTUP_TIMEOUT, matching_process_state, supervise, snapshot, stamp
from hook_bridge import (HOOK_DLL, MANIFEST_NAME, RESOURCE_API_NAME,
                         find_pending_mod_config, hook_ready,
                         read_active_mods_manifest, read_resource_api_status,
                         remove_active_mods, resource_api_status_path,
                         start_hook_watcher, write_active_mods)

LOG = logging.getLogger('modloader')
VERSION = '0.8.2'
MOD_DIR = 'modloader'
BACKUP = 'data.pack.original'
STAGED = 'data.pack.staged'
STATE = 'recovery-state.json'
SESSION = 'modloader-session.json'
LEGACY_BACKUP = 'data.pack.modloader-original'
LEGACY_STAGED = 'data.pack.modloader-staged'
LEGACY_STATE = 'data.pack.modloader-state.json'
LEGACY_LOCK = 'modloader.lock'
ARCHIVE_BASELINE = 'game-archive.json'
LOAD_ORDER_FILE = 'load-order.toml'
DEFAULT_RESTART_DELAY = 2.0
SUPPORTED_HOOK_GAME_SHA256 = 'd8fddd701778b9c4e19ffeedc68243d49bac983c87e6900cc6d14f6997c0e898'
PROFILE_DIR = 'profiles'
REPORT_DIR = 'reports'
REPORT_NAME = 'mod-report-latest.json'
MOD_ID_PATTERN = re.compile(r'[A-Za-z0-9][A-Za-z0-9._-]{0,63}\Z')

_ANSI_RESET = '\x1b[0m'
_ANSI_DIM = '\x1b[90m'
_ANSI_CYAN = '\x1b[36m'
_ANSI_BRIGHT_CYAN = '\x1b[96m'
_ANSI_GREEN = '\x1b[92m'
_ANSI_YELLOW = '\x1b[93m'
_ANSI_RED = '\x1b[91m'
_ANSI_MAGENTA = '\x1b[95m'
_ANSI_BOLD = '\x1b[1m'
_CLI_TOKEN_PATTERN = re.compile(
    r'(?P<err>\b(?:READ_ERROR|ERROR_REPORTED|HOOK_FAILED|UNSUPPORTED_BUILD|INVALID)\b|fatal:)'
    r'|(?P<ok>\b(?:READ_OK|OVERRIDDEN|ACTIVE|READY|VERIFIED_PRESENT|enabled|active)\b)'
    r'|(?P<warn>\b(?:READ_OK_WITH_ERRORS|NOT_ACCESSED|FALLBACK|disabled|not in profile|Conflict winner|Conflict)\b)'
    r'|(?P<accent>#\d+\b|\bv\d+\.\d+\.\d+\b|\b(?:DYNAMIC|ARCHIVE)\b|\b(?:load-order\.toml|mod\.toml|data\.pack)\b|\bsha256=[0-9a-f]{8,64}\b)'
)


def _enable_windows_ansi():
    if os.name != 'nt':
        return True
    try:
        import ctypes
        kernel32 = ctypes.windll.kernel32
        enabled_any = False
        for handle_id in (-11, -12):  # STD_OUTPUT_HANDLE, STD_ERROR_HANDLE
            handle = kernel32.GetStdHandle(handle_id)
            if not handle or handle == ctypes.c_void_p(-1).value:
                continue
            mode = ctypes.c_uint32()
            if kernel32.GetConsoleMode(handle, ctypes.byref(mode)):
                if mode.value & 0x0004:
                    enabled_any = True
                elif kernel32.SetConsoleMode(handle, mode.value | 0x0004):
                    enabled_any = True
        return enabled_any
    except Exception:
        return False


def _should_use_color(stream, no_color=False):
    if no_color or os.environ.get('NO_COLOR'):
        return False
    if os.environ.get('FORCE_COLOR'):
        _enable_windows_ansi()
        return True
    try:
        is_tty = bool(stream and stream.isatty())
    except Exception:
        is_tty = False
    if not is_tty:
        return False
    if os.name == 'nt':
        return _enable_windows_ansi() or bool(os.environ.get('WT_SESSION') or os.environ.get('ANSICON'))
    return os.environ.get('TERM', '').lower() != 'dumb'


def highlight_cli_text(text):
    """Apply lightweight ANSI syntax highlighting to console log messages."""
    def replace(match):
        token = match.group(0)
        if match.group('err'):
            return f'{_ANSI_BOLD}{_ANSI_RED}{token}{_ANSI_RESET}'
        if match.group('ok'):
            return f'{_ANSI_GREEN}{token}{_ANSI_RESET}'
        if match.group('warn'):
            return f'{_ANSI_YELLOW}{token}{_ANSI_RESET}'
        if match.group('accent'):
            color = _ANSI_MAGENTA if token.startswith('sha256=') else _ANSI_BRIGHT_CYAN
            return f'{color}{token}{_ANSI_RESET}'
        return token
    return _CLI_TOKEN_PATTERN.sub(replace, text)


class ColorLogFormatter(logging.Formatter):
    _LEVEL_COLORS = {
        logging.DEBUG: _ANSI_DIM,
        logging.INFO: _ANSI_CYAN,
        logging.WARNING: _ANSI_YELLOW,
        logging.ERROR: f'{_ANSI_BOLD}{_ANSI_RED}',
        logging.CRITICAL: f'{_ANSI_BOLD}{_ANSI_RED}',
    }

    def __init__(self, use_color=False):
        super().__init__('%(asctime)s [%(levelname)s] %(message)s', datefmt='%H:%M:%S')
        self.use_color = bool(use_color)

    def format(self, record):
        if not self.use_color:
            return super().format(record)
        timestamp = f'{_ANSI_DIM}{self.formatTime(record, self.datefmt)}{_ANSI_RESET}'
        level_color = self._LEVEL_COLORS.get(record.levelno, '')
        level = f'{level_color}[{record.levelname}]{_ANSI_RESET}'
        message = highlight_cli_text(record.getMessage())
        if record.exc_info:
            exc_text = self.formatException(record.exc_info)
            message = f'{message}\n{_ANSI_RED}{exc_text}{_ANSI_RESET}'
        return f'{timestamp} {level} {message}'


def _configure_console_logging(no_color=False):
    handler = logging.StreamHandler(sys.stdout)
    handler.setFormatter(ColorLogFormatter(use_color=_should_use_color(sys.stdout, no_color=no_color)))
    root_logger = logging.getLogger()
    root_logger.setLevel(logging.INFO)
    for existing in list(root_logger.handlers):
        root_logger.removeHandler(existing)
    root_logger.addHandler(handler)
    return handler

def mod_dir(root):
    path = root / MOD_DIR
    if path.is_symlink(): raise ValueError('modloader directory must not be a symlink')
    path.mkdir(exist_ok=True)
    return path

def _safe_dir(path):
    if path.is_symlink(): raise ValueError(f'ModLoader directory must not be a symlink: {path}')
    path.mkdir(exist_ok=True)
    return path

def _unique_path(directory, name):
    path = directory / name
    if not path.exists() and not path.is_symlink(): return path
    candidate = Path(name)
    for index in range(1, 10000):
        path = directory / f'{candidate.stem}-{index}{candidate.suffix}'
        if not path.exists() and not path.is_symlink(): return path
    raise RuntimeError(f'Could not create a unique archive name in {directory}')

def _log_archive_path(logs, timestamp):
    day = _safe_dir(logs / timestamp.strftime('%Y-%m-%d'))
    stem = timestamp.strftime('%H-%M-%S-%f')
    return _unique_path(day, f'{stem}.log')

def _demote_latest_logs(logs):
    for path in sorted(logs.rglob('*.latest.log')):
        if path.is_symlink(): raise ValueError(f'Log file must not be a symlink: {path}')
        if not path.is_file(): continue
        target = _unique_path(path.parent, path.name[:-len('.latest.log')] + '.log')
        os.replace(path, target)

def _prune_logs(logs, keep=None, limit=5):
    files = []
    for path in logs.rglob('*.log'):
        if path.is_symlink(): raise ValueError(f'Log file must not be a symlink: {path}')
        if path.is_file(): files.append(path)
    files.sort(key=lambda path: (path.stat().st_mtime_ns, str(path)), reverse=True)
    files = [path for path in files if path != keep]
    keep_count = limit - 1 if keep is not None else limit
    for path in files[keep_count:]: path.unlink()

def setup_log_file(root):
    work = mod_dir(root)
    logs = _safe_dir(work / 'logs')
    for directory in logs.rglob('*'):
        if directory.is_symlink(): raise ValueError(f'Log directory must not be a symlink: {directory}')
    _demote_latest_logs(logs)

    # Preserve logs from versions that wrote directly beside the game EXE.
    legacy = root / 'modloader.log'
    if legacy.is_symlink(): raise ValueError('Legacy modloader.log must be a regular file')
    if legacy.exists():
        if not legacy.is_file(): raise ValueError('Legacy modloader.log must be a regular file')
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
    handler = logging.FileHandler(latest, encoding='utf-8')
    handler.setFormatter(logging.Formatter('%(asctime)s [%(levelname)s] %(message)s'))
    return handler

def migrate_legacy_session(root):
    work = mod_dir(root)
    legacy = root / SESSION
    if legacy.is_symlink(): raise ValueError('Legacy session report must be a regular file')
    if not legacy.exists(): return
    if not legacy.is_file(): raise ValueError('Legacy session report must be a regular file')
    destination = work / SESSION
    if destination.is_symlink(): raise ValueError('modloader session report must not be a symlink')
    if destination.exists():
        if not destination.is_file(): raise ValueError('modloader session report must be a regular file')
        archive = _safe_dir(work / 'legacy')
        stamp = datetime.fromtimestamp(destination.stat().st_mtime).strftime('%Y%m%d-%H%M%S-%f')
        destination = _unique_path(archive, f'modloader-session-{stamp}.json')
        os.replace(work / SESSION, destination)
    os.replace(legacy, work / SESSION)

def recovery_paths(root, legacy=False):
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
    with path.open('rb') as f: return hashlib.file_digest(f, 'sha256').hexdigest()

def archive_fingerprint(root):
    archive = root / 'data.pack'
    if archive.is_symlink(): raise ValueError('Refusing to inspect a symlink at data.pack')
    if not archive.is_file(): raise FileNotFoundError(archive)
    before = archive.stat()
    fingerprint = {'sha256': digest(archive), 'size': before.st_size}
    after = archive.stat()
    if (before.st_size, before.st_mtime_ns, before.st_ino) != (after.st_size, after.st_mtime_ns, after.st_ino):
        raise RuntimeError('data.pack changed while its fingerprint was being calculated')
    return fingerprint

def _archive_baseline_path(root):
    path = mod_dir(root) / ARCHIVE_BASELINE
    if path.is_symlink(): raise ValueError(f'Archive baseline must not be a symlink: {path}')
    return path

def save_archive_baseline(root, fingerprint=None):
    path = _archive_baseline_path(root)
    fingerprint = fingerprint or archive_fingerprint(root)
    state = {'schema': 1, **fingerprint, 'recorded_at': datetime.now().astimezone().isoformat(timespec='seconds')}
    tmp = None
    try:
        with tempfile.NamedTemporaryFile(mode='w', encoding='utf-8', dir=path.parent, delete=False) as f:
            tmp = Path(f.name)
            json.dump(state, f, indent=2)
            f.write('\n')
            f.flush()
            os.fsync(f.fileno())
        os.replace(tmp, path)
    finally:
        if tmp is not None: tmp.unlink(missing_ok=True)
    return fingerprint

def archive_baseline_status(root, initialize=False, current=None):
    current = current or archive_fingerprint(root)
    path = _archive_baseline_path(root)
    if not path.exists():
        if initialize:
            save_archive_baseline(root, current)
            return 'initialized', current, None
        return 'unknown', current, None
    if not path.is_file(): raise ValueError(f'Archive baseline must be a regular file: {path}')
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
        LOG.info('Recorded the current data.pack fingerprint as the initial game baseline')
    elif status == 'changed':
        LOG.warning('data.pack differs from the last accepted baseline (SHA-256 %s -> %s); mods may need updates. Review the game update, then run --accept-game-update to accept it.', expected['sha256'][:12], current['sha256'][:12])
    return status

@contextmanager
def lock(root):
    work = mod_dir(root)
    current_path = work / 'modloader.lock'
    legacy_path = root / LEGACY_LOCK
    if current_path.is_symlink(): raise ValueError('modloader/modloader.lock must not be a symlink')
    if legacy_path.is_symlink(): raise ValueError('Legacy modloader.lock must not be a symlink')
    files = []
    legacy_locked = False

    def acquire(path):
        f = path.open('a+b')
        files.append(f)
        f.seek(0, 2)
        if f.tell() == 0: f.write(b'0'); f.flush()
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
            if legacy_path.is_symlink(): raise ValueError('Legacy modloader.lock must not be a symlink')
            acquire(legacy_path)
            legacy_locked = True
        acquire(current_path)
        yield
    finally:
        for f in reversed(files):
            f.close()
        if legacy_locked and legacy_path.exists():
            archive = _safe_dir(work / 'legacy')
            moved = archive / f'modloader.lock-{datetime.now():%Y%m%d-%H%M%S-%f}'
            try:
                os.replace(legacy_path, moved)
            except OSError as e:
                LOG.warning('Could not move legacy lock file: %s', e)


def _profile_folder(root, create=False):
    folder = mod_dir(root) / PROFILE_DIR
    if folder.is_symlink(): raise ValueError(f'Profile directory must not be a symlink: {folder}')
    if folder.exists() and not folder.is_dir(): raise ValueError(f'Profile path must be a directory: {folder}')
    if create: folder.mkdir(exist_ok=True)
    return folder

def _profile_name(name):
    if not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_-]{0,63}', name or ''):
        raise ValueError('Profile names must start with a letter or number and contain only letters, numbers, _ or - (max 64 characters)')
    return name

def read_profile(root, name):
    name = _profile_name(name)
    folder = _profile_folder(root)
    if not folder.is_dir(): raise FileNotFoundError(f'Profile not found: {name}; expected modloader/profiles/{name}.toml')
    matches = []
    for path in folder.iterdir():
        if path.is_symlink(): raise ValueError(f'Symlink in profile directory: {path}')
        if path.is_file() and path.suffix.lower() == '.toml' and path.stem.casefold() == name.casefold():
            matches.append(path)
    if len(matches) != 1: raise FileNotFoundError(f'Profile not found or ambiguous: {name}; expected one modloader/profiles/{name}.toml')
    document = tomllib.loads(matches[0].read_text(encoding='utf-8-sig'))
    config = document.get('profile')
    if not isinstance(config, dict): raise ValueError(f'Invalid [profile] table: {matches[0]}')
    selected = config.get('mods')
    if not isinstance(selected, list) or any(not isinstance(item, str) or not item for item in selected):
        raise ValueError(f'Profile {name} must define mods as an array of non-empty mod folder names')
    folded = set()
    for item in selected:
        validate(item)
        if '/' in item or item in {'.', '..'}: raise ValueError(f'Invalid mod folder name in profile {name}: {item}')
        if item.casefold() in folded: raise ValueError(f'Duplicate mod in profile {name}: {item}')
        folded.add(item.casefold())
    return folded

def list_profiles(root):
    folder = _profile_folder(root)
    if not folder.is_dir():
        LOG.info('No profiles found. Create TOML files in modloader/profiles/.')
        return []
    result = []
    for path in sorted(folder.iterdir()):
        if path.is_symlink(): raise ValueError(f'Symlink in profile directory: {path}')
        if path.is_file() and path.suffix.lower() == '.toml':
            selected = read_profile(root, path.stem)
            result.append((path.stem, len(selected)))
    if not result: LOG.info('No profiles found. Create TOML files in modloader/profiles/.')
    for name, count in result: LOG.info('Profile: %s (%d selected mods)', name, count)
    return result

def _safe_mod_folder(root, name):
    if not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_-]{0,63}', name or ''):
        raise ValueError('Mod names must start with a letter or number and contain only letters, numbers, _ or - (max 64 characters)')
    folder = root / 'mods'
    if folder.is_symlink(): raise ValueError('mods must not be a symlink')
    if not folder.is_dir(): raise FileNotFoundError(f'Mods directory not found: {folder}')
    matches = [path for path in folder.iterdir() if path.name.casefold() == name.casefold()]
    if len(matches) != 1: raise FileNotFoundError(f'Mod folder not found or ambiguous: {name}')
    mod = matches[0]
    if mod.is_symlink() or not mod.is_dir(): raise ValueError(f'Mod must be a regular directory: {mod}')
    return mod

def _atomic_write(path, payload):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    if path.is_symlink(): raise ValueError(f'Refusing to replace a symlink: {path}')
    if path.exists() and not path.is_file(): raise ValueError(f'Output must be a regular file: {path}')
    descriptor, temporary = tempfile.mkstemp(prefix=f'.{path.name}-', suffix='.tmp', dir=path.parent)
    try:
        with os.fdopen(descriptor, 'wb') as stream:
            stream.write(payload)
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(temporary, path)
    except BaseException:
        try: os.unlink(temporary)
        except OSError: pass
        raise

def _set_enabled_manifest_text(text, enabled):
    newline = '\r\n' if '\r\n' in text else '\n'
    lines = text.splitlines(keepends=True)
    table_start = None
    table_end = len(lines)
    in_mod = False
    table_header = re.compile(r'^[ \t]*\[[^\[\]\r\n]+\][ \t]*(?:#.*)?(?:\r?\n)?$|^[ \t]*\[\[[^\[\]\r\n]+\]\][ \t]*(?:#.*)?(?:\r?\n)?$')
    mod_header = re.compile(r'^[ \t]*\[\s*(?:mod|"mod"|\'mod\')\s*\][ \t]*(?:#.*)?(?:\r?\n)?$')
    for index, line in enumerate(lines):
        if table_header.fullmatch(line):
            if in_mod:
                table_end = index
                break
            in_mod = bool(mod_header.fullmatch(line))
            if in_mod: table_start = index

    value_pattern = re.compile(r'^(?P<prefix>[ \t]*(?:enabled|"enabled"|\'enabled\')[ \t]*=[ \t]*)(?:true|false)(?P<suffix>[ \t]*(?:\#.*)?)(?P<newline>\r?\n|$)$')
    if table_start is not None:
        for index in range(table_start + 1, table_end):
            match = value_pattern.fullmatch(lines[index])
            if match:
                lines[index] = match.group('prefix') + ('true' if enabled else 'false') + match.group('suffix') + match.group('newline')
                return ''.join(lines)
        insertion = table_end
        if insertion and not lines[insertion - 1].endswith(('\n', '\r')):
            lines[insertion - 1] += newline
        lines.insert(insertion, f'enabled = {str(enabled).lower()}{newline}')
        return ''.join(lines)

    suffix = '' if not text or text.endswith(('\n', '\r')) else newline
    return text + suffix + f'[mod]{newline}enabled = {str(enabled).lower()}{newline}'

_UNSET = object()
MAX_ZIP_INSTALL_FILES = 5000
MAX_ZIP_INSTALL_BYTES = 512 * 1024 * 1024


def load_order_path(root):
    return mod_dir(root) / LOAD_ORDER_FILE


def read_load_order_config(root):
    """Read central modloader/load-order.toml (mods list + optional overlay_mode and active_profile)."""
    folder = root / MOD_DIR
    if folder.is_symlink():
        raise ValueError('modloader directory must not be a symlink')
    path = folder / LOAD_ORDER_FILE
    if path.is_symlink():
        raise ValueError(f'Load order file must not be a symlink: {path}')
    if not path.exists():
        return None
    if not path.is_file():
        raise ValueError(f'Load order path must be a regular file: {path}')
    if path.stat().st_size > 1024 * 1024:
        raise ValueError(f'Load order file exceeds 1 MiB: {path}')
    document = tomllib.loads(path.read_text(encoding='utf-8-sig'))
    header = document.get('load_order')
    if not isinstance(header, dict) or type(header.get('version')) is not int or header.get('version') != 1:
        raise ValueError(f'Invalid [load_order] header in {path}; expected version = 1')
    overlay_mode = header.get('overlay_mode')
    if overlay_mode is not None and overlay_mode not in {'ARCHIVE', 'DYNAMIC'}:
        raise ValueError(f'Invalid overlay_mode in {path}; expected ARCHIVE or DYNAMIC')
    active_profile = header.get('active_profile')
    if active_profile is not None:
        if not isinstance(active_profile, str):
            raise ValueError(f'Invalid active_profile in {path}; expected a string')
        active_profile = _profile_name(active_profile) if active_profile else None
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
        validate(name)
        if type(enabled) is not bool:
            raise ValueError(f'Invalid enabled value for {name} in {path}; expected true or false')
        folded = name.casefold()
        if folded in seen:
            raise ValueError(f'Duplicate mod entry in {path}: {name}')
        seen.add(folded)
        entries_list.append({'name': name, 'enabled': enabled})
    return {'mods': entries_list, 'overlay_mode': overlay_mode, 'active_profile': active_profile}


def read_load_order(root):
    """Read central modloader/load-order.toml mod list if present (highest priority first)."""
    config = read_load_order_config(root)
    return config['mods'] if config is not None else None


def _snapshot_load_order_bytes(root):
    path = root / MOD_DIR / LOAD_ORDER_FILE
    if path.is_symlink() or not path.is_file():
        return None
    return path.read_bytes()


def _restore_load_order_bytes(root, previous_bytes):
    path = load_order_path(root)
    if previous_bytes is None:
        if path.exists() and not path.is_symlink() and path.is_file():
            path.unlink()
    else:
        _atomic_write(path, previous_bytes)


def save_load_order(root, entries_list, overlay_mode=None, active_profile=_UNSET):
    """Atomically write central modloader/load-order.toml (highest priority first)."""
    if overlay_mode is not None and overlay_mode not in {'ARCHIVE', 'DYNAMIC'}:
        raise ValueError('overlay_mode must be ARCHIVE or DYNAMIC')
    if active_profile is not _UNSET and active_profile not in (None, ''):
        if not isinstance(active_profile, str):
            raise ValueError('active_profile must be a string or None')
        active_profile = _profile_name(active_profile)
    existing = None
    if overlay_mode is None or active_profile is _UNSET:
        try:
            existing = read_load_order_config(root)
        except (OSError, ValueError):
            existing = None
    if overlay_mode is None and existing is not None:
        overlay_mode = existing.get('overlay_mode')
    if active_profile is _UNSET:
        active_profile = existing.get('active_profile') if existing is not None else None
    elif active_profile == '':
        active_profile = None
    normalized = []
    seen = set()
    for item in entries_list:
        if not isinstance(item, dict):
            raise ValueError('Load order entries must be dictionaries')
        name = item.get('name')
        enabled = item.get('enabled')
        if not isinstance(name, str) or not name or '/' in name or '\\' in name or ':' in name or name in {'.', '..'}:
            raise ValueError(f'Invalid mod folder name in load order: {name!r}')
        validate(name)
        if type(enabled) is not bool:
            raise ValueError(f'Invalid enabled value for {name} in load order; expected true or false')
        folded = name.casefold()
        if folded in seen:
            raise ValueError(f'Duplicate mod in load order: {name}')
        seen.add(folded)
        normalized.append({'name': name, 'enabled': enabled})
    lines = [
        '# Managed by DirtTown ModLoader.',
        '# Mods are listed from highest priority (wins conflicts) to lowest priority.',
        '[load_order]',
        'version = 1',
    ]
    if overlay_mode in {'ARCHIVE', 'DYNAMIC'}:
        lines.append(f'overlay_mode = {json.dumps(overlay_mode)}')
    if active_profile:
        lines.append(f'active_profile = {json.dumps(active_profile)}')
    for entry in normalized:
        lines.extend([
            '',
            '[[mods]]',
            f'name = {json.dumps(entry["name"], ensure_ascii=False)}',
            f'enabled = {"true" if entry["enabled"] else "false"}',
        ])
    text = '\n'.join(lines) + '\n'
    tomllib.loads(text)
    destination = load_order_path(root)
    _atomic_write(destination, text.encode('utf-8'))
    return destination


def _resolve_default_profile(root, explicit_profile=None):
    if explicit_profile is not None:
        return explicit_profile
    try:
        cfg = read_load_order_config(root)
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


def set_load_order_cli(root, ordered_names):
    """Set mod priority order in modloader/load-order.toml from the command line."""
    ensure_game_stopped(root)
    if has_recovery_artifacts(root):
        raise RuntimeError('Recover the previous session before changing mod load order')
    if not ordered_names:
        raise ValueError('Provide at least one mod folder name for --set-order')
    mods_folder = root / 'mods'
    if mods_folder.is_symlink():
        raise ValueError('mods must not be a symlink')
    if not mods_folder.is_dir():
        raise FileNotFoundError(f'Mods directory not found: {mods_folder}')

    archive = root / 'data.pack'
    archive_names = set()
    if archive.is_file() and not archive.is_symlink():
        with archive.open('rb') as src:
            archive_names = {record[0] for record in entries(src)}
    _overlay, current_rows, _conflicts = analyze_mods(root, archive_names)
    current_by_key = {row['name'].casefold(): row for row in current_rows}

    result = []
    seen = set()
    for raw_name in ordered_names:
        mod_path = _safe_mod_folder(root, raw_name)
        key = mod_path.name.casefold()
        if key in seen:
            raise ValueError(f'Duplicate mod in --set-order: {raw_name}')
        seen.add(key)
        row = current_by_key.get(key)
        result.append({'name': mod_path.name, 'enabled': bool(row['enabled']) if row else True})
    # Keep remaining installed mods below the explicitly ordered ones in their existing relative order.
    for row in current_rows:
        key = row['name'].casefold()
        if key not in seen:
            seen.add(key)
            result.append({'name': row['name'], 'enabled': bool(row['enabled'])})

    destination = save_load_order(root, result)
    LOG.info('Updated load order (%d mods): %s', len(result), destination)
    for rank, entry in enumerate(result, start=1):
        LOG.info('#%d %s | %s', rank, entry['name'], 'enabled' if entry['enabled'] else 'disabled')
    return destination


def install_mod_zip(root, archive_path):
    """Safely validate and extract a mod ZIP package into mods/."""
    ensure_game_stopped(root)
    if has_recovery_artifacts(root):
        raise RuntimeError('Recover the previous session before installing a mod')
    zip_path = Path(archive_path).expanduser()
    if zip_path.is_symlink() or not zip_path.is_file():
        raise FileNotFoundError(f'Mod ZIP file not found or not a regular file: {zip_path}')
    game_archive = root / 'data.pack'
    if game_archive.is_symlink() or not game_archive.is_file():
        raise FileNotFoundError(f'Game archive not found: {game_archive}')
    with game_archive.open('rb') as src:
        valid_resources = {record[0] for record in entries(src)}

    mods_folder = root / 'mods'
    if mods_folder.is_symlink():
        raise ValueError('mods must not be a symlink')
    mods_folder.mkdir(exist_ok=True)

    with zipfile.ZipFile(zip_path, 'r') as bundle:
        infos = bundle.infolist()
        if len(infos) > MAX_ZIP_INSTALL_FILES:
            raise ValueError(f'Mod ZIP contains too many entries (limit {MAX_ZIP_INSTALL_FILES})')
        file_entries = []
        total_uncompressed = 0
        for info in infos:
            raw_name = info.filename.replace('\\', '/')
            if raw_name.startswith('/') or ':' in raw_name:
                raise ValueError(f'Unsafe path in mod ZIP: {info.filename!r}')
            mode = (info.external_attr >> 16) & 0o170000
            if mode == 0o120000:
                raise ValueError(f'Symlinks are not allowed in mod ZIP: {info.filename!r}')
            if info.is_dir() or raw_name.endswith('/'):
                continue
            parts = raw_name.split('/')
            if any(part in ('', '.', '..') for part in parts):
                raise ValueError(f'Unsafe path traversal in mod ZIP: {info.filename!r}')
            # Skip common macOS metadata clutter.
            if parts[0] == '__MACOSX' or parts[-1] == '.DS_Store':
                continue
            total_uncompressed += info.file_size
            if total_uncompressed > MAX_ZIP_INSTALL_BYTES:
                raise ValueError('Mod ZIP uncompressed size exceeds the 512 MiB safety limit')
            file_entries.append((info, parts))

        if not file_entries:
            raise ValueError('Mod ZIP contains no installable files')

        # Detect whether all files share a single top-level mod folder or sit directly at ZIP root.
        top_segments = {parts[0] for _info, parts in file_entries}
        has_single_wrapper = (
            len(top_segments) == 1
            and all(len(parts) >= 2 for _info, parts in file_entries)
            and next(iter(top_segments)).casefold() not in {
                name.split('/', 1)[0].casefold() for name in valid_resources if '/' in name
            }
        )
        if has_single_wrapper:
            mod_name = next(iter(top_segments))
            rel_entries = [(info, '/'.join(parts[1:])) for info, parts in file_entries]
        else:
            mod_name = re.sub(r'[^A-Za-z0-9_-]+', '_', zip_path.stem).strip('_-') or 'InstalledMod'
            rel_entries = [(info, '/'.join(parts)) for info, parts in file_entries]

        if not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_-]{0,63}', mod_name):
            raise ValueError(f'Invalid mod folder name {mod_name!r}; use letters, numbers, _ or - (max 64 chars)')
        if any(existing.name.casefold() == mod_name.casefold() for existing in mods_folder.iterdir()):
            raise FileExistsError(f'Mod folder already exists in mods/: {mod_name}')

        seen_rel = set()
        resource_count = 0
        default_enabled = True
        with tempfile.TemporaryDirectory(dir=mods_folder, prefix='.installing-mod-') as temp:
            staging = Path(temp) / mod_name
            staging.mkdir()
            for info, rel in rel_entries:
                validate(rel)
                rel_key = rel.casefold()
                if rel_key in seen_rel:
                    raise ValueError(f'Duplicate file path in mod ZIP: {rel}')
                seen_rel.add(rel_key)
                if rel_key != 'mod.toml' and rel not in valid_resources:
                    raise ValueError(f'Mod ZIP contains unknown resource not in data.pack: {rel}')
                target = staging.joinpath(*rel.split('/'))
                target.parent.mkdir(parents=True, exist_ok=True)
                with bundle.open(info, 'r') as src_member, target.open('wb') as dst_file:
                    written_bytes = 0
                    while True:
                        chunk = src_member.read(1024 * 1024)
                        if not chunk:
                            break
                        written_bytes += len(chunk)
                        if written_bytes > MAX_ZIP_INSTALL_BYTES:
                            raise ValueError('Mod ZIP entry exceeded safety limit while extracting')
                        dst_file.write(chunk)
                if rel_key == 'mod.toml':
                    cfg = tomllib.loads(target.read_text(encoding='utf-8-sig')).get('mod', {})
                    if not isinstance(cfg, dict):
                        raise ValueError('Invalid [mod] table in mod.toml')
                    if 'id' in cfg and (not isinstance(cfg['id'], str) or not MOD_ID_PATTERN.fullmatch(cfg['id'])):
                        raise ValueError('Invalid mod id in mod.toml')
                    if 'enabled' in cfg:
                        if type(cfg['enabled']) is not bool:
                            raise ValueError('Invalid enabled value in mod.toml')
                        default_enabled = cfg['enabled']
                    if 'priority' in cfg and type(cfg['priority']) is not int:
                        raise ValueError('Invalid priority value in mod.toml')
                else:
                    if rel.lower().endswith('.toml'):
                        tomllib.loads(target.read_text(encoding='utf-8-sig'))
                    resource_count += 1
            if resource_count == 0:
                raise ValueError('Mod ZIP contains no matching game resource files')
            destination = mods_folder / mod_name
            os.rename(staging, destination)

    configured = read_load_order_config(root)
    if configured is not None:
        entries_list = list(configured['mods'])
        if all(item['name'].casefold() != mod_name.casefold() for item in entries_list):
            entries_list.append({'name': mod_name, 'enabled': default_enabled})
            save_load_order(root, entries_list)
    LOG.info('Installed mod %s (%d resource overrides) into %s', mod_name, resource_count, destination)
    return destination


def set_mod_enabled(root, name, enabled):
    ensure_game_stopped(root)
    if has_recovery_artifacts(root): raise RuntimeError('Recover the previous session before changing mod settings')
    mod = _safe_mod_folder(root, name)
    manifest = mod / 'mod.toml'
    if manifest.is_symlink(): raise ValueError(f'Symlink in mod manifest: {manifest}')
    if manifest.exists() and not manifest.is_file(): raise ValueError(f'Mod manifest must be a regular file: {manifest}')
    text = manifest.read_text(encoding='utf-8-sig') if manifest.is_file() else ''
    document = tomllib.loads(text) if text else {}
    config = document.get('mod', {})
    if not isinstance(config, dict): raise ValueError(f'Invalid [mod] table: {manifest}')
    if 'enabled' in config and type(config['enabled']) is not bool:
        raise ValueError(f'Invalid enabled value: {name}; expected true or false')
    updated = _set_enabled_manifest_text(text, enabled)
    if tomllib.loads(updated).get('mod', {}).get('enabled') is not enabled:
        raise ValueError(f'Could not update enabled in {manifest}')
    _atomic_write(manifest, updated.encode('utf-8'))
    configured = read_load_order(root)
    if configured is not None:
        matched = False
        for entry in configured:
            if entry['name'].casefold() == mod.name.casefold():
                entry['name'] = mod.name
                entry['enabled'] = enabled
                matched = True
                break
        if not matched:
            configured.append({'name': mod.name, 'enabled': enabled})
        save_load_order(root, configured)
    LOG.info('Mod %s is now %s', mod.name, 'enabled' if enabled else 'disabled')

def create_profile(root, name, mod_names):
    name = _profile_name(name)
    ensure_game_stopped(root)
    if has_recovery_artifacts(root): raise RuntimeError('Recover the previous session before creating a profile')
    if mod_names is None: raise ValueError('Provide --mods when creating a profile (use --mods with no names for an empty profile)')
    selected, folded = [], set()
    for item in mod_names:
        if not isinstance(item, str) or not item or '/' in item or '\\' in item or item in {'.', '..'}:
            raise ValueError(f'Invalid mod folder name in profile: {item!r}')
        mod = _safe_mod_folder(root, item)
        if mod.name.casefold() in folded: raise ValueError(f'Duplicate mod in profile {name}: {item}')
        folded.add(mod.name.casefold())
        selected.append(mod.name)
    folder = _profile_folder(root, create=True)
    if any(path.is_symlink() for path in folder.iterdir()):
        raise ValueError('Symlinks are not allowed in the profile directory')
    if any(path.is_file() and path.suffix.lower() == '.toml' and path.stem.casefold() == name.casefold()
           for path in folder.iterdir()):
        raise FileExistsError(f'Profile already exists: {name}')
    destination = folder / f'{name}.toml'
    values = ', '.join(json.dumps(item, ensure_ascii=False) for item in selected)
    payload = f'[profile]\nmods = [{values}]\n'.encode('utf-8')
    descriptor = os.open(destination, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o666)
    try:
        with os.fdopen(descriptor, 'wb') as stream:
            stream.write(payload)
            stream.flush()
            os.fsync(stream.fileno())
    except BaseException:
        try: destination.unlink()
        except OSError: pass
        raise
    LOG.info('Created profile %s (%d selected mods): %s', name, len(selected), destination)
    return destination

def _clean_metadata_field(config, key, max_length):
    value = config.get(key)
    if value is None:
        return ''
    if not isinstance(value, str):
        raise ValueError(f'Invalid {key} metadata; expected a string')
    cleaned = ' '.join(value.replace('\r', ' ').replace('\n', ' ').split())
    cleaned = ''.join(ch if ord(ch) >= 32 else ' ' for ch in cleaned).strip()
    return cleaned[:max_length]


def _inspect_inactive_mod(mod, names):
    """Validate and list archive resource paths inside an inactive mod without raising."""
    files = []
    first_error = ''
    manifest = mod / 'mod.toml'
    try:
        for p in sorted(mod.rglob('*')):
            if p.is_symlink():
                if not first_error:
                    first_error = f'Symlink in mod: {p.name}'
                continue
            if not p.is_file() or p == manifest:
                continue
            rel = p.relative_to(mod).as_posix()
            try:
                validate(rel)
            except ValueError as error:
                if not first_error:
                    first_error = f'Invalid path {rel}: {error}'
                continue
            if rel not in names:
                if not first_error:
                    first_error = f'Unknown resource: {rel}'
                continue
            if rel.lower().endswith('.toml'):
                try:
                    tomllib.loads(p.read_text(encoding='utf-8-sig'))
                except (OSError, UnicodeError, tomllib.TOMLDecodeError) as error:
                    if not first_error:
                        first_error = f'Invalid TOML in {rel}: {error}'
                    continue
            files.append(rel)
    except OSError as error:
        if not first_error:
            first_error = f'Could not read mod files: {error}'
    return files, first_error[:240]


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


def analyze_mods(root, names, profile=None):
    """Resolve exact-path overrides and explain profile selection and conflicts."""
    folder = root / 'mods'
    folder.mkdir(exist_ok=True)
    if folder.is_symlink(): raise ValueError('mods must not be a symlink')
    selected = read_profile(root, profile) if profile else None
    configured_order = read_load_order(root)
    order_lookup = (
        {entry['name'].casefold(): (index, entry['enabled'])
         for index, entry in enumerate(configured_order)}
        if configured_order is not None else {}
    )
    found, rows, candidates = [], [], {}
    available = set()
    used_ids = {}
    for mod in sorted(folder.iterdir()):
        if not mod.is_dir() or mod.is_symlink(): continue
        folded_name = mod.name.casefold()
        if folded_name in available: raise ValueError(f'Mod folder names differ only by letter case: {mod.name}')
        available.add(folded_name)
        manifest = mod / 'mod.toml'
        if manifest.is_symlink(): raise ValueError(f'Symlink in mod: {manifest}')
        config = tomllib.loads(manifest.read_text(encoding='utf-8-sig')).get('mod', {}) if manifest.is_file() else {}
        if not isinstance(config, dict): raise ValueError(f'Invalid [mod] table: {mod.name}')
        mod_id = config.get('id', mod.name)
        if not isinstance(mod_id, str) or ('id' in config and not MOD_ID_PATTERN.fullmatch(mod_id)):
            raise ValueError(f'Invalid mod id: {mod.name}; use 1-64 letters, digits, dots, underscores, or hyphens')
        previous = used_ids.get(mod_id.casefold())
        if previous is not None and previous != mod.name:
            raise ValueError(f'Duplicate mod id {mod_id!r}: {previous} and {mod.name}')
        used_ids[mod_id.casefold()] = mod.name
        manifest_enabled = config.get('enabled', True)
        if type(manifest_enabled) is not bool:
            raise ValueError(f'Invalid enabled value: {mod.name}; expected true or false')
        manifest_priority = config.get('priority', 0)
        if type(manifest_priority) is not int:
            raise ValueError(f'Invalid priority: {mod.name}')
        meta = {
            'display_name': _clean_metadata_field(config, 'name', 96),
            'version': _clean_metadata_field(config, 'version', 48),
            'author': _clean_metadata_field(config, 'author', 64),
            'description': _clean_metadata_field(config, 'description', 200),
        }

        if folded_name in order_lookup:
            order_index, enabled = order_lookup[folded_name]
            priority = len(configured_order) - order_index
            order_key = (1, -order_index, mod.name)
            config_source = 'load-order.toml'
        else:
            enabled = manifest_enabled
            priority = manifest_priority
            order_key = (0, priority, mod.name)
            config_source = 'mod.toml'

        in_profile = selected is None or folded_name in selected
        if not enabled:
            inactive_files, validation_error = _inspect_inactive_mod(mod, names)
            rows.append({
                'name': mod.name, 'id': mod_id, 'status': 'disabled',
                'enabled': False, 'in_profile': in_profile,
                'priority': priority, 'order_key': order_key,
                'config_source': config_source,
                'overrides': 0, 'files': inactive_files,
                'validation_error': validation_error, **meta,
            })
            continue
        if not in_profile:
            inactive_files, validation_error = _inspect_inactive_mod(mod, names)
            rows.append({
                'name': mod.name, 'id': mod_id, 'status': 'not in profile',
                'enabled': True, 'in_profile': False,
                'priority': priority, 'order_key': order_key,
                'config_source': config_source,
                'overrides': 0, 'files': inactive_files,
                'validation_error': validation_error, **meta,
            })
            continue
        row = {
            'name': mod.name, 'id': mod_id, 'status': 'active',
            'enabled': True, 'in_profile': True,
            'priority': priority, 'order_key': order_key,
            'config_source': config_source,
            'overrides': 0, 'files': [], 'validation_error': '', **meta,
        }
        found.append((order_key, priority, mod.name, mod_id, mod, row))
        rows.append(row)
    if selected is not None:
        missing = sorted(selected - available)
        if missing: raise ValueError('Profile references missing mod folders: ' + ', '.join(missing))
    for order_key, priority, name, mod_id, mod, row in sorted(found, key=lambda item: item[0]):
        mod_files = []
        for p in sorted(mod.rglob('*')):
            if p.is_symlink(): raise ValueError(f'Symlink in mod: {p}')
            if not p.is_file() or p == mod / 'mod.toml': continue
            rel = p.relative_to(mod).as_posix(); validate(rel)
            if rel not in names: raise ValueError(f'Unknown resource: {name}/{rel}')
            if rel.lower().endswith('.toml'): tomllib.loads(p.read_text(encoding='utf-8-sig'))
            mod_files.append(rel)
            candidates.setdefault(rel, []).append((order_key, priority, name, mod_id, p))
        row['files'] = mod_files
    overlay, conflicts = {}, []
    effective = {}
    for rel, options in candidates.items():
        options.sort(key=lambda item: item[0])
        winner = options[-1]
        overlay[rel] = (winner[2], winner[4])
        effective[winner[2]] = effective.get(winner[2], 0) + 1
        if len(options) > 1:
            conflicts.append({
                'resource': rel,
                'losers': [item[2] for item in options[:-1]],
                'winner': winner[2],
                'winner_priority': winner[1],
            })
    rows.sort(key=lambda item: item['order_key'], reverse=True)
    for row in rows:
        row['overrides'] = effective.get(row['name'], 0)
    return overlay, rows, conflicts


def build_mod_catalog(rows):
    """Convert analyze_mods rows (highest priority first) into V6 manifest catalog entries."""
    return [
        {
            'id': row['id'],
            'name': row['name'],
            'enabled': bool(row['enabled']),
            'in_profile': bool(row['in_profile']),
            'priority': int(row['priority']),
            'overrides': int(row['overrides']),
            'files': list(row.get('files', ())),
            'display_name': row.get('display_name', ''),
            'version': row.get('version', ''),
            'author': row.get('author', ''),
            'description': row.get('description', ''),
            'validation_error': row.get('validation_error', ''),
        }
        for row in rows
    ]


def mods(root, names, profile=None, include_mod_ids=False, include_catalog=False):
    """Resolve exact-path replacements for all archive resource types."""
    overlay, rows, conflicts = analyze_mods(root, names, profile)
    for row in rows:
        if row['status'] == 'active':
            LOG.info('Mod detected: %s (id=%s, priority=%s)', row['name'], row['id'], row['priority'])
            if row['overrides']: LOG.info('Mod prepared: %s (%d effective overrides)', row['name'], row['overrides'])
            else: LOG.warning('Mod has no effective overrides: %s', row['name'])
        else:
            LOG.info('Mod skipped: %s (%s)', row['name'], row['status'])
    for conflict in conflicts:
        LOG.warning('Conflict: %s: %s -> %s (winner priority=%s)', conflict['resource'], ', '.join(conflict['losers']), conflict['winner'], conflict['winner_priority'])
    if include_catalog:
        return (overlay,
                {row['name']: row['id'] for row in rows if row['status'] == 'active'},
                build_mod_catalog(rows))
    if include_mod_ids:
        return overlay, {row['name']: row['id'] for row in rows if row['status'] == 'active'}
    return overlay

def preview_mods(root, profile=None):
    original = root / 'data.pack'
    with original.open('rb') as src: names = {record[0] for record in entries(src)}
    overlay, rows, conflicts = analyze_mods(root, names, profile)
    active = sum(row['status'] == 'active' for row in rows)
    cfg = read_load_order_config(root)
    order_source = 'modloader/load-order.toml' if cfg is not None else 'mod.toml defaults'
    LOG.info('Mod preview (%s | order: %s): %d active mods, %d effective resource overrides, %d conflicts',
             profile or 'default selection', order_source, active, len(overlay), len(conflicts))
    for rank, row in enumerate(rows, start=1):
        meta_parts = []
        if row.get('version'): meta_parts.append(f'v{row["version"]}')
        if row.get('author'): meta_parts.append(f'by {row["author"]}')
        meta_suffix = f' ({", ".join(meta_parts)})' if meta_parts else ''
        err_suffix = f' | INVALID: {row["validation_error"]}' if row.get('validation_error') else ''
        LOG.info('#%d Mod: %s%s (id=%s) | %s | priority=%s (%s) | effective overrides=%d/%d%s',
                 rank, row['name'], meta_suffix, row['id'], row['status'],
                 row['priority'], row.get('config_source', 'mod.toml'),
                 row['overrides'], len(row.get('files', ())), err_suffix)
    for conflict in conflicts:
        LOG.warning('Conflict winner: %s | %s loses to %s (priority=%s)', conflict['resource'], ', '.join(conflict['losers']), conflict['winner'], conflict['winner_priority'])
    return overlay

def create_mod(root, name, resource):
    if not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_-]{0,63}', name or ''):
        raise ValueError('Mod names must start with a letter or number and contain only letters, numbers, _ or - (max 64 characters)')
    relative = resource.replace('\\', '/')
    validate(relative)
    if relative.casefold() == 'mod.toml': raise ValueError('mod.toml is reserved for the mod manifest')
    ensure_game_stopped(root)
    if has_recovery_artifacts(root): raise RuntimeError('Recover the previous session before creating a mod')
    archive = root / 'data.pack'
    if archive.is_symlink(): raise ValueError('Refusing to read a symlink at data.pack')
    folder = root / 'mods'
    if folder.is_symlink(): raise ValueError('mods must not be a symlink')
    folder.mkdir(exist_ok=True)
    destination = folder / name
    if destination.exists() or destination.is_symlink(): raise FileExistsError(f'Mod folder already exists: {destination}')
    with archive.open('rb') as src:
        records = list(entries(src))
        matches = [entry for entry in records if entry[0] == relative]
        if not matches: raise ValueError(f'Resource not found in data.pack: {relative}')
        if len(matches) != 1: raise ValueError(f'Resource path is ambiguous in data.pack: {relative}')
        record = matches[0]
        _, flag, pos, plain, stored = record
        with tempfile.TemporaryDirectory(dir=folder, prefix='.creating-mod-') as temp:
            staging = Path(temp) / name
            staging.mkdir()
            asset = staging.joinpath(*relative.split('/'))
            asset.parent.mkdir(parents=True, exist_ok=True)
            with asset.open('xb') as out:
                for chunk in payload_chunks(src, flag, pos, plain, stored): out.write(chunk)
            if relative.lower().endswith('.toml'):
                tomllib.loads(asset.read_text(encoding='utf-8-sig'))
            (staging / 'mod.toml').write_text(
                f'[mod]\nid = "{name.casefold()}"\nenabled = true\npriority = 0\n', encoding='utf-8')
            os.rename(staging, destination)
    LOG.info('Created mod template: %s (copied %s from data.pack)', destination, relative)
    LOG.info('Edit the copied resource, then run --check-mods to preview it')

def build(root, output, overlay=None, profile=None):
    """Stream overrides into a new archive while preserving entry storage modes."""
    original = root / 'data.pack'
    if output.resolve() == original.resolve(): raise ValueError('Refusing to overwrite original')
    with original.open('rb') as src:
        records = list(entries(src))
        if overlay is None: overlay = mods(root, {r[0] for r in records}, profile)
        src.seek(4); _, index_offset, _ = struct.unpack('<IQQ', decode(src.read(20),4))
        output.parent.mkdir(parents=True, exist_ok=True)
        tmp = None
        try:
            with tempfile.NamedTemporaryFile(dir=output.parent, delete=False) as dst:
                tmp = Path(dst.name); src.seek(0); remaining = index_offset
                while remaining:
                    chunk = src.read(min(remaining, 1024*1024))
                    if not chunk: raise ValueError('Truncated archive')
                    dst.write(chunk); remaining -= len(chunk)
                index = bytearray(struct.pack('<I',len(records)))
                for name, flag, pos, plain, stored in records:
                    if name in overlay:
                        owner, path = overlay[name]
                        dst.write(bytes((-dst.tell())%32)); pos = dst.tell()
                        with path.open('rb') as data:
                            plain, stored = write_payload(data, dst, pos, bool(flag))
                        LOG.info('Override: %s (%s)', name, owner)
                    b = validate(name); index.extend(struct.pack('<H',len(b))+b+struct.pack('<BQQQ',flag,pos,plain,stored))
                off = dst.tell(); dst.write(encode(index,off)); dst.seek(4)
                dst.write(encode(struct.pack('<IQQ',1,off,len(index)),4))
            with tmp.open('rb') as check: list(entries(check))
            os.replace(tmp,output)
        finally:
            if tmp is not None: tmp.unlink(missing_ok=True)
    LOG.info('Built %s (%d overrides)', output, len(overlay))
    return overlay

def archive_resource_hashes(archive, wanted):
    """Hash decoded bytes of selected entries in the exact archive prepared for launch."""
    wanted = set(wanted)
    result = {}
    with Path(archive).open('rb') as stream:
        for name, flag, pos, plain, stored in entries(stream):
            if name not in wanted:
                continue
            digestor = hashlib.sha256()
            for chunk in payload_chunks(stream, flag, pos, plain, stored):
                digestor.update(chunk)
            result[name] = digestor.hexdigest()
    missing = wanted - result.keys()
    if missing:
        raise RuntimeError('Prepared archive is missing tracked override(s): ' + ', '.join(sorted(missing)))
    return result

def verify_activated_archive(archive, expected_archive_hash, expected_resources):
    """Verify the exact data.pack now installed at the game's resource path."""
    actual_archive_hash = digest(archive)
    if actual_archive_hash != expected_archive_hash:
        raise RuntimeError('Activated data.pack hash differs from the prepared archive; refusing to launch')
    actual_resources = archive_resource_hashes(archive, expected_resources)
    mismatched = sorted(
        name for name, expected in expected_resources.items()
        if actual_resources.get(name) != expected
    )
    if mismatched:
        raise RuntimeError('Activated data.pack has unexpected mod resource content: ' + ', '.join(mismatched))
    return actual_resources

def recover(root):
    current = recovery_paths(root)
    previous = recovery_paths(root, legacy=True)
    current_found = any(path.exists() or path.is_symlink() for path in current[1:])
    previous_found = any(path.exists() or path.is_symlink() for path in previous[1:])
    if current_found and previous_found:
        raise RuntimeError('Recovery files exist in both root and modloader/; inspect them before continuing')
    original, backup, staged, state = previous if previous_found else current
    for path in (backup, staged, state):
        if path.is_symlink(): raise ValueError(f'Recovery file must not be a symlink: {path}')
    ensure_game_stopped(root)
    if not backup.exists():
        if state.exists():
            info = json.loads(state.read_text())
            if not original.exists() or digest(original) != info['original']:
                raise RuntimeError('Recovery state inconsistent; inspect archive manually')
            state.unlink()
        staged.unlink(missing_ok=True)
        return
    if not state.exists(): raise RuntimeError('Backup exists without recovery state; inspect manually')
    info = json.loads(state.read_text())
    if digest(backup) != info['original']: raise RuntimeError('Backup hash mismatch; refusing restore')
    if original.exists() and digest(original) != info['staged']:
        raise RuntimeError('data.pack changed externally; refusing to overwrite; backup preserved')
    os.replace(backup, original)
    state.unlink()
    staged.unlink(missing_ok=True)
    LOG.info('Original data.pack restored and verified')

def show_status(root):
    LOG.info('Game folder: %s', root)
    exe = root / 'dirttown.exe'
    running, unknown = [], []
    if exe.is_file():
        try:
            running, unknown = matching_process_state(exe)
            if running: LOG.warning('Game process is running: PID %s', ', '.join(map(str, running)))
            elif unknown: LOG.warning('Game process state is unknown: PID %s', ', '.join(map(str, unknown)))
            else: LOG.info('Game process: not detected')
        except Exception as e:
            unknown = ['unavailable']
            LOG.warning('Could not check the game process: %s', e)
    else:
        LOG.warning('Game executable not found: %s', exe)

    archive = root / 'data.pack'
    if archive.is_file() and not archive.is_symlink():
        try:
            baseline, current, expected = archive_baseline_status(root)
            if baseline == 'match': LOG.info('data.pack fingerprint: matches accepted baseline (%s)', current['sha256'][:12])
            elif baseline == 'changed': LOG.warning('data.pack fingerprint changed: accepted %s, current %s; mods may need updates', expected['sha256'][:12], current['sha256'][:12])
            else: LOG.info('data.pack fingerprint: no baseline recorded yet')
        except Exception as e:
            LOG.error('data.pack fingerprint status unavailable: %s', e)
    else:
        LOG.error('data.pack is missing or is not a regular file')

    current_paths = recovery_paths(root)
    legacy_paths = recovery_paths(root, legacy=True)
    groups = []
    for label, paths in (('modloader/', current_paths), ('legacy game-folder files', legacy_paths)):
        present = [path for path in paths[1:] if path.exists() or path.is_symlink()]
        if present: groups.append((label, paths, present))
    if not groups:
        LOG.info('Recovery state: no recovery files found')
    elif len(groups) > 1:
        LOG.error('Recovery files exist in both modloader/ and the game folder; inspect them manually before using --recover')
    else:
        label, paths, present = groups[0]
        names = [path.name for path in present]
        LOG.warning('Recovery files found in %s: %s', label, ', '.join(names))
        if any(path.is_symlink() for path in present):
            LOG.error('A recovery path is a symlink; inspect it manually')
        elif any(not path.is_file() for path in present):
            LOG.error('A recovery path is not a regular file; inspect it manually')
        elif paths[1].exists() and paths[3].exists():
            LOG.warning('A backup exists; data.pack may still contain the modded archive')
            if exe.is_file():
                if running: LOG.warning('Close the game before running --recover')
                elif unknown: LOG.warning('Game state cannot be confirmed; do not recover until it can be checked')
                else: LOG.info('Recommended action: run --recover')
            else:
                LOG.info('Recommended action: run --recover after confirming the game is closed')
        elif paths[1].exists():
            LOG.error('Backup exists without recovery state; --recover will refuse to guess. Preserve files and inspect manually.')
        else:
            LOG.info('Recommended action: run --recover to verify or clean the remaining recovery files')

    work = mod_dir(root)
    report = work / SESSION
    if report.is_symlink():
        LOG.error('Session report is a symlink: %s', report)
    elif report.is_file():
        try:
            info = json.loads(report.read_text(encoding='utf-8'))
            LOG.info('Last session: status=%s, started=%s, ended=%s, exit_code=%s', info.get('status', 'unknown'), info.get('started', 'unknown'), info.get('ended', 'unknown'), info.get('exit_code', 'unknown'))
        except (OSError, json.JSONDecodeError, AttributeError) as e:
            LOG.warning('Could not read the last session report: %s', e)

def show_runtime_status(root, pid=None):
    """Display statuses from the in-process game resource API without taking the launch lock."""
    folder = mod_dir(root)
    if folder.is_symlink(): raise ValueError(f'ModLoader directory must not be a symlink: {folder}')
    if not folder.is_dir(): raise FileNotFoundError(f'ModLoader data folder not found: {folder}')
    manifest = read_active_mods_manifest(folder / MANIFEST_NAME)
    if pid is not None:
        candidates = [resource_api_status_path(folder / RESOURCE_API_NAME, pid)]
    else:
        candidates = sorted(
            (path for path in folder.glob('resource-api.*.tsv')
             if re.fullmatch(r'resource-api\.\d+\.tsv', path.name)),
            key=lambda path: path.stat().st_mtime_ns if not path.is_symlink() else 0,
            reverse=True,
        )
    if not candidates:
        raise FileNotFoundError('No resource API status is available; start the game with ModLoader first')

    exe = root / 'dirttown.exe'
    running = set()
    unknown = set()
    if exe.is_file():
        try:
            active, uncertain = matching_process_state(exe)
            running.update(active)
            unknown.update(uncertain)
        except Exception as error:
            LOG.warning('Could not determine whether the game process is active: %s', error)

    found = 0
    errors = []
    for path in candidates:
        try:
            match = re.fullmatch(r'resource-api\.(\d+)\.tsv', path.name)
            if not match:
                raise ValueError('Unexpected resource API status filename')
            expected_pid = int(match.group(1))
            if pid is not None and expected_pid != pid:
                raise ValueError('Resource API status filename does not match the requested PID')
            status = read_resource_api_status(
                path, session_id=manifest['session_id'], pid=expected_pid,
                expected_archive_hash=manifest['archive_sha256'],
                expected_mods=manifest['mods'], expected_resources=manifest['resources'],
                expected_overlay_mode=manifest['overlay_mode'], expected_native_menu=manifest['native_menu'])
        except (OSError, ValueError) as error:
            errors.append(f'{path.name}: {error}')
            continue
        found += 1
        lifecycle = 'running' if status['pid'] in running else 'process state unknown' if status['pid'] in unknown else 'stale session'
        LOG.info('Resource API: pid=%d (%s) state=%s parser_hook=%s parser_errors=%d session=%s mod_resource_calls=%d total_hook_calls=%d archive_sha256=%s game_sha256=%s',
                 status['pid'], lifecycle, status['state'], status['parser_hook_state'],
                 sum(row['occurrences'] for row in status['parser_errors']),
                 status['session_id'], status['mod_resource_calls'], status['hook_calls'],
                 status['archive_sha256'], status['game_sha256'] or 'unavailable')
        summary = status['summary']
        if status['native_menu']:
            LOG.info('Native menu: action=%(action)s state=%(state)s presses=%(presses)d', status['native_menu'])
        LOG.info('Resource totals: read_ok=%d errors=%d not_accessed=%d total=%d',
                 summary['read_ok'], summary['errors'], summary['not_accessed'], summary['total'])
        for mod in status['mods']:
            LOG.info('Mod %s [%s]: archive_verified_overrides=%d read_ok=%d errors=%d not_accessed=%d',
                     mod['name'], mod['id'], mod['overrides'], mod['read_ok'], mod['errors'], mod['not_accessed'])
        for resource in status['resources']:
            LOG.info('Resource %s [%s]: state=%s attempts=%d successes=%d failures=%d sha256=%s',
                     resource['path'], resource['mod'], resource['state'], resource['attempts'],
                     resource['successes'], resource['failures'], resource['sha256'])
            for error in resource['parser_errors']:
                LOG.error('Parser diagnostic: %s [%s] occurrences=%d: %s', resource['path'],
                          resource['mod'], error['occurrences'], error['message'])
    for error in errors:
        LOG.error('Invalid resource API status: %s', error)
    if not found:
        raise RuntimeError('No valid resource API status was found')
    return 0

def _latest_report_path(root, create=False):
    folder = root / MOD_DIR / REPORT_DIR
    if (root / MOD_DIR).is_symlink() or folder.is_symlink():
        raise ValueError('ModLoader report directories must not be symlinks')
    if folder.exists() and not folder.is_dir(): raise ValueError(f'Report path must be a directory: {folder}')
    if create: folder.mkdir(parents=True, exist_ok=True)
    return folder / REPORT_NAME

def _read_cached_mod_report(root):
    path = _latest_report_path(root)
    if path.is_symlink(): raise ValueError(f'Report must not be a symlink: {path}')
    if not path.is_file():
        raise FileNotFoundError('No current or saved mod report exists; start a game session with ModLoader first')
    if path.stat().st_size > 16 * 1024 * 1024: raise ValueError('Saved mod report exceeds 16 MiB')
    report = json.loads(path.read_text(encoding='utf-8'))
    if not isinstance(report, dict) or report.get('schema_version') != 1 or not isinstance(report.get('mods'), list):
        raise ValueError('Saved mod report has an unsupported or invalid format')
    return report

def collect_mod_report(root, pid=None):
    """Combine activation, hook-handshake, and per-resource runtime evidence."""
    folder = root / MOD_DIR
    manifest_path = folder / MANIFEST_NAME
    if folder.is_symlink(): raise ValueError('modloader directory must not be a symlink')
    if manifest_path.is_symlink(): raise ValueError(f'Active mod manifest must not be a symlink: {manifest_path}')
    if not manifest_path.is_file():
        if pid is not None:
            raise FileNotFoundError('No active session manifest; --pid can only select a current session')
        return _read_cached_mod_report(root)

    manifest = read_active_mods_manifest(manifest_path)
    pids = {pid} if pid is not None else set()
    if pid is None:
        for path in folder.glob('resource-api.*.tsv'):
            match = re.fullmatch(r'resource-api\.(\d+)\.tsv', path.name)
            if match: pids.add(int(match.group(1)))
        for path in folder.glob('hook-status.*.tsv'):
            match = re.fullmatch(r'hook-status\.(\d+)\.tsv', path.name)
            if match: pids.add(int(match.group(1)))

    process_rows, valid_statuses, warnings = [], [], []
    for current_pid in sorted(pids):
        ready_path = folder / f'hook-status.{current_pid}.tsv'
        ready = hook_ready(ready_path, manifest['session_id'], current_pid)
        handshake = {}
        if ready:
            try:
                lines = ready_path.read_text(encoding='ascii').splitlines()
                handshake = dict(line.split('\t', 1) for line in lines[1:] if '\t' in line)
            except (OSError, UnicodeError, ValueError):
                handshake = {}
        api_path = resource_api_status_path(folder / RESOURCE_API_NAME, current_pid)
        status = None
        if api_path.is_file() or api_path.is_symlink():
            try:
                status = read_resource_api_status(
                    api_path, session_id=manifest['session_id'], pid=current_pid,
                    expected_archive_hash=manifest['archive_sha256'],
                    expected_mods=manifest['mods'], expected_resources=manifest['resources'],
                    expected_overlay_mode=manifest['overlay_mode'], expected_native_menu=manifest['native_menu'])
                valid_statuses.append(status)
            except (OSError, ValueError) as error:
                warnings.append(f'{api_path.name}: {error}')
        process_rows.append({
            'pid': current_pid,
            'hook_ready': ready,
            'hook_state': handshake.get('STATE', 'NOT_READY'),
            'resource_api_state': status['state'] if status else 'NOT_AVAILABLE',
            'parser_hook_state': status['parser_hook_state'] if status else 'NOT_MONITORED',
            'resource_api_available': status is not None,
            'native_menu': status['native_menu'] if status else None,
        })

    active_statuses = [status for status in valid_statuses if status['state'] == 'ACTIVE']
    parser_hook_active = any(status['parser_hook_state'] == 'ACTIVE' for status in valid_statuses)
    resource_counts = {}
    parser_diagnostics = {}
    api_events = []
    events_dropped = 0
    for status in active_statuses:
        for resource in status['resources']:
            counts = resource_counts.setdefault(resource['path'].casefold(), {
                'attempts': 0, 'successes': 0, 'failures': 0,
            })
            counts['attempts'] += resource['attempts']
            counts['successes'] += resource['successes']
            counts['failures'] += resource['failures']
        for event in status['parser_errors']:
            key = (event['path'].casefold(), event['message'])
            parser_diagnostics.setdefault(key, {
                'path': event['path'], 'mod_id': event['mod_id'], 'mod': event['mod'],
                'message': event['message'], 'occurrences': 0,
            })['occurrences'] += event['occurrences']
        api_events.extend({'pid': status['pid'], **event} for event in status.get('events', []))
        events_dropped += status.get('events_dropped', 0)

    archive_matches = None
    archive_path = root / 'data.pack'
    try:
        if archive_path.is_symlink(): raise ValueError('data.pack is a symlink')
        if archive_path.is_file(): archive_matches = digest(archive_path) == manifest['archive_sha256']
    except (OSError, ValueError) as error:
        warnings.append(f'Could not verify current data.pack: {error}')

    hook_is_ready = any(row['hook_ready'] for row in process_rows)
    resource_api_state = 'ACTIVE' if active_statuses else next(
        (status['state'] for status in reversed(valid_statuses)), 'NOT_AVAILABLE')
    mods_report = []
    for name, mod_id in sorted(manifest['mods'].items(), key=lambda item: item[0].casefold()):
        resources = []
        for path, (owner, resource_mod_id, sha256) in sorted(
                manifest['resources'].items(), key=lambda item: item[0].casefold()):
            if owner != name or resource_mod_id.casefold() != mod_id.casefold(): continue
            errors_for_resource = [
                {'message': event['message'], 'occurrences': event['occurrences']}
                for event in parser_diagnostics.values() if event['path'].casefold() == path.casefold()
            ]
            counts = resource_counts.get(path.casefold())
            if counts is None:
                read_state = 'NOT_ACCESSED' if active_statuses else 'NOT_AVAILABLE'
                attempts = successes = failures = 0
            else:
                attempts, successes, failures = counts['attempts'], counts['successes'], counts['failures']
                read_state = ('NOT_ACCESSED' if attempts == 0 else
                              'READ_OK_WITH_ERRORS' if successes and failures else
                              'READ_OK' if successes else 'READ_ERROR')
            resources.append({
                'path': path,
                'sha256': sha256,
                'source_file': manifest['source_paths'].get(path),
                'active_source': 'MOD_FILE' if manifest['overlay_mode'] == 'DYNAMIC' else 'DATA_PACK',
                'archive_verified_at_activation': manifest['overlay_mode'] == 'ARCHIVE',
                'archive_presence_now': ('NOT_PACKED' if manifest['overlay_mode'] == 'DYNAMIC' else
                                         'VERIFIED_PRESENT' if archive_matches is True else
                                         'NOT_VERIFIED' if archive_matches is False else 'UNKNOWN'),
                'read_state': read_state,
                'attempts': attempts,
                'successes': successes,
                'failures': failures,
                'parser_state': ('ERROR_REPORTED' if errors_for_resource else
                                 'NO_ERROR_REPORTED' if parser_hook_active else 'NOT_MONITORED'),
                'parser_errors': errors_for_resource,
            })
        mods_report.append({
            'name': name,
            'id': mod_id,
            'active_overrides': len(resources),
            'archive_verified_overrides': (len(resources) if manifest['overlay_mode'] == 'ARCHIVE' else 0),
            'archive_presence_now': ('NOT_PACKED' if manifest['overlay_mode'] == 'DYNAMIC' else
                                     'VERIFIED_PRESENT' if archive_matches is True else
                                     'NOT_VERIFIED' if archive_matches is False else 'UNKNOWN'),
            'hook_ready': hook_is_ready,
            'parser_errors': sum(event['occurrences'] for resource in resources
                                 for event in resource['parser_errors']),
            'resources': resources,
        })

    load_order_report = []
    conflicts_report = []
    if manifest.get('catalog'):
        winner_by_path = {}
        conflict_by_path = {}
        for rank, entry in enumerate(manifest['catalog'], start=1):
            load_order_report.append({
                'rank': rank,
                'name': entry['name'],
                'id': entry['id'],
                'enabled': entry['enabled'],
                'in_profile': entry['in_profile'],
                'priority': entry['priority'],
                'total_files': entry['total_files'],
                'active_overrides': entry['overrides'],
                'validation_error': entry.get('validation_error', ''),
            })
            if not entry['enabled'] or not entry['in_profile'] or entry.get('validation_error'):
                continue
            for rel in entry.get('files', ()):
                key = rel.casefold()
                if key not in winner_by_path:
                    winner_by_path[key] = entry['name']
                else:
                    conflict = conflict_by_path.get(key)
                    if conflict is None:
                        conflict = {'resource': rel, 'winner': winner_by_path[key], 'losers': [entry['name']]}
                        conflict_by_path[key] = conflict
                        conflicts_report.append(conflict)
                    else:
                        conflict['losers'].append(entry['name'])
    load_order_source = 'modloader/load-order.toml' if (folder / LOAD_ORDER_FILE).is_file() else 'mod.toml defaults'

    return {
        'schema_version': 1,
        'generated_at_utc': datetime.now(timezone.utc).isoformat(timespec='seconds').replace('+00:00', 'Z'),
        'session': {
            'session_id': manifest['session_id'],
            'overlay_mode': manifest['overlay_mode'],
            'profile': manifest.get('profile'),
            'load_order_source': load_order_source,
            'archive_sha256': manifest['archive_sha256'],
            'archive_matches_current': archive_matches,
            'hook_ready': hook_is_ready,
            'resource_api_state': resource_api_state,
            'parser_hook_state': ('ACTIVE' if parser_hook_active else
                                  next((status['parser_hook_state'] for status in reversed(valid_statuses)),
                                       'NOT_MONITORED')),
            'processes': process_rows,
            'events_dropped': events_dropped,
            'events': sorted(api_events, key=lambda event: (event['elapsed_ms'], event['pid'], event['sequence']))[-512:],
        },
        'coverage': {
            'overlay': ('reads and hash-checks source files in the game resource-open hook' if
                        manifest['overlay_mode'] == 'DYNAMIC' else
                        'verified archive at activation; current file compared with the session archive hash'),
            'resource_read': 'observes the game resource-open function after hook injection; READ_OK does not prove parser acceptance or gameplay effect',
            'parser_errors': ('captures matching fatal formatted messages after injection; paths must exactly identify a tracked resource'
                              if parser_hook_active else 'NOT_MONITORED'),
        },
        'load_order': load_order_report,
        'conflicts': conflicts_report,
        'mods': mods_report,
        'warnings': warnings,
    }

def _write_mod_report(root, report, output_path=None):
    latest = _latest_report_path(root, create=True)
    encoded = (json.dumps(report, indent=2, ensure_ascii=False) + '\n').encode('utf-8')
    _atomic_write(latest, encoded)
    if output_path:
        destination = Path(output_path).expanduser()
        if not destination.is_absolute(): destination = root / destination
        destination.parent.mkdir(parents=True, exist_ok=True)
        if destination.resolve() != latest.resolve(): _atomic_write(destination, encoded)
    return latest

def show_mod_report(root, pid=None, output_path=None):
    report = collect_mod_report(root, pid)
    latest = _write_mod_report(root, report, output_path)
    session = report.get('session', {})
    LOG.info('Mod report: session=%s overlay_mode=%s hook_ready=%s resource_api=%s archive=%s',
             session.get('session_id', 'saved'), session.get('overlay_mode', 'ARCHIVE'),
             session.get('hook_ready', False),
             session.get('resource_api_state', 'unknown'),
             'verified present' if session.get('archive_matches_current') is True else
             'not verified as current' if session.get('archive_matches_current') is False else 'unknown')
    for process in session.get('processes', []):
        LOG.info('Process %d: hook=%s resource_api=%s', process['pid'],
                 'READY' if process['hook_ready'] else 'NOT READY', process['resource_api_state'])
        if process.get('native_menu'):
            LOG.info('Native menu: action=%(action)s state=%(state)s presses=%(presses)d', process['native_menu'])
    for mod in report.get('mods', []):
        LOG.info('Mod %s [%s]: %d active overrides (%d archive-verified) | hook=%s | archive=%s',
                 mod['name'], mod['id'], mod.get('active_overrides', mod['archive_verified_overrides']),
                 mod['archive_verified_overrides'],
                 'READY' if mod['hook_ready'] else 'NOT READY', mod['archive_presence_now'])
        for resource in mod.get('resources', []):
            LOG.info('  %s | archive=%s | resource=%s (%d attempts, %d errors) | parser=%s (%d reported)',
                     resource['path'], resource['archive_presence_now'], resource['read_state'],
                     resource['attempts'], resource['failures'], resource['parser_state'],
                     sum(event['occurrences'] for event in resource['parser_errors']))
            for error in resource['parser_errors']:
                LOG.error('    Parser error: %s', error['message'])
    for warning in report.get('warnings', []): LOG.warning('Report warning: %s', warning)
    if report.get('load_order'):
        LOG.info('Load order (%s | profile=%s):',
                 session.get('load_order_source', 'mod.toml defaults'),
                 session.get('profile') or 'all mods')
        for item in report['load_order']:
            state_label = ('disabled' if not item['enabled'] else
                           'not in profile' if not item['in_profile'] else 'active')
            err_suffix = f' | INVALID: {item["validation_error"]}' if item.get('validation_error') else ''
            LOG.info('  #%d %s [%s] | %s | overrides=%d/%d%s',
                     item['rank'], item['name'], item['id'], state_label,
                     item['active_overrides'], item['total_files'], err_suffix)
    for conflict in report.get('conflicts', []):
        LOG.warning('Conflict winner: %s | %s loses to %s',
                    conflict['resource'], ', '.join(conflict['losers']), conflict['winner'])
    for event in session.get('events', []):
        message = ('Event seq=%d pid=%d type=%s result=%s source=%s mod=%s path=%s bytes=%d detail=%s' %
                   (event['sequence'], event['pid'], event['type'], event['result'], event['source'],
                    event['mod'], event['path'], event['bytes'], event['detail']))
        if event['type'] == 'PARSER_ERROR' or event['result'] in {'READ_ERROR', 'FALLBACK'}:
            LOG.error('%s', message)
        else:
            LOG.info('%s', message)
    LOG.info('JSON report saved: %s', latest)
    if output_path: LOG.info('JSON report exported: %s', Path(output_path).expanduser().resolve())
    return 0

def accept_game_update(root):
    ensure_game_stopped(root)
    if has_recovery_artifacts(root): raise RuntimeError('Recover the previous session before accepting a data.pack change')
    archive_check(root / 'data.pack')
    current = archive_fingerprint(root)
    save_archive_baseline(root, current)
    LOG.info('Accepted current data.pack fingerprint as the new baseline (%s)', current['sha256'][:12])

def ensure_game_stopped(root):
    exe = root / 'dirttown.exe'
    if not exe.is_file():
        return
    running, unknown = matching_process_state(exe)
    if running:
        raise RuntimeError(f'Dirt Town is already running from this folder (PID {", ".join(map(str, running))}); close it first')
    if unknown:
        raise RuntimeError(f'Cannot confirm whether Dirt Town is running (PID {", ".join(map(str, unknown))}); refusing to modify data.pack')

def find_steam_app_id(root, override=None):
    if override is not None:
        return str(override)
    steamapps = root.parent.parent
    for manifest in steamapps.glob('appmanifest_*.acf'):
        try:
            content = manifest.read_text(encoding='utf-8-sig')
        except OSError:
            continue
        install = re.search(r'^\s*"installdir"\s*"([^"]+)"', content, re.MULTILINE)
        appid = re.search(r'^\s*"appid"\s*"([0-9]+)"', content, re.MULTILINE)
        if install and appid and install.group(1).casefold() == root.name.casefold():
            return appid.group(1)
    raise RuntimeError(f'Steam app manifest not found for {root}; use --steam-appid to specify it')

def start_steam(app_id):
    if os.name != 'nt':
        raise RuntimeError('Steam URI launching is supported on Windows only')
    os.startfile(f'steam://run/{app_id}')

def _prepare_mod_list_hook(root, exe, overlay, startup_timeout, log_path,
                           session_id, mod_ids, file_hashes, archive_hash,
                           overlay_mode='ARCHIVE', required=False, native_menu=True,
                           catalog=None, profile_name=None, available_profiles=None):
    if required and not log_path:
        raise RuntimeError('The in-game API requires a writable ModLoader log path')
    if required:
        dll = root / MOD_DIR / HOOK_DLL
        if dll.is_symlink() or not dll.is_file():
            raise FileNotFoundError(f'The in-game API requires the hook DLL: {dll}')
    manifest = None
    if log_path:
        try:
            manifest = write_active_mods(
                root, overlay, log_path, session_id=session_id,
                mod_ids=mod_ids, file_hashes=file_hashes, archive_hash=archive_hash,
                overlay_mode=overlay_mode, native_menu=native_menu,
                catalog=catalog if native_menu else None,
                profile_name=profile_name if native_menu else None,
                available_profiles=available_profiles if native_menu else None)
        except (OSError, RuntimeError, ValueError) as error:
            if required: raise
            LOG.warning('In-game mod list unavailable; could not prepare its session data: %s', error)
    if required and manifest is None:
        raise RuntimeError('The in-game API session manifest could not be created')
    watcher = None
    if manifest is not None:
        try:
            watcher = start_hook_watcher(
                root, exe, manifest, startup_timeout, overlay,
                manifest.parent / RESOURCE_API_NAME, session_id=session_id,
                mod_ids=mod_ids, file_hashes=file_hashes, archive_hash=archive_hash,
                overlay_mode=overlay_mode, native_menu=native_menu)
        except Exception as error:
            if required: raise
            LOG.warning('In-game mod list hook could not be started: %s', error)
    if required and watcher is None:
        raise RuntimeError('The in-game API watcher could not be started')
    return manifest, watcher


def _consume_pending_mod_config(root, manifest, session_id):
    """Apply pending load-order edits written by the in-game MODS panel and return transition info."""
    empty = {'applied': False, 'restart': False, 'overlay_mode': None, 'profile': None, 'previous_bytes': None}
    if manifest is None or not session_id:
        return empty
    pending = find_pending_mod_config(manifest.parent, session_id)
    if pending is None:
        return empty
    previous_bytes = _snapshot_load_order_bytes(root)
    mods_folder = root / 'mods'
    installed = {}
    if mods_folder.is_dir() and not mods_folder.is_symlink():
        for path in sorted(mods_folder.iterdir()):
            if path.is_dir() and not path.is_symlink():
                installed[path.name.casefold()] = path.name
    resolved = []
    seen = set()
    for entry in pending['mods']:
        key = entry['name'].casefold()
        canonical = installed.get(key)
        if canonical is None or key in seen:
            continue
        seen.add(key)
        resolved.append({'name': canonical, 'enabled': bool(entry['enabled'])})
    # Preserve any mod folder added to mods/ while the game was running.
    for key, canonical in installed.items():
        if key not in seen:
            manifest_file = mods_folder / canonical / 'mod.toml'
            default_enabled = True
            if manifest_file.is_file() and not manifest_file.is_symlink():
                try:
                    cfg = tomllib.loads(manifest_file.read_text(encoding='utf-8-sig')).get('mod', {})
                    if isinstance(cfg, dict) and type(cfg.get('enabled')) is bool:
                        default_enabled = cfg['enabled']
                except (OSError, ValueError):
                    pass
            resolved.append({'name': canonical, 'enabled': default_enabled})
    saved_profile = pending['profile'] if pending.get('profile') is not None else _UNSET
    saved_path = save_load_order(
        root, resolved, overlay_mode=pending.get('overlay_mode'), active_profile=saved_profile)
    LOG.info('Saved in-game mod load order (%d mods, action=%s%s%s): %s',
             len(resolved), pending['action'],
             f', mode={pending["overlay_mode"]}' if pending.get('overlay_mode') else '',
             f', profile={pending["profile"] or "all"}' if pending.get('profile') is not None else '',
             saved_path)
    return {
        'applied': True,
        'restart': pending['action'] == 'APPLY_AND_RESTART',
        'overlay_mode': pending.get('overlay_mode'),
        'profile': pending.get('profile'),
        'previous_bytes': previous_bytes,
    }


def _can_use_dynamic_overlay(root):
    exe = root / 'dirttown.exe'
    dll = root / MOD_DIR / HOOK_DLL
    if exe.is_symlink() or not exe.is_file() or dll.is_symlink() or not dll.is_file():
        return False
    try:
        return digest(exe) == SUPPORTED_HOOK_GAME_SHA256
    except OSError:
        return False


def _resolve_default_overlay_mode(root, explicit_mode=None):
    if explicit_mode in {'ARCHIVE', 'DYNAMIC'}:
        return explicit_mode
    saved_mode = None
    try:
        cfg = read_load_order_config(root)
        if cfg is not None:
            saved_mode = cfg.get('overlay_mode')
    except (OSError, ValueError):
        saved_mode = None
    if saved_mode == 'ARCHIVE':
        return 'ARCHIVE'
    if _can_use_dynamic_overlay(root):
        return 'DYNAMIC'
    if saved_mode == 'DYNAMIC':
        LOG.warning('Saved DYNAMIC overlay mode is unavailable on this game build or missing hook DLL; falling back to ARCHIVE mode')
    return 'ARCHIVE'


def _finish_mod_list_hook(manifest):
    if manifest is None:
        return
    try:
        remove_active_mods(manifest)
    except (OSError, RuntimeError, ValueError) as error:
        LOG.warning('Could not remove in-game mod list session data: %s', error)

def _save_final_mod_report(root, manifest):
    if manifest is None: return
    try:
        report = collect_mod_report(root)
        path = _write_mod_report(root, report)
        LOG.info('Saved final mod report: %s', path)
    except Exception as error:
        LOG.warning('Could not save the final mod report: %s', error)


def _launch_archive_once(root, interval, heartbeat, startup_timeout,
                         app_id, profile, log_path, native_menu):
    original, backup, staged, state = recovery_paths(root)
    exe = root / 'dirttown.exe'
    if not exe.is_file(): raise FileNotFoundError(exe)
    ensure_game_stopped(root)
    if has_recovery_artifacts(root):
        raise RuntimeError('Previous session artifacts found. Close game, then run --recover')
    original_stamp = stamp(original)
    original_fp = archive_fingerprint(root)
    warn_archive_baseline(root, initialize=True, current=original_fp)
    with original.open('rb') as f:
        overlay, mod_ids, catalog = mods(root, {r[0] for r in entries(f)}, profile, include_catalog=True)
    available_profiles = _load_available_profiles(root) if native_menu else None
    initial = snapshot(root)
    session_id = uuid.uuid4().hex
    transition = {'applied': False, 'restart': False, 'overlay_mode': None, 'profile': None, 'previous_bytes': None}
    if not overlay:
        LOG.warning('No active overrides; starting vanilla game through Steam (AppID %s)', app_id)
        ensure_game_stopped(root)
        vanilla_hash = original_fp['sha256'] if stamp(original) == original_stamp else digest(original)
        manifest, hook_watcher = _prepare_mod_list_hook(
            root, exe, overlay, startup_timeout, log_path, session_id, mod_ids, {}, vanilla_hash,
            native_menu=native_menu, catalog=catalog, profile_name=profile,
            available_profiles=available_profiles)
        launch_attempted = False
        supervision_completed = False
        result = 1
        try:
            launch_attempted = True
            start_steam(app_id)
            result = supervise(None, root, initial, interval, heartbeat,
                               game_executable=exe, startup_timeout=startup_timeout)
            supervision_completed = True
        finally:
            if hook_watcher:
                hook_watcher.stop()
            if not launch_attempted or supervision_completed:
                if supervision_completed:
                    _save_final_mod_report(root, manifest)
                    try:
                        transition = _consume_pending_mod_config(root, manifest, session_id)
                    except Exception as error:
                        LOG.warning('Could not apply pending in-game mod configuration: %s', error)
                _finish_mod_list_hook(manifest)
        if not (supervision_completed and result == 0):
            transition['restart'] = False
        return result, transition
    build(root, staged, overlay)
    file_hashes = archive_resource_hashes(staged, overlay)
    archive_hash = digest(staged)
    for relative, file_hash in sorted(file_hashes.items()):
        owner, _source = overlay[relative]
        LOG.info('Prepared resource identity: %s (mod=%s id=%s sha256=%s)',
                 relative, owner, mod_ids[owner], file_hash)
    # Building can take time; close the race with a game started during that work.
    ensure_game_stopped(root)
    original_hash = original_fp['sha256'] if stamp(original) == original_stamp else digest(original)
    info = {'original': original_hash, 'staged': archive_hash}
    with state.open('x') as f:
        json.dump(info, f); f.flush(); os.fsync(f.fileno())
    os.rename(original, backup)
    launch_attempted = False
    supervision_completed = False
    manifest = None
    hook_watcher = None
    result = 1
    try:
        os.replace(staged, original)
        activated_hashes = verify_activated_archive(original, archive_hash, file_hashes)
        for relative, file_hash in sorted(activated_hashes.items()):
            owner, _source = overlay[relative]
            LOG.info('Activated resource verified: %s (mod=%s id=%s sha256=%s)',
                     relative, owner, mod_ids[owner], file_hash)
        LOG.info('Activated data.pack verified: sha256=%s (%d mod resources)',
                 archive_hash, len(activated_hashes))
        LOG.info('Mod archive activated; requesting Steam launch (AppID %s)', app_id)
        manifest, hook_watcher = _prepare_mod_list_hook(
            root, exe, overlay, startup_timeout, log_path, session_id,
            mod_ids, file_hashes, archive_hash, native_menu=native_menu,
            catalog=catalog, profile_name=profile, available_profiles=available_profiles)
        # Once ShellExecute is entered, an exception does not prove Steam did not start the game.
        launch_attempted = True
        start_steam(app_id)
        result = supervise(None, root, initial, interval, heartbeat, game_executable=exe, startup_timeout=startup_timeout)
        supervision_completed = True
    finally:
        if hook_watcher:
            hook_watcher.stop()
        if not launch_attempted or supervision_completed:
            if supervision_completed: _save_final_mod_report(root, manifest)
            recover(root)
            if supervision_completed:
                try:
                    transition = _consume_pending_mod_config(root, manifest, session_id)
                except Exception as error:
                    LOG.warning('Could not apply pending in-game mod configuration: %s', error)
            _finish_mod_list_hook(manifest)
        else:
            LOG.warning('Steam game may still be running. Backup preserved. Close the game before --recover.')
    if not (supervision_completed and result == 0):
        transition['restart'] = False
    return result, transition


def _run_session_loop(root, initial_mode, interval, heartbeat, startup_timeout,
                      app_id, profile, log_path, native_menu, restart_delay):
    exe = root / 'dirttown.exe'
    if not exe.is_file(): raise FileNotFoundError(exe)
    app_id = find_steam_app_id(root, app_id)
    current_mode = initial_mode
    current_profile = profile
    rollback_state = None  # (previous_bytes, previous_mode, previous_profile) when restarting
    verified_archive_cache = None  # (stamp, fingerprint) reused across fast DYNAMIC restarts
    while True:
        try:
            if current_mode == 'DYNAMIC':
                result, transition = _launch_dynamic_once(
                    root, interval, heartbeat, startup_timeout, app_id, current_profile,
                    log_path, native_menu, verified_archive=verified_archive_cache)
                if transition.get('verified_archive') is not None:
                    verified_archive_cache = transition['verified_archive']
            else:
                result, transition = _launch_archive_once(
                    root, interval, heartbeat, startup_timeout, app_id, current_profile,
                    log_path, native_menu)
                verified_archive_cache = None
        except Exception as error:
            if rollback_state is not None:
                prev_bytes, prev_mode, prev_profile = rollback_state
                LOG.error('Relaunch validation failed (%s); restoring previous load-order.toml', error)
                try:
                    _restore_load_order_bytes(root, prev_bytes)
                except Exception as restore_error:
                    LOG.error('Could not restore previous load-order.toml: %s', restore_error)
                current_mode = prev_mode
                current_profile = prev_profile
                return 1
            raise
        rollback_state = None
        if not transition.get('restart'):
            return result
        next_mode = transition.get('overlay_mode') or current_mode
        if next_mode == 'DYNAMIC' and not (root / MOD_DIR / HOOK_DLL).is_file():
            LOG.warning('Cannot switch to DYNAMIC overlay because hook DLL is missing; keeping ARCHIVE mode')
            next_mode = 'ARCHIVE'
        next_profile = current_profile
        if transition.get('profile') is not None:
            next_profile = transition['profile'] or None
        rollback_state = (transition.get('previous_bytes'), current_mode, current_profile)
        current_mode = next_mode
        current_profile = next_profile
        LOG.info('Applying updated mod load order (mode=%s, profile=%s) and restarting Dirt Town...',
                 current_mode, current_profile or 'default')
        if restart_delay > 0:
            time.sleep(restart_delay)


def launch(root, interval=2, heartbeat=30, startup_timeout=DEFAULT_STARTUP_TIMEOUT,
           app_id=None, profile=None, log_path=None, native_menu=True,
           restart_delay=DEFAULT_RESTART_DELAY):
    return _run_session_loop(
        root, 'ARCHIVE', interval, heartbeat, startup_timeout,
        app_id, profile, log_path, native_menu, restart_delay)


def _dynamic_overlay_hashes(root, overlay):
    mods_root = root / 'mods'
    if mods_root.is_symlink() or not mods_root.is_dir():
        raise ValueError('Dynamic overlays require a regular mods directory')
    resolved_root = mods_root.resolve(strict=True)
    hashes = {}
    for relative, (_owner, source) in overlay.items():
        source = Path(source)
        if source.is_symlink() or not source.is_file():
            raise ValueError(f'Dynamic override source must be a regular file: {source}')
        resolved_source = source.resolve(strict=True)
        try:
            resolved_source.relative_to(resolved_root)
        except ValueError as error:
            raise ValueError(f'Dynamic override source must stay inside {resolved_root}: {source}') from error
        before = resolved_source.stat()
        file_hash = digest(resolved_source)
        after = resolved_source.stat()
        if (before.st_size, before.st_mtime_ns, before.st_ino) != (
                after.st_size, after.st_mtime_ns, after.st_ino):
            raise RuntimeError(f'Dynamic override source changed while hashing: {resolved_source}')
        hashes[relative] = file_hash
    return hashes


def _launch_dynamic_once(root, interval, heartbeat, startup_timeout,
                         app_id, profile, log_path, native_menu, verified_archive=None):
    exe = root / 'dirttown.exe'
    archive = root / 'data.pack'
    if not exe.is_file(): raise FileNotFoundError(exe)
    ensure_game_stopped(root)
    if has_recovery_artifacts(root):
        raise RuntimeError('Previous archive session artifacts found. Run --recover before dynamic overlay')
    before_stamp = stamp(archive)
    if verified_archive is not None and verified_archive[0] == before_stamp:
        archive_before = verified_archive[1]
        LOG.info('Reusing verified data.pack (unchanged since previous session; sha256=%s)',
                 archive_before['sha256'][:12])
    else:
        archive_check(archive)
        before_stamp = stamp(archive)
        archive_before = archive_fingerprint(root)
        warn_archive_baseline(root, initialize=True, current=archive_before)
    with archive.open('rb') as stream:
        overlay, mod_ids, catalog = mods(root, {record[0] for record in entries(stream)}, profile,
                                         include_catalog=True)
    available_profiles = _load_available_profiles(root) if native_menu else None
    file_hashes = _dynamic_overlay_hashes(root, overlay)
    archive_hash = archive_before['sha256']
    for relative, file_hash in sorted(file_hashes.items()):
        owner, _source = overlay[relative]
        LOG.info('Prepared dynamic resource: %s (mod=%s id=%s sha256=%s)',
                 relative, owner, mod_ids[owner], file_hash)

    initial = snapshot(root)
    session_id = uuid.uuid4().hex
    manifest = None
    hook_watcher = None
    launch_attempted = False
    supervision_completed = False
    transition = {'applied': False, 'restart': False, 'overlay_mode': None, 'profile': None, 'previous_bytes': None}
    result = 1
    try:
        ensure_game_stopped(root)
        if stamp(archive) != before_stamp and archive_fingerprint(root) != archive_before:
            raise RuntimeError('data.pack changed while preparing dynamic overlay; launch was cancelled')
        manifest, hook_watcher = _prepare_mod_list_hook(
            root, exe, overlay, startup_timeout, log_path, session_id,
            mod_ids, file_hashes, archive_hash, overlay_mode='DYNAMIC', required=True,
            native_menu=native_menu, catalog=catalog, profile_name=profile,
            available_profiles=available_profiles)
        if _dynamic_overlay_hashes(root, overlay) != file_hashes:
            raise RuntimeError('A mod source changed after activation; launch was cancelled')
        if stamp(archive) != before_stamp and archive_fingerprint(root) != archive_before:
            raise RuntimeError('data.pack changed before Steam launch; dynamic overlay was cancelled')
        LOG.info('Dynamic overlay active: %d resources; data.pack sha256 remains %s',
                 len(overlay), archive_hash[:12])
        launch_attempted = True
        start_steam(app_id)
        result = supervise(None, root, initial, interval, heartbeat,
                           game_executable=exe, startup_timeout=startup_timeout)
        supervision_completed = True
    finally:
        if hook_watcher:
            hook_watcher.stop()
        if supervision_completed:
            _save_final_mod_report(root, manifest)
            try:
                transition = _consume_pending_mod_config(root, manifest, session_id)
            except Exception as error:
                LOG.warning('Could not apply pending in-game mod configuration: %s', error)
            _finish_mod_list_hook(manifest)
        elif not launch_attempted:
            _finish_mod_list_hook(manifest)
        elif manifest is not None:
            try:
                running, unknown = matching_process_state(exe)
            except Exception:
                running, unknown = [], [0]
            if running or unknown:
                LOG.warning('Game launch outcome is uncertain; dynamic overlay manifest was preserved for live diagnostics.')
            else:
                _save_final_mod_report(root, manifest)
                _finish_mod_list_hook(manifest)
    transition['verified_archive'] = (before_stamp, archive_before)
    if not (supervision_completed and result == 0):
        transition['restart'] = False
    return result, transition


def launch_dynamic(root, interval=2, heartbeat=30, startup_timeout=DEFAULT_STARTUP_TIMEOUT,
                   app_id=None, profile=None, log_path=None, native_menu=True,
                   restart_delay=DEFAULT_RESTART_DELAY):
    """Run mods through the resource hook while leaving the game's data.pack untouched."""
    return _run_session_loop(
        root, 'DYNAMIC', interval, heartbeat, startup_timeout,
        app_id, profile, log_path, native_menu, restart_delay)

def archive_check(path, destination=None):
    with path.open('rb') as f:
        records = list(entries(f))
        seen = set()
        for name, flag, pos, plain, stored in records:
            validate(name)
            folded = name.casefold()
            if folded in seen:
                raise ValueError(f'Unsafe Windows path: {name}')
            seen.add(folded)
            toml_data = bytearray() if name.lower().endswith('.toml') else None
            target = None
            if destination is not None:
                target = destination / name
                target.parent.mkdir(parents=True, exist_ok=True)
                target = target.open('xb')
            try:
                for chunk in payload_chunks(f, flag, pos, plain, stored):
                    if target is not None: target.write(chunk)
                    if toml_data is not None: toml_data.extend(chunk)
            finally:
                if target is not None: target.close()
            if toml_data is not None: tomllib.loads(toml_data.decode('utf-8-sig'))
        LOG.info('Archive validated: %s (%d files)', path, len(records))

def unpack(root):
    dest = root / 'data'
    if dest.exists(): raise FileExistsError('data already exists; rename it before unpacking')
    with tempfile.TemporaryDirectory(dir=mod_dir(root), prefix='.unpack-') as temp:
        stage = Path(temp) / 'data'; stage.mkdir()
        archive_check(root / 'data.pack', stage)
        stage.rename(dest)
    LOG.info('Extracted to %s', dest)

def validate_data(root):
    source = root / 'data'
    if not source.is_dir() or source.is_symlink(): raise ValueError('Missing or invalid data directory')
    count = 0
    for path in source.rglob('*'):
        if path.is_symlink(): raise ValueError(f'Symlink: {path}')
        if path.is_file() and path != source / 'data.pack':
            validate(path.relative_to(source).as_posix()); count += 1
            if path.suffix.lower() == '.toml': tomllib.loads(path.read_text(encoding='utf-8-sig'))
    if not count: raise ValueError('Empty data directory')
    LOG.info('Data directory validated: %d files', count)

def pack_game_data(root, no_backup=False):
    ensure_game_stopped(root)
    source = root / 'data'
    output = root / 'data.pack'
    backup = root / 'data.old'
    validate_data(root)
    if output.is_symlink(): raise ValueError('Refusing to replace a symlink at data.pack')
    if backup.is_symlink() and not no_backup: raise ValueError('Refusing to replace a symlink at data.old')
    if output.exists() and backup.exists() and not no_backup:
        raise FileExistsError(f'{backup} already exists; move it aside or use --no-backup')

    backup_created = False
    with tempfile.TemporaryDirectory(dir=mod_dir(root), prefix='.pack-') as temp:
        temp = Path(temp)
        candidate = temp / 'data.pack'
        pack_directory(source, candidate, exclude={'data.pack'})
        archive_check(candidate)
        ensure_game_stopped(root)
        staged_backup = None
        if output.exists() and not no_backup:
            staged_backup = temp / 'data.old'
            shutil.copy2(output, staged_backup)
            if digest(staged_backup) != digest(output):
                raise RuntimeError('Backup verification failed; original data.pack was preserved')
        # Recheck after staging the optional backup, immediately before replacing the live archive.
        ensure_game_stopped(root)
        if staged_backup is not None:
            os.replace(staged_backup, backup)
            backup_created = True
        try:
            # This final guard is directly adjacent to replacing data.pack.
            ensure_game_stopped(root)
        except Exception:
            if backup_created and backup.exists():
                try:
                    if output.exists() and digest(backup) == digest(output):
                        backup.unlink()
                        backup_created = False
                except OSError as cleanup_error:
                    LOG.warning('Could not remove the unused data.old copy after aborting pack: %s', cleanup_error)
            raise
        os.replace(candidate, output)
    LOG.info('Packed and validated: %s', output)
    try:
        current = archive_fingerprint(root)
        save_archive_baseline(root, current)
        LOG.info('Updated the accepted data.pack fingerprint (%s)', current['sha256'][:12])
    except (OSError, RuntimeError, ValueError) as e:
        LOG.warning('Pack succeeded, but the game archive baseline could not be updated; run --accept-game-update before launching mods: %s', e)
    if backup_created:
        LOG.info('Previous data.pack saved as %s', backup)


def main():
    default = Path(sys.executable if getattr(sys, 'frozen', False) else __file__).resolve().parent
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--game-dir', type=Path, default=default)
    menu_group = p.add_mutually_exclusive_group()
    menu_group.add_argument('--native-menu', dest='native_menu', action='store_true', default=None,
                            help='Enable the native MODS button and in-game panel (enabled by default)')
    menu_group.add_argument('--no-native-menu', dest='native_menu', action='store_false',
                            help='Disable the native MODS button and in-game panel')
    g = p.add_mutually_exclusive_group()
    g.add_argument('--build-only', action='store_true')
    g.add_argument('--dynamic-overlay', action='store_true',
                   help='Force dynamic overlay mode from mods/ without replacing data.pack')
    g.add_argument('--archive-mode', action='store_true',
                   help='Force archive replacement mode instead of auto-selecting dynamic overlay')
    g.add_argument('--check-mods', action='store_true', help='Preview enabled mods, overrides, conflicts, and winners')
    g.add_argument('--recover', action='store_true')
    g.add_argument('--status', action='store_true', help='Show game, archive, session, and recovery status')
    g.add_argument('--runtime-status', action='store_true', help='Query live per-resource results from the in-process game API')
    g.add_argument('--mod-report', nargs='?', const='', metavar='PATH', help='Show and export the unified mod report as JSON (optional extra output path)')
    g.add_argument('--accept-game-update', action='store_true', help='Accept the current data.pack as the new game baseline')
    g.add_argument('--list-profiles', action='store_true', help='List mod profiles in modloader/profiles/')
    g.add_argument('--enable-mod', metavar='NAME', help='Enable a mod by updating its mod.toml')
    g.add_argument('--disable-mod', metavar='NAME', help='Disable a mod by updating its mod.toml')
    g.add_argument('--set-order', nargs='+', metavar='MOD', help='Set mod priority order in modloader/load-order.toml (highest priority first)')
    g.add_argument('--install-mod', metavar='ZIP', help='Safely validate and install a mod package from a ZIP file into mods/')
    g.add_argument('--create-profile', metavar='NAME', help='Create a named profile selecting the folders listed by --mods')
    g.add_argument('--create-mod', metavar='NAME', help='Create a mod folder by copying a resource from data.pack')
    g.add_argument('--unpack', action='store_true')
    g.add_argument('--pack', action='store_true')
    g.add_argument('--valid', '--vaild', dest='valid', action='store_true')
    p.add_argument('--resource', help='Exact data.pack resource path used with --create-mod')
    p.add_argument('--profile', help='Use modloader/profiles/NAME.toml for launch, --build-only, or --check-mods')
    p.add_argument('--mods', nargs='*', help='Mod folder names selected by --create-profile')
    p.add_argument('--force', action='store_true', help='Legacy flag; --pack now replaces the root data.pack by default')
    p.add_argument('--no-backup', action='store_true', help='Replace data.pack without saving the previous pack as data.old')
    p.add_argument('--no-pause', action='store_true', help='Legacy no-op; the loader now exits automatically')
    p.add_argument('--monitor-interval', type=float, default=2)
    p.add_argument('--heartbeat', type=float, default=30)
    p.add_argument('--startup-timeout', type=float, default=DEFAULT_STARTUP_TIMEOUT, help='Seconds to wait for Steam to start the game')
    p.add_argument('--steam-appid', type=int, help='Override AppID detection from the Steam app manifest')
    p.add_argument('--pid', type=int, help='Select a game process when used with --runtime-status or --mod-report')
    p.add_argument('--no-color', action='store_true', help='Disable ANSI colored CLI output')
    a = p.parse_args()
    maintenance = (a.status or a.runtime_status or a.mod_report is not None or a.recover or a.accept_game_update or
                   a.list_profiles or a.enable_mod is not None or a.disable_mod is not None or
                   a.set_order is not None or a.install_mod is not None or
                   a.create_profile is not None or a.create_mod is not None or a.unpack or a.pack or a.valid)
    if a.native_menu is not None and (maintenance or a.build_only or a.check_mods):
        p.error('--native-menu / --no-native-menu is a launch option')
    import math
    if not all(math.isfinite(v) and v >= 0.1 for v in (a.monitor_interval, a.heartbeat, a.startup_timeout)): p.error('Monitoring and startup times must be finite and >= 0.1 seconds')
    if a.steam_appid is not None and a.steam_appid <= 0: p.error('--steam-appid must be a positive integer')
    if a.no_backup and not a.pack: p.error('--no-backup can only be used with --pack')
    if a.create_mod and not a.resource: p.error('--create-mod requires --resource')
    if a.resource and not a.create_mod: p.error('--resource can only be used with --create-mod')
    if a.mods is not None and not a.create_profile: p.error('--mods can only be used with --create-profile')
    if a.create_profile and a.mods is None: p.error('--create-profile requires --mods (use --mods with no names for an empty profile)')
    if a.pid is not None and not (a.runtime_status or a.mod_report is not None): p.error('--pid can only be used with --runtime-status or --mod-report')
    if a.pid is not None and a.pid <= 0: p.error('--pid must be a positive integer')
    if a.profile and maintenance:
        p.error('--profile can only be used with normal launch, --build-only, or --check-mods')
    root = a.game_dir.resolve()
    if a.runtime_status or a.mod_report is not None:
        _configure_console_logging(no_color=a.no_color)
        try:
            if a.runtime_status: return show_runtime_status(root, a.pid)
            return show_mod_report(root, a.pid, a.mod_report or None)
        except Exception:
            LOG.exception('Could not read or export mod status')
            return 1
    _configure_console_logging(no_color=a.no_color)
    file_handler = None
    try:
        with lock(root):
            migrate_legacy_session(root)
            file_handler = setup_log_file(root)
            LOG.addHandler(file_handler)
            LOG.info('DirtTown ModLoader v%s | %s', VERSION, root)
            if a.status: show_status(root)
            elif a.recover: recover(root)
            elif a.accept_game_update: accept_game_update(root)
            elif a.list_profiles: list_profiles(root)
            elif a.enable_mod: set_mod_enabled(root, a.enable_mod, True)
            elif a.disable_mod: set_mod_enabled(root, a.disable_mod, False)
            elif a.set_order: set_load_order_cli(root, a.set_order)
            elif a.install_mod: install_mod_zip(root, a.install_mod)
            elif a.create_profile: create_profile(root, a.create_profile, a.mods)
            elif a.create_mod:
                if has_recovery_artifacts(root): raise RuntimeError('Recover the previous session before creating a mod')
                warn_archive_baseline(root, initialize=True)
                create_mod(root, a.create_mod, a.resource)
            elif a.check_mods:
                if has_recovery_artifacts(root): raise RuntimeError('Recover the previous session before checking mods')
                warn_archive_baseline(root, initialize=True)
                preview_mods(root, _resolve_default_profile(root, a.profile))
            elif a.unpack or a.pack or a.valid:
                if has_recovery_artifacts(root): raise RuntimeError('Recover previous session first')
                if a.unpack: unpack(root)
                elif a.pack:
                    if a.force: LOG.warning('--force is deprecated; --pack now replaces root data.pack by default')
                    pack_game_data(root, a.no_backup)
                else:
                    archive_check(root / 'data.pack')
                    if (root / 'data').is_dir():
                        validate_data(root)
                    warn_archive_baseline(root)
            elif a.build_only:
                if has_recovery_artifacts(root): raise RuntimeError('Recover previous session first')
                warn_archive_baseline(root, initialize=True)
                build(root, mod_dir(root) / 'data.modded.pack', profile=_resolve_default_profile(root, a.profile))
            else:
                explicit_mode = 'DYNAMIC' if a.dynamic_overlay else ('ARCHIVE' if a.archive_mode else None)
                selected_mode = _resolve_default_overlay_mode(root, explicit_mode)
                effective_profile = _resolve_default_profile(root, a.profile)
                launcher = launch_dynamic if selected_mode == 'DYNAMIC' else launch
                use_native_menu = True if a.native_menu is None else a.native_menu
                return launcher(root, a.monitor_interval, a.heartbeat, a.startup_timeout,
                                a.steam_appid, effective_profile,
                                file_handler.baseFilename if file_handler else None,
                                native_menu=use_native_menu)
        return 0
    except KeyboardInterrupt:
        LOG.warning('Interrupted'); return 130
    except Exception:
        LOG.exception('ModLoader failed'); return 1
    finally:
        if file_handler is not None:
            LOG.removeHandler(file_handler)
            file_handler.close()
if __name__ == '__main__': raise SystemExit(main())
