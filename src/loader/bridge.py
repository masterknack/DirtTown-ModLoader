"""Session metadata, IPC status readers, and process injection for dt_hook.dll."""
import ctypes
import logging
import os
import re
import tempfile
import threading
import time
import uuid
from ctypes import wintypes
from pathlib import Path

from .config import VERSION, runtime_dir
from .monitor import matching_process_state
from .telemetry import capture_hook_error

LOG = logging.getLogger('modloader')
HOOK_DLL = 'dt_hook.dll'
MANIFEST_NAME = 'active-mods.tsv'
MANIFEST_MAGIC_V3 = 'DIRTTOWN_MODS_V3'
MANIFEST_MAGIC = 'DIRTTOWN_MODS_V4'
MENU_MANIFEST_MAGIC = 'DIRTTOWN_MODS_V5'
MENU_MANAGE_MANIFEST_MAGIC = 'DIRTTOWN_MODS_V6'
PENDING_CONFIG_MAGIC = 'DIRTTOWN_PENDING_CONFIG_V1'
ONBOARDING_CHOICE_MAGIC = 'DIRTTOWN_ONBOARDING_V1'
RESOURCE_API_NAME = 'resource-api.tsv'
RESOURCE_API_MAGIC_V1 = 'DIRTTOWN_RESOURCE_API_V1'
RESOURCE_API_MAGIC_V2 = 'DIRTTOWN_RESOURCE_API_V2'
RESOURCE_API_MAGIC = 'DIRTTOWN_RESOURCE_API_V3'
MENU_RESOURCE_API_MAGIC = 'DIRTTOWN_RESOURCE_API_V4'
HOOK_STATUS_MAGIC = 'DIRTTOWN_HOOK_V1'
HOOK_VERSION = VERSION


def _hex_text(value):
    return value.encode('utf-8').hex().upper()


def _valid_session_id(value):
    return isinstance(value, str) and re.fullmatch(r'[0-9a-f]{32}', value) is not None


def _valid_sha256(value):
    return isinstance(value, str) and re.fullmatch(r'[0-9a-f]{64}', value) is not None


def _valid_relative_path(value):
    if (not isinstance(value, str) or not value or value.startswith(('/', '\\')) or
            ':' in value or any(ord(character) < 32 for character in value)):
        return False
    parts = value.replace('\\', '/').split('/')
    return all(part not in ('', '.', '..') for part in parts)


def _valid_mod_folder_name(value):
    return (isinstance(value, str) and bool(value) and '/' not in value and '\\' not in value
            and ':' not in value and value not in {'.', '..'}
            and all(ord(character) >= 32 for character in value))


def _source_owner_segment(source_relative):
    """Return the mod-name path segment from '<mod>/...' or '@zip/<mod>/...'."""
    if not isinstance(source_relative, str):
        return ''
    trimmed = source_relative[5:] if source_relative.startswith('@zip/') else source_relative
    if '/' not in trimmed:
        return ''
    return trimmed.split('/', 1)[0]


def write_active_mods(root, overlay, log_path, session_id=None, mod_ids=None,
                      file_hashes=None, archive_hash=None, overlay_mode='ARCHIVE',
                      native_menu=False, catalog=None, profile_name=None,
                      available_profiles=None, debug_mode=False, scripts=None,
                      telemetry_enabled=False, onboarding=None):
    """Atomically write active mod metadata into modloader/.runtime/active-mods.tsv."""
    session_id = session_id or uuid.uuid4().hex
    if not _valid_session_id(session_id):
        raise ValueError('Session ID must be 32 lowercase hexadecimal characters')
    mod_ids = dict(mod_ids or {})
    file_hashes = file_hashes or {}
    if overlay_mode not in {'ARCHIVE', 'DYNAMIC'}:
        raise ValueError('Overlay mode must be ARCHIVE or DYNAMIC')
    if type(native_menu) is not bool:
        raise ValueError('native_menu must be a boolean')
    if type(debug_mode) is not bool:
        raise ValueError('debug_mode must be a boolean')
    if catalog is not None and not native_menu:
        raise ValueError('Catalog metadata requires native_menu=True')
    if profile_name is not None and (
            not isinstance(profile_name, str) or not profile_name or
            any(ord(character) < 32 for character in profile_name)):
        raise ValueError('Invalid profile name for active mod manifest')
    if any(not isinstance(name, str) or not name or not isinstance(mod_id, str) or not mod_id
           for name, mod_id in mod_ids.items()):
        raise ValueError('Every active mod must have a non-empty name and mod ID')
    if len({mod_id.casefold() for mod_id in mod_ids.values()}) != len(mod_ids):
        raise ValueError('Active mod IDs must be unique')
    if set(file_hashes) != set(overlay):
        raise ValueError('A verified SHA-256 hash is required for every effective override')
    if any(not _valid_sha256(value) for value in file_hashes.values()):
        raise ValueError('Override hashes must be lowercase SHA-256 values')
    if not _valid_sha256(archive_hash):
        raise ValueError('A verified SHA-256 hash is required for the prepared archive')
    if any(not isinstance(mod_ids.get(owner, owner), str) or not mod_ids.get(owner, owner)
           for owner, _source in overlay.values()):
        raise ValueError('Every active override must have a non-empty mod ID')

    folder = runtime_dir(root, create=True)
    destination = folder / MANIFEST_NAME
    if destination.is_symlink():
        raise ValueError(f'{MANIFEST_NAME} must not be a symlink')
    if destination.exists() and not destination.is_file():
        raise ValueError(f'{MANIFEST_NAME} must be a regular file')

    counts = {name: 0 for name in mod_ids}
    source_paths = {}
    mods_root = Path(root) / 'mods'
    zip_mods_root = None
    if overlay_mode == 'DYNAMIC':
        if mods_root.is_symlink() or not mods_root.is_dir():
            raise ValueError('Dynamic overlays require a regular mods directory')
        mods_root = mods_root.resolve(strict=True)
        zip_stage = folder / 'zip-mods'
        if zip_stage.is_symlink():
            raise ValueError('Runtime zip-mods directory must not be a symlink')
        if zip_stage.is_dir():
            zip_mods_root = zip_stage.resolve(strict=True)
    for mod_name, _source in overlay.values():
        if not isinstance(mod_name, str) or not mod_name:
            raise ValueError('Every effective override must have a non-empty mod name')
        mod_ids.setdefault(mod_name, mod_name)
        counts.setdefault(mod_name, 0)
        counts[mod_name] = counts.get(mod_name, 0) + 1
    if overlay_mode == 'DYNAMIC':
        for relative, (owner, source) in overlay.items():
            source_path = Path(source)
            if source_path.is_symlink() or not source_path.is_file():
                raise ValueError(f'Dynamic override source must be a regular file: {source_path}')
            resolved_source = source_path.resolve(strict=True)
            source_relative = None
            try:
                source_relative = resolved_source.relative_to(mods_root).as_posix()
            except ValueError:
                if zip_mods_root is not None:
                    try:
                        source_relative = '@zip/' + resolved_source.relative_to(zip_mods_root).as_posix()
                    except ValueError:
                        source_relative = None
            if source_relative is None:
                raise ValueError(f'Dynamic override source must stay inside {mods_root}: {source_path}')
            if (not _valid_relative_path(source_relative) or
                    _source_owner_segment(source_relative).casefold() != owner.casefold()):
                raise ValueError(f'Dynamic override source does not belong to mod {owner}: {source_path}')
            source_paths[relative] = source_relative

    catalog_rows = []
    catalog_file_rows = []
    catalog_script_rows = []
    catalog_meta_rows = []
    catalog_error_rows = []
    available_profile_rows = []
    script_rows = []
    if scripts:
        seen_scripts = set()
        for item in scripts:
            if not isinstance(item, dict):
                raise ValueError('Script entries must be dictionaries')
            s_mod_id = item.get('mod_id')
            s_mod_name = item.get('mod_name')
            s_source = item.get('source_path')
            s_sha256 = item.get('sha256')
            s_rank = item.get('priority_rank', 0)
            if (not isinstance(s_mod_id, str) or not s_mod_id or
                    not _valid_mod_folder_name(s_mod_name) or
                    not _valid_relative_path(s_source) or '\\' in s_source or
                    not s_source.casefold().endswith('.lua') or
                    _source_owner_segment(s_source).casefold() != s_mod_name.casefold() or
                    not _valid_sha256(s_sha256) or
                    type(s_rank) is not int or s_rank < 0 or s_rank > 1_000_000):
                raise ValueError(f'Invalid script entry in active mod manifest: {s_source!r}')
            s_key = s_source.casefold()
            if s_key in seen_scripts:
                raise ValueError(f'Duplicate script path in active mod manifest: {s_source}')
            seen_scripts.add(s_key)
            script_rows.append(
                f'SCRIPT\t{_hex_text(s_mod_id)}\t{_hex_text(s_mod_name)}\t'
                f'{_hex_text(s_source)}\t{s_sha256}\t{s_rank}'
            )
    if catalog is not None:
        seen_cat_names = set()
        seen_cat_ids = set()
        cat_by_name = {}
        for order_index, entry in enumerate(catalog):
            if not isinstance(entry, dict):
                raise ValueError('Catalog entries must be dictionaries')
            cat_name = entry.get('name')
            cat_id = entry.get('id', cat_name)
            cat_enabled = entry.get('enabled')
            cat_in_profile = entry.get('in_profile', True)
            cat_priority = entry.get('priority', 0)
            cat_overrides = entry.get('overrides', counts.get(cat_name, 0))
            cat_files = entry.get('files', [])
            cat_scripts = entry.get('scripts', [])
            cat_error = entry.get('validation_error', '') or ''
            cat_display_name = entry.get('display_name', '') or ''
            cat_version = entry.get('version', '') or ''
            cat_author = entry.get('author', '') or ''
            cat_description = entry.get('description', '') or ''
            if (not _valid_mod_folder_name(cat_name) or not isinstance(cat_id, str) or not cat_id or
                    any(ord(character) < 32 for character in cat_id) or
                    type(cat_enabled) is not bool or type(cat_in_profile) is not bool or
                    type(cat_priority) is not int or abs(cat_priority) > 1_000_000_000 or
                    type(cat_overrides) is not int or cat_overrides < 0 or cat_overrides > 1_000_000 or
                    not isinstance(cat_files, (list, tuple, set)) or
                    not isinstance(cat_scripts, (list, tuple, set)) or
                    any(not isinstance(text, str) or len(text) > 512 or any(ord(c) < 32 for c in text)
                        for text in (cat_error, cat_display_name, cat_version, cat_author, cat_description))):
                raise ValueError(f'Invalid catalog entry in active mod manifest: {cat_name!r}')
            name_key = cat_name.casefold()
            id_key = cat_id.casefold()
            if name_key in seen_cat_names or id_key in seen_cat_ids:
                raise ValueError(f'Duplicate mod identity in catalog: {cat_name}')
            seen_cat_names.add(name_key)
            seen_cat_ids.add(id_key)
            seen_files = set()
            clean_files = []
            for rel in sorted(cat_files):
                if not _valid_relative_path(rel) or '\\' in rel:
                    raise ValueError(f'Invalid catalog file path for {cat_name}: {rel!r}')
                rel_key = rel.casefold()
                if rel_key in seen_files:
                    raise ValueError(f'Duplicate catalog file path for {cat_name}: {rel}')
                seen_files.add(rel_key)
                clean_files.append(rel)
            seen_cat_scripts = set()
            clean_scripts = []
            for rel in sorted(cat_scripts):
                if not _valid_relative_path(rel) or '\\' in rel or not rel.casefold().endswith('.lua'):
                    raise ValueError(f'Invalid catalog script path for {cat_name}: {rel!r}')
                rel_key = rel.casefold()
                if rel_key in seen_cat_scripts:
                    raise ValueError(f'Duplicate catalog script path for {cat_name}: {rel}')
                seen_cat_scripts.add(rel_key)
                clean_scripts.append(rel)
            cat_by_name[name_key] = (cat_name, cat_id, cat_overrides)
            catalog_rows.append(
                f'CATALOG\t{_hex_text(cat_id)}\t{_hex_text(cat_name)}\t'
                f'{1 if cat_enabled else 0}\t{1 if cat_in_profile else 0}\t'
                f'{order_index}\t{cat_priority}\t{len(clean_files)}\t{cat_overrides}'
            )
            for rel in clean_files:
                catalog_file_rows.append(f'CATALOG_FILE\t{_hex_text(cat_name)}\t{_hex_text(rel)}')
            for rel in clean_scripts:
                catalog_script_rows.append(f'CATALOG_SCRIPT\t{_hex_text(cat_name)}\t{_hex_text(rel)}')
            if any((cat_display_name, cat_version, cat_author, cat_description)):
                catalog_meta_rows.append(
                    f'CATALOG_META\t{_hex_text(cat_name)}\t{_hex_text(cat_display_name)}\t'
                    f'{_hex_text(cat_version)}\t{_hex_text(cat_author)}\t{_hex_text(cat_description)}'
                )
            if cat_error:
                catalog_error_rows.append(f'CATALOG_ERROR\t{_hex_text(cat_name)}\t{_hex_text(cat_error)}')
        for name, mod_id in mod_ids.items():
            matched = cat_by_name.get(name.casefold())
            if matched is None or matched[0] != name or matched[1] != mod_id or matched[2] != counts.get(name, 0):
                raise ValueError(f'Active mod {name} does not match catalog metadata')
        if available_profiles:
            seen_profiles = set()
            for prof_name, prof_mods in sorted(available_profiles.items(), key=lambda item: item[0].casefold()):
                if (not isinstance(prof_name, str) or not prof_name or
                        any(ord(c) < 32 for c in prof_name) or prof_name.casefold() in seen_profiles):
                    raise ValueError(f'Invalid available profile in active mod manifest: {prof_name!r}')
                seen_profiles.add(prof_name.casefold())
                available_profile_rows.append(f'AVAILABLE_PROFILE\t{_hex_text(prof_name)}')
                for prof_mod in sorted(prof_mods, key=str.casefold):
                    if not _valid_mod_folder_name(prof_mod):
                        raise ValueError(f'Invalid profile mod name in active mod manifest: {prof_mod!r}')
                    available_profile_rows.append(
                        f'AVAILABLE_PROFILE_MOD\t{_hex_text(prof_name)}\t{_hex_text(prof_mod)}'
                    )

    magic = (MENU_MANAGE_MANIFEST_MAGIC if catalog is not None else
             MENU_MANIFEST_MAGIC if native_menu else MANIFEST_MAGIC)
    rows = [
        magic,
        f'SESSION\t{session_id}',
        f'ARCHIVE\t{archive_hash}',
        f'MODE\t{overlay_mode}',
        f'LOG\t{_hex_text(str(Path(log_path).resolve()))}',
    ]
    if native_menu:
        rows.append('NATIVE_MENU\tMOD_LIST')
    if catalog is not None:
        rows.append(f'DEBUG\t{1 if debug_mode else 0}')
        telemetry_state = ('BLOCKED' if onboarding and onboarding.get('telemetry_blocked')
                           else '1' if telemetry_enabled else '0')
        rows.append(f'TELEMETRY\t{telemetry_state}')
        if isinstance(onboarding, dict) and onboarding.get('mode') in {'FIRST_RUN', 'WHATS_NEW'}:
            onb_ver = str(onboarding.get('version') or VERSION)[:48]
            rows.append(f'ONBOARDING\t{onboarding["mode"]}\t{_hex_text(onb_ver)}')
            for line in list(onboarding.get('bullets') or ())[:10]:
                cleaned = ' '.join(str(line).replace('\r', ' ').replace('\n', ' ').split())[:280]
                if cleaned:
                    rows.append(f'ONBOARDING_LINE\t{_hex_text(cleaned)}')
    if catalog is not None and profile_name:
        rows.append(f'PROFILE\t{_hex_text(profile_name)}')
    rows.extend(
        f'MOD\t{_hex_text(mod_ids.get(name, name))}\t{_hex_text(name)}\t{count}'
        for name, count in sorted(counts.items())
    )
    rows.extend(
        f'FILE\t{_hex_text(relative)}\t{_hex_text(mod_ids.get(owner, owner))}\t'
        f'{_hex_text(owner)}\t{file_hashes[relative]}\t{_hex_text(source_paths.get(relative, ""))}'
        for relative, (owner, _source) in sorted(overlay.items())
    )
    rows.extend(catalog_rows)
    rows.extend(catalog_file_rows)
    rows.extend(catalog_script_rows)
    rows.extend(catalog_meta_rows)
    rows.extend(catalog_error_rows)
    rows.extend(script_rows)
    rows.extend(available_profile_rows)
    payload = ('\n'.join(rows) + '\n').encode('ascii')

    descriptor, temporary = tempfile.mkstemp(prefix='.active-mods-', suffix='.tmp', dir=folder)
    try:
        with os.fdopen(descriptor, 'wb') as stream:
            stream.write(payload)
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(temporary, destination)
    except BaseException:
        try:
            os.unlink(temporary)
        except OSError:
            pass
        raise
    return destination


