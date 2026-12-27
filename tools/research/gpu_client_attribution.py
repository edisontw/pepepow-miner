"""Read-only Windows GPU client attribution and conservative preflight evidence."""

import csv
import ctypes
from datetime import datetime, timedelta, timezone
import ntpath
import subprocess


def utc_now():
    return datetime.now(timezone.utc).isoformat()


class ObservationError(RuntimeError):
    def __init__(self, message, evidence):
        super().__init__(message)
        self.evidence = evidence


def query_clients():
    command = ['nvidia-smi', '--query-compute-apps=pid,process_name',
               '--format=csv,noheader,nounits']
    try:
        result = subprocess.run(command, capture_output=True, text=True, encoding='utf-8',
                                errors='replace', timeout=5)
        return dict(command=command, exit_code=result.returncode, stdout=result.stdout,
                    stderr=result.stderr, error=None)
    except (OSError, subprocess.SubprocessError) as error:
        def captured(value):
            return value.decode(errors='replace') if isinstance(value, bytes) else value
        return dict(command=command, exit_code=None, stdout=captured(getattr(error, 'stdout', None)),
                    stderr=captured(getattr(error, 'stderr', None)), error=str(error))


def windows_identity(pid):
    """Query limited process information; access denial remains visible in evidence."""
    from ctypes import wintypes as w

    api = ctypes.WinDLL('kernel32', use_last_error=True)
    api.OpenProcess.argtypes = [w.DWORD, w.BOOL, w.DWORD]
    api.OpenProcess.restype = w.HANDLE
    api.CloseHandle.argtypes = [w.HANDLE]
    handle = api.OpenProcess(0x1000, False, pid)  # PROCESS_QUERY_LIMITED_INFORMATION
    if not handle:
        return {'path': None, 'created_utc': None, 'errors': [f'OpenProcess: {ctypes.get_last_error()}']}
    try:
        return identity_from_handle(api, handle)
    finally:
        api.CloseHandle(handle)


