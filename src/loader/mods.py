"""Mod discovery (folders & .zip archives), preflight TOML validation, conflict resolution, and CLI operations."""
import json
import logging
import os
import re
import tempfile
import tomllib
import zipfile
from contextlib import contextmanager
from pathlib import Path

from .archive import ensure_game_stopped, entries, payload_chunks, validate
from .config import (
    MOD_ID_PATTERN,
    VERSION,
    _atomic_write,
    _profile_folder,
    _profile_name,
    _remove_runtime_tree,
    has_recovery_artifacts,
    read_config,
    read_load_order,
    read_profile,
    runtime_dir,
    save_config,
)
from .toml_validator import validate_mod_manifest_toml, validate_resource_toml_against_vanilla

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


class ZipModMember:
    """File-like reference to a validated entry inside a .zip mod archive in mods/."""

    def __init__(self, zip_path, member_name, mod_name, rel_path):
        self.zip_path = Path(zip_path)
        self.member_name = member_name
        self.mod_name = mod_name
        self.rel_path = rel_path

    @contextmanager
    def open(self, mode='rb'):
        if mode != 'rb':
            raise ValueError('ZipModMember only supports binary read mode ("rb")')
        with zipfile.ZipFile(self.zip_path, 'r') as bundle:
            with bundle.open(self.member_name, 'r') as stream:
                yield stream

    def read_bytes(self):
        with self.open('rb') as stream:
            return stream.read()

    def read_text(self, encoding='utf-8-sig'):
        return self.read_bytes().decode(encoding)

    def __fspath__(self):
        return f'{self.zip_path}!/{self.member_name}'

    def __repr__(self):
        return f'ZipModMember({self.zip_path.name!r}, {self.member_name!r})'


def _is_mod_script_path(rel):
    lower = rel.casefold()
    return lower.startswith('scripts/') and lower.endswith('.lua') and not lower.endswith('/.lua')


def _is_mod_doc_file(rel):
    return '/' not in rel and '\\' not in rel and rel.casefold() in MOD_ROOT_DOC_FILES


def _build_vanilla_toml_loader(root):
    """Return a lazy cached loader reading vanilla .toml texts from data.pack."""
    archive = Path(root) / 'data.pack'
    index = None
    cache = {}

    def load_vanilla_toml(rel_path):
        nonlocal index
        if rel_path in cache:
            return cache[rel_path]
        if archive.is_symlink() or not archive.is_file():
            cache[rel_path] = None
            return None
        try:
            with archive.open('rb') as src:
                if index is None:
                    index = {
                        name: (flag, pos, plain, stored)
                        for name, flag, pos, plain, stored in entries(src)
                        if name.lower().endswith('.toml')
                    }
                rec = index.get(rel_path)
                if rec is None:
                    cache[rel_path] = None
                    return None
                flag, pos, plain, stored = rec
                buf = bytearray()
                for chunk in payload_chunks(src, flag, pos, plain, stored):
                    buf.extend(chunk)
                text = buf.decode('utf-8-sig')
                cache[rel_path] = text
                return text
        except (OSError, UnicodeError, ValueError):
            cache[rel_path] = None
            return None

    return load_vanilla_toml


def _parse_zip_mod_entries(zip_path, valid_resources):
    """Validate a .zip mod archive and return (rel_to_member_info, has_single_wrapper)."""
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
        return {}, False

    resource_roots = {name.split('/', 1)[0].casefold() for name in valid_resources if '/' in name}
    resource_roots.add('scripts')
    top_segments = {parts[0] for _info, parts in file_entries}
    has_single_wrapper = (
        len(top_segments) == 1
        and all(len(parts) >= 2 for _info, parts in file_entries)
        and next(iter(top_segments)).casefold() not in resource_roots
        # A wrapper with root-level replacements needs a manifest. Without it,
        # stripping an unknown resource directory could match by basename.
        and (any(len(parts) == 2 and parts[1].casefold() == 'mod.toml' for _info, parts in file_entries)
             or all(len(parts) > 2 or _is_mod_doc_file(parts[1]) for _info, parts in file_entries))
    )
    rel_map = {}
    seen_rel = set()
    for info, parts in file_entries:
        rel = '/'.join(parts[1:]) if has_single_wrapper else '/'.join(parts)
        validate(rel)
        rel_key = rel.casefold()
        if rel_key in seen_rel:
            raise ValueError(f'Duplicate file path in mod ZIP: {rel}')
        seen_rel.add(rel_key)
        rel_map[rel] = info
    return rel_map, has_single_wrapper