def read_active_mods_manifest(path):
    """Read the session manifest used to validate the in-game resource API."""
    path = Path(path)
    if path.is_symlink() or not path.is_file():
        raise ValueError('Active mod manifest must be a regular file')
    if path.stat().st_size > 8 * 1024 * 1024:
        raise ValueError('Active mod manifest exceeds 8 MiB')
    try:
        lines = path.read_text(encoding='ascii').splitlines()
    except (OSError, UnicodeError) as error:
        raise ValueError(f'Could not read active mod manifest: {error}') from error
    versions = {
        MANIFEST_MAGIC_V3: 3, MANIFEST_MAGIC: 4,
        MENU_MANIFEST_MAGIC: 5, MENU_MANAGE_MANIFEST_MAGIC: 6,
    }
    if not lines or lines[0] not in versions:
        raise ValueError('Unsupported active mod manifest format')
    manifest_version = versions[lines[0]]

    def decode_text(value, label):
        if not re.fullmatch(r'(?:[0-9A-Fa-f]{2})+', value or ''):
            raise ValueError(f'Invalid encoded {label} in active mod manifest')
        try:
            return bytes.fromhex(value).decode('utf-8')
        except UnicodeError as error:
            raise ValueError(f'Invalid UTF-8 {label} in active mod manifest') from error

    def count(value, label):
        if not value.isdecimal() or int(value) > 1_000_000:
            raise ValueError(f'Invalid {label} in active mod manifest')
        return int(value)

    def signed_int(value, label):
        if not re.fullmatch(r'-?[0-9]+', value or ''):
            raise ValueError(f'Invalid {label} in active mod manifest')
        parsed = int(value)
        if abs(parsed) > 1_000_000_000:
            raise ValueError(f'{label} out of range in active mod manifest')
        return parsed

    session_id = None
    archive_hash = None
    log_path = None
    overlay_mode = 'ARCHIVE'
    mode_seen = False
    native_menu = False
    debug_seen = False
    debug_mode = False
    telemetry_seen = False
    telemetry_enabled = False
    telemetry_blocked = False
    onboarding_seen = False
    onboarding_mode = None
    onboarding_version = None
    onboarding_bullets = []
    profile_name = None
    mods = {}
    resources = {}
    source_paths = {}
    catalog = []
    catalog_by_name = {}
    catalog_ids = set()
    catalog_file_seen = {}
    catalog_script_seen = {}
    catalog_meta_seen = set()
    catalog_error_seen = set()
    available_profiles = {}
    available_profiles_folded = {}
    parsed_scripts = []
    seen_script_sources = set()
    for line in lines[1:]:
        if not line:
            continue
        fields = line.split('\t')
        if fields[0] in {'SESSION', 'ARCHIVE', 'LOG', 'MODE'}:
            if len(fields) != 2:
                raise ValueError(f'Malformed {fields[0]} field in active mod manifest')
            if fields[0] == 'SESSION' and session_id is None and _valid_session_id(fields[1]):
                session_id = fields[1]
            elif fields[0] == 'ARCHIVE' and archive_hash is None and _valid_sha256(fields[1]):
                archive_hash = fields[1]
            elif fields[0] == 'LOG' and log_path is None:
                log_path = decode_text(fields[1], 'log path')
            elif fields[0] == 'MODE' and manifest_version >= 4 and not mode_seen and fields[1] in {'ARCHIVE', 'DYNAMIC'}:
                overlay_mode = fields[1]
                mode_seen = True
            else:
                raise ValueError(f'Duplicate or invalid {fields[0]} field in active mod manifest')
        elif fields[0] == 'NATIVE_MENU':
            if manifest_version < 5 or native_menu or fields != ['NATIVE_MENU', 'MOD_LIST']:
                raise ValueError('Invalid native menu declaration in active mod manifest')
            native_menu = True
        elif fields[0] == 'DEBUG':
            if manifest_version < 6 or debug_seen or len(fields) != 2 or fields[1] not in {'0', '1'}:
                raise ValueError('Invalid DEBUG declaration in active mod manifest')
            debug_seen = True
            debug_mode = fields[1] == '1'
        elif fields[0] == 'TELEMETRY':
            if manifest_version < 6 or telemetry_seen or len(fields) != 2 or fields[1] not in {'0', '1', 'BLOCKED'}:
                raise ValueError('Invalid TELEMETRY declaration in active mod manifest')
            telemetry_seen = True
            telemetry_enabled = fields[1] == '1'
            telemetry_blocked = fields[1] == 'BLOCKED'
        elif fields[0] == 'ONBOARDING':
            if (manifest_version < 6 or onboarding_seen or len(fields) != 3 or
                    fields[1] not in {'FIRST_RUN', 'WHATS_NEW'}):
                raise ValueError('Invalid ONBOARDING declaration in active mod manifest')
            onboarding_seen = True
            onboarding_mode = fields[1]
            onboarding_version = decode_text(fields[2], 'onboarding version')
        elif fields[0] == 'ONBOARDING_LINE':
            if manifest_version < 6 or not onboarding_seen or len(fields) != 2 or len(onboarding_bullets) >= 10:
                raise ValueError('Invalid ONBOARDING_LINE declaration in active mod manifest')
            onboarding_bullets.append(decode_text(fields[1], 'onboarding line'))
        elif fields[0] == 'PROFILE':
            if manifest_version < 6 or profile_name is not None or len(fields) != 2:
                raise ValueError('Invalid profile declaration in active mod manifest')
            decoded_profile = decode_text(fields[1], 'profile name')
            if not decoded_profile or any(ord(character) < 32 for character in decoded_profile):
                raise ValueError('Invalid profile name in active mod manifest')
            profile_name = decoded_profile
        elif fields[0] == 'MOD':
            if len(fields) != 4:
                raise ValueError('Malformed mod row in active mod manifest')
            mod_id = decode_text(fields[1], 'mod ID')
            name = decode_text(fields[2], 'mod name')
            key = mod_id.casefold()
            if not mod_id or not name or key in mods:
                raise ValueError('Duplicate or empty mod identity in active mod manifest')
            mods[key] = {'id': mod_id, 'name': name, 'overrides': count(fields[3], 'override count')}
        elif fields[0] == 'FILE':
            expected_field_count = 6 if manifest_version >= 4 else 5
            if len(fields) != expected_field_count or not _valid_sha256(fields[4]):
                raise ValueError('Malformed resource row in active mod manifest')
            relative = decode_text(fields[1], 'resource path')
            mod_id = decode_text(fields[2], 'resource mod ID')
            mod_name = decode_text(fields[3], 'resource mod name')
            key = relative.casefold()
            if (not relative or relative.startswith('/') or relative.endswith('/') or '\\' in relative
                    or ':' in relative or any(part in ('', '.', '..') for part in relative.split('/'))
                    or any(ord(character) < 32 for character in relative) or key in resources):
                raise ValueError('Invalid or duplicate resource path in active mod manifest')
            if not mod_id or not mod_name:
                raise ValueError('Empty mod identity in active mod resource row')
            resources[key] = (relative, mod_id, mod_name, fields[4])
            source_relative = decode_text(fields[5], 'resource source path') if manifest_version >= 4 and fields[5] else ''
            if source_relative and (not _valid_relative_path(source_relative) or
                                    _source_owner_segment(source_relative).casefold() != mod_name.casefold()):
                raise ValueError('Invalid or misattributed resource source path in active mod manifest')
            if overlay_mode == 'DYNAMIC' and not source_relative:
                raise ValueError('Dynamic resource row is missing its source path')
            if source_relative:
                source_paths[relative] = source_relative
        elif fields[0] == 'CATALOG':
            if manifest_version < 6 or len(fields) != 9:
                raise ValueError('Malformed catalog row in active mod manifest')
            cat_id = decode_text(fields[1], 'catalog mod ID')
            cat_name = decode_text(fields[2], 'catalog mod name')
            if (not cat_id or not _valid_mod_folder_name(cat_name) or
                    fields[3] not in {'0', '1'} or fields[4] not in {'0', '1'}):
                raise ValueError('Invalid catalog mod fields in active mod manifest')
            order_index = count(fields[5], 'catalog order index')
            if order_index != len(catalog):
                raise ValueError('Non-sequential catalog order index in active mod manifest')
            cat_priority = signed_int(fields[6], 'catalog priority')
            total_files = count(fields[7], 'catalog file count')
            cat_overrides = count(fields[8], 'catalog override count')
            name_key = cat_name.casefold()
            id_key = cat_id.casefold()
            if name_key in catalog_by_name or id_key in catalog_ids:
                raise ValueError('Duplicate mod identity in active mod catalog')
            entry = {
                'id': cat_id, 'name': cat_name,
                'enabled': fields[3] == '1', 'in_profile': fields[4] == '1',
                'order_index': order_index, 'priority': cat_priority,
                'total_files': total_files, 'overrides': cat_overrides,
                'files': [], 'scripts': [], 'display_name': '', 'version': '', 'author': '',
                'description': '', 'validation_error': '',
            }
            catalog.append(entry)
            catalog_by_name[name_key] = entry
            catalog_ids.add(id_key)
            catalog_file_seen[name_key] = set()
            catalog_script_seen[name_key] = set()
        elif fields[0] == 'CATALOG_FILE':
            if manifest_version < 6 or len(fields) != 3:
                raise ValueError('Malformed catalog file row in active mod manifest')
            cat_name = decode_text(fields[1], 'catalog file mod name')
            rel = decode_text(fields[2], 'catalog file path')
            name_key = cat_name.casefold()
            entry = catalog_by_name.get(name_key)
            if (entry is None or entry['name'] != cat_name or
                    not _valid_relative_path(rel) or '\\' in rel or rel.endswith('/')):
                raise ValueError('Invalid catalog file reference in active mod manifest')
            rel_key = rel.casefold()
            if rel_key in catalog_file_seen[name_key]:
                raise ValueError('Duplicate catalog file path in active mod manifest')
            catalog_file_seen[name_key].add(rel_key)
            entry['files'].append(rel)
        elif fields[0] == 'CATALOG_SCRIPT':
            if manifest_version < 6 or len(fields) != 3:
                raise ValueError('Malformed catalog script row in active mod manifest')
            cat_name = decode_text(fields[1], 'catalog script mod name')
            rel = decode_text(fields[2], 'catalog script path')
            name_key = cat_name.casefold()
            entry = catalog_by_name.get(name_key)
            if (entry is None or entry['name'] != cat_name or
                    not _valid_relative_path(rel) or '\\' in rel or
                    not rel.casefold().endswith('.lua')):
                raise ValueError('Invalid catalog script reference in active mod manifest')
            rel_key = rel.casefold()
            if rel_key in catalog_script_seen[name_key]:
                raise ValueError('Duplicate catalog script path in active mod manifest')
            catalog_script_seen[name_key].add(rel_key)
            entry['scripts'].append(rel)
        elif fields[0] == 'CATALOG_META':
            if manifest_version < 6 or len(fields) != 6:
                raise ValueError('Malformed catalog metadata row in active mod manifest')
            cat_name = decode_text(fields[1], 'catalog metadata mod name')
            name_key = cat_name.casefold()
            entry = catalog_by_name.get(name_key)
            if entry is None or entry['name'] != cat_name or name_key in catalog_meta_seen:
                raise ValueError('Invalid or duplicate catalog metadata row in active mod manifest')
            catalog_meta_seen.add(name_key)
            decoded_meta = [decode_text(value, 'catalog metadata field') if value else '' for value in fields[2:6]]
            if any(len(text) > 512 or any(ord(c) < 32 for c in text) for text in decoded_meta):
                raise ValueError('Invalid catalog metadata text in active mod manifest')
            entry['display_name'], entry['version'], entry['author'], entry['description'] = decoded_meta
        elif fields[0] == 'CATALOG_ERROR':
            if manifest_version < 6 or len(fields) != 3:
                raise ValueError('Malformed catalog error row in active mod manifest')
            cat_name = decode_text(fields[1], 'catalog error mod name')
            name_key = cat_name.casefold()
            entry = catalog_by_name.get(name_key)
            if entry is None or entry['name'] != cat_name or name_key in catalog_error_seen:
                raise ValueError('Invalid or duplicate catalog error row in active mod manifest')
            error_text = decode_text(fields[2], 'catalog error text')
            if not error_text or len(error_text) > 512 or any(ord(c) < 32 for c in error_text):
                raise ValueError('Invalid catalog error message in active mod manifest')
            catalog_error_seen.add(name_key)
            entry['validation_error'] = error_text
        elif fields[0] == 'SCRIPT':
            if manifest_version < 4 or len(fields) != 6 or not _valid_sha256(fields[4]):
                raise ValueError('Malformed script row in active mod manifest')
            s_mod_id = decode_text(fields[1], 'script mod ID')
            s_mod_name = decode_text(fields[2], 'script mod name')
            s_source = decode_text(fields[3], 'script source path')
            s_rank = count(fields[5], 'script priority rank')
            if (not s_mod_id or not _valid_mod_folder_name(s_mod_name) or
                    not _valid_relative_path(s_source) or '\\' in s_source or
                    not s_source.casefold().endswith('.lua') or
                    _source_owner_segment(s_source).casefold() != s_mod_name.casefold() or
                    s_source.casefold() in seen_script_sources):
                raise ValueError('Invalid or duplicate script row in active mod manifest')
            seen_script_sources.add(s_source.casefold())
            parsed_scripts.append({
                'mod_id': s_mod_id,
                'mod_name': s_mod_name,
                'source_path': s_source,
                'sha256': fields[4],
                'priority_rank': s_rank,
            })
        elif fields[0] == 'AVAILABLE_PROFILE':
            if manifest_version < 6 or len(fields) != 2:
                raise ValueError('Malformed available profile row in active mod manifest')
            prof_name = decode_text(fields[1], 'available profile name')
            prof_key = prof_name.casefold()
            if not prof_name or any(ord(c) < 32 for c in prof_name) or prof_key in available_profiles_folded:
                raise ValueError('Invalid or duplicate available profile in active mod manifest')
            available_profiles_folded[prof_key] = prof_name
            available_profiles[prof_name] = []
        elif fields[0] == 'AVAILABLE_PROFILE_MOD':
            if manifest_version < 6 or len(fields) != 3:
                raise ValueError('Malformed available profile mod row in active mod manifest')
            prof_name = decode_text(fields[1], 'available profile name')
            mod_name = decode_text(fields[2], 'available profile mod name')
            canonical_prof = available_profiles_folded.get(prof_name.casefold())
            if canonical_prof != prof_name or not _valid_mod_folder_name(mod_name):
                raise ValueError('Invalid available profile mod entry in active mod manifest')
            available_profiles[prof_name].append(mod_name)
        else:
            raise ValueError(f'Unknown row in active mod manifest: {fields[0]}')

    if (session_id is None or archive_hash is None or log_path is None or
            (manifest_version >= 4 and not mode_seen) or (manifest_version >= 5 and not native_menu)):
        raise ValueError('Active mod manifest is incomplete')
    if overlay_mode == 'DYNAMIC' and len(source_paths) != len(resources):
        raise ValueError('Every dynamic resource must have exactly one mod source path')
    if overlay_mode == 'ARCHIVE' and source_paths:
        raise ValueError('Archive manifest must not contain dynamic source paths')
    actual_counts = {key: 0 for key in mods}
    for _path, mod_id, mod_name, _sha256 in resources.values():
        mod = mods.get(mod_id.casefold())
        if mod is None or mod['name'] != mod_name:
            raise ValueError('Resource row refers to an unknown mod in active mod manifest')
        actual_counts[mod_id.casefold()] += 1
    if any(mod['overrides'] != actual_counts[key] for key, mod in mods.items()):
        raise ValueError('Mod override counts do not match manifest resource rows')
    if manifest_version >= 6:
        for entry in catalog:
            if len(entry['files']) != entry['total_files']:
                raise ValueError('Catalog file counts do not match CATALOG_FILE rows')
        for mod in mods.values():
            entry = catalog_by_name.get(mod['name'].casefold())
            if entry is None or entry['name'] != mod['name'] or entry['id'] != mod['id'] or entry['overrides'] != mod['overrides']:
                raise ValueError('Active mod row does not match catalog in active mod manifest')
    return {
        'session_id': session_id,
        'archive_sha256': archive_hash,
        'overlay_mode': overlay_mode,
        'native_menu': native_menu,
        'debug': debug_mode,
        'telemetry_enabled': telemetry_enabled,
        'telemetry_blocked': telemetry_blocked,
        'onboarding': (
            {'mode': onboarding_mode, 'version': onboarding_version, 'bullets': onboarding_bullets}
            if onboarding_seen else None
        ),
        'profile': profile_name,
        'log_path': log_path,
        'mods': {row['name']: row['id'] for row in mods.values()},
        'resources': {relative: (name, mod_id, sha256)
                      for relative, mod_id, name, sha256 in resources.values()},
        'source_paths': source_paths,
        'catalog': catalog,
        'scripts': parsed_scripts,
        'available_profiles': available_profiles,
    }


