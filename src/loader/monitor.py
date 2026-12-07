"""Process tree supervision, Windows Job Object binding, console close guard, and mod file monitoring."""
import ctypes
import json
import logging
import os
import subprocess
import threading
import time
import tomllib
from pathlib import Path

from .config import SESSION_FILE, runtime_dir

LOG = logging.getLogger('modloader')
DEFAULT_STARTUP_TIMEOUT = 60
PROCESS_TREE_QUIESCENCE = 0.5
PROCESS_TERMINATE = 0x0001
PROCESS_SET_QUOTA = 0x0100
PROCESS_QUERY_LIMITED_INFORMATION = 0x1000
SYNCHRONIZE = 0x00100000
JOB_OBJECT_EXTENDED_LIMIT_INFORMATION_CLASS = 9
JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE = 0x00002000
WM_CLOSE = 0x0010
CTRL_C_EVENT = 0
CTRL_BREAK_EVENT = 1
CTRL_CLOSE_EVENT = 2
CTRL_LOGOFF_EVENT = 5
CTRL_SHUTDOWN_EVENT = 6

_KERNEL32 = None
_USER32 = None
_PROCESSENTRY32W = None
_JOBOBJECT_EXTENDED_LIMIT_INFORMATION = None


def _win32_kernel32():
    """Return a cached kernel32 WinDLL with configured Toolhelp/process/job signatures."""
    global _KERNEL32, _PROCESSENTRY32W, _JOBOBJECT_EXTENDED_LIMIT_INFORMATION
    if os.name != 'nt':
        return None
    if _KERNEL32 is not None:
        return _KERNEL32
    from ctypes import wintypes

    class PROCESSENTRY32W(ctypes.Structure):
        _fields_ = [
            ('dwSize', wintypes.DWORD), ('cntUsage', wintypes.DWORD),
            ('th32ProcessID', wintypes.DWORD), ('th32DefaultHeapID', ctypes.c_size_t),
            ('th32ModuleID', wintypes.DWORD), ('cntThreads', wintypes.DWORD),
            ('th32ParentProcessID', wintypes.DWORD), ('pcPriClassBase', ctypes.c_long),
            ('dwFlags', wintypes.DWORD), ('szExeFile', wintypes.WCHAR * 260),
        ]

    class JOBOBJECT_BASIC_LIMIT_INFORMATION(ctypes.Structure):
        _fields_ = [
            ('PerProcessUserTimeLimit', ctypes.c_int64),
            ('PerJobUserTimeLimit', ctypes.c_int64),
            ('LimitFlags', wintypes.DWORD),
            ('MinimumWorkingSetSize', ctypes.c_size_t),
            ('MaximumWorkingSetSize', ctypes.c_size_t),
            ('ActiveProcessLimit', wintypes.DWORD),
            ('Affinity', ctypes.c_size_t),
            ('PriorityClass', wintypes.DWORD),
            ('SchedulingClass', wintypes.DWORD),
        ]

    class IO_COUNTERS(ctypes.Structure):
        _fields_ = [
            ('ReadOperationCount', ctypes.c_uint64),
            ('WriteOperationCount', ctypes.c_uint64),
            ('OtherOperationCount', ctypes.c_uint64),
            ('ReadTransferCount', ctypes.c_uint64),
            ('WriteTransferCount', ctypes.c_uint64),
            ('OtherTransferCount', ctypes.c_uint64),
        ]

    class JOBOBJECT_EXTENDED_LIMIT_INFORMATION(ctypes.Structure):
        _fields_ = [
            ('BasicLimitInformation', JOBOBJECT_BASIC_LIMIT_INFORMATION),
            ('IoInfo', IO_COUNTERS),
            ('ProcessMemoryLimit', ctypes.c_size_t),
            ('JobMemoryLimit', ctypes.c_size_t),
            ('PeakProcessMemoryUsed', ctypes.c_size_t),
            ('PeakJobMemoryUsed', ctypes.c_size_t),
        ]

    kernel32 = ctypes.WinDLL('kernel32', use_last_error=True)
    kernel32.CreateToolhelp32Snapshot.argtypes = [wintypes.DWORD, wintypes.DWORD]
    kernel32.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
    kernel32.Process32FirstW.argtypes = [wintypes.HANDLE, ctypes.POINTER(PROCESSENTRY32W)]
    kernel32.Process32FirstW.restype = wintypes.BOOL
    kernel32.Process32NextW.argtypes = [wintypes.HANDLE, ctypes.POINTER(PROCESSENTRY32W)]
    kernel32.Process32NextW.restype = wintypes.BOOL
    kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    kernel32.OpenProcess.restype = wintypes.HANDLE
    kernel32.QueryFullProcessImageNameW.argtypes = [wintypes.HANDLE, wintypes.DWORD, wintypes.LPWSTR, ctypes.POINTER(wintypes.DWORD)]
    kernel32.QueryFullProcessImageNameW.restype = wintypes.BOOL
    kernel32.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
    kernel32.WaitForSingleObject.restype = wintypes.DWORD
    kernel32.GetExitCodeProcess.argtypes = [wintypes.HANDLE, ctypes.POINTER(wintypes.DWORD)]
    kernel32.GetExitCodeProcess.restype = wintypes.BOOL
    kernel32.TerminateProcess.argtypes = [wintypes.HANDLE, wintypes.UINT]
    kernel32.TerminateProcess.restype = wintypes.BOOL
    kernel32.CreateJobObjectW.argtypes = [ctypes.c_void_p, wintypes.LPCWSTR]
    kernel32.CreateJobObjectW.restype = wintypes.HANDLE
    kernel32.SetInformationJobObject.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.DWORD]
    kernel32.SetInformationJobObject.restype = wintypes.BOOL
    kernel32.AssignProcessToJobObject.argtypes = [wintypes.HANDLE, wintypes.HANDLE]
    kernel32.AssignProcessToJobObject.restype = wintypes.BOOL
    kernel32.SetConsoleCtrlHandler.argtypes = [ctypes.c_void_p, wintypes.BOOL]
    kernel32.SetConsoleCtrlHandler.restype = wintypes.BOOL
    kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
    _PROCESSENTRY32W = PROCESSENTRY32W
    _JOBOBJECT_EXTENDED_LIMIT_INFORMATION = JOBOBJECT_EXTENDED_LIMIT_INFORMATION
    _KERNEL32 = kernel32
    return _KERNEL32


