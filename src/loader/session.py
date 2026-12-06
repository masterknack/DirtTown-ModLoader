"""Steam launch orchestration, dynamic/archive session loops, and in-game config transitions."""
import json
import logging
import os
import re
import time
import tomllib
import uuid
from pathlib import Path

from .archive import (
    archive_check,
    archive_resource_hashes,
    build,
    ensure_game_stopped,
    entries,
    recover,
    verify_activated_archive,
)
from .bridge import (
    HOOK_DLL,
    RESOURCE_API_NAME,
    find_pending_mod_config,
    remove_active_mods,
    start_hook_watcher,
    write_active_mods,
)
from .config import (
    DEFAULT_RESTART_DELAY,
    MOD_DIR,
    SUPPORTED_HOOK_GAME_SHA256,
    _UNSET,
    _load_available_profiles,
    _restore_config_bytes,
    _snapshot_config_bytes,
    archive_fingerprint,
    cleanup_runtime_dir,
    digest,
    has_recovery_artifacts,
    read_config,
    recovery_paths,
    runtime_dir,
    save_config,
    warn_archive_baseline,
)
from .mods import _discover_mod_entries, _parse_zip_mod_entries, mods, stage_zip_mods_for_dynamic
from .monitor import DEFAULT_STARTUP_TIMEOUT, matching_process_state, snapshot, stamp, supervise
from .onboarding import _is_env_no_telemetry, compute_onboarding_payload
from .pe_scan import probe_game_executable
from .report import _save_final_mod_report
from .telemetry import (
    add_telemetry_breadcrumb,
    disable_telemetry,
    init_telemetry,
    set_telemetry_context,
)

LOG = logging.getLogger('modloader')


def find_steam_app_id(root, override=None):
    root = Path(root)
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


def _make_telemetry_choice_handler(root, *, no_telemetry=False, telemetry_ctx=None):
    """Return a callback persisting in-game onboarding/telemetry toggles and updating Sentry live."""
    root = Path(root)

    def _on_choice(enabled, version):
        telemetry_choice = enabled if not no_telemetry and not _is_env_no_telemetry() else None
        try:
            cfg = read_config(root)
        except (OSError, ValueError):
            cfg = None
        existing_mods = list(cfg['mods']) if cfg is not None else []
        try:
            save_config(
                root,
                existing_mods,
                crash_reporting=_UNSET if telemetry_choice is None else bool(telemetry_choice),
                last_seen_version=version or None,
            )
        except (OSError, ValueError) as exc:
            LOG.warning('Could not save telemetry preference to config.toml: %s', exc)
        if telemetry_choice is None:
            return
        if telemetry_choice:
            if init_telemetry(enabled=True):
                if isinstance(telemetry_ctx, dict):
                    set_telemetry_context(**telemetry_ctx)
                add_telemetry_breadcrumb('telemetry', 'User opted in via in-game UI')
            LOG.info('Anonymous crash reporting & telemetry enabled (saved in modloader/config.toml)')
        else:
            disable_telemetry()
            LOG.info('Anonymous crash reporting & telemetry disabled (saved in modloader/config.toml)')

    return _on_choice