def read_pending_mod_config(path, *, session_id=None, pid=None):
    """Read and validate pending config changes saved by the in-game MODS panel."""
    path = Path(path)
    if path.is_symlink() or not path.is_file():
        raise ValueError('Pending mod config must be a regular file')
    if path.stat().st_size > 1024 * 1024:
        raise ValueError('Pending mod config exceeds 1 MiB')
    try:
        lines = path.read_text(encoding='ascii').splitlines()
    except (OSError, UnicodeError) as error:
        raise ValueError(f'Could not read pending mod config: {error}') from error
    if not lines or lines[0] != PENDING_CONFIG_MAGIC:
        raise ValueError('Unsupported pending mod config format')

    parsed_session = None
    parsed_pid = None
    action = None
    overlay_mode = None
    profile_seen = False
    profile_name = None
    debug_seen = False
    debug_mode = None
    entries = []
    seen = set()
    for line in lines[1:]:
        if not line:
            continue
        fields = line.split('\t')
        kind = fields[0]
        if kind == 'SESSION':
            if len(fields) != 2 or parsed_session is not None or not _valid_session_id(fields[1]):
                raise ValueError('Invalid SESSION field in pending mod config')
            parsed_session = fields[1]
        elif kind == 'PID':
            if len(fields) != 2 or parsed_pid is not None or not fields[1].isdecimal():
                raise ValueError('Invalid PID field in pending mod config')
            value = int(fields[1])
            if value <= 0 or value > 0xFFFFFFFF:
                raise ValueError('PID out of range in pending mod config')
            parsed_pid = value
        elif kind == 'ACTION':
            if len(fields) != 2 or action is not None or fields[1] not in {'SAVE', 'APPLY_AND_RESTART'}:
                raise ValueError('Invalid ACTION field in pending mod config')
            action = fields[1]
        elif kind == 'MODE':
            if len(fields) != 2 or overlay_mode is not None or fields[1] not in {'ARCHIVE', 'DYNAMIC'}:
                raise ValueError('Invalid MODE field in pending mod config')
            overlay_mode = fields[1]
        elif kind == 'DEBUG':
            if len(fields) != 2 or debug_seen or fields[1] not in {'0', '1'}:
                raise ValueError('Invalid DEBUG field in pending mod config')
            debug_seen = True
            debug_mode = fields[1] == '1'
        elif kind == 'PROFILE':
            if len(fields) != 2 or profile_seen:
                raise ValueError('Invalid PROFILE field in pending mod config')
            profile_seen = True
            if fields[1]:
                if not re.fullmatch(r'(?:[0-9A-Fa-f]{2})+', fields[1]):
                    raise ValueError('Invalid encoded profile name in pending mod config')
                try:
                    decoded_profile = bytes.fromhex(fields[1]).decode('utf-8')
                except UnicodeError as error:
                    raise ValueError('Invalid UTF-8 profile name in pending mod config') from error
                if not decoded_profile or any(ord(character) < 32 for character in decoded_profile):
                    raise ValueError('Invalid profile name in pending mod config')
                profile_name = decoded_profile
            else:
                profile_name = ''
        elif kind == 'MOD':
            if len(fields) != 3 or fields[2] not in {'0', '1'}:
                raise ValueError('Invalid MOD row in pending mod config')
            if not re.fullmatch(r'(?:[0-9A-Fa-f]{2})+', fields[1]):
                raise ValueError('Invalid encoded mod name in pending mod config')
            try:
                name = bytes.fromhex(fields[1]).decode('utf-8')
            except UnicodeError as error:
                raise ValueError('Invalid UTF-8 mod name in pending mod config') from error
            if not _valid_mod_folder_name(name):
                raise ValueError(f'Unsafe mod name in pending mod config: {name!r}')
            key = name.casefold()
            if key in seen:
                raise ValueError(f'Duplicate mod in pending mod config: {name}')
            seen.add(key)
            entries.append({'name': name, 'enabled': fields[2] == '1'})
        else:
            raise ValueError(f'Unknown row in pending mod config: {kind}')

    if parsed_session is None or parsed_pid is None or action is None:
        raise ValueError('Pending mod config is incomplete')
    if session_id is not None and parsed_session != session_id:
        raise ValueError('Pending mod config belongs to a different session')
    if pid is not None and parsed_pid != pid:
        raise ValueError('Pending mod config belongs to a different process')
    return {
        'session_id': parsed_session,
        'pid': parsed_pid,
        'action': action,
        'overlay_mode': overlay_mode,
        'profile': profile_name if profile_seen else None,
        'debug': debug_mode if debug_seen else None,
        'mods': entries,
    }


