"""Opt-in, quota-friendly Sentry crash reporting, Release Health, and privacy-scrubbed telemetry."""
import logging
import os
import platform
import re
import sys

from .config import VERSION

LOG = logging.getLogger('modloader')

# Public, write-only Sentry ingest DSN (cannot read issues or modify project settings).
# Override with DT_SENTRY_DSN for custom builds or forks.
SENTRY_DSN = 'https://924d7cf035947af43868d2c29e3dd21f@o4512538091847680.ingest.de.sentry.io/4512538101547088'
_USER_PATH_PATTERN = re.compile(r'([A-Za-z]:\\Users\\)[^\\/\s"\']+', re.IGNORECASE)
_UNIX_HOME_PATTERN = re.compile(r'(/home/|/Users/)[^/\s"\']+')
_MAX_HOOK_ERRORS_PER_SESSION = 5

_initialized = False
_hook_errors_reported = set()


def _scrub_string(value):
    if not isinstance(value, str) or not value:
        return value
    value = _USER_PATH_PATTERN.sub(r'\1<user>', value)
    value = _UNIX_HOME_PATTERN.sub(r'\1<user>', value)
    return value


def _scrub_value(value, depth=0):
    if depth > 8:
        return value
    if isinstance(value, str):
        return _scrub_string(value)
    if isinstance(value, list):
        return [_scrub_value(item, depth + 1) for item in value]
    if isinstance(value, dict):
        return {k: _scrub_value(v, depth + 1) for k, v in value.items()}
    return value


def _before_send(event, _hint):
    """Strip hostname, user identity, and local OS usernames from paths before sending."""
    if not isinstance(event, dict):
        return event
    event.pop('server_name', None)
    event.pop('user', None)
    tags = event.get('tags')
    if isinstance(tags, dict):
        tags.pop('server_name', None)
    return _scrub_value(event)


def _is_env_disabled():
    raw = os.environ.get('DT_NO_TELEMETRY', '').strip().lower()
    return raw in {'1', 'true', 'yes', 'on'}


def _os_tag():
    try:
        if os.name == 'nt':
            ver = sys.getwindowsversion()
            win_major = '11' if (ver.major == 10 and ver.build >= 22000) else str(ver.major)
            return f'Windows-{win_major} (build {ver.build})'
        return f'{platform.system()}-{platform.release()}'
    except Exception:
        return platform.system() or 'unknown'


def init_telemetry(enabled=True, dsn=None, *, allow_in_tests=False, transport=None):
    """Initialize Sentry SDK (errors + Release Health, zero transaction quota burn) fail-safely."""
    global _initialized
    effective_dsn = dsn if dsn is not None else os.environ.get('DT_SENTRY_DSN', SENTRY_DSN).strip()
    if not enabled or not effective_dsn or _is_env_disabled():
        return False
    if not allow_in_tests and ('unittest' in sys.modules or 'pytest' in sys.modules):
        return False
    try:
        import sentry_sdk
    except Exception:
        return False
    try:
        kwargs = {
            'dsn': effective_dsn,
            'release': f'dirttown-modloader@{VERSION}',
            'environment': 'dev' if '-' in VERSION else 'release',
            'data_collection': {'user_info': False},
            'auto_session_tracking': True,
            'traces_sample_rate': 0.0,
            'max_breadcrumbs': 30,
            'shutdown_timeout': 0,
            'before_send': _before_send,
        }
        if transport is not None:
            kwargs['transport'] = transport
        sentry_sdk.init(**kwargs)
        sentry_sdk.set_tag('modloader_version', VERSION)
        sentry_sdk.set_tag('os_version', _os_tag())
        sentry_sdk.set_tag('frozen', 'true' if getattr(sys, 'frozen', False) else 'false')
        # CLI/desktop apps need explicit Release Health session lifecycle calls.
        try:
            sentry_sdk.get_isolation_scope().start_session()
        except Exception:
            pass
        _initialized = True
        return True
    except Exception:
        return False


def disable_telemetry():
    """Flushes and disables Sentry telemetry live (e.g. when toggled off in-game)."""
    global _initialized
    if not _initialized:
        return
    try:
        import sentry_sdk
        try:
            sentry_sdk.get_isolation_scope().end_session()
        except Exception:
            pass
        sentry_sdk.flush(timeout=1.0)
        sentry_sdk.init(dsn='')
    except Exception:
        pass
    _initialized = False


def is_telemetry_active():
    return _initialized


def set_telemetry_context(*, command=None, overlay_mode=None, build_compat=None,
                          active_mods=None, zip_mods=None, lua_scripts=None,
                          uses_profile=None):
    """Attach strictly non-PII technical metadata to future Sentry reports."""
    if not _initialized:
        return
    try:
        import sentry_sdk
        if command is not None:
            sentry_sdk.set_tag('command', str(command))
        if overlay_mode is not None:
            sentry_sdk.set_tag('overlay_mode', str(overlay_mode))
        if build_compat is not None:
            sentry_sdk.set_tag('build_compat', str(build_compat))
        context = {}
        if active_mods is not None:
            context['active_mods'] = int(active_mods)
        if zip_mods is not None:
            context['zip_mods'] = int(zip_mods)
        if lua_scripts is not None:
            context['lua_scripts'] = int(lua_scripts)
        if uses_profile is not None:
            context['uses_profile'] = bool(uses_profile)
        if context:
            sentry_sdk.set_context('modloader_session', context)
    except Exception:
        pass


def add_telemetry_breadcrumb(category, message, *, level='info', data=None):
    """Record a zero-quota local breadcrumb attached only if an error actually occurs."""
    if not _initialized:
        return
    try:
        import sentry_sdk
        sentry_sdk.add_breadcrumb(
            category=str(category),
            message=_scrub_string(str(message)),
            level=level,
            data=_scrub_value(data) if isinstance(data, dict) else None,
        )
    except Exception:
        pass


def capture_exception(exc, *, command=None, extra=None):
    """Capture an unexpected ModLoader exception in Sentry if initialized."""
    if not _initialized or exc is None:
        return None
    try:
        import sentry_sdk
        with sentry_sdk.new_scope() as scope:
            if command:
                scope.set_tag('command', str(command))
            if extra and isinstance(extra, dict):
                for key, val in extra.items():
                    scope.set_extra(key, _scrub_value(val))
            return sentry_sdk.capture_exception(exc)
    except Exception:
        return None


def capture_hook_error(source, message):
    """Capture a bounded number of internal dt_hook errors per session (max 5 unique)."""
    if not _initialized:
        return None
    if not source or source.lower() != 'dt_hook':
        return None
    cleaned = _scrub_string(str(message or '').strip())
    if not cleaned:
        return None
    key = cleaned[:160]
    if key in _hook_errors_reported or len(_hook_errors_reported) >= _MAX_HOOK_ERRORS_PER_SESSION:
        return None
    _hook_errors_reported.add(key)
    try:
        import sentry_sdk
        with sentry_sdk.new_scope() as scope:
            scope.set_tag('error_source', 'dt_hook')
            return sentry_sdk.capture_message(f'[dt_hook] {cleaned}', level='error')
    except Exception:
        return None


def flush_telemetry(timeout=2.0):
    """End active Release Health session and flush pending Sentry events before exiting."""
    if not _initialized:
        return
    try:
        import sentry_sdk
        try:
            sentry_sdk.get_isolation_scope().end_session()
        except Exception:
            pass
        sentry_sdk.flush(timeout=timeout)
    except Exception:
        pass


def reset_telemetry_for_tests():
    """Reset module state for isolated unit tests."""
    global _initialized
    _initialized = False
    _hook_errors_reported.clear()
