"""Mod discovery, conflict resolution, CLI enable/disable/order/install/create operations."""
import json
import logging
import os
import re
import tempfile
import tomllib
import zipfile
from pathlib import Path

from .archive import ensure_game_stopped, entries, payload_chunks, validate
from .config import (
    MOD_ID_PATTERN,
    _atomic_write,
    _profile_folder,
    _profile_name,
    has_recovery_artifacts,
    read_config,
    read_load_order,
    read_profile,
    save_config,
)

LOG = logging.getLogger('modloader')
MAX_ZIP_INSTALL_FILES = 5000
MAX_ZIP_INSTALL_BYTES = 512 * 1024 * 1024
MAX_SCRIPT_FILE_BYTES = 1024 * 1024
MOD_ROOT_DOC_FILES = frozenset({
    'readme.md',
    'readme.txt',
    'license',
    'license.txt',
    'license.md',
    'changelog.md',
})


def _is_mod_script_path(rel):
    lower = rel.casefold()
    return lower.startswith('scripts/') and lower.endswith('.lua') and not lower.endswith('/.lua')


def _is_mod_doc_file(rel):
    return '/' not in rel and '\\' not in rel and rel.casefold() in MOD_ROOT_DOC_FILES


def _safe_mod_folder(root, name):
    if not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_-]{0,63}', name or ''):
        raise ValueError('Mod names must start with a letter or number and contain only letters, numbers, _ or - (max 64 characters)')
    folder = Path(root) / 'mods'
    if folder.is_symlink():
        raise ValueError('mods must not be a symlink')
    if not folder.is_dir():
        raise FileNotFoundError(f'Mods directory not found: {folder}')
    matches = [path for path in folder.iterdir() if path.name.casefold() == name.casefold()]
    if len(matches) != 1:
        raise FileNotFoundError(f'Mod folder not found or ambiguous: {name}')
    mod = matches[0]
    if mod.is_symlink() or not mod.is_dir():
        raise ValueError(f'Mod must be a regular directory: {mod}')
    return mod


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
            if in_mod:
                table_start = index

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
    """Validate and list archive resource paths and Lua scripts inside an inactive mod without raising."""
    files = []
    scripts = []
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
            if _is_mod_script_path(rel):
                try:
                    if p.stat().st_size > MAX_SCRIPT_FILE_BYTES:
                        raise ValueError('exceeds 1 MiB limit')
                    p.read_text(encoding='utf-8-sig')
                except (OSError, UnicodeError, ValueError) as error:
                    if not first_error:
                        first_error = f'Invalid script {rel}: {error}'
                    continue
                scripts.append(rel)
                continue
            if rel not in names:
                if _is_mod_doc_file(rel):
                    continue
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
    return files, scripts, first_error[:240]