def find_pending_mod_config(directory, session_id, pid=None):
    """Find the newest valid pending mod configuration file for this session."""
    folder = Path(directory)
    if folder.is_symlink() or not folder.is_dir():
        return None
    candidates = []
    for path in folder.glob('pending-config.*.tsv'):
        match = re.fullmatch(r'pending-config\.(\d+)\.tsv', path.name)
        if not match or path.is_symlink() or not path.is_file():
            continue
        file_pid = int(match.group(1))
        if pid is not None and file_pid != pid:
            continue
        try:
            mtime = path.stat().st_mtime_ns
        except OSError:
            continue
        candidates.append((mtime, file_pid, path))
    for _mtime, file_pid, path in sorted(candidates, reverse=True):
        try:
            return read_pending_mod_config(path, session_id=session_id, pid=file_pid)
        except ValueError as error:
            LOG.warning('Ignoring invalid pending mod config %s: %s', path.name, error)
    return None


def resource_api_status_path(path, pid):
    """Return the per-process status file written by the in-process resource hook."""
    if path is None:
        return None
    if type(pid) is not int or pid <= 0:
        raise ValueError('Game PID must be a positive integer')
    path = Path(path)
    return path.with_name(f'{path.stem}.{pid}{path.suffix}')


def lua_log_path(path, pid):
    """Return the per-process Lua CLI log stream file written by dt_hook.dll."""
    if path is None:
        return None
    if type(pid) is not int or pid <= 0:
        raise ValueError('Game PID must be a positive integer')
    return Path(path).parent / f'lua-log.{pid}.tsv'


def read_lua_log_entries(path, offset=0, *, session_id=None, max_chunk_bytes=1024 * 1024):
    """Incrementally read complete session-bound Lua log rows from lua-log.<PID>.tsv."""
    path = Path(path)
    if path.is_symlink():
        raise ValueError('Lua log stream must not be a symlink')
    if not path.exists():
        return [], offset
    if not path.is_file():
        raise ValueError('Lua log stream must be a regular file')
    file_size = path.stat().st_size
    if offset < 0 or file_size < offset:
        offset = 0
    if file_size == offset:
        return [], offset
    with path.open('rb') as handle:
        handle.seek(offset)
        data = handle.read(max_chunk_bytes)
    last_nl = data.rfind(b'\n')
    if last_nl < 0:
        return [], offset
    chunk = data[:last_nl + 1]
    new_offset = offset + len(chunk)
    entries = []
    for raw_line in chunk.split(b'\n')[:-1]:
        raw_line = raw_line.rstrip(b'\r')
        if not raw_line:
            continue
        try:
            text_line = raw_line.decode('ascii')
        except UnicodeDecodeError:
            continue
        fields = text_line.split('\t')
        if len(fields) != 4:
            continue
        row_session, level, hex_mod, hex_msg = fields
        if session_id is not None and row_session != session_id:
            continue
        if level not in {'DEBUG', 'INFO', 'WARN', 'ERROR'}:
            continue
        try:
            mod_id = bytes.fromhex(hex_mod).decode('utf-8') if hex_mod else 'lua'
            message = bytes.fromhex(hex_msg).decode('utf-8') if hex_msg else ''
        except (ValueError, UnicodeDecodeError):
            continue
        mod_id = ''.join(ch if ord(ch) >= 32 else ' ' for ch in mod_id).strip() or 'lua'
        message = ''.join(ch if ord(ch) >= 32 else ' ' for ch in message)
        entries.append((level, mod_id, message))
    return entries, new_offset