def _prepare_mod_list_hook(root, exe, overlay, startup_timeout, log_path,
                           session_id, mod_ids, file_hashes, archive_hash,
                           overlay_mode='ARCHIVE', required=False, native_menu=True,
                           catalog=None, profile_name=None, available_profiles=None,
                           debug_mode=False, scripts=None, telemetry_enabled=False,
                           onboarding=None, on_telemetry_choice=None):
    root = Path(root)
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
                available_profiles=available_profiles if native_menu else None,
                debug_mode=debug_mode,
                scripts=scripts,
                telemetry_enabled=telemetry_enabled,
                onboarding=onboarding if native_menu else None)
        except (OSError, RuntimeError, ValueError) as error:
            if required:
                raise
            LOG.warning('In-game hook unavailable; could not prepare session data: %s', error)
    if required and manifest is None:
        raise RuntimeError('The in-game API session manifest could not be created')
    watcher = None
    if manifest is not None:
        try:
            watcher = start_hook_watcher(
                root, exe, manifest, startup_timeout, overlay,
                manifest.parent / RESOURCE_API_NAME, session_id=session_id,
                mod_ids=mod_ids, file_hashes=file_hashes, archive_hash=archive_hash,
                overlay_mode=overlay_mode, native_menu=native_menu,
                on_telemetry_choice=on_telemetry_choice)
        except Exception as error:
            if required:
                raise
            LOG.warning('In-game hook watcher could not be started: %s', error)
    if required and watcher is None:
        raise RuntimeError('The in-game API watcher could not be started')
    return manifest, watcher


def _consume_pending_mod_config(root, manifest, session_id):
    """Apply pending config edits written by the in-game MODS panel and return transition info."""
    root = Path(root)
    empty = {
        'applied': False, 'restart': False, 'overlay_mode': None,
        'profile': None, 'debug': None, 'previous_bytes': None,
    }
    if manifest is None or not session_id:
        return empty
    pending = find_pending_mod_config(manifest.parent, session_id)
    if pending is None:
        return empty
    previous_bytes = _snapshot_config_bytes(root)
    mods_folder = root / 'mods'
    installed = {}
    if mods_folder.is_dir() and not mods_folder.is_symlink():
        try:
            for mod_name, source_type, mod_path in _discover_mod_entries(mods_folder):
                installed[mod_name.casefold()] = (mod_name, source_type, mod_path)
        except ValueError:
            pass
    resolved = []
    seen = set()
    for entry in pending['mods']:
        key = entry['name'].casefold()
        found = installed.get(key)
        if found is None or key in seen:
            continue
        seen.add(key)
        resolved.append({'name': found[0], 'enabled': bool(entry['enabled'])})
    for key, (canonical, source_type, mod_path) in installed.items():
        if key not in seen:
            default_enabled = True
            if source_type == 'dir':
                manifest_file = mod_path / 'mod.toml'
                if manifest_file.is_file() and not manifest_file.is_symlink():
                    try:
                        cfg = tomllib.loads(manifest_file.read_text(encoding='utf-8-sig')).get('mod', {})
                        if isinstance(cfg, dict) and type(cfg.get('enabled')) is bool:
                            default_enabled = cfg['enabled']
                    except (OSError, ValueError):
                        pass
            else:
                try:
                    import zipfile
                    rel_map, _w = _parse_zip_mod_entries(mod_path, set())
                    for rel_key, info in rel_map.items():
                        if rel_key.casefold() == 'mod.toml':
                            with zipfile.ZipFile(mod_path, 'r') as bundle:
                                cfg = tomllib.loads(bundle.read(info).decode('utf-8-sig')).get('mod', {})
                            if isinstance(cfg, dict) and type(cfg.get('enabled')) is bool:
                                default_enabled = cfg['enabled']
                            break
                except (OSError, UnicodeError, ValueError, Exception):
                    pass
            resolved.append({'name': canonical, 'enabled': default_enabled})
    saved_profile = pending['profile'] if pending.get('profile') is not None else _UNSET
    saved_debug = pending['debug'] if pending.get('debug') is not None else _UNSET
    saved_path = save_config(
        root, resolved,
        overlay_mode=pending.get('overlay_mode'),
        active_profile=saved_profile,
        debug=saved_debug,
    )
    LOG.info('Saved in-game config (%d mods, action=%s%s%s%s): %s',
             len(resolved), pending['action'],
             f', mode={pending["overlay_mode"]}' if pending.get('overlay_mode') else '',
             f', profile={pending["profile"] or "all"}' if pending.get('profile') is not None else '',
             f', debug={"on" if pending["debug"] else "off"}' if pending.get('debug') is not None else '',
             saved_path)
    return {
        'applied': True,
        'restart': pending['action'] == 'APPLY_AND_RESTART',
        'overlay_mode': pending.get('overlay_mode'),
        'profile': pending.get('profile'),
        'debug': pending.get('debug'),
        'previous_bytes': previous_bytes,
    }