def analyze_mods(root, names, profile=None):
    """Resolve exact-path overrides and explain profile selection and conflicts."""
    root = Path(root)
    folder = root / 'mods'
    folder.mkdir(exist_ok=True)
    if folder.is_symlink():
        raise ValueError('mods must not be a symlink')
    selected = read_profile(root, profile) if profile else None
    cfg = read_config(root)
    configured_order = cfg['mods'] if cfg is not None else None
    cfg_source_name = cfg.get('source', 'config.toml') if cfg is not None else 'config.toml'
    order_lookup = (
        {entry['name'].casefold(): (index, entry['enabled'])
         for index, entry in enumerate(configured_order)}
        if configured_order is not None else {}
    )
    found, rows, candidates = [], [], {}
    available = set()
    used_ids = {}
    for mod in sorted(folder.iterdir()):
        if not mod.is_dir() or mod.is_symlink():
            continue
        folded_name = mod.name.casefold()
        if folded_name in available:
            raise ValueError(f'Mod folder names differ only by letter case: {mod.name}')
        available.add(folded_name)
        manifest = mod / 'mod.toml'
        if manifest.is_symlink():
            raise ValueError(f'Symlink in mod: {manifest}')
        config = tomllib.loads(manifest.read_text(encoding='utf-8-sig')).get('mod', {}) if manifest.is_file() else {}
        if not isinstance(config, dict):
            raise ValueError(f'Invalid [mod] table: {mod.name}')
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
            config_source = cfg_source_name
        else:
            enabled = manifest_enabled
            priority = manifest_priority
            order_key = (0, priority, mod.name)
            config_source = 'mod.toml'

        in_profile = selected is None or folded_name in selected
        if not enabled:
            inactive_files, inactive_scripts, validation_error = _inspect_inactive_mod(mod, names)
            rows.append({
                'name': mod.name, 'id': mod_id, 'status': 'disabled',
                'enabled': False, 'in_profile': in_profile,
                'priority': priority, 'order_key': order_key,
                'config_source': config_source,
                'overrides': 0, 'files': inactive_files, 'scripts': inactive_scripts,
                'validation_error': validation_error, **meta,
            })
            continue
        if not in_profile:
            inactive_files, inactive_scripts, validation_error = _inspect_inactive_mod(mod, names)
            rows.append({
                'name': mod.name, 'id': mod_id, 'status': 'not in profile',
                'enabled': True, 'in_profile': False,
                'priority': priority, 'order_key': order_key,
                'config_source': config_source,
                'overrides': 0, 'files': inactive_files, 'scripts': inactive_scripts,
                'validation_error': validation_error, **meta,
            })
            continue
        row = {
            'name': mod.name, 'id': mod_id, 'status': 'active',
            'enabled': True, 'in_profile': True,
            'priority': priority, 'order_key': order_key,
            'config_source': config_source,
            'overrides': 0, 'files': [], 'scripts': [], 'validation_error': '', **meta,
        }
        found.append((order_key, priority, mod.name, mod_id, mod, row))
        rows.append(row)
    if selected is not None:
        missing = sorted(selected - available)
        if missing:
            raise ValueError('Profile references missing mod folders: ' + ', '.join(missing))
    for order_key, priority, name, mod_id, mod, row in sorted(found, key=lambda item: item[0]):
        mod_files = []
        mod_scripts = []
        for p in sorted(mod.rglob('*')):
            if p.is_symlink():
                raise ValueError(f'Symlink in mod: {p}')
            if not p.is_file() or p == mod / 'mod.toml':
                continue
            rel = p.relative_to(mod).as_posix()
            validate(rel)
            if _is_mod_script_path(rel):
                if p.stat().st_size > MAX_SCRIPT_FILE_BYTES:
                    raise ValueError(f'Lua script exceeds 1 MiB limit: {name}/{rel}')
                p.read_text(encoding='utf-8-sig')
                mod_scripts.append(rel)
                continue
            if rel not in names:
                if _is_mod_doc_file(rel):
                    continue
                raise ValueError(f'Unknown resource: {name}/{rel}')
            if rel.lower().endswith('.toml'):
                tomllib.loads(p.read_text(encoding='utf-8-sig'))
            mod_files.append(rel)
            candidates.setdefault(rel, []).append((order_key, priority, name, mod_id, p))
        row['files'] = mod_files
        row['scripts'] = mod_scripts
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
            'scripts': list(row.get('scripts', ())),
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
            script_count = len(row.get('scripts', ()))
            LOG.info('Mod detected: %s (id=%s, priority=%s)', row['name'], row['id'], row['priority'])
            if row['overrides'] or script_count:
                script_note = f', {script_count} Lua script(s)' if script_count else ''
                LOG.info('Mod prepared: %s (%d effective overrides%s)', row['name'], row['overrides'], script_note)
            else:
                LOG.warning('Mod has no effective overrides or scripts: %s', row['name'])
        else:
            LOG.info('Mod skipped: %s (%s)', row['name'], row['status'])
    for conflict in conflicts:
        LOG.warning('Conflict: %s: %s -> %s (winner priority=%s)',
                    conflict['resource'], ', '.join(conflict['losers']), conflict['winner'], conflict['winner_priority'])
    if include_catalog:
        return (overlay,
                {row['name']: row['id'] for row in rows if row['status'] == 'active'},
                build_mod_catalog(rows))
    if include_mod_ids:
        return overlay, {row['name']: row['id'] for row in rows if row['status'] == 'active'}
    return overlay