def read_resource_api_status(path, *, session_id=None, pid=None,
                             expected_archive_hash=None, expected_mods=None,
                             expected_resources=None, expected_overlay_mode=None,
                             expected_native_menu=None):
    """Read and validate the live status published by the game's resource-open hook."""
    path = Path(path)
    if path.is_symlink() or not path.is_file():
        raise ValueError('Resource API status must be a regular file')
    if path.stat().st_size > 8 * 1024 * 1024:
        raise ValueError('Resource API status exceeds 8 MiB')
    try:
        lines = path.read_text(encoding='ascii').splitlines()
    except (OSError, UnicodeError) as error:
        raise ValueError(f'Could not read resource API status: {error}') from error
    versions = {RESOURCE_API_MAGIC_V1: 1, RESOURCE_API_MAGIC_V2: 2,
                RESOURCE_API_MAGIC: 3, MENU_RESOURCE_API_MAGIC: 4}
    if not lines or lines[0] not in versions:
        raise ValueError('Unsupported resource API status format')
    api_version = versions[lines[0]]
    native_menu = None

    scalars = {}
    raw_mods = {}
    raw_resources = {}
    parser_errors = []
    api_events = []
    event_sequences = set()
    summary = None
    events_dropped = None

    def count(value, label, maximum=1_000_000):
        if not value.isdecimal():
            raise ValueError(f'Invalid {label} in resource API status')
        parsed = int(value)
        if parsed > maximum:
            raise ValueError(f'{label} exceeds its supported range')
        return parsed

    def decoded_text(value, label):
        try:
            if not value or len(value) % 2:
                raise ValueError
            return bytes.fromhex(value).decode('utf-8')
        except (ValueError, UnicodeError) as error:
            raise ValueError(f'Invalid encoded {label} in resource API status') from error

    def valid_resource_path(value):
        if (not value or value.startswith('/') or value.endswith('/') or '\\' in value or ':' in value
                or any(ord(character) < 32 for character in value)):
            return False
        parts = value.split('/')
        return all(part not in ('', '.', '..') for part in parts)

    for line in lines[1:]:
        if not line:
            continue
        fields = line.split('\t')
        kind = fields[0]
        if kind in {'SESSION', 'PID', 'STATE', 'ARCHIVE', 'GAME', 'HOOK_CALLS',
                    'MOD_RESOURCE_CALLS', 'PARSER_HOOK', 'MODE', 'EVENTS_DROPPED'}:
            if len(fields) != 2 or kind in scalars:
                raise ValueError(f'Duplicate or malformed {kind} field in resource API status')
            scalars[kind] = fields[1]
        elif kind == 'NATIVE_MENU':
            if (api_version != 4 or native_menu is not None or len(fields) != 4 or
                    fields[1] != 'modloader.mod_list' or
                    fields[2] not in {'ACTIVE', 'UNAVAILABLE', 'UNSUPPORTED_BUILD'}):
                raise ValueError('Invalid native menu status')
            presses = count(fields[3], 'native menu presses', maximum=0xFFFFFFFFFFFFFFFF)
            if presses and fields[2] != 'ACTIVE':
                raise ValueError('Native menu presses require an active menu')
            native_menu = {'action': fields[1], 'state': fields[2], 'presses': presses}
        elif kind == 'SUMMARY':
            if len(fields) != 7 or summary is not None:
                raise ValueError('Duplicate or malformed summary in resource API status')
            summary = tuple(count(value, 'summary count') for value in fields[1:])
        elif kind == 'MOD':
            if len(fields) != 8:
                raise ValueError('Malformed mod row in resource API status')
            mod_id = decoded_text(fields[1], 'mod ID')
            name = decoded_text(fields[2], 'mod name')
            key = mod_id.casefold()
            if key in raw_mods or not mod_id or not name:
                raise ValueError('Duplicate or empty mod identity in resource API status')
            raw_mods[key] = {
                'id': mod_id, 'name': name,
                'read_ok': count(fields[3], 'mod read count'),
                'errors': count(fields[4], 'mod error count'),
                'not_accessed': count(fields[5], 'mod not accessed count'),
                'observed': count(fields[6], 'mod access count'),
                'overrides': count(fields[7], 'mod override count'),
            }
        elif kind == 'FILE':
            if len(fields) != 9 or not _valid_sha256(fields[4]):
                raise ValueError('Malformed resource row in resource API status')
            relative = decoded_text(fields[1], 'resource path')
            mod_id = decoded_text(fields[2], 'resource mod ID')
            mod_name = decoded_text(fields[3], 'resource mod name')
            key = relative.casefold()
            if not valid_resource_path(relative) or key in raw_resources:
                raise ValueError('Invalid or duplicate resource path in resource API status')
            attempts = count(fields[6], 'resource attempt count')
            successes = count(fields[7], 'resource success count')
            failures = count(fields[8], 'resource failure count')
            if attempts != successes + failures:
                raise ValueError('Inconsistent resource attempt counts in resource API status')
            expected_state = (
                'NOT_ACCESSED' if attempts == 0 else
                'READ_OK_WITH_ERRORS' if successes and failures else
                'READ_OK' if successes else 'READ_ERROR'
            )
            if fields[5] != expected_state:
                raise ValueError('Inconsistent resource state in resource API status')
            raw_resources[key] = {
                'path': relative, 'mod_id': mod_id, 'mod': mod_name,
                'sha256': fields[4], 'state': fields[5], 'attempts': attempts,
                'successes': successes, 'failures': failures, 'parser_errors': [],
            }
        elif kind == 'PARSER_ERROR':
            if len(fields) != 6:
                raise ValueError('Malformed parser error row in resource API status')
            relative = decoded_text(fields[1], 'parser error resource path')
            mod_id = decoded_text(fields[2], 'parser error mod ID')
            mod_name = decoded_text(fields[3], 'parser error mod name')
            message = decoded_text(fields[4], 'parser error message')
            occurrences = count(fields[5], 'parser error occurrence count')
            if (not valid_resource_path(relative) or not mod_id or not mod_name or not message or
                    len(message) > 4096 or any(ord(character) < 32 for character in message) or occurrences <= 0):
                raise ValueError('Invalid parser error details in resource API status')
            parser_errors.append({
                'path': relative, 'mod_id': mod_id, 'mod': mod_name,
                'message': message, 'occurrences': occurrences,
            })
        elif kind == 'EVENT':
            if api_version < 3 or len(fields) != 11:
                raise ValueError('Malformed event row in resource API status')
            sequence = count(fields[1], 'event sequence', maximum=0xFFFFFFFFFFFFFFFF)
            elapsed_ms = count(fields[2], 'event elapsed time', maximum=0xFFFFFFFFFFFFFFFF)
            event_kind = fields[3]
            relative = decoded_text(fields[4], 'event resource path')
            mod_id = decoded_text(fields[5], 'event mod ID')
            mod_name = decoded_text(fields[6], 'event mod name')
            result = fields[7]
            source = fields[8]
            byte_count = count(fields[9], 'event byte count', maximum=256 * 1024 * 1024)
            try:
                detail = bytes.fromhex(fields[10]).decode('utf-8') if fields[10] else ''
            except (ValueError, UnicodeError) as error:
                raise ValueError('Invalid encoded event detail in resource API status') from error
            valid_result = ({'READ_OK', 'READ_ERROR', 'OVERRIDDEN', 'FALLBACK'}
                            if event_kind == 'RESOURCE_OPEN' else {'ERROR'}
                            if event_kind == 'PARSER_ERROR' else set())
            valid_sources = ({'PACK', 'MOD', 'PACK_FALLBACK', 'NONE'}
                             if event_kind == 'RESOURCE_OPEN' else {'GAME'}
                             if event_kind == 'PARSER_ERROR' else set())
            if (sequence <= 0 or sequence in event_sequences or
                    (api_events and sequence <= api_events[-1]['sequence']) or
                    not valid_resource_path(relative) or not mod_id or not mod_name or
                    result not in valid_result or source not in valid_sources or
                    len(detail) > 4096 or any(ord(character) < 32 for character in detail)):
                raise ValueError('Invalid event details in resource API status')
            if ((event_kind == 'PARSER_ERROR' and (result != 'ERROR' or source != 'GAME')) or
                    (event_kind == 'RESOURCE_OPEN' and (
                        (result == 'READ_OK' and source != 'PACK') or
                        (result == 'READ_ERROR' and source != 'NONE') or
                        (result == 'OVERRIDDEN' and source != 'MOD') or
                        (result == 'FALLBACK' and source != 'PACK_FALLBACK')))):
                raise ValueError('Inconsistent event result and source in resource API status')
            event_sequences.add(sequence)
            api_events.append({
                'sequence': sequence, 'elapsed_ms': elapsed_ms, 'type': event_kind,
                'path': relative, 'mod_id': mod_id, 'mod': mod_name,
                'result': result, 'source': source, 'bytes': byte_count, 'detail': detail,
            })
        else:
            raise ValueError(f'Unknown row in resource API status: {kind}')

    required = {'SESSION', 'PID', 'STATE', 'ARCHIVE', 'GAME', 'HOOK_CALLS', 'MOD_RESOURCE_CALLS'}
    if api_version >= 2:
        required.add('PARSER_HOOK')
    if api_version >= 3:
        required.update({'MODE', 'EVENTS_DROPPED'})
    if set(scalars) != required or summary is None:
        raise ValueError('Resource API status is incomplete')
    if (api_version == 4 and native_menu is None) or (
            expected_native_menu is not None and (native_menu is not None) != expected_native_menu):
        raise ValueError('Native menu status does not match the active session')
    if native_menu and native_menu['state'] == 'ACTIVE' and scalars['STATE'] != 'ACTIVE':
        raise ValueError('Active native menu requires an active resource API')
    parser_hook_state = scalars.get('PARSER_HOOK', 'NOT_MONITORED')
    if parser_hook_state not in {'ACTIVE', 'HOOK_FAILED', 'UNSUPPORTED_BUILD', 'NOT_INSTALLED', 'NOT_MONITORED'}:
        raise ValueError('Invalid parser hook state in resource API status')
    if not _valid_session_id(scalars['SESSION']):
        raise ValueError('Invalid session ID in resource API status')
    parsed_pid = count(scalars['PID'], 'PID', maximum=0xFFFFFFFF)
    if parsed_pid <= 0:
        raise ValueError('Invalid PID in resource API status')
    if scalars['STATE'] not in {'ACTIVE', 'UNSUPPORTED_BUILD', 'HOOK_FAILED'}:
        raise ValueError('Invalid resource API state')
    overlay_mode = scalars.get('MODE', 'ARCHIVE')
    if overlay_mode not in {'ARCHIVE', 'DYNAMIC'}:
        raise ValueError('Invalid overlay mode in resource API status')
    if expected_overlay_mode is not None and overlay_mode != expected_overlay_mode:
        raise ValueError('Resource API overlay mode does not match the active session')
    events_dropped = count(scalars['EVENTS_DROPPED'], 'dropped event count',
                           maximum=0xFFFFFFFFFFFFFFFF) if api_version >= 3 else 0
    if not _valid_sha256(scalars['ARCHIVE']):
        raise ValueError('Invalid archive hash in resource API status')
    if scalars['GAME'] and not _valid_sha256(scalars['GAME']):
        raise ValueError('Invalid game executable hash in resource API status')
    hook_calls = count(scalars['HOOK_CALLS'], 'hook call count', maximum=0xFFFFFFFFFFFFFFFF)
    mod_resource_calls = count(scalars['MOD_RESOURCE_CALLS'], 'mod resource call count', maximum=0xFFFFFFFFFFFFFFFF)
    if mod_resource_calls > hook_calls:
        raise ValueError('Mod resource call count exceeds total hook calls')
    if session_id is not None and scalars['SESSION'] != session_id:
        raise ValueError('Resource API status belongs to a different session')
    if pid is not None and parsed_pid != pid:
        raise ValueError('Resource API status belongs to a different process')
    if expected_archive_hash is not None and scalars['ARCHIVE'] != expected_archive_hash:
        raise ValueError('Resource API archive hash does not match the active session')

    by_mod = {key: {'read_ok': 0, 'errors': 0, 'not_accessed': 0, 'observed': 0, 'overrides': 0,
                    'parser_errors': 0}
              for key in raw_mods}
    for resource in raw_resources.values():
        key = resource['mod_id'].casefold()
        mod = raw_mods.get(key)
        if mod is None or mod['name'] != resource['mod']:
            raise ValueError('Resource row refers to an unknown mod')
        counts = by_mod[key]
        counts['overrides'] += 1
        if resource['successes']:
            counts['read_ok'] += 1
        if resource['failures']:
            counts['errors'] += 1
        if not resource['attempts']:
            counts['not_accessed'] += 1
        else:
            counts['observed'] += 1
    seen_parser_errors = set()
    for event in parser_errors:
        key = event['path'].casefold()
        resource = raw_resources.get(key)
        if (resource is None or resource['mod'] != event['mod'] or
                resource['mod_id'].casefold() != event['mod_id'].casefold()):
            raise ValueError('Parser error row refers to a resource or mod outside the active manifest')
        event_key = (key, event['message'])
        if event_key in seen_parser_errors:
            raise ValueError('Duplicate parser error row in resource API status')
        seen_parser_errors.add(event_key)
        resource['parser_errors'].append({
            'message': event['message'], 'occurrences': event['occurrences'],
        })
        by_mod[event['mod_id'].casefold()]['parser_errors'] += event['occurrences']
    if parser_errors and parser_hook_state != 'ACTIVE':
        raise ValueError('Parser error rows require an active parser hook')
    for event in api_events:
        key = event['path'].casefold()
        resource = raw_resources.get(key)
        if (resource is None or resource['mod'] != event['mod'] or
                resource['mod_id'].casefold() != event['mod_id'].casefold()):
            raise ValueError('Event row refers to a resource or mod outside the active manifest')
        if (event['source'] == 'MOD' and overlay_mode != 'DYNAMIC') or (
                event['source'] == 'PACK_FALLBACK' and overlay_mode != 'DYNAMIC'):
            raise ValueError('Event source does not match the active overlay mode')
    for key, mod in raw_mods.items():
        if mod['overrides'] != by_mod[key]['overrides'] or any(
                mod[field] != by_mod[key][field]
                for field in ('read_ok', 'errors', 'not_accessed', 'observed')):
            raise ValueError('Mod counts do not match resource rows')

    totals = tuple(sum(row[field] for row in by_mod.values()) for field in
                   ('read_ok', 'errors', 'not_accessed', 'observed', 'overrides'))
    if summary[:5] != totals or summary[5] != 0:
        raise ValueError('Summary does not match mod and resource rows')

    resources = sorted(raw_resources.values(), key=lambda row: row['path'].casefold())
    mods = sorted(({'id': row['id'], 'name': row['name'], **by_mod[key]}
                   for key, row in raw_mods.items()), key=lambda row: row['name'].casefold())
    if expected_mods is not None:
        expected = {mod_id.casefold(): name for name, mod_id in expected_mods.items()}
        actual = {row['id'].casefold(): row['name'] for row in mods}
        if actual != expected:
            raise ValueError('Resource API mod rows do not match the active mod manifest')
    if expected_resources is not None:
        expected = {path.casefold(): (owner, mod_id, file_hash)
                    for path, (owner, mod_id, file_hash) in expected_resources.items()}
        actual = {row['path'].casefold(): (row['mod'], row['mod_id'], row['sha256'])
                  for row in resources}
        if actual != expected:
            raise ValueError('Resource API rows do not match the active mod manifest')

    return {
        'session_id': scalars['SESSION'], 'pid': parsed_pid, 'state': scalars['STATE'],
        'overlay_mode': overlay_mode,
        'archive_sha256': scalars['ARCHIVE'], 'game_sha256': scalars['GAME'],
        'parser_hook_state': parser_hook_state,
        'parser_errors': sorted(parser_errors, key=lambda row: (row['path'].casefold(), row['message'])),
        'events': api_events, 'events_dropped': events_dropped,
        'native_menu': native_menu,
        'hook_calls': hook_calls, 'mod_resource_calls': mod_resource_calls,
        'summary': dict(zip(('read_ok', 'errors', 'not_accessed', 'observed', 'total'), totals)),
        'mods': mods, 'resources': resources,
    }