def _win32_user32():
    """Return a cached user32 WinDLL for graceful WM_CLOSE window shutdown."""
    global _USER32
    if os.name != 'nt':
        return None
    if _USER32 is not None:
        return _USER32
    from ctypes import wintypes
    user32 = ctypes.WinDLL('user32', use_last_error=True)
    user32.EnumWindows.argtypes = [ctypes.c_void_p, wintypes.LPARAM]
    user32.EnumWindows.restype = wintypes.BOOL
    user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
    user32.GetWindowThreadProcessId.restype = wintypes.DWORD
    user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
    user32.PostMessageW.restype = wintypes.BOOL
    _USER32 = user32
    return _USER32


class GameJobObject:
    """Windows Job Object configured with KILL_ON_JOB_CLOSE so abrupt CLI exit closes the game."""
    def __init__(self, kernel32=None):
        self.handle = None
        self.assigned_pids = set()
        self._kernel32 = kernel32 if kernel32 is not None else _win32_kernel32()
        if self._kernel32 is None or not hasattr(self._kernel32, 'CreateJobObjectW'):
            return
        try:
            handle = self._kernel32.CreateJobObjectW(None, None)
        except OSError:
            return
        if not handle:
            LOG.debug('Could not create Windows Job Object (err=%d)', ctypes.get_last_error())
            return
        info = _JOBOBJECT_EXTENDED_LIMIT_INFORMATION()
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
        try:
            ok = self._kernel32.SetInformationJobObject(
                handle,
                JOB_OBJECT_EXTENDED_LIMIT_INFORMATION_CLASS,
                ctypes.byref(info),
                ctypes.sizeof(info))
        except OSError:
            ok = False
        if not ok:
            LOG.debug('Could not configure KILL_ON_JOB_CLOSE on Job Object (err=%d)', ctypes.get_last_error())
            self._kernel32.CloseHandle(handle)
            return
        self.handle = handle

    def assign(self, pid, process_handle):
        if not self.handle or not process_handle or pid in self.assigned_pids:
            return False
        try:
            ok = bool(self._kernel32.AssignProcessToJobObject(self.handle, process_handle))
        except OSError as error:
            LOG.debug('Could not bind PID %d to Job Object (%s); console close handler remains active', pid, error)
            return False
        if ok:
            self.assigned_pids.add(pid)
            LOG.debug('Bound game process PID %d to ModLoader console Job Object', pid)
            return True
        LOG.debug('Could not bind PID %d to Job Object (err=%d); console close handler remains active',
                  pid, ctypes.get_last_error())
        return False

    def close(self):
        if self.handle and self._kernel32 is not None:
            self._kernel32.CloseHandle(self.handle)
            self.handle = None
        self.assigned_pids.clear()


