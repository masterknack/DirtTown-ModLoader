"""DirtTown ModLoader: resource replacement and Steam session manager. Python 3.11+."""
import shutil, argparse, logging, os, re, struct, tempfile, tomllib, sys, hashlib, json, uuid
from contextlib import contextmanager
from datetime import datetime
from pathlib import Path
from pack_digp import encode, validate, write_payload, build as pack_directory
from unpack_digp import entries, decode, payload_chunks
from monitor import DEFAULT_STARTUP_TIMEOUT, matching_process_state, supervise, snapshot
from hook_bridge import (MANIFEST_NAME, RESOURCE_API_NAME,
                         read_active_mods_manifest, read_resource_api_status,
                         remove_active_mods, resource_api_status_path,
                         start_hook_watcher, write_active_mods)

LOG = logging.getLogger('modloader')
VERSION = '0.8.0'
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
PROFILE_DIR = 'profiles'
MOD_ID_PATTERN = re.compile(r'[A-Za-z0-9][A-Za-z0-9._-]{0,63}\Z')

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

def archive_baseline_status(root, initialize=False):
    current = archive_fingerprint(root)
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

def warn_archive_baseline(root, initialize=False):
    status, current, expected = archive_baseline_status(root, initialize)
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

def analyze_mods(root, names, profile=None):
    """Resolve exact-path overrides and explain profile selection and conflicts."""
    folder = root / 'mods'
    folder.mkdir(exist_ok=True)
    if folder.is_symlink(): raise ValueError('mods must not be a symlink')
    selected = read_profile(root, profile) if profile else None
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
        enabled = config.get('enabled', True)
        if type(enabled) is not bool: raise ValueError(f'Invalid enabled value: {mod.name}; expected true or false')
        if not enabled:
            rows.append({'name': mod.name, 'id': mod_id, 'status': 'disabled', 'priority': config.get('priority', 0), 'overrides': 0})
            continue
        priority = config.get('priority', 0)
        if type(priority) is not int: raise ValueError(f'Invalid priority: {mod.name}')
        if selected is not None and folded_name not in selected:
            rows.append({'name': mod.name, 'id': mod_id, 'status': 'not in profile', 'priority': priority, 'overrides': 0})
            continue
        found.append((priority, mod.name, mod_id, mod))
        rows.append({'name': mod.name, 'id': mod_id, 'status': 'active', 'priority': priority, 'overrides': 0})
    if selected is not None:
        missing = sorted(selected - available)
        if missing: raise ValueError('Profile references missing mod folders: ' + ', '.join(missing))
    for priority, name, mod_id, mod in sorted(found):
        for p in sorted(mod.rglob('*')):
            if p.is_symlink(): raise ValueError(f'Symlink in mod: {p}')
            if not p.is_file() or p == mod / 'mod.toml': continue
            rel = p.relative_to(mod).as_posix(); validate(rel)
            if rel not in names: raise ValueError(f'Unknown resource: {name}/{rel}')
            if rel.lower().endswith('.toml'): tomllib.loads(p.read_text(encoding='utf-8-sig'))
            candidates.setdefault(rel, []).append((priority, name, mod_id, p))
    overlay, conflicts = {}, []
    effective = {}
    for rel, options in candidates.items():
        options.sort(key=lambda item: (item[0], item[1]))
        winner = options[-1]
        overlay[rel] = (winner[1], winner[3])
        effective[winner[1]] = effective.get(winner[1], 0) + 1
        if len(options) > 1:
            conflicts.append({'resource': rel, 'losers': [item[1] for item in options[:-1]], 'winner': winner[1], 'winner_priority': winner[0]})
    for row in rows:
        row['overrides'] = effective.get(row['name'], 0)
    return overlay, rows, conflicts

def mods(root, names, profile=None, include_mod_ids=False):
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
    if include_mod_ids:
        return overlay, {row['name']: row['id'] for row in rows if row['status'] == 'active'}
    return overlay