def _can_use_dynamic_overlay(root):
    root = Path(root)
    exe = root / 'dirttown.exe'
    dll = root / MOD_DIR / HOOK_DLL
    if exe.is_symlink() or not exe.is_file() or dll.is_symlink() or not dll.is_file():
        return False
    probe = probe_game_executable(exe)
    if probe['overlay_supported'] and probe['method'] == 'aob-scan':
        LOG.info('Detected compatible dirttown.exe via AOB+IAT scan (resource_open=0x%08X)',
                 probe['resource_open_rva'])
    return bool(probe['overlay_supported'])


def _resolve_default_overlay_mode(root, explicit_mode=None):
    if explicit_mode in {'ARCHIVE', 'DYNAMIC'}:
        return explicit_mode
    saved_mode = None
    try:
        cfg = read_config(root)
        if cfg is not None:
            saved_mode = cfg.get('overlay_mode')
    except (OSError, ValueError):
        saved_mode = None
    if saved_mode == 'ARCHIVE':
        return 'ARCHIVE'
    if _can_use_dynamic_overlay(root):
        return 'DYNAMIC'
    if saved_mode == 'DYNAMIC':
        LOG.warning('Saved DYNAMIC overlay mode is unavailable; falling back to ARCHIVE mode')
    return 'ARCHIVE'


def _finish_mod_list_hook(root, manifest):
    if manifest is not None:
        try:
            remove_active_mods(manifest)
        except (OSError, RuntimeError, ValueError) as error:
            LOG.warning('Could not remove in-game session data: %s', error)
    try:
        cleanup_runtime_dir(root)
    except (OSError, RuntimeError, ValueError) as error:
        LOG.warning('Could not clean runtime directory: %s', error)


def _collect_active_scripts(root, catalog, zip_script_roots=None):
    """Verify and hash active Lua scripts (from mod folders or staged .zip mods) for Dynamic Overlay."""
    if not catalog:
        return []
    mods_root = Path(root) / 'mods'
    if mods_root.is_symlink() or not mods_root.is_dir():
        return []
    resolved_root = mods_root.resolve(strict=True)
    zip_roots = zip_script_roots or {}
    resolved_zip_root = None
    if zip_roots:
        zip_stage = runtime_dir(root) / 'zip-mods'
        if zip_stage.is_symlink() or not zip_stage.is_dir():
            raise ValueError('Staged zip-mods directory is missing or invalid')
        resolved_zip_root = zip_stage.resolve(strict=True)
    result = []
    for rank, entry in enumerate(catalog):
        if not entry.get('enabled') or not entry.get('in_profile', True) or entry.get('validation_error'):
            continue
        mod_name = entry['name']
        mod_id = entry['id']
        is_zip = mod_name in zip_roots
        for rel in entry.get('scripts', ()):
            script_path = (zip_roots[mod_name] / rel) if is_zip else (mods_root / mod_name / rel)
            if script_path.is_symlink() or not script_path.is_file():
                raise ValueError(f'Lua script must be a regular file: {script_path}')
            resolved = script_path.resolve(strict=True)
            base_root = resolved_zip_root if is_zip else resolved_root
            try:
                rel_under_root = resolved.relative_to(base_root).as_posix()
            except ValueError as error:
                raise ValueError(f'Lua script must stay inside {base_root}: {script_path}') from error
            source_rel = f'@zip/{rel_under_root}' if is_zip else rel_under_root
            before = resolved.stat()
            if before.st_size > 1024 * 1024:
                raise ValueError(f'Lua script exceeds 1 MiB limit: {source_rel}')
            file_hash = digest(resolved)
            after = resolved.stat()
            if (before.st_size, before.st_mtime_ns, before.st_ino) != (
                    after.st_size, after.st_mtime_ns, after.st_ino):
                raise RuntimeError(f'Lua script changed while hashing: {resolved}')
            result.append({
                'mod_id': mod_id,
                'mod_name': mod_name,
                'source_path': source_rel,
                'sha256': file_hash,
                'priority_rank': rank,
            })
    return result