def _discover_mod_entries(mods_folder):
    """Discover regular mod directories and direct .zip mod archives inside mods/."""
    discovered = []
    seen = {}
    for entry in sorted(mods_folder.iterdir(), key=lambda p: (p.name.casefold(), p.name)):
        if entry.is_symlink():
            continue
        if entry.is_dir():
            name = entry.name
            source_type = 'dir'
        elif entry.is_file() and entry.suffix.lower() == '.zip':
            name = entry.stem
            if not name or name in {'.', '..'} or '/' in name or '\\' in name or ':' in name:
                raise ValueError(f'Invalid mod ZIP filename: {entry.name}')
            source_type = 'zip'
        else:
            continue
        folded = name.casefold()
        if folded in seen:
            prev_name, prev_type = seen[folded]
            if prev_type != source_type:
                raise ValueError(f'Duplicate mod name {name!r}: both folder and .zip archive exist in mods/')
            raise ValueError(f'Mod names differ only by letter case: {prev_name} and {name}')
        seen[folded] = (name, source_type)
        discovered.append((name, source_type, entry))
    return discovered


def _safe_mod_entry(root, name):
    """Locate a single mod directory or .zip archive by canonical name."""
    if (
        not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_.-]{0,63}', name or '')
        or '..' in name
        or name.endswith('.')
    ):
        raise ValueError('Mod names must start with a letter or number and contain only letters, numbers, _, -, or . (no "..", max 64 characters)')
    folder = Path(root) / 'mods'
    if folder.is_symlink():
        raise ValueError('mods must not be a symlink')
    if not folder.is_dir():
        raise FileNotFoundError(f'Mods directory not found: {folder}')
    matches = []
    for path in folder.iterdir():
        if path.is_symlink():
            if path.name.casefold() == name.casefold() or (
                path.suffix.lower() == '.zip' and path.stem.casefold() == name.casefold()
            ):
                raise ValueError(f'Mod must not be a symlink: {path}')
            continue
        if path.is_dir() and path.name.casefold() == name.casefold():
            matches.append((path.name, 'dir', path))
        elif path.is_file() and path.suffix.lower() == '.zip' and path.stem.casefold() == name.casefold():
            matches.append((path.stem, 'zip', path))
    if len(matches) != 1:
        raise FileNotFoundError(f'Mod not found or ambiguous: {name}')
    return matches[0]


def _safe_mod_folder(root, name):
    _mod_name, source_type, path = _safe_mod_entry(root, name)
    if source_type != 'dir':
        raise ValueError(f'Mod must be a regular directory: {path}')
    return path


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