def preview_mods(root, profile=None):
    original = root / 'data.pack'
    with original.open('rb') as src: names = {record[0] for record in entries(src)}
    overlay, rows, conflicts = analyze_mods(root, names, profile)
    active = sum(row['status'] == 'active' for row in rows)
    LOG.info('Mod preview (%s): %d active mods, %d effective resource overrides, %d conflicts', profile or 'default selection', active, len(overlay), len(conflicts))
    for row in rows:
        LOG.info('Mod: %s (id=%s) | %s | priority=%s | effective overrides=%d', row['name'], row['id'], row['status'], row['priority'], row['overrides'])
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
                expected_mods=manifest['mods'], expected_resources=manifest['resources'])
        except (OSError, ValueError) as error:
            errors.append(f'{path.name}: {error}')
            continue
        found += 1
        lifecycle = 'running' if status['pid'] in running else 'process state unknown' if status['pid'] in unknown else 'stale session'
        LOG.info('Resource API: pid=%d (%s) state=%s session=%s mod_resource_calls=%d total_hook_calls=%d archive_sha256=%s game_sha256=%s',
                 status['pid'], lifecycle, status['state'], status['session_id'],
                 status['mod_resource_calls'], status['hook_calls'],
                 status['archive_sha256'], status['game_sha256'] or 'unavailable')
        summary = status['summary']
        LOG.info('Resource totals: read_ok=%d errors=%d not_accessed=%d total=%d',
                 summary['read_ok'], summary['errors'], summary['not_accessed'], summary['total'])
        for mod in status['mods']:
            LOG.info('Mod %s [%s]: archive_verified_overrides=%d read_ok=%d errors=%d not_accessed=%d',
                     mod['name'], mod['id'], mod['overrides'], mod['read_ok'], mod['errors'], mod['not_accessed'])
        for resource in status['resources']:
            LOG.info('Resource %s [%s]: state=%s attempts=%d successes=%d failures=%d sha256=%s',
                     resource['path'], resource['mod'], resource['state'], resource['attempts'],
                     resource['successes'], resource['failures'], resource['sha256'])
    for error in errors:
        LOG.error('Invalid resource API status: %s', error)
    if not found:
        raise RuntimeError('No valid resource API status was found')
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
                           session_id, mod_ids, file_hashes, archive_hash):
    manifest = None
    if log_path:
        try:
            manifest = write_active_mods(
                root, overlay, log_path, session_id=session_id,
                mod_ids=mod_ids, file_hashes=file_hashes, archive_hash=archive_hash)
        except (OSError, RuntimeError, ValueError) as error:
            LOG.warning('In-game mod list unavailable; could not prepare its session data: %s', error)
    watcher = None
    if manifest is not None:
        try:
            watcher = start_hook_watcher(
                root, exe, manifest, startup_timeout, overlay,
                manifest.parent / RESOURCE_API_NAME, session_id=session_id,
                mod_ids=mod_ids, file_hashes=file_hashes, archive_hash=archive_hash)
        except Exception as error:
            LOG.warning('In-game mod list hook could not be started: %s', error)
    return manifest, watcher


def _finish_mod_list_hook(manifest):
    if manifest is None:
        return
    try:
        remove_active_mods(manifest)
    except (OSError, RuntimeError, ValueError) as error:
        LOG.warning('Could not remove in-game mod list session data: %s', error)


def launch(root, interval=2, heartbeat=30, startup_timeout=DEFAULT_STARTUP_TIMEOUT,
           app_id=None, profile=None, log_path=None):
    original, backup, staged, state = recovery_paths(root)
    exe = root / 'dirttown.exe'
    if not exe.is_file(): raise FileNotFoundError(exe)
    app_id = find_steam_app_id(root, app_id)
    ensure_game_stopped(root)
    if has_recovery_artifacts(root):
        raise RuntimeError('Previous session artifacts found. Close game, then run --recover')
    warn_archive_baseline(root, initialize=True)
    with original.open('rb') as f:
        overlay, mod_ids = mods(root, {r[0] for r in entries(f)}, profile, include_mod_ids=True)
    initial = snapshot(root)
    session_id = uuid.uuid4().hex
    if not overlay:
        LOG.warning('No active overrides; starting vanilla game through Steam (AppID %s)', app_id)
        ensure_game_stopped(root)
        manifest, hook_watcher = _prepare_mod_list_hook(
            root, exe, overlay, startup_timeout, log_path, session_id, mod_ids, {}, digest(original))
        launch_attempted = False
        supervision_completed = False
        try:
            launch_attempted = True
            start_steam(app_id)
            result = supervise(None, root, initial, interval, heartbeat,
                               game_executable=exe, startup_timeout=startup_timeout)
            supervision_completed = True
            return result
        finally:
            if hook_watcher:
                hook_watcher.stop()
            if not launch_attempted or supervision_completed:
                _finish_mod_list_hook(manifest)
    build(root, staged, overlay)
    file_hashes = archive_resource_hashes(staged, overlay)
    archive_hash = digest(staged)
    for relative, file_hash in sorted(file_hashes.items()):
        owner, _source = overlay[relative]
        LOG.info('Prepared resource identity: %s (mod=%s id=%s sha256=%s)',
                 relative, owner, mod_ids[owner], file_hash)
    # Building can take time; close the race with a game started during that work.
    ensure_game_stopped(root)
    info = {'original': digest(original), 'staged': digest(staged)}
    with state.open('x') as f:
        json.dump(info, f); f.flush(); os.fsync(f.fileno())
    os.rename(original, backup)
    launch_attempted = False
    supervision_completed = False
    manifest = None
    hook_watcher = None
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
            mod_ids, file_hashes, archive_hash)
        # Once ShellExecute is entered, an exception does not prove Steam did not start the game.
        launch_attempted = True
        start_steam(app_id)
        result = supervise(None, root, initial, interval, heartbeat, game_executable=exe, startup_timeout=startup_timeout)
        supervision_completed = True
        return result
    finally:
        if hook_watcher:
            hook_watcher.stop()
        if not launch_attempted or supervision_completed:
            recover(root)
            _finish_mod_list_hook(manifest)
        else:
            LOG.warning('Steam game may still be running. Backup preserved. Close the game before --recover.')