def _dynamic_overlay_hashes(root, overlay, zip_mods_root=None):
    mods_root = Path(root) / 'mods'
    if mods_root.is_symlink() or not mods_root.is_dir():
        raise ValueError('Dynamic overlays require a regular mods directory')
    resolved_root = mods_root.resolve(strict=True)
    resolved_zip_root = None
    if zip_mods_root is not None:
        zip_stage = Path(zip_mods_root)
        if zip_stage.is_symlink() or not zip_stage.is_dir():
            raise ValueError('Staged zip-mods directory is missing or invalid')
        resolved_zip_root = zip_stage.resolve(strict=True)
    hashes = {}
    for relative, (_owner, source) in overlay.items():
        source = Path(source)
        if source.is_symlink() or not source.is_file():
            raise ValueError(f'Dynamic override source must be a regular file: {source}')
        resolved_source = source.resolve(strict=True)
        contained = False
        try:
            resolved_source.relative_to(resolved_root)
            contained = True
        except ValueError:
            if resolved_zip_root is not None:
                try:
                    resolved_source.relative_to(resolved_zip_root)
                    contained = True
                except ValueError:
                    contained = False
        if not contained:
            raise ValueError(f'Dynamic override source must stay inside {resolved_root}: {source}')
        before = resolved_source.stat()
        file_hash = digest(resolved_source)
        after = resolved_source.stat()
        if (before.st_size, before.st_mtime_ns, before.st_ino) != (
                after.st_size, after.st_mtime_ns, after.st_ino):
            raise RuntimeError(f'Dynamic override source changed while hashing: {resolved_source}')
        hashes[relative] = file_hash
    return hashes


def _verify_session_archive(root, archive, before_stamp):
    fingerprint = archive_fingerprint(root)
    archive_check(archive)
    if stamp(archive) != before_stamp:
        raise RuntimeError('data.pack changed while validating the archive; launch cancelled')
    warn_archive_baseline(root, initialize=True, current=fingerprint)
    return fingerprint


def _resolve_session_mods(root, archive, profile):
    with archive.open('rb') as stream:
        names = {record[0] for record in entries(stream)}
    return mods(root, names, profile, include_catalog=True, skip_missing_resources=True)


