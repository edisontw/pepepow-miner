#!/usr/bin/env python3
"""One bounded, Owner-approved local Nsight comparison. Windows only."""

import argparse
import ctypes
from ctypes import wintypes
import csv
from datetime import datetime, timezone
import json
from pathlib import Path
import subprocess
import sys
import time

from gpu_throughput_counters import BINARIES, NCU, ORACLE, profile_result
from gpu_throughput_loopback import OwnedJob
from gpu_throughput_manifest import sha256
from gpu_throughput_run import ROOT, StopRun, gpu_sample, nvidia_query
from test_cuda_hoohash_digest import HEADER_NONCE6

SECTIONS = ('LaunchStats', 'Occupancy', 'WarpStateStats', 'MemoryWorkloadAnalysis',
            'SpeedOfLight', 'ComputeWorkloadAnalysis')
DESKTOP = {'dwm.exe', 'explorer.exe', 'chrome.exe', 'msedge.exe', 'firefox.exe',
           'searchhost.exe', 'shellexperiencehost.exe', 'applicationframehost.exe',
           'windowsterminal.exe', 'code.exe', 'taskmgr.exe', 'startmenuexperiencehost.exe',
           'msedgewebview2.exe', 'textinputhost.exe', 'chatgpt.exe', 'wwahost.exe',
           'systemsettings.exe', 'phoneexperiencehost.exe', 'line.exe', 'notepad.exe',
           'shellhost.exe', 'crossdeviceresume.exe', 'codex-computer-use-swift.exe'}
MONITORS = {'nvidia-smi.exe'}


def now():
    return datetime.now(timezone.utc).isoformat()


def process_names():
    # Toolhelp enumerates executable names even when NVML cannot disclose them.
    class Entry(ctypes.Structure):
        _fields_ = [('size', wintypes.DWORD), ('usage', wintypes.DWORD),
                    ('pid', wintypes.DWORD), ('heap', ctypes.c_size_t),
                    ('module', wintypes.DWORD), ('threads', wintypes.DWORD),
                    ('parent', wintypes.DWORD), ('priority', wintypes.LONG),
                    ('flags', wintypes.DWORD), ('name', wintypes.WCHAR * 260)]
    api = ctypes.WinDLL('kernel32', use_last_error=True)
    api.CreateToolhelp32Snapshot.argtypes = [wintypes.DWORD, wintypes.DWORD]
    api.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
    for name in ('Process32FirstW', 'Process32NextW'):
        function = getattr(api, name)
        function.argtypes = [wintypes.HANDLE, ctypes.POINTER(Entry)]
        function.restype = wintypes.BOOL
    api.CloseHandle.argtypes = [wintypes.HANDLE]
    snapshot = api.CreateToolhelp32Snapshot(2, 0)
    if snapshot == ctypes.c_void_p(-1).value:
        raise ctypes.WinError(ctypes.get_last_error())
    result = {4: 'system'}
    try:
        entry = Entry()
        entry.size = ctypes.sizeof(entry)
        more = api.Process32FirstW(snapshot, ctypes.byref(entry))
        if not more:
            raise ctypes.WinError(ctypes.get_last_error())
        while more:
            result[entry.pid] = entry.name.lower()
            more = api.Process32NextW(snapshot, ctypes.byref(entry))
        error = ctypes.get_last_error()
        if error != 18:  # ERROR_NO_MORE_FILES
            raise ctypes.WinError(error)
    finally:
        api.CloseHandle(snapshot)
    return result


def client_types():
    raw = nvidia_query('--query-compute-apps=pid,process_name')
    if not raw or raw == 'No running processes found':
        return {}
    result = {}
    processes = process_names()
    for row in csv.reader(raw.splitlines()):
        if len(row) != 2:
            raise StopRun('Unrecognized NVIDIA client record')
        pid, name = int(row[0].strip()), Path(row[1].strip()).name.lower()
        if name.startswith('['):
            name = processes.get(pid, 'stale_gpu_context' if pid not in processes else name)
        kind = ('stale' if name == 'stale_gpu_context' else
                'desktop' if name in DESKTOP or name == 'system' else
                'monitor' if name in MONITORS else 'compute_or_unknown')
        result[pid] = {'name': name, 'kind': kind}
    return result


def save(path, data):
    with path.open('x', encoding='utf-8') as stream:
        json.dump(data, stream, indent=2)
        stream.write('\n')


def command(name, output):
    args = [str(NCU), '--target-processes', 'application-only', '--clock-control', 'none',
            '--cache-control', 'none', '--kernel-name', 'regex:.*calculateDigests.*',
            '--launch-count', '1', '--export', str(output / name), '--page', 'raw', '--csv']
    for section in SECTIONS:
        args += ['--section', section]
    return args + [str(BINARIES[name]), '--header-hex', HEADER_NONCE6.hex(), '--nonce-start', '0',
                   '--nonce-count', '4096', '--target-hex', '00' * 32, '--batch-size', '256',
                   '--timeout-ms', '30000', '--cpu-oracle', str(ORACLE),
                   '--cancel-file', str(output / 'cancel')]