def archive_check(path, destination=None):
    with path.open('rb') as f:
        records = list(entries(f))
        seen = set()
        for name, flag, pos, plain, stored in records:
            validate(name)
            folded = name.casefold()
            if folded in seen or any(part.endswith((' ', '.')) or part.split('.')[0].upper() in {'CON','PRN','AUX','NUL', *(f'COM{i}' for i in range(1,10)), *(f'LPT{i}' for i in range(1,10))} for part in name.split('/')):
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
    g = p.add_mutually_exclusive_group()
    g.add_argument('--build-only', action='store_true')
    g.add_argument('--check-mods', action='store_true', help='Preview enabled mods, overrides, conflicts, and winners')
    g.add_argument('--recover', action='store_true')
    g.add_argument('--status', action='store_true', help='Show game, archive, session, and recovery status')
    g.add_argument('--runtime-status', action='store_true', help='Query live per-resource results from the in-process game API')
    g.add_argument('--accept-game-update', action='store_true', help='Accept the current data.pack as the new game baseline')
    g.add_argument('--list-profiles', action='store_true', help='List mod profiles in modloader/profiles/')
    g.add_argument('--create-mod', metavar='NAME', help='Create a mod folder by copying a resource from data.pack')
    g.add_argument('--unpack', action='store_true')
    g.add_argument('--pack', action='store_true')
    g.add_argument('--valid', '--vaild', dest='valid', action='store_true')
    p.add_argument('--resource', help='Exact data.pack resource path used with --create-mod')
    p.add_argument('--profile', help='Use modloader/profiles/NAME.toml for launch, --build-only, or --check-mods')
    p.add_argument('--force', action='store_true', help='Legacy flag; --pack now replaces the root data.pack by default')
    p.add_argument('--no-backup', action='store_true', help='Replace data.pack without saving the previous pack as data.old')
    p.add_argument('--no-pause', action='store_true', help='Legacy no-op; the loader now exits automatically')
    p.add_argument('--monitor-interval', type=float, default=2)
    p.add_argument('--heartbeat', type=float, default=30)
    p.add_argument('--startup-timeout', type=float, default=DEFAULT_STARTUP_TIMEOUT, help='Seconds to wait for Steam to start the game')
    p.add_argument('--steam-appid', type=int, help='Override AppID detection from the Steam app manifest')
    p.add_argument('--pid', type=int, help='Select a game process when used with --runtime-status')
    a = p.parse_args()
    import math
    if not all(math.isfinite(v) and v >= 0.1 for v in (a.monitor_interval, a.heartbeat, a.startup_timeout)): p.error('Monitoring and startup times must be finite and >= 0.1 seconds')
    if a.steam_appid is not None and a.steam_appid <= 0: p.error('--steam-appid must be a positive integer')
    if a.no_backup and not a.pack: p.error('--no-backup can only be used with --pack')
    if a.create_mod and not a.resource: p.error('--create-mod requires --resource')
    if a.resource and not a.create_mod: p.error('--resource can only be used with --create-mod')
    if a.pid is not None and not a.runtime_status: p.error('--pid can only be used with --runtime-status')
    if a.pid is not None and a.pid <= 0: p.error('--pid must be a positive integer')
    if a.profile and (a.status or a.runtime_status or a.recover or a.accept_game_update or a.list_profiles or a.create_mod or a.unpack or a.pack or a.valid):
        p.error('--profile can only be used with normal launch, --build-only, or --check-mods')
    root = a.game_dir.resolve()
    if a.runtime_status:
        logging.basicConfig(level=logging.INFO, format='%(asctime)s [%(levelname)s] %(message)s', datefmt='%H:%M:%S', handlers=[logging.StreamHandler(sys.stdout)])
        try:
            return show_runtime_status(root, a.pid)
        except Exception:
            LOG.exception('Could not read the live resource API status')
            return 1
    logging.basicConfig(level=logging.INFO, format='%(asctime)s [%(levelname)s] %(message)s', datefmt='%H:%M:%S', handlers=[logging.StreamHandler(sys.stdout)])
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
            elif a.create_mod:
                if has_recovery_artifacts(root): raise RuntimeError('Recover the previous session before creating a mod')
                warn_archive_baseline(root, initialize=True)
                create_mod(root, a.create_mod, a.resource)
            elif a.check_mods:
                if has_recovery_artifacts(root): raise RuntimeError('Recover the previous session before checking mods')
                warn_archive_baseline(root, initialize=True)
                preview_mods(root, a.profile)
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
                build(root, mod_dir(root) / 'data.modded.pack', profile=a.profile)
            else: return launch(root, a.monitor_interval, a.heartbeat, a.startup_timeout,
                                a.steam_appid, a.profile,
                                file_handler.baseFilename if file_handler else None)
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