def _launch_archive_once(root, interval, heartbeat, startup_timeout,
                         app_id, profile, log_path, native_menu, debug_mode=False,
                         shutdown_event=None, no_telemetry=False):
    root = Path(root)
    original, backup, staged, state = recovery_paths(root)
    exe = root / 'dirttown.exe'
    if not exe.is_file():
        raise FileNotFoundError(exe)
    ensure_game_stopped(root)
    if has_recovery_artifacts(root):
        raise RuntimeError('Previous session artifacts found. Close game, then run --recover')
    original_stamp = stamp(original)
    original_fp = _verify_session_archive(root, original, original_stamp)
    overlay, mod_ids, catalog = _resolve_session_mods(root, original, profile)
    telemetry_ctx = {
        'overlay_mode': 'ARCHIVE',
        'active_mods': len(mod_ids),
        'zip_mods': sum(1 for c in catalog if c.get('source_type') == 'zip' and c['name'] in mod_ids),
        'lua_scripts': 0,
        'uses_profile': bool(profile),
    }
    set_telemetry_context(**telemetry_ctx)
    add_telemetry_breadcrumb('session', 'Prepared ARCHIVE session', data=telemetry_ctx)
    onboarding = compute_onboarding_payload(root, no_telemetry=no_telemetry) if native_menu else None
    telemetry_enabled = bool(onboarding['telemetry_enabled']) if onboarding else False
    on_tel_choice = _make_telemetry_choice_handler(root, no_telemetry=no_telemetry, telemetry_ctx=telemetry_ctx)
    if any(entry.get('enabled') and entry.get('in_profile', True) and entry.get('scripts') for entry in catalog):
        LOG.warning('One or more active mods include Lua scripts, which only run in Dynamic Overlay mode')
    available_profiles = _load_available_profiles(root) if native_menu else None
    initial = snapshot(root)
    session_id = uuid.uuid4().hex
    transition = {
        'applied': False, 'restart': False, 'overlay_mode': None,
        'profile': None, 'debug': None, 'previous_bytes': None,
    }
    if not overlay:
        LOG.warning('No active overrides; starting vanilla game through Steam (AppID %s)', app_id)
        ensure_game_stopped(root)
        if stamp(original) != original_stamp and archive_fingerprint(root) != original_fp:
            raise RuntimeError('data.pack changed while preparing Archive Mode; launch cancelled')
        vanilla_hash = original_fp['sha256']
        manifest, hook_watcher = _prepare_mod_list_hook(
            root, exe, overlay, startup_timeout, log_path, session_id, mod_ids, {}, vanilla_hash,
            native_menu=native_menu, catalog=catalog, profile_name=profile,
            available_profiles=available_profiles, debug_mode=debug_mode,
            telemetry_enabled=telemetry_enabled, onboarding=onboarding,
            on_telemetry_choice=on_tel_choice)
        launch_attempted = False
        supervision_completed = False
        result = 1
        try:
            launch_attempted = True
            start_steam(app_id)
            result = supervise(None, root, initial, interval, heartbeat,
                               game_executable=exe, startup_timeout=startup_timeout,
                               shutdown_event=shutdown_event)
            supervision_completed = True
        finally:
            if hook_watcher:
                hook_watcher.stop()
            if not launch_attempted or supervision_completed:
                if supervision_completed:
                    watcher_issues = bool(hook_watcher and hook_watcher.had_runtime_issues)
                    _save_final_mod_report(root, manifest, debug=debug_mode,
                                           had_issues=(result != 0 or watcher_issues))
                    try:
                        transition = _consume_pending_mod_config(root, manifest, session_id)
                    except Exception as error:
                        LOG.warning('Could not apply pending in-game configuration: %s', error)
                _finish_mod_list_hook(root, manifest)
        if not (supervision_completed and result == 0):
            transition['restart'] = False
        return result, transition

    if stamp(original) != original_stamp and archive_fingerprint(root) != original_fp:
        raise RuntimeError('data.pack changed while preparing Archive Mode; launch cancelled')
    build(root, staged, overlay)
    file_hashes = archive_resource_hashes(staged, overlay)
    archive_hash = digest(staged)
    for relative, file_hash in sorted(file_hashes.items()):
        owner, _source = overlay[relative]
        LOG.info('Prepared resource: %s (mod=%s id=%s sha256=%s)',
                 relative, owner, mod_ids[owner], file_hash)
    ensure_game_stopped(root)
    if stamp(original) != original_stamp and archive_fingerprint(root) != original_fp:
        raise RuntimeError('data.pack changed while building the mod archive; run --recover before retrying')
    info = {'original': original_fp['sha256'], 'staged': archive_hash}
    with state.open('x') as f:
        json.dump(info, f)
        f.flush()
        os.fsync(f.fileno())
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
            catalog=catalog, profile_name=profile, available_profiles=available_profiles,
            debug_mode=debug_mode, telemetry_enabled=telemetry_enabled,
            onboarding=onboarding, on_telemetry_choice=on_tel_choice)
        launch_attempted = True
        start_steam(app_id)
        result = supervise(None, root, initial, interval, heartbeat,
                           game_executable=exe, startup_timeout=startup_timeout,
                           shutdown_event=shutdown_event)
        supervision_completed = True
    finally:
        if hook_watcher:
            hook_watcher.stop()
        if not launch_attempted or supervision_completed:
            if supervision_completed:
                watcher_issues = bool(hook_watcher and hook_watcher.had_runtime_issues)
                _save_final_mod_report(root, manifest, debug=debug_mode,
                                       had_issues=(result != 0 or watcher_issues))
            recover(root)
            if supervision_completed:
                try:
                    transition = _consume_pending_mod_config(root, manifest, session_id)
                except Exception as error:
                    LOG.warning('Could not apply pending in-game configuration: %s', error)
            _finish_mod_list_hook(root, manifest)
        else:
            LOG.warning('Steam game may still be running. Backup preserved. Close the game before --recover.')
    if not (supervision_completed and result == 0):
        transition['restart'] = False
    return result, transition


