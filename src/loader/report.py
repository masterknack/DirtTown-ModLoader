"""Status queries, runtime diagnostics, and JSON mod report generation."""
import json
import logging
import re
from datetime import datetime, timezone
from pathlib import Path

from .bridge import (
    MANIFEST_NAME,
    RESOURCE_API_NAME,
    hook_ready,
    read_active_mods_manifest,
    read_resource_api_status,
    resource_api_status_path,
)
from .config import (
    CONFIG_FILE,
    LEGACY_LOAD_ORDER_FILE,
    LEGACY_SESSION,
    MOD_DIR,
    REPORT_DIR,
    REPORT_NAME,
    RUNTIME_DIR,
    SESSION_FILE,
    _atomic_write,
    archive_baseline_status,
    digest,
    mod_dir,
    recovery_paths,
)
from .monitor import matching_process_state
from .pe_scan import probe_game_executable

LOG = logging.getLogger('modloader')


def _find_ipc_folder(root):
    """Return the active IPC folder (modloader/.runtime if manifest present, else modloader/)."""
    work = Path(root) / MOD_DIR
    if work.is_symlink():
        raise ValueError('modloader directory must not be a symlink')
    runtime = work / RUNTIME_DIR
    if runtime.is_symlink():
        raise ValueError(f'Runtime directory must not be a symlink: {runtime}')
    if (runtime / MANIFEST_NAME).is_file():
        return runtime
    if (work / MANIFEST_NAME).is_file():
        return work
    return runtime if runtime.is_dir() else work