def _post_wm_close_to_pids(pids):
    """Send WM_CLOSE to top-level windows owned by the given PIDs."""
    user32 = _win32_user32()
    if user32 is None or not pids:
        return 0
    from ctypes import wintypes
    target_pids = set(pids)
    sent = 0
    enum_proc_type = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

    def callback(hwnd, _lparam):
        nonlocal sent
        window_pid = wintypes.DWORD(0)
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(window_pid))
        if window_pid.value in target_pids:
            if user32.PostMessageW(hwnd, WM_CLOSE, 0, 0):
                sent += 1
        return True

    cb = enum_proc_type(callback)
    user32.EnumWindows(cb, 0)
    return sent


def terminate_tracked_processes(pids, handles=None, grace_timeout=1.5, force_timeout=1.5):
    """Gracefully close tracked game windows (WM_CLOSE), then force-terminate survivors."""
    kernel32 = _win32_kernel32()
    if kernel32 is None or not pids:
        return True
    target_pids = sorted(set(pids))
    opened = {}
    existing = handles or {}
    try:
        for pid in target_pids:
            if pid in existing:
                opened[pid] = (existing[pid], False)
            else:
                handle = kernel32.OpenProcess(
                    PROCESS_TERMINATE | SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION,
                    False, pid)
                if handle:
                    opened[pid] = (handle, True)

        def remaining_pids():
            alive = []
            for pid, (handle, _owned) in opened.items():
                if kernel32.WaitForSingleObject(handle, 0) == 0x00000102:  # WAIT_TIMEOUT
                    alive.append(pid)
            return alive

        alive = remaining_pids()
        if not alive:
            return True

        windows_signaled = _post_wm_close_to_pids(alive)
        if windows_signaled > 0 and grace_timeout > 0:
            deadline = time.monotonic() + grace_timeout
            while time.monotonic() < deadline:
                alive = remaining_pids()
                if not alive:
                    LOG.info('Game closed cleanly after console close request')
                    return True
                time.sleep(0.05)

        alive = remaining_pids()
        if alive:
            for pid in alive:
                handle = opened[pid][0]
                if not kernel32.TerminateProcess(handle, 1):
                    # Try reopening with explicit PROCESS_TERMINATE if existing handle lacked it.
                    term_handle = kernel32.OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, False, pid)
                    if term_handle:
                        try:
                            kernel32.TerminateProcess(term_handle, 1)
                        finally:
                            kernel32.CloseHandle(term_handle)
            deadline = time.monotonic() + max(0.1, force_timeout)
            while time.monotonic() < deadline:
                alive = remaining_pids()
                if not alive:
                    LOG.warning('Terminated Dirt Town process(es) (%s) on console close',
                                ', '.join(map(str, target_pids)))
                    return True
                time.sleep(0.05)
        return not remaining_pids()
    finally:
        for _pid, (handle, owned) in opened.items():
            if owned:
                kernel32.CloseHandle(handle)