def _launch_dynamic_once(root, interval, heartbeat, startup_timeout,
                         app_id, profile, log_path, native_menu,
                         verified_archive=None, debug_mode=False,
                         shutdown_event=None, no_telemetry=False):
    root = Path(root)
    exe = root / 'dirttown.exe'
    archive = root / 'data.pack'
    if not exe.is_file():
        raise FileNotFoundError(exe)
    ensure_game_stopped(root)
    if has_recovery_artifacts(root):
        raise RuntimeError('Previous archive session artifacts found. Run --recover before dynamic overlay')
    before_stamp = stamp(archive)
    if verified_archive is not None and verified_archive[0] == before_stamp:
        archive_before = verified_archive[1]
        LOG.info('Reusing verified data.pack (unchanged; sha256=%s)',
                 archive_before['sha256'][:12])
    else:
        archive_before = _verify_session_archive(root, archive, before_stamp)
    overlay, mod_ids, catalog = _resolve_session_mods(root, archive, profile)
    overlay, zip_script_roots = stage_zip_mods_for_dynamic(root, overlay, catalog)
    zip_mods_root = (runtime_dir(root) / 'zip-mods') if zip_script_roots else None
    available_profiles = _load_available_profiles(root) if native_menu else None
    file_hashes = _dynamic_overlay_hashes(root, overlay, zip_mods_root=zip_mods_root)
    active_scripts = _collect_active_scripts(root, catalog, zip_script_roots=zip_script_roots)
    probe_compat = None
    try:
        probe_compat = probe_game_executable(exe).get('method')
    except Exception:
        probe_compat = None
    telemetry_ctx = {
        'overlay_mode': 'DYNAMIC',
        'build_compat': probe_compat,
        'active_mods': len(mod_ids),
        'zip_mods': sum(1 for c in catalog if c.get('source_type') == 'zip' and c['name'] in mod_ids),
        'lua_scripts': len(active_scripts),
        'uses_profile': bool(profile),
    }
    set_telemetry_context(**telemetry_ctx)
    add_telemetry_breadcrumb('session', 'Prepared DYNAMIC session', data=telemetry_ctx)
    onboarding = compute_onboarding_payload(root, no_telemetry=no_telemetry) if native_menu else None
    telemetry_enabled = bool(onboarding['telemetry_enabled']) if onboarding else False
    on_tel_choice = _make_telemetry_choice_handler(root, no_telemetry=no_telemetry, telemetry_ctx=telemetry_ctx)
    archive_hash = archive_before['sha256']
    for relative, file_hash in sorted(file_hashes.items()):
        owner, _source = overlay[relative]
        LOG.info('Prepared dynamic resource: %s (mod=%s id=%s sha256=%s)',
                 relative, owner, mod_ids[owner], file_hash)
    for script in active_scripts:
        LOG.info('Prepared Lua script: %s (mod=%s id=%s sha256=%s)',
                 script['source_path'], script['mod_name'], script['mod_id'], script['sha256'])

    initial = snapshot(root)
    session_id = uuid.uuid4().hex
    manifest = None
    hook_watcher = None
    launch_attempted = False
    supervision_completed = False
    transition = {
        'applied': False, 'restart': False, 'overlay_mode': None,
        'profile': None, 'debug': None, 'previous_bytes': None,
    }
    result = 1
    try:
        ensure_game_stopped(root)
        if stamp(archive) != before_stamp and archive_fingerprint(root) != archive_before:
            raise RuntimeError('data.pack changed while preparing dynamic overlay; launch cancelled')
        manifest, hook_watcher = _prepare_mod_list_hook(
            root, exe, overlay, startup_timeout, log_path, session_id,
            mod_ids, file_hashes, archive_hash, overlay_mode='DYNAMIC', required=True,
            native_menu=native_menu, catalog=catalog, profile_name=profile,
            available_profiles=available_profiles, debug_mode=debug_mode,
            scripts=active_scripts, telemetry_enabled=telemetry_enabled,
            onboarding=onboarding, on_telemetry_choice=on_tel_choice)
        if _dynamic_overlay_hashes(root, overlay, zip_mods_root=zip_mods_root) != file_hashes:
            raise RuntimeError('A mod source changed after activation; launch cancelled')
        if _collect_active_scripts(root, catalog, zip_script_roots=zip_script_roots) != active_scripts:
            raise RuntimeError('A Lua script changed after activation; launch cancelled')
        if stamp(archive) != before_stamp and archive_fingerprint(root) != archive_before:
            raise RuntimeError('data.pack changed before Steam launch; dynamic overlay cancelled')
        LOG.info('Dynamic overlay active: %d resources, %d Lua scripts; data.pack sha256 remains %s',
                 len(overlay), len(active_scripts), archive_hash[:12])
        launch_attempted = True
        start_steam(app_id)
        result = supervise(None, root, initial, interval, heartbeat,
                           game_executable=exe, startup_timeout=startup_timeout,
                           shutdown_event=shutdown_event)
        supervision_completed = True
    finally:
        if hook_watcher:
            hook_watcher.stop()
        if supervision_completed:
            watcher_issues = bool(hook_watcher and hook_watcher.had_runtime_issues)
            _save_final_mod_report(root, manifest, debug=debug_mode,
                                   had_issues=(result != 0 or watcher_issues))
            try:
                transition = _consume_pending_mod_config(root, manifest, session_id)
            except Exception as error:
                LOG.warning('Could not apply pending in-game configuration: %s', error)
            _finish_mod_list_hook(root, manifest)
        elif not launch_attempted:
            _finish_mod_list_hook(root, manifest)
        elif manifest is not None:
            try:
                running, unknown = matching_process_state(exe)
            except Exception:
                running, unknown = [], [0]
            if running or unknown:
                LOG.warning('Game launch outcome is uncertain; runtime session data preserved.')
            else:
                _save_final_mod_report(root, manifest, debug=debug_mode, had_issues=True)
                _finish_mod_list_hook(root, manifest)
    transition['verified_archive'] = (before_stamp, archive_before)
    if not (supervision_completed and result == 0):
        transition['restart'] = False
    return result, transition