def _inspect_inactive_mod(mod_path, names, source_type='dir', zip_rel_map=None, vanilla_toml_loader=None):
    """Validate and list archive resource paths and Lua scripts inside an inactive mod without raising."""
    files = []
    scripts = []
    warnings = []
    first_error = ''
    if source_type == 'zip':
        try:
            with zipfile.ZipFile(mod_path, 'r') as bundle:
                rel_map = zip_rel_map if zip_rel_map is not None else _parse_zip_mod_entries(mod_path, names)[0]
                for rel in sorted(rel_map):
                    if rel.casefold() == 'mod.toml':
                        continue
                    info = rel_map[rel]
                    if _is_mod_script_path(rel):
                        try:
                            if info.file_size > MAX_SCRIPT_FILE_BYTES:
                                raise ValueError('exceeds 1 MiB limit')
                            data = bundle.read(info)
                            if len(data) > MAX_SCRIPT_FILE_BYTES:
                                raise ValueError('exceeds 1 MiB limit')
                            data.decode('utf-8-sig')
                        except (OSError, UnicodeError, ValueError, zipfile.BadZipFile) as error:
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
                            text = bundle.read(info).decode('utf-8-sig')
                            vanilla_text = vanilla_toml_loader(rel) if vanilla_toml_loader else None
                            errs, warns = validate_resource_toml_against_vanilla(rel, text, vanilla_text)
                            warnings.extend(warns)
                            if errs:
                                if not first_error:
                                    first_error = errs[0]
                                continue
                        except (OSError, UnicodeError, ValueError, zipfile.BadZipFile) as error:
                            if not first_error:
                                first_error = f'Invalid TOML in {rel}: {error}'
                            continue
                    files.append(rel)
        except (OSError, ValueError, zipfile.BadZipFile) as error:
            if not first_error:
                first_error = f'Could not read mod ZIP: {error}'
        return files, scripts, first_error[:240], warnings

    manifest = mod_path / 'mod.toml'
    try:
        for p in sorted(mod_path.rglob('*')):
            if p.is_symlink():
                if not first_error:
                    first_error = f'Symlink in mod: {p.name}'
                continue
            if not p.is_file() or p == manifest:
                continue
            rel = p.relative_to(mod_path).as_posix()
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
                    text = p.read_text(encoding='utf-8-sig')
                    vanilla_text = vanilla_toml_loader(rel) if vanilla_toml_loader else None
                    errs, warns = validate_resource_toml_against_vanilla(rel, text, vanilla_text)
                    warnings.extend(warns)
                    if errs:
                        if not first_error:
                            first_error = errs[0]
                        continue
                except (OSError, UnicodeError, tomllib.TOMLDecodeError) as error:
                    if not first_error:
                        first_error = f'Invalid TOML in {rel}: {error}'
                    continue
            files.append(rel)
    except OSError as error:
        if not first_error:
            first_error = f'Could not read mod files: {error}'
    return files, scripts, first_error[:240], warnings