def read_onboarding_choice(path, session_id, pid):
    """Read and validate an in-game onboarding/telemetry choice file written by dt_hook.dll."""
    path = Path(path)
    if path.is_symlink() or not path.is_file():
        return None
    if path.stat().st_size > 64 * 1024:
        raise ValueError('Onboarding choice file exceeds 64 KiB')
    lines = path.read_text(encoding='ascii').splitlines()
    if not lines or lines[0] != ONBOARDING_CHOICE_MAGIC:
        raise ValueError('Unsupported onboarding choice format')
    fields = {}
    for line in lines[1:]:
        if not line:
            continue
        parts = line.split('\t')
        if len(parts) != 2 or parts[0] in fields:
            raise ValueError('Malformed onboarding choice row')
        fields[parts[0]] = parts[1]
    if fields.get('SESSION') != session_id or fields.get('PID') != str(pid):
        raise ValueError('Onboarding choice belongs to a different session or PID')
    tel_raw = fields.get('TELEMETRY')
    if tel_raw not in {'0', '1', 'KEEP'}:
        raise ValueError('Invalid TELEMETRY value in onboarding choice')
    ver_hex = fields.get('VERSION', '')
    if not re.fullmatch(r'(?:[0-9A-Fa-f]{2})+', ver_hex):
        raise ValueError('Invalid VERSION field in onboarding choice')
    version = bytes.fromhex(ver_hex).decode('utf-8')
    return {'telemetry': None if tel_raw == 'KEEP' else tel_raw == '1', 'version': version}


class ResourceApiWatcher:
    """Poll the in-process hook's per-resource results."""
    def __init__(self, status_path, pid, session_id, expected_archive_hash,
                 expected_mods, expected_resources, poll_interval=0.25,
                 expected_overlay_mode='ARCHIVE', expected_native_menu=None,
                 on_telemetry_choice=None):
        self.status_path = Path(status_path)
        self.pid = pid
        self.session_id = session_id
        self.expected_archive_hash = expected_archive_hash
        self.expected_mods = dict(expected_mods)
        self.expected_resources = dict(expected_resources)
        self.expected_overlay_mode = expected_overlay_mode
        self.expected_native_menu = expected_native_menu
        self.poll_interval = poll_interval
        self._on_telemetry_choice = on_telemetry_choice
        self._onboarding_choice_path = self.status_path.parent / f'onboarding-choice.{pid}.tsv'
        self._last_onboarding_stamp = None
        self._stop = threading.Event()
        self._last = None
        self._last_event_sequence = 0
        self._reported_error = None
        self._lua_log_path = lua_log_path(self.status_path, self.pid)
        self._lua_log_offset = 0
        self.had_runtime_issues = False
        self._thread = threading.Thread(
            target=self._run, name=f'DirtTownResourceAPI-{pid}', daemon=True)

    def start(self):
        self._thread.start()
        return self

    def stop(self):
        self._stop.set()
        if self._thread.is_alive() and threading.current_thread() is not self._thread:
            self._thread.join(timeout=3)
        self._poll_onboarding_choice()
        self._drain_lua_log()
        self._report_final()

    def _poll_onboarding_choice(self):
        if self._on_telemetry_choice is None:
            return
        path = self._onboarding_choice_path
        try:
            if path.is_symlink() or not path.is_file():
                return
            st = path.stat()
            stamp = (st.st_mtime_ns, st.st_size)
            if stamp == self._last_onboarding_stamp:
                return
            choice = read_onboarding_choice(path, self.session_id, self.pid)
            self._last_onboarding_stamp = stamp
            if choice is not None:
                self._on_telemetry_choice(choice['telemetry'], choice['version'])
        except (OSError, ValueError) as exc:
            LOG.debug('Ignoring invalid onboarding choice file: %s', exc)

    def _drain_lua_log(self):
        if self._lua_log_path is None:
            return
        try:
            entries, self._lua_log_offset = read_lua_log_entries(
                self._lua_log_path, self._lua_log_offset, session_id=self.session_id)
        except (OSError, ValueError):
            return
        for level, mod_id, message in entries:
            if mod_id == 'dt_hook':
                prefix = '[dt_hook]'
            elif mod_id == 'lua':
                prefix = '[lua]'
            else:
                prefix = f'[lua:{mod_id}]'
            if level == 'ERROR':
                self.had_runtime_issues = True
                LOG.error('%s %s', prefix, message)
                if mod_id == 'dt_hook':
                    capture_hook_error('dt_hook', message)
            elif level == 'WARN':
                self.had_runtime_issues = True
                LOG.warning('%s %s', prefix, message)
            elif level == 'DEBUG':
                LOG.debug('%s %s', prefix, message)
            else:
                LOG.info('%s %s', prefix, message)

    def _read(self):
        return read_resource_api_status(
            self.status_path, session_id=self.session_id, pid=self.pid,
            expected_archive_hash=self.expected_archive_hash,
            expected_mods=self.expected_mods,
            expected_resources=self.expected_resources,
            expected_overlay_mode=self.expected_overlay_mode, expected_native_menu=self.expected_native_menu)

    def _consume(self, status):
        if self._last is None or status['state'] != self._last['state']:
            if status['state'] == 'ACTIVE':
                LOG.info('Game resource API active: session=%s pid=%d overlay_mode=%s game_sha256=%s archive_sha256=%s',
                         self.session_id, self.pid, status['overlay_mode'],
                         status['game_sha256'], status['archive_sha256'])
            else:
                LOG.warning('Game resource API state=%s: session=%s pid=%d overlay_mode=%s',
                            status['state'], self.session_id, self.pid, status['overlay_mode'])

        previous = {row['path']: row for row in self._last['resources']} if self._last else {}
        for resource in status['resources']:
            before = previous.get(resource['path'], {})
            added_successes = resource['successes'] - before.get('successes', 0)
            added_failures = resource['failures'] - before.get('failures', 0)
            identity = (
                f'session={self.session_id} pid={self.pid} path={resource["path"]} '
                f'mod_id={resource["mod_id"]} mod={resource["mod"]} sha256={resource["sha256"]}'
            )
            if added_successes > 0:
                LOG.info('Game resource API result: %s result=READ_OK new_successes=%d total_attempts=%d',
                         identity, added_successes, resource['attempts'])
            if added_failures > 0:
                LOG.error('Game resource API result: %s result=READ_ERROR new_failures=%d total_attempts=%d',
                          identity, added_failures, resource['attempts'])
        for event in status.get('events', []):
            if event['sequence'] <= self._last_event_sequence:
                continue
            message = ('Game mod event: session=%s pid=%d seq=%d elapsed_ms=%d type=%s '
                       'mod_id=%s mod=%s path=%s result=%s source=%s bytes=%d detail=%s') % (
                           self.session_id, self.pid, event['sequence'], event['elapsed_ms'],
                           event['type'], event['mod_id'], event['mod'], event['path'],
                           event['result'], event['source'], event['bytes'], event['detail'])
            if event['type'] == 'PARSER_ERROR' or event['result'] in {'READ_ERROR', 'FALLBACK'}:
                LOG.error(message)
            else:
                LOG.info(message)
            self._last_event_sequence = event['sequence']
        dropped_before = self._last.get('events_dropped', 0) if self._last else 0
        if status.get('events_dropped', 0) > dropped_before:
            LOG.warning('Game mod event history dropped %d entries: session=%s pid=%d total_dropped=%d',
                        status['events_dropped'] - dropped_before, self.session_id,
                        self.pid, status['events_dropped'])
        self._last = status
        self._reported_error = None

    def _report_final(self):
        if self._last is None:
            LOG.warning('Game resource API produced no status for session=%s pid=%d',
                        self.session_id, self.pid)
            return
        summary = self._last['summary']
        LOG.info('Game resource API summary: session=%s pid=%d state=%s read_ok=%d errors=%d not_accessed=%d/%d mod_resource_calls=%d total_hook_calls=%d',
                 self.session_id, self.pid, self._last['state'], summary['read_ok'],
                 summary['errors'], summary['not_accessed'], summary['total'],
                 self._last['mod_resource_calls'], self._last['hook_calls'])
        for mod in self._last['mods']:
            if mod['overrides'] == 0:
                result = 'ACTIVE_NO_OVERRIDES'
            elif mod['errors'] and mod['read_ok']:
                result = 'READ_OK_WITH_ERRORS'
            elif mod['errors']:
                result = 'READ_ERROR'
            elif mod['read_ok']:
                result = 'READ_OK'
            else:
                result = 'NOT_ACCESSED'
            LOG.info('Game mod resource API result: session=%s pid=%d mod_id=%s mod=%s active_overrides=%d overlay_mode=%s read_ok=%d errors=%d not_accessed=%d status=%s api_state=%s',
                     self.session_id, self.pid, mod['id'], mod['name'], mod['overrides'],
                     self._last['overlay_mode'], mod['read_ok'], mod['errors'],
                     mod['not_accessed'], result, self._last['state'])
        for resource in self._last['resources']:
            LOG.info('Game resource API final: session=%s pid=%d path=%s mod_id=%s mod=%s sha256=%s state=%s attempts=%d successes=%d failures=%d',
                     self.session_id, self.pid, resource['path'], resource['mod_id'],
                     resource['mod'], resource['sha256'], resource['state'], resource['attempts'],
                     resource['successes'], resource['failures'])

    def _run(self):
        while not self._stop.is_set():
            self._poll_onboarding_choice()
            self._drain_lua_log()
            try:
                status = self._read()
                self._consume(status)
            except (OSError, ValueError) as error:
                message = str(error)
                if message != self._reported_error and 'regular file' not in message:
                    LOG.warning('Game resource API status unavailable for PID %d: %s', self.pid, error)
                    self._reported_error = message
            self._stop.wait(self.poll_interval)