def show_status(root):
    root = Path(root)
    LOG.info('Game folder: %s', root)
    exe = root / 'dirttown.exe'
    running, unknown = [], []
    if exe.is_file():
        try:
            running, unknown = matching_process_state(exe)
            if running:
                LOG.warning('Game process is running: PID %s', ', '.join(map(str, running)))
            elif unknown:
                LOG.warning('Game process state is unknown: PID %s', ', '.join(map(str, unknown)))
            else:
                LOG.info('Game process: not detected')
        except Exception as e:
            unknown = ['unavailable']
            LOG.warning('Could not check the game process: %s', e)
        try:
            probe = probe_game_executable(exe)
            if probe['method'] == 'verified-hash':
                LOG.info('Build compatibility: verified-hash (Dynamic Overlay + Lua + Native MODS)')
            elif probe['method'] == 'aob-scan':
                LOG.info('Build compatibility: aob-scan (Dynamic Overlay + Lua; native MODS %s; resource_open=0x%08X)',
                         'supported' if probe['native_menu_supported'] else 'unavailable',
                         probe['resource_open_rva'])
            else:
                LOG.warning('Build compatibility: unsupported build (default launch falls back to Archive Mode)')
            detected = [
                label for key, label in (
                    ('game_session_supported', 'session mode'),
                    ('player_teleport_supported', 'local player relocation'),
                    ('vehicle_spawn_catalog_supported', 'vehicle delivery catalogue'),
                    ('vehicle_placement_supported', 'local vehicle placement'),
                    ('vehicle_model_paint_supported', 'vehicle model paint'),
                    ('vehicle_model_paint_profile_supported', 'vehicle model paint profile saving'),
                    ('vehicle_physics_supported', 'wheel-drive tuning'),
                    ('vehicle_traction_supported', 'tractive-force tuning'),
                )
                if probe.get(key)
            ]
            if detected:
                LOG.info('Build features detected offline: %s', ', '.join(detected))
        except Exception as e:
            LOG.warning('Could not probe game executable compatibility: %s', e)
    else:
        LOG.warning('Game executable not found: %s', exe)

    archive = root / 'data.pack'
    if archive.is_file() and not archive.is_symlink():
        try:
            baseline, current, expected = archive_baseline_status(root)
            if baseline == 'match':
                LOG.info('data.pack fingerprint: matches accepted baseline (%s)', current['sha256'][:12])
            elif baseline == 'changed':
                LOG.info('data.pack fingerprint: game archive updated (%s -> %s); baseline refreshes automatically on next clean launch',
                         expected['sha256'][:12], current['sha256'][:12])
            else:
                LOG.info('data.pack fingerprint: no baseline recorded yet')
        except Exception as e:
            LOG.error('data.pack fingerprint status unavailable: %s', e)
    else:
        LOG.error('data.pack is missing or is not a regular file')

    current_paths = recovery_paths(root)
    legacy_paths = recovery_paths(root, legacy=True)
    groups = []
    for label, paths in (('modloader/', current_paths), ('legacy game-folder files', legacy_paths)):
        present = [path for path in paths[1:] if path.exists() or path.is_symlink()]
        if present:
            groups.append((label, paths, present))
    if not groups:
        LOG.info('Recovery state: clean')
    elif len(groups) > 1:
        LOG.error('Recovery files exist in both modloader/ and game folder; inspect manually before --recover')
    else:
        label, paths, present = groups[0]
        names = [path.name for path in present]
        LOG.warning('Recovery files found in %s: %s', label, ', '.join(names))
        if any(path.is_symlink() for path in present):
            LOG.error('A recovery path is a symlink; inspect manually')
        elif any(not path.is_file() for path in present):
            LOG.error('A recovery path is not a regular file; inspect manually')
        elif paths[1].exists() and paths[3].exists():
            LOG.warning('A backup exists; data.pack may still contain the modded archive')
            if exe.is_file():
                if running:
                    LOG.warning('Close the game before running --recover')
                elif unknown:
                    LOG.warning('Game state cannot be confirmed; wait until it can be checked')
                else:
                    LOG.info('Recommended action: run --recover')
            else:
                LOG.info('Recommended action: run --recover after confirming the game is closed')
        elif paths[1].exists():
            LOG.error('Backup exists without recovery state; inspect manually')
        else:
            LOG.info('Recommended action: run --recover to clean remaining recovery files')

    work = mod_dir(root)
    for report in (work / RUNTIME_DIR / SESSION_FILE, work / LEGACY_SESSION):
        if report.is_symlink():
            LOG.error('Session report is a symlink: %s', report)
            break
        if report.is_file():
            try:
                info = json.loads(report.read_text(encoding='utf-8'))
                LOG.info('Session: status=%s, started=%s, ended=%s, exit_code=%s',
                         info.get('status', 'unknown'), info.get('started', 'unknown'),
                         info.get('ended', 'unknown'), info.get('exit_code', 'unknown'))
            except (OSError, json.JSONDecodeError, AttributeError) as e:
                LOG.warning('Could not read session report: %s', e)
            break