class ConsoleCloseGuard:
    """Intercept Windows console close / Ctrl+C so ModLoader closes the game and cleans up first."""
    def __init__(self, cleanup_wait_timeout=4.5):
        self.shutdown_event = threading.Event()
        self.cleanup_done_event = threading.Event()
        self.ctrl_type = None
        self._cleanup_wait_timeout = cleanup_wait_timeout
        self._kernel32 = _win32_kernel32()
        self._callback = None
        self._registered = False

    def _on_ctrl(self, ctrl_type):
        self.ctrl_type = ctrl_type
        self.shutdown_event.set()
        if ctrl_type in (CTRL_CLOSE_EVENT, CTRL_LOGOFF_EVENT, CTRL_SHUTDOWN_EVENT):
            # Hold Windows console teardown briefly while main thread stops the game & cleans up.
            self.cleanup_done_event.wait(timeout=self._cleanup_wait_timeout)
            return True
        if ctrl_type in (CTRL_C_EVENT, CTRL_BREAK_EVENT):
            return True
        return False

    def mark_cleanup_done(self):
        self.cleanup_done_event.set()

    def install(self):
        if self._kernel32 is not None and not self._registered:
            from ctypes import wintypes
            handler_type = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.DWORD)
            self._callback = handler_type(self._on_ctrl)
            if self._kernel32.SetConsoleCtrlHandler(self._callback, True):
                self._registered = True
        return self

    def uninstall(self):
        self.cleanup_done_event.set()
        if self._registered and self._kernel32 is not None and self._callback is not None:
            self._kernel32.SetConsoleCtrlHandler(self._callback, False)
            self._registered = False
        self._callback = None

    def __enter__(self):
        return self.install()

    def __exit__(self, _exc_type, _exc, _tb):
        self.uninstall()
        return False


def _sleep_or_shutdown(shutdown_event, seconds):
    if seconds <= 0:
        return
    if shutdown_event is not None:
        shutdown_event.wait(seconds)
    else:
        time.sleep(seconds)


def _windows_processes():
    """Return (pid -> (parent pid, executable name)) from Toolhelp."""
    kernel32 = _win32_kernel32()
    if kernel32 is None:
        return None
    snapshot_handle = kernel32.CreateToolhelp32Snapshot(0x00000002, 0)
    invalid = ctypes.c_void_p(-1).value
    if snapshot_handle == invalid:
        raise ctypes.WinError(ctypes.get_last_error())
    result = {}
    try:
        entry = _PROCESSENTRY32W()
        entry.dwSize = ctypes.sizeof(entry)
        ok = kernel32.Process32FirstW(snapshot_handle, ctypes.byref(entry))
        while ok:
            result[entry.th32ProcessID] = (entry.th32ParentProcessID, entry.szExeFile)
            ok = kernel32.Process32NextW(snapshot_handle, ctypes.byref(entry))
    finally:
        kernel32.CloseHandle(snapshot_handle)
    return result


def _image_path(pid):
    kernel32 = _win32_kernel32()
    if kernel32 is None:
        return None
    from ctypes import wintypes
    handle = kernel32.OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, False, pid)
    if not handle:
        return None
    try:
        size = wintypes.DWORD(32768)
        buffer = ctypes.create_unicode_buffer(size.value)
        if not kernel32.QueryFullProcessImageNameW(handle, 0, buffer, ctypes.byref(size)):
            return None
        return buffer.value
    finally:
        kernel32.CloseHandle(handle)


def matching_process_state(executable):
    """Return exact matches and same-name PIDs whose image path is unreadable."""
    table = _windows_processes()
    if table is None:
        return [], []
    wanted = os.path.normcase(str(Path(executable).resolve())).casefold()
    matches = []
    unknown = []
    for pid, (_, image) in table.items():
        if image.casefold() != Path(executable).name.casefold():
            continue
        actual = _image_path(pid)
        if not actual:
            unknown.append(pid)
            continue
        try:
            actual_path = os.path.normcase(str(Path(actual).resolve())).casefold()
        except OSError:
            unknown.append(pid)
            continue
        if actual_path == wanted:
            matches.append(pid)
    return matches, unknown


def matching_processes(executable):
    """Find running processes whose full image path matches executable."""
    return matching_process_state(executable)[0]


