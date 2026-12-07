"""Command-line interface and colored console output for DirtTown ModLoader."""
import argparse
import logging
import math
import os
import re
import sys
from pathlib import Path

from .archive import (
    accept_game_update,
    archive_check,
    build,
    pack_game_data,
    recover,
    unpack,
    validate_data,
)
from .compat import diagnose_game_build, format_diagnose_report
from .config import (
    VERSION,
    _resolve_crash_reporting,
    _resolve_debug_mode,
    _resolve_default_profile,
    finalize_log_file,
    has_recovery_artifacts,
    list_profiles,
    lock,
    migrate_legacy_config,
    migrate_legacy_session,
    mod_dir,
    setup_log_file,
    warn_archive_baseline,
)
from .mods import (
    create_mod,
    create_profile,
    install_mod_zip,
    preview_mods,
    set_load_order_cli,
    set_mod_enabled,
)
from .monitor import ConsoleCloseGuard, DEFAULT_STARTUP_TIMEOUT
from .report import show_mod_report, show_runtime_status, show_status
from .session import _resolve_default_overlay_mode, launch, launch_dynamic
from . import updates
from .telemetry import (
    capture_exception,
    flush_telemetry,
    init_telemetry,
    set_telemetry_context,
)

LOG = logging.getLogger('modloader')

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
    r'|(?P<accent>\[(?:lua(?::[^\]]+)?|dt_hook)\]|#\d+\b|\bv\d+\.\d+\.\d+(?:-[0-9A-Za-z.-]+)?\b|\b(?:DYNAMIC|ARCHIVE)\b|\b(?:config\.toml|load-order\.toml|mod\.toml|data\.pack)\b|\bsha256=[0-9a-f]{8,64}\b)'
)


def _enable_windows_ansi():
    if os.name != 'nt':
        return True
    try:
        import ctypes
        kernel32 = ctypes.windll.kernel32
        enabled_any = False
        for handle_id in (-11, -12):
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