def preview_mods(root, profile=None):
    root = Path(root)
    original = root / 'data.pack'
    with original.open('rb') as src:
        names = {record[0] for record in entries(src)}
    overlay, rows, conflicts = analyze_mods(root, names, profile)
    active = sum(row['status'] == 'active' for row in rows)
    cfg = read_config(root)
    order_source = f'modloader/{cfg["source"]}' if cfg is not None else 'mod.toml defaults'
    LOG.info('Mod preview (%s | order: %s): %d active mods, %d effective resource overrides, %d conflicts',
             profile or 'all mods', order_source, active, len(overlay), len(conflicts))
    for rank, row in enumerate(rows, start=1):
        meta_parts = []
        if row.get('version'):
            meta_parts.append(f'v{row["version"]}')
        if row.get('author'):
            meta_parts.append(f'by {row["author"]}')
        meta_suffix = f' ({", ".join(meta_parts)})' if meta_parts else ''
        script_count = len(row.get('scripts', ()))
        script_suffix = f' | scripts={script_count}' if script_count else ''
        err_suffix = f' | INVALID: {row["validation_error"]}' if row.get('validation_error') else ''
        LOG.info('#%d Mod: %s%s (id=%s) | %s | priority=%s (%s) | overrides=%d/%d%s%s',
                 rank, row['name'], meta_suffix, row['id'], row['status'],
                 row['priority'], row.get('config_source', 'mod.toml'),
                 row['overrides'], len(row.get('files', ())), script_suffix, err_suffix)
    for conflict in conflicts:
        LOG.warning('Conflict winner: %s | %s loses to %s (priority=%s)',
                    conflict['resource'], ', '.join(conflict['losers']), conflict['winner'], conflict['winner_priority'])
    return overlay


def set_mod_enabled(root, name, enabled):
    ensure_game_stopped(root)
    if has_recovery_artifacts(root):
        raise RuntimeError('Recover the previous session before changing mod settings')
    mod = _safe_mod_folder(root, name)
    manifest = mod / 'mod.toml'
    if manifest.is_symlink():
        raise ValueError(f'Symlink in mod manifest: {manifest}')
    if manifest.exists() and not manifest.is_file():
        raise ValueError(f'Mod manifest must be a regular file: {manifest}')
    text = manifest.read_text(encoding='utf-8-sig') if manifest.is_file() else ''
    document = tomllib.loads(text) if text else {}
    config = document.get('mod', {})
    if not isinstance(config, dict):
        raise ValueError(f'Invalid [mod] table: {manifest}')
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
        save_config(root, configured)
    LOG.info('Mod %s is now %s', mod.name, 'enabled' if enabled else 'disabled')


def set_load_order_cli(root, ordered_names):
    """Set mod priority order in modloader/config.toml from the command line."""
    root = Path(root)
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
    for row in current_rows:
        key = row['name'].casefold()
        if key not in seen:
            seen.add(key)
            result.append({'name': row['name'], 'enabled': bool(row['enabled'])})

    destination = save_config(root, result)
    LOG.info('Updated load order (%d mods): %s', len(result), destination)
    for rank, entry in enumerate(result, start=1):
        LOG.info('#%d %s | %s', rank, entry['name'], 'enabled' if entry['enabled'] else 'disabled')
    return destination


def create_profile(root, name, mod_names):
    name = _profile_name(name)
    ensure_game_stopped(root)
    if has_recovery_artifacts(root):
        raise RuntimeError('Recover the previous session before creating a profile')
    if mod_names is None:
        raise ValueError('Provide --mods when creating a profile (use --mods with no names for an empty profile)')
    selected, folded = [], set()
    for item in mod_names:
        if not isinstance(item, str) or not item or '/' in item or '\\' in item or item in {'.', '..'}:
            raise ValueError(f'Invalid mod folder name in profile: {item!r}')
        mod = _safe_mod_folder(root, item)
        if mod.name.casefold() in folded:
            raise ValueError(f'Duplicate mod in profile {name}: {item}')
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
        try:
            destination.unlink()
        except OSError:
            pass
        raise
    LOG.info('Created profile %s (%d selected mods): %s', name, len(selected), destination)
    return destination