class ProcessTree:
    """Keep handles (and a Windows Job Object) for tracked game roots and descendants."""
    def __init__(self, root_pid=None, bind_job=True):
        self.root_pid = root_pid
        self.roots = set()
        self.observed = set()
        self.handles = {}
        self.exit_codes = {}
        self.unknown = set()
        self.kernel32 = None
        self.job = None
        if root_pid is not None:
            self.add_root(root_pid)
        if os.name == 'nt':
            self.kernel32 = _win32_kernel32()
            if bind_job:
                self.job = GameJobObject()

    def add_root(self, pid):
        self.roots.add(pid)
        self.observed.add(pid)

    def active(self, root_running):
        self.unknown.clear()
        if self.kernel32 is None:
            return [self.root_pid] if root_running and self.root_pid is not None else []
        processes = _windows_processes()
        descendants = set(self.observed)
        changed = True
        while changed:
            changed = False
            for pid, (parent, _) in processes.items():
                if parent in descendants and pid not in descendants:
                    descendants.add(pid)
                    changed = True
        self.observed.update(descendants)
        if root_running and self.root_pid is not None:
            descendants.add(self.root_pid)
        for pid in descendants:
            if pid not in self.handles:
                if pid not in processes and not (root_running and pid == self.root_pid):
                    continue
                full_access = (PROCESS_SET_QUOTA | PROCESS_TERMINATE |
                               SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION)
                handle = self.kernel32.OpenProcess(full_access, False, pid)
                if not handle:
                    fallback_access = SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION
                    handle = self.kernel32.OpenProcess(fallback_access, False, pid)
                if handle:
                    self.handles[pid] = handle
                    if self.job is not None and self.job._kernel32 is self.kernel32:
                        self.job.assign(pid, handle)
                else:
                    self.unknown.add(pid)
        active = []
        for pid, handle in list(self.handles.items()):
            wait_result = self.kernel32.WaitForSingleObject(handle, 0)
            if wait_result == 0x00000102:  # WAIT_TIMEOUT
                active.append(pid)
            elif wait_result == 0x00000000:  # WAIT_OBJECT_0
                from ctypes import wintypes
                code = wintypes.DWORD()
                if self.kernel32.GetExitCodeProcess(handle, ctypes.byref(code)):
                    self.exit_codes[pid] = code.value
                    self.kernel32.CloseHandle(handle)
                    del self.handles[pid]
                    self.observed.discard(pid)
                    self.roots.discard(pid)
                else:
                    self.unknown.add(pid)
            else:
                self.unknown.add(pid)
        if root_running and self.root_pid is not None and self.root_pid not in active:
            active.append(self.root_pid)
        return active

    def close(self):
        if self.kernel32 is not None:
            for handle in self.handles.values():
                self.kernel32.CloseHandle(handle)
        self.handles.clear()
        if self.job is not None:
            self.job.close()


def snapshot(root):
    result = {}
    mods_root = Path(root) / 'mods'
    if not mods_root.exists():
        return result
    for p in sorted(mods_root.rglob('*')):
        if p.is_symlink():
            result[str(p.relative_to(root))] = ('symlink',)
        elif p.is_file():
            try:
                s = p.stat()
                result[str(p.relative_to(root))] = (s.st_size, s.st_mtime_ns)
            except OSError as e:
                LOG.warning('Cannot inspect %s: %s', p, e)
    return result


def stamp(p):
    try:
        s = Path(p).stat()
        return s.st_size, s.st_mtime_ns, s.st_ino
    except OSError:
        return None


def _read_recent_game_fatal(start_epoch, appdata_root=None):
    """Return (log_path, fatal_line) from the latest recent Dirt Town run log if it recorded a fatal line."""
    try:
        base = Path(appdata_root) if appdata_root is not None else Path(os.environ.get('APPDATA', ''))
        if not base or not str(base):
            return None
        dt_dir = base / 'Dirt Town'
        if not dt_dir.is_dir():
            return None
        candidates = []
        for log_file in dt_dir.glob('*/log/run.*.log'):
            try:
                st = log_file.stat()
            except OSError:
                continue
            if st.st_mtime >= float(start_epoch) - 5.0:
                candidates.append((st.st_mtime, log_file))
        candidates.sort(key=lambda item: item[0], reverse=True)
        for _, log_file in candidates[:3]:
            try:
                text = log_file.read_text(encoding='utf-8', errors='replace')
            except OSError:
                continue
            fatal_lines = [ln.strip() for ln in text.splitlines() if 'fatal:' in ln.lower()]
            if fatal_lines:
                msg = fatal_lines[-1]
                if len(msg) > 300:
                    msg = msg[:297] + '...'
                return (str(log_file), msg)
    except Exception:
        return None
    return None