def main(argv=None):
    default = Path(sys.executable if getattr(sys, 'frozen', False) else __file__).resolve().parent
    if not getattr(sys, 'frozen', False) and default.name == 'loader' and default.parent.name == 'src':
        default = default.parent.parent
    p = argparse.ArgumentParser(description='DirtTown ModLoader: mod manager and Steam session launcher.')
    p.add_argument('--game-dir', type=Path, default=default)
    menu_group = p.add_mutually_exclusive_group()
    menu_group.add_argument('--native-menu', dest='native_menu', action='store_true', default=None,
                            help='Enable the native MODS button and in-game panel (default)')
    menu_group.add_argument('--no-native-menu', dest='native_menu', action='store_false',
                            help='Disable the native MODS button and in-game panel')
    g = p.add_mutually_exclusive_group()
    g.add_argument('--build-only', action='store_true', help='Build modloader/data.modded.pack without launching')
    g.add_argument('--dynamic-overlay', action='store_true',
                   help='Force dynamic overlay mode from mods/ without modifying data.pack')
    g.add_argument('--archive-mode', action='store_true',
                   help='Force archive replacement mode instead of auto-selecting dynamic overlay')
    g.add_argument('--check-mods', action='store_true', help='Preview mods, load order, overrides, and conflicts')
    g.add_argument('--check-update', action='store_true', help='Check GitHub for a newer ModLoader release')
    g.add_argument('--update', action='store_true', help='Install a verified ModLoader update after exiting')
    g.add_argument('--auto-update', choices=('on', 'off'),
                   help='Toggle automatic ModLoader updates before launching the game')
    g.add_argument('--update-channel', choices=('stable', 'dev'), help='Choose the ModLoader release channel')
    g.add_argument('--apply-staged-update', metavar='ID', help=argparse.SUPPRESS)
    g.add_argument('--diagnose-build', nargs='?', const='', metavar='EXPORT_JSON',
                   help='Scan dirttown.exe compatibility across all hook domains (optional profile export path)')
    g.add_argument('--recover', action='store_true', help='Restore data.pack from backup after an interrupted archive session')
    g.add_argument('--status', action='store_true', help='Show game, archive, and recovery status')
    g.add_argument('--runtime-status', action='store_true', help='Query live resource status from the running game')
    g.add_argument('--mod-report', nargs='?', const='', metavar='PATH',
                   help='Show and export unified JSON mod report (optional extra path)')
    g.add_argument('--accept-game-update', action='store_true', help='Accept current data.pack as the new baseline')
    g.add_argument('--list-profiles', action='store_true', help='List mod profiles in modloader/profiles/')
    g.add_argument('--enable-mod', metavar='NAME', help='Enable a mod')
    g.add_argument('--disable-mod', metavar='NAME', help='Disable a mod')
    g.add_argument('--set-order', nargs='+', metavar='MOD',
                   help='Set mod priority order in modloader/config.toml (highest priority first)')
    g.add_argument('--install-mod', metavar='ZIP', help='Validate and install a mod ZIP package into mods/')
    g.add_argument('--create-profile', metavar='NAME', help='Create a profile selecting the folders listed by --mods')
    g.add_argument('--create-mod', metavar='NAME', help='Create a mod folder by copying a resource from data.pack')
    g.add_argument('--unpack', action='store_true', help='Extract data.pack into data/')
    g.add_argument('--pack', action='store_true', help='Pack data/ into data.pack')
    g.add_argument('--valid', '--vaild', dest='valid', action='store_true', help='Validate data.pack and data/')
    p.add_argument('--resource', help='Exact data.pack resource path used with --create-mod')
    p.add_argument('--profile', help='Use modloader/profiles/NAME.toml for launch, --build-only, or --check-mods')
    p.add_argument('--mods', nargs='*', help='Mod folder names selected by --create-profile')
    p.add_argument('--force', action='store_true', help='Deprecated; --pack replaces data.pack by default')
    p.add_argument('--no-backup', action='store_true', help='Replace data.pack without saving data.old')
    p.add_argument('--no-pause', action='store_true', help='Deprecated no-op')
    p.add_argument('--monitor-interval', type=float, default=2)
    p.add_argument('--heartbeat', type=float, default=30)
    p.add_argument('--startup-timeout', type=float, default=DEFAULT_STARTUP_TIMEOUT,
                   help='Seconds to wait for Steam to start the game')
    p.add_argument('--steam-appid', type=int, help='Override Steam AppID detection')
    p.add_argument('--pid', type=int, help='Select a game PID for --runtime-status or --mod-report')
    p.add_argument('--debug', action='store_true',
                   help='Keep rotated logs and save mod-report-latest.json after sessions')
    p.add_argument('--no-color', action='store_true', help='Disable ANSI colored console output')
    p.add_argument('--no-telemetry', action='store_true',
                   help='Disable Sentry crash and error reporting for this run')
    a = p.parse_args(argv)

    update_command = a.check_update or a.update or a.auto_update or a.update_channel
    maintenance = (update_command or a.status or a.runtime_status or a.mod_report is not None or
                   a.diagnose_build is not None or a.recover or a.accept_game_update or
                   a.list_profiles or a.enable_mod is not None or a.disable_mod is not None or
                   a.set_order is not None or a.install_mod is not None or
                   a.create_profile is not None or a.create_mod is not None or a.unpack or a.pack or a.valid)
    if a.native_menu is not None and (maintenance or a.build_only or a.check_mods):
        p.error('--native-menu / --no-native-menu is a launch option')
    if not all(math.isfinite(v) and v >= 0.1 for v in (a.monitor_interval, a.heartbeat, a.startup_timeout)):
        p.error('Monitoring and startup times must be finite and >= 0.1 seconds')
    if a.steam_appid is not None and a.steam_appid <= 0:
        p.error('--steam-appid must be a positive integer')
    if a.no_backup and not a.pack:
        p.error('--no-backup can only be used with --pack')
    if a.create_mod and not a.resource:
        p.error('--create-mod requires --resource')
    if a.resource and not a.create_mod:
        p.error('--resource can only be used with --create-mod')
    if a.mods is not None and not a.create_profile:
        p.error('--mods can only be used with --create-profile')
    if a.create_profile and a.mods is None:
        p.error('--create-profile requires --mods (use --mods with no names for an empty profile)')
    if a.pid is not None and not (a.runtime_status or a.mod_report is not None):
        p.error('--pid can only be used with --runtime-status or --mod-report')
    if a.pid is not None and a.pid <= 0:
        p.error('--pid must be a positive integer')
    if a.profile and maintenance:
        p.error('--profile can only be used with normal launch, --build-only, or --check-mods')

    root = a.game_dir.resolve()
    _configure_console_logging(no_color=a.no_color)
    if a.apply_staged_update:
        try:
            return updates.run_worker(root, a.apply_staged_update)
        except (OSError, ValueError, KeyError) as exc:
            LOG.error('ModLoader updater could not start: %s', exc)
            return 1
    command_tag = (
        'runtime-status' if a.runtime_status else
        'mod-report' if a.mod_report is not None else
        'status' if a.status else
        'recover' if a.recover else
        'accept-game-update' if a.accept_game_update else
        'list-profiles' if a.list_profiles else
        'enable-mod' if a.enable_mod else
        'disable-mod' if a.disable_mod else
        'set-order' if a.set_order else
        'install-mod' if a.install_mod else
        'create-profile' if a.create_profile else
        'create-mod' if a.create_mod else
        'check-mods' if a.check_mods else
        'unpack' if a.unpack else
        'pack' if a.pack else
        'valid' if a.valid else
        'build-only' if a.build_only else
        'launch'
    )
    init_telemetry(enabled=_resolve_crash_reporting(root, disabled_by_cli=a.no_telemetry))
    set_telemetry_context(command=command_tag)
    if a.runtime_status or a.mod_report is not None:
        try:
            if a.runtime_status:
                return show_runtime_status(root, a.pid)
            return show_mod_report(root, a.pid, a.mod_report or None)
        except Exception as exc:
            capture_exception(exc, command=command_tag)
            LOG.exception('Could not read or export mod status')
            return 1
        finally:
            flush_telemetry()

    file_handler = None
    keep_log = False
    console_guard = None
    try:
        with lock(root):
            migrate_legacy_session(root)
            migrate_legacy_config(root)
            debug_mode = _resolve_debug_mode(root, explicit_debug=a.debug)
            logging.getLogger().setLevel(logging.DEBUG if debug_mode else logging.INFO)
            file_handler = setup_log_file(root, debug=debug_mode)
            LOG.addHandler(file_handler)
            LOG.info('DirtTown ModLoader v%s | %s%s', VERSION, root, ' [debug]' if debug_mode else '')
            updates.recover_pending_update(root)
            updates.show_previous_result(root)
            if a.auto_update or a.update_channel:
                settings = updates.save_settings(root, automatic=(a.auto_update == 'on') if a.auto_update else None,
                                                 channel=a.update_channel)
                LOG.info('Update channel: %s | automatic updates: %s', settings['channel'],
                         'on' if settings['automatic'] else 'off')
            elif a.check_update:
                channel = updates.read_settings(root)['channel']
                found = updates.check_release(channel)
                LOG.info('ModLoader update available: %s' if found else 'No newer ModLoader release (%s)',
                         found[1] if found else channel)
            elif a.update:
                updates.queue_update(root)
            elif a.status:
                show_status(root)
            elif a.diagnose_build is not None:
                export_to = a.diagnose_build if a.diagnose_build else None
                diag = diagnose_game_build(root, export_path=export_to)
                for line in format_diagnose_report(diag).splitlines():
                    LOG.info('%s', line)
            elif a.recover:
                recover(root)
            elif a.accept_game_update:
                accept_game_update(root)
            elif a.list_profiles:
                list_profiles(root)
            elif a.enable_mod:
                set_mod_enabled(root, a.enable_mod, True)
            elif a.disable_mod:
                set_mod_enabled(root, a.disable_mod, False)
            elif a.set_order:
                set_load_order_cli(root, a.set_order)
            elif a.install_mod:
                install_mod_zip(root, a.install_mod)
            elif a.create_profile:
                create_profile(root, a.create_profile, a.mods)
            elif a.create_mod:
                if has_recovery_artifacts(root):
                    raise RuntimeError('Recover the previous session before creating a mod')
                warn_archive_baseline(root, initialize=True)
                create_mod(root, a.create_mod, a.resource)
            elif a.check_mods:
                if has_recovery_artifacts(root):
                    raise RuntimeError('Recover the previous session before checking mods')
                warn_archive_baseline(root, initialize=True)
                preview_mods(root, _resolve_default_profile(root, a.profile))
            elif a.unpack or a.pack or a.valid:
                if has_recovery_artifacts(root):
                    raise RuntimeError('Recover previous session first')
                if a.unpack:
                    unpack(root)
                elif a.pack:
                    if a.force:
                        LOG.warning('--force is deprecated; --pack replaces data.pack by default')
                    pack_game_data(root, a.no_backup)
                else:
                    archive_check(root / 'data.pack')
                    if (root / 'data').is_dir():
                        validate_data(root)
                    warn_archive_baseline(root)
            elif a.build_only:
                if has_recovery_artifacts(root):
                    raise RuntimeError('Recover previous session first')
                warn_archive_baseline(root, initialize=True)
                build(root, mod_dir(root) / 'data.modded.pack',
                      profile=_resolve_default_profile(root, a.profile))
            else:
                launch_argv = list(sys.argv[1:] if argv is None else argv)
                if updates.run_prelaunch_auto_update(root, relaunch_args=launch_argv):
                    return 0
                explicit_mode = 'DYNAMIC' if a.dynamic_overlay else ('ARCHIVE' if a.archive_mode else None)
                selected_mode = _resolve_default_overlay_mode(root, explicit_mode)
                effective_profile = _resolve_default_profile(root, a.profile)
                launcher = launch_dynamic if selected_mode == 'DYNAMIC' else launch
                use_native_menu = True if a.native_menu is None else a.native_menu

                def _on_debug_change(new_debug, restarting=False):
                    nonlocal file_handler, keep_log, debug_mode
                    debug_mode = bool(new_debug)
                    if debug_mode:
                        keep_log = True
                    logging.getLogger().setLevel(logging.DEBUG if debug_mode else logging.INFO)
                    if not restarting:
                        return file_handler.baseFilename if file_handler else None
                    old_had_issues = bool(file_handler and getattr(file_handler, 'had_issues', False))
                    finalize_log_file(file_handler, keep=(keep_log or old_had_issues))
                    file_handler = setup_log_file(root, debug=debug_mode)
                    LOG.addHandler(file_handler)
                    return file_handler.baseFilename

                console_guard = ConsoleCloseGuard().install()
                rc = launcher(root, a.monitor_interval, a.heartbeat, a.startup_timeout,
                              a.steam_appid, effective_profile,
                              file_handler.baseFilename if file_handler else None,
                              native_menu=use_native_menu,
                              debug_mode=debug_mode,
                              shutdown_event=console_guard.shutdown_event,
                              on_debug_change=_on_debug_change,
                              no_telemetry=a.no_telemetry)
                keep_log = keep_log or rc != 0
                if rc == 0 and not console_guard.shutdown_event.is_set():
                    try:
                        updates.queue_update(root, automatic=True)
                    except (OSError, ValueError, KeyError) as exc:
                        LOG.warning('Automatic ModLoader update unavailable: %s', exc)
                return rc
        return 0
    except KeyboardInterrupt:
        LOG.warning('Interrupted')
        keep_log = True
        return 130
    except Exception as exc:
        capture_exception(exc, command=command_tag)
        LOG.exception('ModLoader failed')
        keep_log = True
        return 1
    finally:
        flush_telemetry()
        finalize_log_file(file_handler, keep=keep_log)
        if console_guard is not None:
            console_guard.uninstall()