def analyze_mods(root, names, profile=None, vanilla_toml_loader=None, *, skip_missing_resources=False):
    """Resolve exact-path overrides. Launches may skip mods with missing targets."""
    root = Path(root)
    folder = root / 'mods'
    folder.mkdir(exist_ok=True)
    if folder.is_symlink():
        raise ValueError('mods must not be a symlink')
    if vanilla_toml_loader is None:
        vanilla_toml_loader = _build_vanilla_toml_loader(root)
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
    for mod_name, source_type, mod_path in _discover_mod_entries(folder):
        folded_name = mod_name.casefold()
        available.add(folded_name)
        zip_rel_map = None
        manifest_warnings = []
        manifest_text = None
        if source_type == 'dir':
            manifest = mod_path / 'mod.toml'
            if manifest.is_symlink():
                raise ValueError(f'Symlink in mod: {manifest}')
            if manifest.is_file():
                manifest_text = manifest.read_text(encoding='utf-8-sig')
        else:
            try:
                zip_rel_map, _wrapped = _parse_zip_mod_entries(mod_path, names)
                for rel_key, info in zip_rel_map.items():
                    if rel_key.casefold() == 'mod.toml':
                        with zipfile.ZipFile(mod_path, 'r') as bundle:
                            manifest_text = bundle.read(info).decode('utf-8-sig')
                        break
            except (OSError, UnicodeError, ValueError, zipfile.BadZipFile) as error:
                raise ValueError(f'Invalid mod ZIP {mod_path.name}: {error}') from error

        document = tomllib.loads(manifest_text) if manifest_text is not None else {}
        if manifest_text is not None:
            m_errs, m_warns = validate_mod_manifest_toml(document, mod_name, loader_version=VERSION)
            if m_errs:
                raise ValueError(m_errs[0])
            manifest_warnings.extend(m_warns)
        config = document.get('mod', {})
        if not isinstance(config, dict):
            raise ValueError(f'Invalid [mod] table: {mod_name}')
        compat_raw = document.get('compatibility')
        compat_meta = {}
        if isinstance(compat_raw, dict):
            for key in ('min_loader_version', 'max_loader_version'):
                if isinstance(compat_raw.get(key), str):
                    compat_meta[key] = compat_raw[key].strip()
            for key in ('required_capabilities', 'tested_game_builds'):
                if isinstance(compat_raw.get(key), list):
                    compat_meta[key] = [str(item).strip() for item in compat_raw[key] if isinstance(item, str) and item.strip()]
        mod_id = config.get('id', mod_name)
        if not isinstance(mod_id, str) or ('id' in config and not MOD_ID_PATTERN.fullmatch(mod_id)):
            raise ValueError(f'Invalid mod id: {mod_name}; use 1-64 letters, digits, dots, underscores, or hyphens')
        previous = used_ids.get(mod_id.casefold())
        if previous is not None and previous != mod_name:
            raise ValueError(f'Duplicate mod id {mod_id!r}: {previous} and {mod_name}')
        used_ids[mod_id.casefold()] = mod_name
        manifest_enabled = config.get('enabled', True)
        if type(manifest_enabled) is not bool:
            raise ValueError(f'Invalid enabled value: {mod_name}; expected true or false')
        manifest_priority = config.get('priority', 0)
        if type(manifest_priority) is not int:
            raise ValueError(f'Invalid priority: {mod_name}')
        meta = {
            'display_name': _clean_metadata_field(config, 'name', 96),
            'version': _clean_metadata_field(config, 'version', 48),
            'author': _clean_metadata_field(config, 'author', 64),
            'description': _clean_metadata_field(config, 'description', 200),
            'compatibility': compat_meta,
        }

        if folded_name in order_lookup:
            order_index, enabled = order_lookup[folded_name]
            priority = len(configured_order) - order_index
            order_key = (1, -order_index, mod_name)
            config_source = cfg_source_name
        else:
            enabled = manifest_enabled
            priority = manifest_priority
            order_key = (0, priority, mod_name)
            config_source = 'mod.toml'

        in_profile = selected is None or folded_name in selected
        if not enabled:
            inactive_files, inactive_scripts, validation_error, inspect_warns = _inspect_inactive_mod(
                mod_path, names, source_type=source_type, zip_rel_map=zip_rel_map,
                vanilla_toml_loader=vanilla_toml_loader)
            rows.append({
                'name': mod_name, 'id': mod_id, 'status': 'disabled',
                'source_type': source_type, 'source_path': mod_path,
                'enabled': False, 'in_profile': in_profile,
                'priority': priority, 'order_key': order_key,
                'config_source': config_source,
                'overrides': 0, 'files': inactive_files, 'scripts': inactive_scripts,
                'validation_error': validation_error,
                'warnings': manifest_warnings + inspect_warns, **meta,
            })
            continue
        if not in_profile:
            inactive_files, inactive_scripts, validation_error, inspect_warns = _inspect_inactive_mod(
                mod_path, names, source_type=source_type, zip_rel_map=zip_rel_map,
                vanilla_toml_loader=vanilla_toml_loader)
            rows.append({
                'name': mod_name, 'id': mod_id, 'status': 'not in profile',
                'source_type': source_type, 'source_path': mod_path,
                'enabled': True, 'in_profile': False,
                'priority': priority, 'order_key': order_key,
                'config_source': config_source,
                'overrides': 0, 'files': inactive_files, 'scripts': inactive_scripts,
                'validation_error': validation_error,
                'warnings': manifest_warnings + inspect_warns, **meta,
            })
            continue
        row = {
            'name': mod_name, 'id': mod_id, 'status': 'active',
            'source_type': source_type, 'source_path': mod_path,
            'enabled': True, 'in_profile': True,
            'priority': priority, 'order_key': order_key,
            'config_source': config_source,
            'overrides': 0, 'files': [], 'scripts': [], 'validation_error': '',
            'warnings': list(manifest_warnings), **meta,
        }
        if source_type == 'zip':
            row['zip_members'] = {rel: info.filename for rel, info in (zip_rel_map or {}).items()}
        found.append((order_key, priority, mod_name, mod_id, source_type, mod_path, zip_rel_map, row))
        rows.append(row)
    if selected is not None:
        missing = sorted(selected - available)
        if missing:
            raise ValueError('Profile references missing mod folders: ' + ', '.join(missing))
    for order_key, priority, name, mod_id, source_type, mod_path, zip_rel_map, row in sorted(
            found, key=lambda item: item[0]):
        if source_type == 'zip':
            sources = [(rel, info) for rel, info in sorted(zip_rel_map.items())
                       if rel.casefold() != 'mod.toml']
        else:
            sources = []
            for path in sorted(mod_path.rglob('*')):
                if path.is_symlink():
                    raise ValueError(f'Symlink in mod: {path}')
                if not path.is_file() or path == mod_path / 'mod.toml':
                    continue
                rel = path.relative_to(mod_path).as_posix()
                validate(rel)
                sources.append((rel, path))

        missing = [rel for rel, _ in sources
                   if rel not in names and not _is_mod_script_path(rel) and not _is_mod_doc_file(rel)]
        if missing:
            if not skip_missing_resources:
                raise ValueError(f'Unknown resource: {name}/{missing[0]}')
            row['status'] = 'incompatible'
            row['validation_error'] = f'Missing from data.pack: {missing[0]}'[:240]
            for rel in missing:
                LOG.warning('Skipping incompatible mod %s: replacement target missing from data.pack: %s', name, rel)
            continue

        mod_files = []
        mod_scripts = []
        if source_type == 'zip':
            with zipfile.ZipFile(mod_path, 'r') as bundle:
                for rel, info in sources:
                    if _is_mod_script_path(rel):
                        if info.file_size > MAX_SCRIPT_FILE_BYTES:
                            raise ValueError(f'Lua script exceeds 1 MiB limit: {name}/{rel}')
                        script_bytes = bundle.read(info)
                        if len(script_bytes) > MAX_SCRIPT_FILE_BYTES:
                            raise ValueError(f'Lua script exceeds 1 MiB limit: {name}/{rel}')
                        script_bytes.decode('utf-8-sig')
                        mod_scripts.append(rel)
                        continue
                    if rel not in names:
                        continue
                    if rel.lower().endswith('.toml'):
                        text = bundle.read(info).decode('utf-8-sig')
                        vanilla_text = vanilla_toml_loader(rel) if vanilla_toml_loader else None
                        errs, warns = validate_resource_toml_against_vanilla(rel, text, vanilla_text)
                        row['warnings'].extend(f'{name}: {w}' for w in warns)
                        if errs:
                            raise ValueError(f'{name}: {errs[0]}')
                    mod_files.append(rel)
                    member_ref = ZipModMember(mod_path, info.filename, name, rel)
                    candidates.setdefault(rel, []).append((order_key, priority, name, mod_id, member_ref))
        else:
            for rel, p in sources:
                if _is_mod_script_path(rel):
                    if p.stat().st_size > MAX_SCRIPT_FILE_BYTES:
                        raise ValueError(f'Lua script exceeds 1 MiB limit: {name}/{rel}')
                    p.read_text(encoding='utf-8-sig')
                    mod_scripts.append(rel)
                    continue
                if rel not in names:
                    continue
                if rel.lower().endswith('.toml'):
                    text = p.read_text(encoding='utf-8-sig')
                    vanilla_text = vanilla_toml_loader(rel) if vanilla_toml_loader else None
                    errs, warns = validate_resource_toml_against_vanilla(rel, text, vanilla_text)
                    row['warnings'].extend(f'{name}: {w}' for w in warns)
                    if errs:
                        raise ValueError(f'{name}: {errs[0]}')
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