def supervise(proc, root, initial, interval=2, heartbeat=30, game_executable=None,
              startup_timeout=DEFAULT_STARTUP_TIMEOUT, shutdown_event=None):
    root = Path(root)
    start_epoch = time.time()
    start = time.monotonic()
    last = start
    next_scan = start
    changes = 0
    errors = 0
    archive = root / 'data.pack'
    baseline = stamp(archive)
    previous = baseline
    report = {
        'pid': proc.pid if proc else None,
        'game_pid': None,
        'started': time.strftime('%Y-%m-%dT%H:%M:%S'),
        'status': 'waiting_for_game' if game_executable else 'running',
        'mod_changes': 0,
        'validation_errors': 0,
    }
    path = runtime_dir(root, create=True) / SESSION_FILE
    tree = ProcessTree(proc.pid if proc else None)
    active = []
    game_pids = []
    empty_since = None
    startup_deadline = start + startup_timeout if game_executable else None
    startup_timeout_logged = False
    uncertainty_logged = False

    def save():
        try:
            if path.parent.is_symlink():
                raise ValueError('runtime directory must not be a symlink')
            path.parent.mkdir(parents=True, exist_ok=True)
            tmp = path.with_suffix('.tmp')
            tmp.write_text(json.dumps(report, indent=2), encoding='utf-8')
            os.replace(tmp, path)
        except (OSError, ValueError) as e:
            LOG.warning('Cannot write session report: %s', e)

    save()
    if game_executable:
        LOG.info('Waiting up to %.1fs for Steam game process %s', startup_timeout, game_executable)
    LOG.info('Runtime monitor active (interval %.1fs)', interval)
    try:
        while True:
            if shutdown_event is not None and shutdown_event.is_set():
                to_close = sorted(set(active) | set(game_pids))
                if proc is not None and proc.poll() is None:
                    to_close = sorted(set(to_close) | {proc.pid})
                if to_close:
                    LOG.warning('ModLoader console closing; shutting down Dirt Town (PID %s)...',
                                ', '.join(map(str, to_close)))
                    terminated = terminate_tracked_processes(to_close, handles=tree.handles)
                    if proc is not None and proc.poll() is None:
                        try:
                            proc.terminate()
                            proc.wait(timeout=1.0)
                        except Exception:
                            pass
                    if terminated:
                        active = []
                else:
                    LOG.warning('ModLoader console closing; cancelling session wait')
                report.update(status='console_closed', exit_code=130)
                return 130
            root_running = proc is not None and proc.poll() is None
            path_unknown = []
            if game_executable:
                matching, path_unknown = matching_process_state(game_executable)
                for pid in matching:
                    if pid not in game_pids:
                        game_pids.append(pid)
                        tree.add_root(pid)
                        report.update(game_pid=pid, status='running')
                        LOG.info('Steam game process detected (PID %d)', pid)
            active = tree.active(root_running)
            unknown_pids = sorted(set(tree.unknown) | set(path_unknown))
            if active:
                empty_since = None
            if active and report.get('status') == 'monitor_uncertain':
                report.update(status='running')
                report.pop('unobserved_pids', None)
                uncertainty_logged = False
            elif not tree.unknown and report.get('status') == 'monitor_uncertain':
                report.pop('unobserved_pids', None)
            if not active:
                if unknown_pids:
                    now = time.monotonic()
                    if not uncertainty_logged:
                        LOG.error('Cannot confirm whether tracked process(es) are still running: %s; keeping active archive',
                                  ', '.join(map(str, unknown_pids)))
                        uncertainty_logged = True
                    report.update(status='monitor_uncertain', unobserved_pids=unknown_pids,
                                  uptime_seconds=round(now - start, 1))
                    if now >= next_scan:
                        save()
                        next_scan = now + interval
                    _sleep_or_shutdown(shutdown_event, min(0.25, interval))
                    continue
                uncertainty_logged = False
                if game_executable and not game_pids:
                    now = time.monotonic()
                    if now < startup_deadline:
                        if not startup_timeout_logged:
                            LOG.info('Launcher returned; waiting for Steam to start the game')
                            startup_timeout_logged = True
                        report.update(status='waiting_for_game', uptime_seconds=round(now - start, 1))
                        save()
                        _sleep_or_shutdown(shutdown_event, min(0.25, max(0.02, startup_deadline - now)))
                        continue
                    LOG.error('No game process appeared within %.1fs; restoring original archive', startup_timeout)
                    report.update(status='startup_timeout', startup_timeout_seconds=startup_timeout)
                    break
                if proc is not None or game_pids:
                    now = time.monotonic()
                    if empty_since is None:
                        empty_since = now
                    if now - empty_since < PROCESS_TREE_QUIESCENCE:
                        _sleep_or_shutdown(shutdown_event, 0.05)
                        continue
                break
            now = time.monotonic()
            if now >= next_scan:
                current = snapshot(root)
                for name in sorted(initial.keys() | current.keys()):
                    if initial.get(name) == current.get(name):
                        continue
                    changes += 1
                    LOG.warning('Mod file %s: %s; restart required to apply',
                                'removed' if name not in current else 'added' if name not in initial else 'changed', name)
                    if name in current and name.lower().endswith('.toml'):
                        try:
                            if current[name] == ('symlink',):
                                raise ValueError('Symlink not allowed')
                            tomllib.loads((root / name).read_text(encoding='utf-8-sig'))
                            LOG.info('TOML syntax OK: %s', name)
                        except Exception as e:
                            errors += 1
                            LOG.error('Invalid mod file %s: %s', name, e)
                initial = current
                nowstamp = stamp(archive)
                if nowstamp != previous:
                    LOG.error('Active archive metadata changed or archive missing; do not edit while playing')
                    errors += 1
                    previous = nowstamp
                if now - last >= heartbeat:
                    pid = game_pids[0] if game_pids else (proc.pid if proc else 0)
                    LOG.info('Game process tree active | PID %d | uptime %.0fs | mod changes %d | validation errors %d',
                             pid, now - start, changes, errors)
                    last = now
                report.update(mod_changes=changes, validation_errors=errors, uptime_seconds=round(now - start, 1))
                save()
                next_scan = now + interval
            if root_running:
                try:
                    proc.wait(timeout=min(0.25, max(0.05, next_scan - time.monotonic())))
                except subprocess.TimeoutExpired:
                    pass
            else:
                _sleep_or_shutdown(shutdown_event, min(0.1, max(0.02, next_scan - time.monotonic())))
        if report.get('status') == 'startup_timeout':
            report.update(exit_code=1)
            return 1
        if proc:
            rc = proc.wait()
        elif game_pids and game_pids[-1] in tree.exit_codes:
            rc = tree.exit_codes[game_pids[-1]]
        elif game_pids:
            rc = 1
            LOG.error('Game process ended without an observable exit code; reporting failure')
            report['exit_code_observed'] = False
        else:
            rc = 1
        LOG.log(logging.INFO if rc == 0 else logging.ERROR, 'Game exited: %d (0x%08X)', rc, rc & 0xffffffff)
        if rc != 0:
            fatal_info = _read_recent_game_fatal(start_epoch)
            if fatal_info:
                log_path, fatal_line = fatal_info
                LOG.error('Game fatal error (%s): %s', Path(log_path).name, fatal_line)
                report['game_fatal'] = fatal_line
                report['game_log'] = log_path
        report.update(status='exited' if rc == 0 else 'nonzero_exit', exit_code=rc)
        return rc
    finally:
        if active:
            report['status'] = 'monitor_interrupted_game_running'
        report.update(ended=time.strftime('%Y-%m-%dT%H:%M:%S'), uptime_seconds=round(time.monotonic() - start, 1))
        save()
        tree.close()