def remove_active_mods(path):
    path = Path(path)
    paths = [path, path.parent / 'runtime-status.tsv']
    paths.extend(
        candidate for candidate in path.parent.glob('resource-api.*.tsv')
        if re.fullmatch(r'resource-api\.\d+\.tsv', candidate.name)
    )
    paths.extend(
        candidate for candidate in path.parent.glob('runtime-status.*.tsv')
        if re.fullmatch(r'runtime-status\.\d+\.tsv', candidate.name)
    )
    paths.extend(
        candidate for candidate in path.parent.glob('hook-status.*.tsv')
        if re.fullmatch(r'hook-status\.\d+\.tsv', candidate.name)
    )
    paths.extend(
        candidate for candidate in path.parent.glob('pending-config.*.tsv')
        if re.fullmatch(r'pending-config\.\d+\.tsv', candidate.name)
    )
    paths.extend(
        candidate for candidate in path.parent.glob('lua-log.*.tsv')
        if re.fullmatch(r'lua-log\.\d+\.tsv', candidate.name)
    )
    paths.extend(
        candidate for candidate in path.parent.glob('onboarding-choice.*.tsv')
        if re.fullmatch(r'onboarding-choice\.\d+\.tsv', candidate.name)
    )
    for target in paths:
        if target.is_symlink():
            raise ValueError(f'{target.name} became a symlink during the game session')
        if target.exists() and not target.is_file():
            raise ValueError(f'{target.name} is not a regular file')
    for target in paths:
        if target.exists():
            target.unlink()


class _MODULEINFO(ctypes.Structure):
    _fields_ = [('lpBaseOfDll', wintypes.LPVOID), ('SizeOfImage', wintypes.DWORD),
                ('EntryPoint', wintypes.LPVOID)]