def install_mod_zip(root, archive_path):
    """Safely validate and extract a mod ZIP package into mods/."""
    root = Path(root)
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
            if parts[0] == '__MACOSX' or parts[-1] == '.DS_Store':
                continue
            total_uncompressed += info.file_size
            if total_uncompressed > MAX_ZIP_INSTALL_BYTES:
                raise ValueError('Mod ZIP uncompressed size exceeds the 512 MiB safety limit')
            file_entries.append((info, parts))

        if not file_entries:
            raise ValueError('Mod ZIP contains no installable files')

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
        script_count = 0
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
                is_script = _is_mod_script_path(rel)
                is_doc = rel not in valid_resources and _is_mod_doc_file(rel)
                if rel_key != 'mod.toml' and not is_script and not is_doc and rel not in valid_resources:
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
                elif is_script:
                    if target.stat().st_size > MAX_SCRIPT_FILE_BYTES:
                        raise ValueError(f'Lua script exceeds 1 MiB limit: {rel}')
                    target.read_text(encoding='utf-8-sig')
                    script_count += 1
                elif is_doc:
                    pass
                else:
                    if rel.lower().endswith('.toml'):
                        tomllib.loads(target.read_text(encoding='utf-8-sig'))
                    resource_count += 1
            if resource_count == 0 and script_count == 0:
                raise ValueError('Mod ZIP contains no matching game resource files or Lua scripts')
            destination = mods_folder / mod_name
            os.rename(staging, destination)

    configured = read_config(root)
    if configured is not None:
        entries_list = list(configured['mods'])
        if all(item['name'].casefold() != mod_name.casefold() for item in entries_list):
            entries_list.append({'name': mod_name, 'enabled': default_enabled})
            save_config(root, entries_list)
    LOG.info('Installed mod %s (%d resource overrides) into %s', mod_name, resource_count, destination)
    return destination


def create_mod(root, name, resource):
    root = Path(root)
    if not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_-]{0,63}', name or ''):
        raise ValueError('Mod names must start with a letter or number and contain only letters, numbers, _ or - (max 64 characters)')
    relative = resource.replace('\\', '/')
    validate(relative)
    if relative.casefold() == 'mod.toml':
        raise ValueError('mod.toml is reserved for the mod manifest')
    ensure_game_stopped(root)
    if has_recovery_artifacts(root):
        raise RuntimeError('Recover the previous session before creating a mod')
    archive = root / 'data.pack'
    if archive.is_symlink():
        raise ValueError('Refusing to read a symlink at data.pack')
    folder = root / 'mods'
    if folder.is_symlink():
        raise ValueError('mods must not be a symlink')
    folder.mkdir(exist_ok=True)
    destination = folder / name
    if destination.exists() or destination.is_symlink():
        raise FileExistsError(f'Mod folder already exists: {destination}')
    with archive.open('rb') as src:
        records = list(entries(src))
        matches = [entry for entry in records if entry[0] == relative]
        if not matches:
            raise ValueError(f'Resource not found in data.pack: {relative}')
        if len(matches) != 1:
            raise ValueError(f'Resource path is ambiguous in data.pack: {relative}')
        record = matches[0]
        _, flag, pos, plain, stored = record
        with tempfile.TemporaryDirectory(dir=folder, prefix='.creating-mod-') as temp:
            staging = Path(temp) / name
            staging.mkdir()
            asset = staging.joinpath(*relative.split('/'))
            asset.parent.mkdir(parents=True, exist_ok=True)
            with asset.open('xb') as out:
                for chunk in payload_chunks(src, flag, pos, plain, stored):
                    out.write(chunk)
            if relative.lower().endswith('.toml'):
                tomllib.loads(asset.read_text(encoding='utf-8-sig'))
            (staging / 'mod.toml').write_text(
                f'[mod]\nid = "{name.casefold()}"\nenabled = true\npriority = 0\n', encoding='utf-8')
            os.rename(staging, destination)
    LOG.info('Created mod template: %s (copied %s from data.pack)', destination, relative)
    LOG.info('Edit the copied resource, then run --check-mods to preview it')