def identity_from_handle(api, handle):
    """Read identity from the same handle used for job membership checks."""
    from ctypes import wintypes as w

    api.QueryFullProcessImageNameW.argtypes = [w.HANDLE, w.DWORD, w.LPWSTR, ctypes.POINTER(w.DWORD)]
    api.QueryFullProcessImageNameW.restype = w.BOOL
    api.GetProcessTimes.argtypes = [w.HANDLE] + [ctypes.POINTER(w.FILETIME)] * 4
    api.GetProcessTimes.restype = w.BOOL
    identity = {'path': None, 'created_utc': None, 'creation_ticks': None, 'errors': []}
    if handle:
        size = w.DWORD(32768)
        path = ctypes.create_unicode_buffer(size.value)
        if api.QueryFullProcessImageNameW(handle, 0, path, ctypes.byref(size)):
            identity['path'] = path.value
        else:
            identity['errors'].append(f'QueryFullProcessImageNameW: {ctypes.get_last_error()}')
        times = [w.FILETIME() for _ in range(4)]
        if api.GetProcessTimes(handle, *(ctypes.byref(t) for t in times)):
            ticks = (times[0].dwHighDateTime << 32) | times[0].dwLowDateTime
            identity['creation_ticks'] = ticks
            epoch = datetime(1601, 1, 1, tzinfo=timezone.utc)
            identity['created_utc'] = (epoch + timedelta(microseconds=ticks // 10)).isoformat()
        else:
            identity['errors'].append(f'GetProcessTimes: {ctypes.get_last_error()}')
    return identity


def complete_identity(client):
    return bool(client.get('path') and ntpath.isabs(client['path']) and ntpath.splitdrive(client['path'])[0] and
                client.get('created_utc') and isinstance(client.get('creation_ticks'), int) and
                client['creation_ticks'] > 0 and
                not client.get('errors'))


def same_identity(left, right):
    return (complete_identity(left) and complete_identity(right) and
            ntpath.normcase(left['path']) == ntpath.normcase(right['path']) and
            left['creation_ticks'] == right['creation_ticks'])


def classify(raw_name, os_name, desktop, monitors):
    """Retain the existing allow sets. Missing or conflicting identities never become desktop."""
    raw = ntpath.basename(raw_name.strip()).lower()
    redacted = raw == '[insufficient permissions]'
    if raw.startswith('[') and not redacted:
        return 'compute_or_unknown', 'unrecognized_nvidia_identity'
    if os_name is None:
        return ('stale' if redacted else 'compute_or_unknown'), 'absent'
    name = os_name.lower()
    if not redacted and raw != name:
        return 'compute_or_unknown', 'identity_conflict'
    kind = ('desktop' if name in desktop or name == 'system' else
            'monitor' if name in monitors else 'compute_or_unknown')
    return kind, 'present'


def observe(query=None, names=None, identity=None):
    from gpu_stage41_profile import DESKTOP, MONITORS, process_names

    evidence = {'observed_utc': utc_now(), 'query': (query or query_clients)(), 'clients': {}}
    q = evidence['query']
    if q['error'] or q['exit_code'] != 0 or q['stdout'] is None or (q['stderr'] or '').strip():
        raise ObservationError('NVIDIA client query failed', evidence)
    raw = (q['stdout'] or '').strip()
    if not raw or raw == 'No running processes found':
        return evidence
    try:
        processes = (names or process_names)()
        rows = list(csv.reader(raw.splitlines(), strict=True))
        for row in rows:
            if len(row) != 2:
                raise ValueError('Expected PID and process name')
            pid = int(row[0].strip())
            if pid <= 0 or pid in evidence['clients']:
                raise ValueError('Invalid or duplicate PID')
            os_name = processes.get(pid)
            kind, status = classify(row[1], os_name, DESKTOP, MONITORS)
            details = (identity or windows_identity)(pid) if os_name else {
                'path': None, 'created_utc': None, 'errors': ['PID absent from process snapshot']}
            path = details['path']
            if path and ntpath.basename(path).lower() != os_name.lower():
                kind, status = 'compute_or_unknown', 'identity_conflict'
            if status != 'present':
                kind = 'compute_or_unknown'
            elif (not complete_identity(details) or
                    row[1].strip().lower() == '[insufficient permissions]' or
                    (ntpath.isabs(row[1].strip()) and path and
                     ntpath.normcase(row[1].strip()) != ntpath.normcase(path))):
                kind, status = 'compute_or_unknown', 'incomplete_or_conflicting_identity'
            completeness = ('identified' if path and details['created_utc'] else
                            'partial' if path or details['created_utc'] else 'unavailable')
            evidence['clients'][pid] = {'name': os_name, 'nvidia_name': row[1].strip(),
                                         'kind': kind, 'identity_status': status,
                                         'identity_completeness': completeness, **details}
    except (OSError, ValueError, csv.Error) as error:
        evidence['error'] = str(error)
        raise ObservationError('GPU client identity query failed', evidence) from error
    return evidence


class ClientHistory:
    """Retain transitions, including disappearance and PID reuse, until the run ends."""
    def __init__(self):
        self.previous = {}
        self.events = []

    def record(self, observation):
        current = observation['clients']
        stamp = observation['observed_utc']
        for pid, old in self.previous.items():
            if pid not in current:
                self.events.append({'observed_utc': stamp, 'pid': pid, 'event': 'disappeared', 'client': old})
        for pid, client in current.items():
            old = self.previous.get(pid)
            if old != client:
                event = 'appeared' if old is None else 'identity_changed'
                self.events.append({'observed_utc': stamp, 'pid': pid, 'event': event, 'client': client})
        self.previous = current.copy()


def sustained_high(since, utilization, timestamp):
    """A transient spike alone is insufficient to stop the existing five-second gate."""
    return ((timestamp if since is None else since) if utilization > 35 else None)


def high_too_long(since, timestamp):
    return since is not None and timestamp - since >= 5