def stage_zip_mods_for_dynamic(root, overlay, catalog):
    """Extract active .zip mod overrides and Lua scripts into modloader/.runtime/zip-mods/."""
    rt = runtime_dir(root, create=True)
    zip_stage_root = rt / 'zip-mods'
    if zip_stage_root.exists() or zip_stage_root.is_symlink():
        _remove_runtime_tree(zip_stage_root)

    needed_by_mod = {}
    for rel, (owner, source) in overlay.items():
        if isinstance(source, ZipModMember):
            needed_by_mod.setdefault(owner, {'zip_path': source.zip_path, 'files': {}})
            needed_by_mod[owner]['files'][rel] = source.member_name

    for entry in (catalog or ()):
        if (entry.get('source_type') != 'zip' or not entry.get('enabled') or
                not entry.get('in_profile', True) or entry.get('validation_error')):
            continue
        scripts = entry.get('scripts', ())
        if not scripts:
            continue
        mod_name = entry['name']
        zip_path = Path(entry['source_path'])
        members = entry.get('zip_members', {})
        bucket = needed_by_mod.setdefault(mod_name, {'zip_path': zip_path, 'files': {}})
        for rel in scripts:
            member_name = members.get(rel)
            if not member_name:
                raise ValueError(f'Missing staged script {rel} in mod ZIP {zip_path.name}')
            bucket['files'][rel] = member_name

    if not needed_by_mod:
        return dict(overlay), {}

    zip_stage_root.mkdir(parents=True, exist_ok=True)
    staged_overlay = dict(overlay)
    staged_mod_dirs = {}
    for mod_name, info in needed_by_mod.items():
        zip_path = info['zip_path']
        mod_stage_dir = zip_stage_root / mod_name
        mod_stage_dir.mkdir(parents=True, exist_ok=True)
        staged_mod_dirs[mod_name] = mod_stage_dir
        with zipfile.ZipFile(zip_path, 'r') as bundle:
            total_written = 0
            for rel, member_name in info['files'].items():
                validate(rel)
                target = mod_stage_dir.joinpath(*rel.split('/'))
                target.parent.mkdir(parents=True, exist_ok=True)
                with bundle.open(member_name, 'r') as src_stream, target.open('wb') as dst_stream:
                    while True:
                        chunk = src_stream.read(1024 * 1024)
                        if not chunk:
                            break
                        total_written += len(chunk)
                        if total_written > MAX_ZIP_INSTALL_BYTES:
                            raise ValueError(f'Staged ZIP mod {mod_name} exceeded safety limit')
                        dst_stream.write(chunk)
                if rel in staged_overlay and staged_overlay[rel][0] == mod_name and isinstance(
                        staged_overlay[rel][1], ZipModMember):
                    staged_overlay[rel] = (mod_name, target)
    return staged_overlay, staged_mod_dirs