def _run_session_loop(root, initial_mode, interval, heartbeat, startup_timeout,
                      app_id, profile, log_path, native_menu, restart_delay,
                      debug_mode=False, shutdown_event=None, on_debug_change=None,
                      no_telemetry=False):
    root = Path(root)
    exe = root / 'dirttown.exe'
    if not exe.is_file():
        raise FileNotFoundError(exe)
    app_id = find_steam_app_id(root, app_id)
    current_mode = initial_mode
    current_profile = profile
    current_debug = bool(debug_mode)
    rollback_state = None
    verified_archive_cache = None
    while True:
        try:
            if current_mode == 'DYNAMIC':
                result, transition = _launch_dynamic_once(
                    root, interval, heartbeat, startup_timeout, app_id, current_profile,
                    log_path, native_menu, verified_archive=verified_archive_cache,
                    debug_mode=current_debug, shutdown_event=shutdown_event,
                    no_telemetry=no_telemetry)
                if transition.get('verified_archive') is not None:
                    verified_archive_cache = transition['verified_archive']
            else:
                result, transition = _launch_archive_once(
                    root, interval, heartbeat, startup_timeout, app_id, current_profile,
                    log_path, native_menu, debug_mode=current_debug,
                    shutdown_event=shutdown_event, no_telemetry=no_telemetry)
                verified_archive_cache = None
        except Exception as error:
            if rollback_state is not None:
                prev_bytes, prev_mode, prev_profile, prev_debug = rollback_state
                LOG.error('Relaunch validation failed (%s); restoring previous config.toml', error)
                try:
                    _restore_config_bytes(root, prev_bytes)
                except Exception as restore_error:
                    LOG.error('Could not restore previous config.toml: %s', restore_error)
                current_mode = prev_mode
                current_profile = prev_profile
                current_debug = prev_debug
                return 1
            raise
        rollback_state = None
        if shutdown_event is not None and shutdown_event.is_set():
            return result
        if not transition.get('restart'):
            if transition.get('debug') is not None and on_debug_change is not None:
                on_debug_change(bool(transition['debug']), restarting=False)
            return result
        next_mode = transition.get('overlay_mode') or current_mode
        if next_mode == 'DYNAMIC' and not (root / MOD_DIR / HOOK_DLL).is_file():
            LOG.warning('Cannot switch to DYNAMIC overlay because hook DLL is missing; keeping ARCHIVE mode')
            next_mode = 'ARCHIVE'
        next_profile = current_profile
        if transition.get('profile') is not None:
            next_profile = transition['profile'] or None
        next_debug = current_debug if transition.get('debug') is None else bool(transition['debug'])
        rollback_state = (transition.get('previous_bytes'), current_mode, current_profile, current_debug)
        if next_debug != current_debug and on_debug_change is not None:
            updated_log_path = on_debug_change(next_debug, restarting=True)
            if updated_log_path:
                log_path = updated_log_path
        current_mode = next_mode
        current_profile = next_profile
        current_debug = next_debug
        LOG.info('Applying updated config (mode=%s, profile=%s, debug=%s) and restarting Dirt Town...',
                 current_mode, current_profile or 'all', 'on' if current_debug else 'off')
        if restart_delay > 0:
            if shutdown_event is not None:
                if shutdown_event.wait(restart_delay):
                    return 130
            else:
                time.sleep(restart_delay)