def show_runtime_status(root, pid=None):
    """Display live statuses from the in-process game resource API."""
    root = Path(root)
    folder = _find_ipc_folder(root)
    if not folder.is_dir():
        raise FileNotFoundError(f'ModLoader runtime folder not found: {folder}')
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
        raise FileNotFoundError('No resource API status available; start the game with ModLoader first')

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
        lifecycle = ('running' if status['pid'] in running else
                     'process state unknown' if status['pid'] in unknown else 'stale session')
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
            LOG.info('Mod %s [%s]: overrides=%d read_ok=%d errors=%d not_accessed=%d',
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
    root = Path(root)
    folder = root / MOD_DIR / REPORT_DIR
    if (root / MOD_DIR).is_symlink() or folder.is_symlink():
        raise ValueError('ModLoader report directories must not be symlinks')
    if folder.exists() and not folder.is_dir():
        raise ValueError(f'Report path must be a directory: {folder}')
    if create:
        folder.mkdir(parents=True, exist_ok=True)
    return folder / REPORT_NAME


def _read_cached_mod_report(root):
    path = _latest_report_path(root)
    if path.is_symlink():
        raise ValueError(f'Report must not be a symlink: {path}')
    if not path.is_file():
        raise FileNotFoundError('No current or saved mod report exists; run with --debug or query while the game is running')
    if path.stat().st_size > 16 * 1024 * 1024:
        raise ValueError('Saved mod report exceeds 16 MiB')
    report = json.loads(path.read_text(encoding='utf-8'))
    if not isinstance(report, dict) or report.get('schema_version') != 1 or not isinstance(report.get('mods'), list):
        raise ValueError('Saved mod report has an unsupported or invalid format')
    return report


def collect_mod_report(root, pid=None):
    """Combine activation, hook-handshake, and per-resource runtime evidence."""
    root = Path(root)
    work = root / MOD_DIR
    if work.is_symlink():
        raise ValueError('modloader directory must not be a symlink')
    folder = _find_ipc_folder(root)
    manifest_path = folder / MANIFEST_NAME
    if manifest_path.is_symlink():
        raise ValueError(f'Active mod manifest must not be a symlink: {manifest_path}')
    if not manifest_path.is_file():
        if pid is not None:
            raise FileNotFoundError('No active session manifest; --pid can only select a current session')
        return _read_cached_mod_report(root)

    manifest = read_active_mods_manifest(manifest_path)
    pids = {pid} if pid is not None else set()
    if pid is None:
        for path in folder.glob('resource-api.*.tsv'):
            match = re.fullmatch(r'resource-api\.(\d+)\.tsv', path.name)
            if match:
                pids.add(int(match.group(1)))
        for path in folder.glob('hook-status.*.tsv'):
            match = re.fullmatch(r'hook-status\.(\d+)\.tsv', path.name)
            if match:
                pids.add(int(match.group(1)))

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
        if archive_path.is_symlink():
            raise ValueError('data.pack is a symlink')
        if archive_path.is_file():
            archive_matches = digest(archive_path) == manifest['archive_sha256']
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
            if owner != name or resource_mod_id.casefold() != mod_id.casefold():
                continue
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
    if (work / CONFIG_FILE).is_file():
        load_order_source = f'modloader/{CONFIG_FILE}'
    elif (work / LEGACY_LOAD_ORDER_FILE).is_file():
        load_order_source = f'modloader/{LEGACY_LOAD_ORDER_FILE}'
    else:
        load_order_source = 'mod.toml defaults'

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
            'overlay': ('dynamic file overlay in resource-open hook' if
                        manifest['overlay_mode'] == 'DYNAMIC' else
                        'verified archive at activation'),
            'resource_read': 'observed via resource-open hook after injection',
            'parser_errors': ('path-attributed fatal messages after injection'
                              if parser_hook_active else 'NOT_MONITORED'),
        },
        'load_order': load_order_report,
        'conflicts': conflicts_report,
        'mods': mods_report,
        'warnings': warnings,
    }


def _report_has_errors(report):
    if report.get('warnings'):
        return True
    for mod in report.get('mods', []):
        if mod.get('parser_errors', 0) > 0:
            return True
        for resource in mod.get('resources', []):
            if resource.get('failures', 0) > 0 or resource.get('parser_errors'):
                return True
    return False


def _write_mod_report(root, report, output_path=None):
    latest = _latest_report_path(root, create=True)
    encoded = (json.dumps(report, indent=2, ensure_ascii=False) + '\n').encode('utf-8')
    _atomic_write(latest, encoded)
    if output_path:
        destination = Path(output_path).expanduser()
        if not destination.is_absolute():
            destination = Path(root) / destination
        destination.parent.mkdir(parents=True, exist_ok=True)
        if destination.resolve() != latest.resolve():
            _atomic_write(destination, encoded)
    return latest


def _save_final_mod_report(root, manifest, debug=False, had_issues=False):
    if manifest is None:
        return
    try:
        report = collect_mod_report(root)
        if not debug and not had_issues and not _report_has_errors(report):
            return
        path = _write_mod_report(root, report)
        LOG.info('Saved final mod report: %s', path)
    except Exception as error:
        LOG.warning('Could not save final mod report: %s', error)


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
    for warning in report.get('warnings', []):
        LOG.warning('Report warning: %s', warning)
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
    if output_path:
        LOG.info('JSON report exported: %s', Path(output_path).expanduser().resolve())
    return 0