def worker(output):
    if sys.stdin.readline().strip() != 'GO':
        return 1
    results = []
    for name in BINARIES:
        (output / 'phase.txt').write_text('active', encoding='ascii')
        with (output / (name + '.log')).open('x', encoding='utf-8') as log:
            result = subprocess.run(command(name, output), stdin=subprocess.DEVNULL,
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            log.write(result.stdout)
        if result.returncode or '==ERROR==' in result.stdout:
            raise StopRun(f'Nsight {name} failed, see log')
        results.append(profile_result(result.stdout))
        if not (output / (name + '.ncu-rep')).is_file():
            raise StopRun(f'Missing {name} Nsight report')
        (output / 'phase.txt').write_text('idle', encoding='ascii')
        time.sleep(6)
    if results[0] != results[1]:
        raise StopRun('Profiled search outcomes differ')
    return 0


def run(output):
    output = output.resolve()
    if not output.is_relative_to((ROOT / 'build').resolve()) or output.exists():
        raise StopRun('Use a new directory under repository build')
    output.mkdir(parents=True)
    artifacts = {name: sha256(path) for name, path in {**BINARIES, 'ncu': NCU, 'oracle': ORACLE}.items()}
    report = {'status': 'stopped', 'started_utc': now(), 'approved_seconds': 150,
              'artifact_sha256': artifacts, 'sections': SECTIONS, 'clock_control': 'none',
              'cache_control': 'none', 'samples': []}
    job = process = None
    started = time.monotonic()
    try:
        uuid = None
        high_since = None
        for _ in range(30):
            device, name, utilization = gpu_sample()
            clients = client_types()
            if uuid is None:
                uuid = device
            if uuid != device:
                raise StopRun('GPU identity changed')
            report['samples'].append({'utilization': utilization, 'clients': clients})
            if any(c['kind'] == 'compute_or_unknown' for c in clients.values()):
                raise StopRun('Other compute or unidentified GPU client detected')
            high_since = None if utilization <= 35 else (high_since or time.monotonic())
            if high_since and time.monotonic() - high_since >= 5:
                raise StopRun('Idle utilization remained above 35% for five seconds')
            time.sleep(1)
        average = sum(s['utilization'] for s in report['samples']) / 30
        report['idle_average_percent'] = average
        if average > 20:
            raise StopRun('30-second idle average exceeds 20%')
        query = subprocess.run([str(NCU), '--devices', '0', '--query-metrics', '--metrics',
                                'sm__warps_active.avg.pct_of_peak_sustained_active'],
                               capture_output=True, text=True, timeout=15)
        if query.returncode or '==ERROR==' in query.stdout + query.stderr:
            report['counter_query_error'] = (query.stdout + query.stderr)[-4000:]
            raise StopRun('Nsight counter query denied or failed')
        allowed = set(report['samples'][-1]['clients'])
        job = OwnedJob()
        with (output / 'worker.log').open('x', encoding='utf-8') as log:
            process = subprocess.Popen([sys.executable, '-B', str(Path(__file__).resolve()),
                                        '--worker', str(output)], stdin=subprocess.PIPE,
                                       stdout=log, stderr=subprocess.STDOUT, text=True)
            job.assign(process)
            process.stdin.write('GO\n')
            process.stdin.close()
            high_since = None
            idle_since = None
            while process.poll() is None:
                if time.monotonic() - started >= 145:
                    raise StopRun('150-second budget approached')
                device, _, utilization = gpu_sample()
                if device != uuid:
                    raise StopRun('GPU identity changed')
                for pid, client in client_types().items():
                    if job.contains(pid) or client['kind'] == 'monitor':
                        continue
                    if pid not in allowed or client['kind'] not in ('desktop', 'stale'):
                        raise StopRun('New or compute GPU client detected')
                try:
                    idle = (output / 'phase.txt').read_text(encoding='ascii') == 'idle'
                except OSError:
                    idle = False
                idle_since = (idle_since or time.monotonic()) if idle else None
                # Device-wide utilization during the owned kernel cannot be attributed
                # to other clients. Check the settled idle intervals separately.
                high_since = ((high_since or time.monotonic())
                              if idle_since and time.monotonic() - idle_since >= 1.5 and utilization > 35
                              else None)
                if high_since and time.monotonic() - high_since >= 3:
                    raise StopRun('Settled idle utilization remained above 35%')
                time.sleep(0.5)
            if process.returncode:
                raise StopRun(f'Worker failed with exit {process.returncode}; see worker.log')
        if artifacts != {name: sha256(path) for name, path in {**BINARIES, 'ncu': NCU, 'oracle': ORACLE}.items()}:
            raise StopRun('An artifact changed')
        report['status'] = 'pass'
    except (OSError, ValueError, StopRun, subprocess.SubprocessError, KeyboardInterrupt) as error:
        report['reason'] = str(error) or type(error).__name__
        if job:
            job.stop()
    finally:
        if job:
            job.close()
        if process and process.poll() is None:
            process.kill()
            process.wait(timeout=5)
        report['elapsed_seconds'] = time.monotonic() - started
        save(output / 'summary.json', report)
    print(json.dumps({k: v for k, v in report.items() if k != 'samples'}, indent=2))
    return 0 if report['status'] == 'pass' else 1


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument('--output', type=Path)
    group.add_argument('--worker', type=Path)
    parser.add_argument('--owner-approved', action='store_true')
    args = parser.parse_args()
    if args.output and not args.owner_approved:
        parser.error('An explicit Owner approval is required')
    sys.exit(worker(args.worker) if args.worker else run(args.output))