def build_mod_catalog(rows):
    """Convert analyze_mods rows (highest priority first) into V6 manifest catalog entries."""
    result = []
    for row in rows:
        entry = {
            'id': row['id'],
            'name': row['name'],
            'source_type': row.get('source_type', 'dir'),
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
        if 'source_path' in row:
            entry['source_path'] = row['source_path']
        if 'zip_members' in row:
            entry['zip_members'] = dict(row['zip_members'])
        result.append(entry)
    return result


def mods(root, names, profile=None, include_mod_ids=False, include_catalog=False, *, skip_missing_resources=False):
    """Resolve exact-path replacements for all archive resource types."""
    overlay, rows, conflicts = analyze_mods(root, names, profile, skip_missing_resources=skip_missing_resources)
    for row in rows:
        kind_tag = ' [zip]' if row.get('source_type') == 'zip' else ''
        if row['status'] == 'active':
            script_count = len(row.get('scripts', ()))
            LOG.info('Mod detected: %s%s (id=%s, priority=%s)', row['name'], kind_tag, row['id'], row['priority'])
            if row['overrides'] or script_count:
                script_note = f', {script_count} Lua script(s)' if script_count else ''
                LOG.info('Mod prepared: %s (%d effective overrides%s)', row['name'], row['overrides'], script_note)
            else:
                LOG.warning('Mod has no effective overrides or scripts: %s', row['name'])
        else:
            LOG.info('Mod skipped: %s%s (%s)', row['name'], kind_tag, row['status'])
        for warning in row.get('warnings', ()):
            LOG.warning('TOML check: %s', warning)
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
        zip_suffix = ' [zip]' if row.get('source_type') == 'zip' else ''
        script_count = len(row.get('scripts', ()))
        script_suffix = f' | scripts={script_count}' if script_count else ''
        err_suffix = f' | INVALID: {row["validation_error"]}' if row.get('validation_error') else ''
        LOG.info('#%d Mod: %s%s%s (id=%s) | %s | priority=%s (%s) | overrides=%d/%d%s%s',
                 rank, row['name'], zip_suffix, meta_suffix, row['id'], row['status'],
                 row['priority'], row.get('config_source', 'mod.toml'),
                 row['overrides'], len(row.get('files', ())), script_suffix, err_suffix)
        for warning in row.get('warnings', ()):
            LOG.warning('TOML check: %s', warning)
    for conflict in conflicts:
        LOG.warning('Conflict winner: %s | %s loses to %s (priority=%s)',
                    conflict['resource'], ', '.join(conflict['losers']), conflict['winner'], conflict['winner_priority'])
    return overlay


def set_mod_enabled(root, name, enabled):
    ensure_game_stopped(root)
    if has_recovery_artifacts(root):
        raise RuntimeError('Recover the previous session before changing mod settings')
    mod_name, source_type, mod_path = _safe_mod_entry(root, name)
    if source_type == 'zip':
        configured = read_load_order(root)
        if configured is None:
            archive = Path(root) / 'data.pack'
            archive_names = set()
            if archive.is_file() and not archive.is_symlink():
                with archive.open('rb') as src:
                    archive_names = {record[0] for record in entries(src)}
            _overlay, current_rows, _conflicts = analyze_mods(root, archive_names)
            configured = [{'name': row['name'], 'enabled': bool(row['enabled'])} for row in current_rows]
        matched = False
        for entry in configured:
            if entry['name'].casefold() == mod_name.casefold():
                entry['name'] = mod_name
                entry['enabled'] = enabled
                matched = True
                break
        if not matched:
            configured.append({'name': mod_name, 'enabled': enabled})
        save_config(root, configured)
        LOG.info('Mod %s [zip] is now %s (saved in modloader/config.toml)', mod_name, 'enabled' if enabled else 'disabled')
        return

    manifest = mod_path / 'mod.toml'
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
            if entry['name'].casefold() == mod_path.name.casefold():
                entry['name'] = mod_path.name
                entry['enabled'] = enabled
                matched = True
                break
        if not matched:
            configured.append({'name': mod_path.name, 'enabled': enabled})
        save_config(root, configured)
    LOG.info('Mod %s is now %s', mod_path.name, 'enabled' if enabled else 'disabled')


def set_load_order_cli(root, ordered_names):
    """Set mod priority order in modloader/config.toml from the command line."""
    root = Path(root)
    ensure_game_stopped(root)
    if has_recovery_artifacts(root):
        raise RuntimeError('Recover the previous session before changing mod load order')
    if not ordered_names:
        raise ValueError('Provide at least one mod name for --set-order')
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
        mod_name, _source_type, _mod_path = _safe_mod_entry(root, raw_name)
        key = mod_name.casefold()
        if key in seen:
            raise ValueError(f'Duplicate mod in --set-order: {raw_name}')
        seen.add(key)
        row = current_by_key.get(key)
        result.append({'name': mod_name, 'enabled': bool(row['enabled']) if row else True})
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
        mod_name, _source_type, _mod_path = _safe_mod_entry(root, item)
        if mod_name.casefold() in folded:
            raise ValueError(f'Duplicate mod in profile {name}: {item}')
        folded.add(mod_name.casefold())
        selected.append(mod_name)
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
    vanilla_toml_loader = _build_vanilla_toml_loader(root)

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
            } | {'scripts'}
        )
        if has_single_wrapper:
            mod_name = next(iter(top_segments))
            rel_entries = [(info, '/'.join(parts[1:])) for info, parts in file_entries]
        else:
            mod_name = re.sub(r'[^A-Za-z0-9_-]+', '_', zip_path.stem).strip('_-') or 'InstalledMod'
            rel_entries = [(info, '/'.join(parts)) for info, parts in file_entries]

        if not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_-]{0,63}', mod_name):
            raise ValueError(f'Invalid mod folder name {mod_name!r}; use letters, numbers, _ or - (max 64 chars)')
        if any(
            existing.name.casefold() == mod_name.casefold() or
            (existing.is_file() and existing.suffix.lower() == '.zip' and existing.stem.casefold() == mod_name.casefold())
            for existing in mods_folder.iterdir()
        ):
            raise FileExistsError(f'Mod already exists in mods/: {mod_name}')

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
                    doc = tomllib.loads(target.read_text(encoding='utf-8-sig'))
                    m_errs, m_warns = validate_mod_manifest_toml(doc, mod_name, loader_version=VERSION)
                    if m_errs:
                        raise ValueError(m_errs[0])
                    for warn in m_warns:
                        LOG.warning('TOML check: %s', warn)
                    cfg = doc.get('mod', {})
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
                        text = target.read_text(encoding='utf-8-sig')
                        errs, warns = validate_resource_toml_against_vanilla(
                            rel, text, vanilla_toml_loader(rel))
                        for warn in warns:
                            LOG.warning('TOML check: %s', warn)
                        if errs:
                            raise ValueError(errs[0])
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