def _configure_win32():
    kernel32 = ctypes.WinDLL('kernel32', use_last_error=True)
    psapi = ctypes.WinDLL('psapi', use_last_error=True)
    kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    kernel32.OpenProcess.restype = wintypes.HANDLE
    kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
    kernel32.CloseHandle.restype = wintypes.BOOL
    kernel32.VirtualAllocEx.argtypes = [wintypes.HANDLE, wintypes.LPVOID, ctypes.c_size_t,
                                        wintypes.DWORD, wintypes.DWORD]
    kernel32.VirtualAllocEx.restype = wintypes.LPVOID
    kernel32.VirtualFreeEx.argtypes = [wintypes.HANDLE, wintypes.LPVOID, ctypes.c_size_t, wintypes.DWORD]
    kernel32.VirtualFreeEx.restype = wintypes.BOOL
    kernel32.WriteProcessMemory.argtypes = [wintypes.HANDLE, wintypes.LPVOID, wintypes.LPVOID,
                                            ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
    kernel32.WriteProcessMemory.restype = wintypes.BOOL
    kernel32.CreateRemoteThread.argtypes = [wintypes.HANDLE, wintypes.LPVOID, ctypes.c_size_t,
                                            wintypes.LPVOID, wintypes.LPVOID, wintypes.DWORD,
                                            ctypes.POINTER(wintypes.DWORD)]
    kernel32.CreateRemoteThread.restype = wintypes.HANDLE
    kernel32.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
    kernel32.WaitForSingleObject.restype = wintypes.DWORD
    kernel32.GetExitCodeThread.argtypes = [wintypes.HANDLE, ctypes.POINTER(wintypes.DWORD)]
    kernel32.GetExitCodeThread.restype = wintypes.BOOL
    kernel32.QueryFullProcessImageNameW.argtypes = [wintypes.HANDLE, wintypes.DWORD,
                                                    wintypes.LPWSTR, ctypes.POINTER(wintypes.DWORD)]
    kernel32.QueryFullProcessImageNameW.restype = wintypes.BOOL
    kernel32.GetModuleHandleW.argtypes = [wintypes.LPCWSTR]
    kernel32.GetModuleHandleW.restype = wintypes.HMODULE
    kernel32.GetProcAddress.argtypes = [wintypes.HMODULE, ctypes.c_char_p]
    kernel32.GetProcAddress.restype = wintypes.LPVOID
    kernel32.GetModuleHandleExW.argtypes = [wintypes.DWORD, wintypes.LPVOID,
                                           ctypes.POINTER(wintypes.HMODULE)]
    kernel32.GetModuleHandleExW.restype = wintypes.BOOL
    kernel32.GetModuleFileNameW.argtypes = [wintypes.HMODULE, wintypes.LPWSTR, wintypes.DWORD]
    kernel32.GetModuleFileNameW.restype = wintypes.DWORD
    psapi.EnumProcessModules.argtypes = [wintypes.HANDLE, ctypes.POINTER(wintypes.HMODULE),
                                         wintypes.DWORD, ctypes.POINTER(wintypes.DWORD)]
    psapi.EnumProcessModules.restype = wintypes.BOOL
    psapi.GetModuleFileNameExW.argtypes = [wintypes.HANDLE, wintypes.HMODULE,
                                           wintypes.LPWSTR, wintypes.DWORD]
    psapi.GetModuleFileNameExW.restype = wintypes.DWORD
    psapi.GetModuleInformation.argtypes = [wintypes.HANDLE, wintypes.HMODULE,
                                           ctypes.POINTER(_MODULEINFO), wintypes.DWORD]
    psapi.GetModuleInformation.restype = wintypes.BOOL
    return kernel32, psapi


def _winerror(kernel32, action):
    code = ctypes.get_last_error()
    return OSError(code, f'{action}: {ctypes.FormatError(code).strip()}')


def _process_path(kernel32, process):
    buffer = ctypes.create_unicode_buffer(32768)
    size = wintypes.DWORD(len(buffer))
    if not kernel32.QueryFullProcessImageNameW(process, 0, buffer, ctypes.byref(size)):
        raise _winerror(kernel32, 'QueryFullProcessImageNameW')
    return Path(buffer.value)


def _modules(kernel32, psapi, process):
    capacity = 512
    for attempt in range(16):
        handles = (wintypes.HMODULE * capacity)()
        needed = wintypes.DWORD()
        if psapi.EnumProcessModules(process, handles, ctypes.sizeof(handles), ctypes.byref(needed)):
            count = needed.value // ctypes.sizeof(wintypes.HMODULE)
            if count > capacity:
                capacity = min(count + 64, 16384)
                continue
            result = {}
            for module in handles[:count]:
                path = ctypes.create_unicode_buffer(32768)
                if psapi.GetModuleFileNameExW(process, module, path, len(path)):
                    result[Path(path.value).name.casefold()] = module
            return result

        error = ctypes.get_last_error()
        if error == 299 and attempt < 15:  # ERROR_PARTIAL_COPY
            time.sleep(0.2)
            continue
        raise _winerror(kernel32, 'EnumProcessModules')
    raise RuntimeError('Could not obtain a stable module list from the game process')


def _remote_load_library_address(kernel32, psapi, process):
    local_module = kernel32.GetModuleHandleW('kernel32.dll')
    if not local_module:
        raise _winerror(kernel32, 'GetModuleHandleW(kernel32.dll)')
    local_function = kernel32.GetProcAddress(local_module, b'LoadLibraryW')
    if not local_function:
        raise _winerror(kernel32, 'GetProcAddress(LoadLibraryW)')

    function_module = wintypes.HMODULE()
    flags = 0x00000004 | 0x00000002  # FROM_ADDRESS | UNCHANGED_REFCOUNT
    if not kernel32.GetModuleHandleExW(flags, local_function, ctypes.byref(function_module)):
        raise _winerror(kernel32, 'GetModuleHandleExW(LoadLibraryW)')
    local_path = ctypes.create_unicode_buffer(32768)
    if not kernel32.GetModuleFileNameW(function_module, local_path, len(local_path)):
        raise _winerror(kernel32, 'GetModuleFileNameW(LoadLibraryW module)')

    remote_module = _modules(kernel32, psapi, process).get(Path(local_path.value).name.casefold())
    if not remote_module:
        raise RuntimeError(f'Target process does not have {Path(local_path.value).name} loaded')
    info = _MODULEINFO()
    if not psapi.GetModuleInformation(process, remote_module, ctypes.byref(info), ctypes.sizeof(info)):
        raise _winerror(kernel32, 'GetModuleInformation')
    local_base = ctypes.cast(function_module, ctypes.c_void_p).value
    function_address = ctypes.cast(local_function, ctypes.c_void_p).value
    offset = function_address - local_base
    if offset < 0 or offset >= info.SizeOfImage:
        raise RuntimeError('LoadLibraryW address is outside its local module')
    return ctypes.c_void_p(ctypes.cast(remote_module, ctypes.c_void_p).value + offset)


def inject_overlay(pid, executable, dll_path, timeout_ms=15000):
    """Load the x64 hook DLL into the exact game process."""
    if os.name != 'nt' or ctypes.sizeof(ctypes.c_void_p) != 8:
        raise RuntimeError('The in-game hook requires 64-bit Python on Windows')
    executable = Path(executable).resolve(strict=True)
    dll_path = Path(dll_path).resolve(strict=True)
    if dll_path.suffix.casefold() != '.dll':
        raise ValueError('Hook path must point to a DLL')
    kernel32, psapi = _configure_win32()

    access = 0x0002 | 0x0008 | 0x0010 | 0x0020 | 0x0400
    process = kernel32.OpenProcess(access, False, pid)
    if not process:
        raise _winerror(kernel32, 'OpenProcess')
    remote_buffer = None
    thread = None
    thread_finished = False
    try:
        actual_executable = _process_path(kernel32, process)
        expected = os.path.normcase(str(executable)).casefold()
        actual = os.path.normcase(str(actual_executable.resolve())).casefold()
        if actual != expected:
            raise RuntimeError(f'Refusing to target unexpected process image: {actual_executable}')
        remote_loader = _remote_load_library_address(kernel32, psapi, process)
        encoded_path = str(dll_path).encode('utf-16-le') + b'\0\0'
        remote_buffer = kernel32.VirtualAllocEx(process, None, len(encoded_path), 0x3000, 0x04)
        if not remote_buffer:
            raise _winerror(kernel32, 'VirtualAllocEx')
        source = ctypes.create_string_buffer(encoded_path)
        written = ctypes.c_size_t()
        if not kernel32.WriteProcessMemory(process, remote_buffer, source, len(encoded_path),
                                           ctypes.byref(written)) or written.value != len(encoded_path):
            raise _winerror(kernel32, 'WriteProcessMemory')
        thread_id = wintypes.DWORD()
        thread = kernel32.CreateRemoteThread(process, None, 0, remote_loader, remote_buffer,
                                             0, ctypes.byref(thread_id))
        if not thread:
            raise _winerror(kernel32, 'CreateRemoteThread')
        result = kernel32.WaitForSingleObject(thread, timeout_ms)
        if result != 0:
            raise RuntimeError(f'DLL load thread did not finish (wait result 0x{result:08x})')
        thread_finished = True
        exit_code = wintypes.DWORD()
        if not kernel32.GetExitCodeThread(thread, ctypes.byref(exit_code)):
            raise _winerror(kernel32, 'GetExitCodeThread')
        loaded_module = _modules(kernel32, psapi, process).get(dll_path.name.casefold())
        if loaded_module:
            return ctypes.cast(loaded_module, ctypes.c_void_p).value
        if exit_code.value == 0:
            raise RuntimeError('LoadLibraryW failed in the game process')
        return exit_code.value
    finally:
        if thread:
            kernel32.CloseHandle(thread)
        if remote_buffer and (thread is None or thread_finished):
            kernel32.VirtualFreeEx(process, remote_buffer, 0, 0x8000)
        kernel32.CloseHandle(process)


def hook_ready(path, session_id, pid):
    """Accept only the in-process DLL acknowledgement for this run and PID."""
    path = Path(path)
    if path.is_symlink() or not path.is_file():
        return False
    try:
        lines = path.read_text(encoding='ascii').splitlines()
    except (OSError, UnicodeError):
        return False
    fields = {}
    for line in lines[1:]:
        if not line:
            continue
        key, separator, value = line.partition('\t')
        if not separator or key in fields:
            return False
        fields[key] = value
    return (
        bool(lines) and lines[0] == HOOK_STATUS_MAGIC
        and fields.get('SESSION') == session_id
        and fields.get('PID') == str(pid)
        and fields.get('STATE') == 'READY'
        and fields.get('VERSION') == HOOK_VERSION
        and fields.get('RESOURCE_API') in {'ACTIVE', 'UNSUPPORTED_BUILD', 'HOOK_FAILED'}
    )


class HookWatcher:
    """Inject dt_hook.dll once into each matching game PID."""
    def __init__(self, executable, dll_path, startup_timeout, overlay=None,
                 status_path=None, session_id=None, mod_ids=None,
                 file_hashes=None, archive_hash=None, overlay_mode='ARCHIVE', native_menu=False,
                 on_telemetry_choice=None):
        self.executable = Path(executable).resolve()
        self.dll_path = Path(dll_path).resolve() if dll_path else None
        self.startup_timeout = startup_timeout
        self.overlay = overlay or {}
        self.session_id = session_id or uuid.uuid4().hex
        if not _valid_session_id(self.session_id):
            raise ValueError('Session ID must be 32 lowercase hexadecimal characters')
        self.mod_ids = mod_ids or {}
        self.file_hashes = file_hashes or {}
        self.archive_hash = archive_hash
        self.overlay_mode = overlay_mode
        self.native_menu = native_menu
        self._on_telemetry_choice = on_telemetry_choice
        for owner, _source in self.overlay.values():
            self.mod_ids.setdefault(owner, owner)
        self.status_path = Path(status_path) if status_path else None
        self._stop = threading.Event()
        self._resource_api_watchers = {}
        self._thread = threading.Thread(target=self._watch, name='DirtTownHookWatcher', daemon=True)

    def start(self):
        self._thread.start()
        return self

    @property
    def had_runtime_issues(self):
        return any(watcher.had_runtime_issues for watcher in self._resource_api_watchers.values())

    def stop(self):
        self._stop.set()
        if self._thread.is_alive() and threading.current_thread() is not self._thread:
            self._thread.join(timeout=3)
        for watcher in self._resource_api_watchers.values():
            watcher.stop()

    def _watch(self):
        deadline = time.monotonic() + self.startup_timeout
        attempted = set()
        unknown_seen = False
        while not self._stop.is_set():
            try:
                matches, unknown = matching_process_state(self.executable)
                unknown_seen = unknown_seen or bool(unknown)
            except Exception as error:
                LOG.warning('Could not inspect game processes for hook injection: %s', error)
                matches = []
                unknown_seen = True
            for pid in matches:
                if pid not in self._resource_api_watchers and self.status_path is not None:
                    api_status_path = resource_api_status_path(self.status_path, pid)
                    expected_resources = {
                        relative: (owner, self.mod_ids.get(owner, owner), self.file_hashes[relative])
                        for relative, (owner, _source) in self.overlay.items()
                        if relative in self.file_hashes
                    }
                    api_watcher = ResourceApiWatcher(
                        api_status_path, pid, self.session_id, self.archive_hash,
                        self.mod_ids, expected_resources,
                        expected_overlay_mode=self.overlay_mode, expected_native_menu=self.native_menu,
                        on_telemetry_choice=self._on_telemetry_choice).start()
                    self._resource_api_watchers[pid] = api_watcher
                if pid in attempted:
                    continue
                attempted.add(pid)
                if self.dll_path is None:
                    continue
                try:
                    handle = inject_overlay(pid, self.executable, self.dll_path)
                    LOG.info('Hook DLL loaded (PID %d, module 0x%08X)', pid, handle)
                    if self.status_path is not None:
                        ready_path = self.status_path.parent / f'hook-status.{pid}.tsv'
                        deadline_ready = time.monotonic() + 3.0
                        while not self._stop.is_set() and time.monotonic() < deadline_ready:
                            if hook_ready(ready_path, self.session_id, pid):
                                try:
                                    handshake = dict(
                                        line.split('\t', 1) for line in ready_path.read_text(encoding='ascii').splitlines()[1:]
                                        if '\t' in line)
                                except (OSError, UnicodeError, ValueError):
                                    handshake = {}
                                LOG.info('Hook handshake: READY session=%s pid=%d version=%s resource_api=%s',
                                         self.session_id, pid, HOOK_VERSION,
                                         handshake.get('RESOURCE_API', 'unknown'))
                                break
                            self._stop.wait(0.05)
                        else:
                            LOG.warning('Hook handshake not received: session=%s pid=%d',
                                        self.session_id, pid)
                except Exception as error:
                    LOG.warning('Could not load hook DLL into PID %d: %s', pid, error)
            if time.monotonic() >= deadline:
                if not attempted:
                    LOG.warning('No game process appeared for hook injection within %.1fs',
                                self.startup_timeout)
                if not self._resource_api_watchers and unknown_seen:
                    LOG.warning('Game process state could not be confirmed; no resource API status is available')
                return
            self._stop.wait(0.2)


def start_hook_watcher(root, executable, manifest, startup_timeout,
                       overlay=None, status_path=None, session_id=None,
                       mod_ids=None, file_hashes=None, archive_hash=None,
                       overlay_mode='ARCHIVE', native_menu=False,
                       on_telemetry_choice=None):
    """Start direct resource-API monitoring for each matching game process."""
    if manifest is None:
        return None
    dll = Path(root) / 'modloader' / HOOK_DLL
    if dll.is_symlink() or not dll.is_file():
        LOG.warning('In-game resource API unavailable: missing or unsafe hook DLL at %s', dll)
        dll = None
    return HookWatcher(executable, dll, startup_timeout, overlay, status_path,
                       session_id, mod_ids, file_hashes, archive_hash,
                       overlay_mode, native_menu,
                       on_telemetry_choice=on_telemetry_choice).start()