def launch(root, interval=2, heartbeat=30, startup_timeout=DEFAULT_STARTUP_TIMEOUT,
           app_id=None, profile=None, log_path=None, native_menu=True,
           restart_delay=DEFAULT_RESTART_DELAY, debug_mode=False,
           shutdown_event=None, on_debug_change=None, no_telemetry=False):
    return _run_session_loop(
        root, 'ARCHIVE', interval, heartbeat, startup_timeout,
        app_id, profile, log_path, native_menu, restart_delay, debug_mode=debug_mode,
        shutdown_event=shutdown_event, on_debug_change=on_debug_change,
        no_telemetry=no_telemetry)


def launch_dynamic(root, interval=2, heartbeat=30, startup_timeout=DEFAULT_STARTUP_TIMEOUT,
                   app_id=None, profile=None, log_path=None, native_menu=True,
                   restart_delay=DEFAULT_RESTART_DELAY, debug_mode=False,
                   shutdown_event=None, on_debug_change=None, no_telemetry=False):
    """Run mods through the resource hook while leaving data.pack untouched."""
    return _run_session_loop(
        root, 'DYNAMIC', interval, heartbeat, startup_timeout,
        app_id, profile, log_path, native_menu, restart_delay, debug_mode=debug_mode,
        shutdown_event=shutdown_event, on_debug_change=on_debug_change,
        no_telemetry=no_telemetry)
