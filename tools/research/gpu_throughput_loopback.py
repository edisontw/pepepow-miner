#!/usr/bin/env python3
"""Supervise a bounded Windows localhost comparison of CUDA search helpers."""

import argparse
import ctypes
from ctypes import wintypes
import json
from pathlib import Path
import statistics
import subprocess
import sys
import time

from gpu_throughput_run import ROOT, StopRun, clients, gpu_sample


class BasicLimits(ctypes.Structure):
    _fields_ = [('process_time', ctypes.c_longlong), ('job_time', ctypes.c_longlong),
                ('flags', wintypes.DWORD), ('min_ws', ctypes.c_size_t),
                ('max_ws', ctypes.c_size_t), ('active', wintypes.DWORD),
                ('affinity', ctypes.c_size_t), ('priority', wintypes.DWORD),
                ('scheduling', wintypes.DWORD)]


class IoCounters(ctypes.Structure):
    _fields_ = [(name, ctypes.c_ulonglong) for name in
                ('read_ops', 'write_ops', 'other_ops', 'read_bytes', 'write_bytes', 'other_bytes')]


class ExtendedLimits(ctypes.Structure):
    _fields_ = [('basic', BasicLimits), ('io', IoCounters),
                ('process_memory', ctypes.c_size_t), ('job_memory', ctypes.c_size_t),
                ('peak_process_memory', ctypes.c_size_t), ('peak_job_memory', ctypes.c_size_t)]


class OwnedJob:
    def __init__(self):
        self.api = ctypes.WinDLL('kernel32', use_last_error=True)
        for name, result, args in [
            ('CreateJobObjectW', wintypes.HANDLE, [ctypes.c_void_p, wintypes.LPCWSTR]),
            ('SetInformationJobObject', wintypes.BOOL, [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.DWORD]),
            ('AssignProcessToJobObject', wintypes.BOOL, [wintypes.HANDLE, wintypes.HANDLE]),
            ('OpenProcess', wintypes.HANDLE, [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]),
            ('IsProcessInJob', wintypes.BOOL, [wintypes.HANDLE, wintypes.HANDLE, ctypes.POINTER(wintypes.BOOL)]),
            ('TerminateJobObject', wintypes.BOOL, [wintypes.HANDLE, wintypes.UINT]),
            ('CloseHandle', wintypes.BOOL, [wintypes.HANDLE]),
        ]:
            function = getattr(self.api, name)
            function.restype, function.argtypes = result, args
        self.handle = self.api.CreateJobObjectW(None, None)
        if not self.handle:
            raise ctypes.WinError(ctypes.get_last_error())
        limits = ExtendedLimits()
        limits.basic.flags = 0x2000  # JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
        if not self.api.SetInformationJobObject(self.handle, 9, ctypes.byref(limits), ctypes.sizeof(limits)):
            self.close()
            raise ctypes.WinError(ctypes.get_last_error())

    def assign(self, process):
        if not self.api.AssignProcessToJobObject(self.handle, int(process._handle)):
            raise ctypes.WinError(ctypes.get_last_error())

    def contains(self, pid):
        handle = self.api.OpenProcess(0x1000, False, pid)
        if not handle:
            return False
        try:
            result = wintypes.BOOL()
            if not self.api.IsProcessInJob(handle, self.handle, ctypes.byref(result)):
                raise ctypes.WinError(ctypes.get_last_error())
            return bool(result.value)
        finally:
            self.api.CloseHandle(handle)

    def contains_identity(self, pid, expected):
        """Verify membership and identity on one process handle, avoiding PID reuse."""
        from gpu_client_attribution import identity_from_handle, same_identity

        handle = self.api.OpenProcess(0x1000, False, pid)
        if not handle:
            raise OSError('Cannot verify GPU client process handle')
        try:
            identity = identity_from_handle(self.api, handle)
            if not same_identity(identity, expected):
                raise OSError('GPU client identity changed or is incomplete')
            result = wintypes.BOOL()
            if not self.api.IsProcessInJob(handle, self.handle, ctypes.byref(result)):
                raise ctypes.WinError(ctypes.get_last_error())
            return bool(result.value)
        finally:
            self.api.CloseHandle(handle)

    def stop(self):
        if self.handle:
            self.api.TerminateJobObject(self.handle, 1)

    def close(self):
        if getattr(self, 'handle', None):
            self.api.CloseHandle(self.handle)
            self.handle = None


def worker(config_path):
    if sys.stdin.readline().strip() != 'GO':
        return 1
    config = json.loads(Path(config_path).read_text(encoding='utf-8'))
    out = Path(config['output'])
    a = config['artifacts']
    state = out / 'state.json'

    def phase(name, command):
        state.write_text(json.dumps({'phase': 'active', 'name': name}), encoding='utf-8')
        with (out / (name + '.log')).open('xb') as log:
            subprocess.run(command, stdin=subprocess.DEVNULL, stdout=log,
                           stderr=subprocess.STDOUT, check=True)
        state.write_text(json.dumps({'phase': 'idle', 'name': name}), encoding='utf-8')
        time.sleep(3.5)

    for pair in range(0 if config.get('contracts_only') else 2):
        order = [('one-shot', 'strict'), ('one-shot', 'candidate'),
                 ('persistent', 'candidate'), ('persistent', 'strict')]
        if pair:
            order.reverse()
        for mode, kind in order:
            name = f'pair-{pair}-{mode}-{kind}'
            phase(name, [sys.executable, '-B', str(ROOT / 'tools/profile_loopback_mining.py'),
                '--miner', a['miner']['path'], '--device', 'cuda', '--seconds', str(config.get('profile_seconds', 6)),
                '--threads', '1', '--nonce-count', '512', '--cuda-batch-size', '128',
                '--cuda-engine-mode', mode, '--cuda-engine', a[kind]['path'],
                '--cpu-oracle', a['oracle']['path'], '--output', str(out / (name + '.json'))])
    if config.get('profiles_only'):
        return 0
    phase('bounded-contract', [sys.executable, '-B', str(ROOT / 'tests/test_cuda_bounded_search.py'),
          '--engine', a['candidate']['path'], '--oracle', a['oracle']['path'],
          '--cpu-oracle', a['oracle']['path'], '--slow-oracle-proxy', a['slow_proxy']['path'],
          '--evidence-dir', str(out / 'bounded-evidence')])
    phase('persistent-contract', [sys.executable, '-B', str(ROOT / 'tests/test_cuda_persistent_search.py'),
          '--engine', a['candidate']['path'], '--oracle', a['oracle']['path'],
          '--evidence-dir', str(out / 'persistent-evidence')])
    return 0


def supervise(args):
    manifest = json.loads(args.manifest.read_text(encoding='utf-8'))
    verify = [sys.executable, '-B', str(ROOT / 'tools/research/gpu_throughput_manifest.py'),
              'verify', '--repo', str(ROOT), '--manifest', str(args.manifest)]
    subprocess.run(verify, check=True)
    args.output.mkdir(parents=True, exist_ok=False)
    config = {'output': str(args.output.resolve()), 'artifacts': manifest['artifacts'],
              'contracts_only': args.contracts_only, 'profiles_only': args.profiles_only,
              'profile_seconds': args.profile_seconds}
    config_path = args.output / 'worker-config.json'
    config_path.write_text(json.dumps(config, indent=2), encoding='utf-8')
    baseline = clients()
    approved = None
    if args.baseline_clients:
        approved = json.loads(args.baseline_clients.read_text(encoding='utf-8'))
        if baseline - set(approved['client_ids']):
            raise StopRun('GPU clients changed since the recorded baseline')
    samples = []
    uuid = None
    for _ in range(5):
        if clients() - baseline:
            raise StopRun('New GPU client during preflight')
        current_uuid, _, utilization = gpu_sample()
        if approved and (current_uuid != approved['gpu_uuid'] or
                         utilization > approved['utilization_percent'] + 10):
            raise StopRun('GPU identity or idle utilization changed since the recorded baseline')
        if uuid is not None and current_uuid != uuid:
            raise StopRun('GPU identity changed')
        uuid = current_uuid
        samples.append(utilization)
        time.sleep(1)
    job = OwnedJob()
    process = None
    started = time.monotonic()
    report = {'status': 'stopped', 'baseline_utilization': samples,
              'baseline_client_count': len(baseline), 'baseline_client_ids': sorted(baseline),
              'budget_seconds': args.budget_seconds}
    try:
        with (args.output / 'worker.log').open('xb') as log:
            process = subprocess.Popen([sys.executable, '-B', __file__, '--_worker', str(config_path.resolve())],
                                       stdin=subprocess.PIPE, stdout=log, stderr=subprocess.STDOUT, text=True)
            job.assign(process)
            process.stdin.write('GO\n')
            process.stdin.close()
            idle_since = None
            while process.poll() is None:
                if time.monotonic() - started >= args.budget_seconds:
                    raise StopRun('Offline time budget exhausted')
                current = clients()
                for pid in current - baseline:
                    if not job.contains(pid) and pid in clients():
                        raise StopRun(f'New GPU client outside the owned job: {pid}')
                try:
                    state = json.loads((args.output / 'state.json').read_text(encoding='utf-8'))
                except (OSError, json.JSONDecodeError):
                    state = {}
                idle_name = state.get('name') if state.get('phase') == 'idle' else None
                if idle_name != (idle_since[0] if idle_since else None):
                    idle_since = (idle_name, time.monotonic()) if idle_name else None
                if idle_since and time.monotonic() - idle_since[1] >= 2:
                    current_uuid, _, utilization = gpu_sample()
                    if current_uuid != uuid or utilization > max(samples) + 10:
                        raise StopRun(f'Idle GPU utilization or identity changed: {utilization}%')
                time.sleep(0.3)
            if process.returncode != 0:
                raise StopRun(f'Worker exited {process.returncode}; see worker.log')
        subprocess.run(verify, check=True)
        report['status'] = 'pass'
    except (Exception, KeyboardInterrupt) as error:
        report['reason'] = str(error) or type(error).__name__
        job.stop()
    finally:
        job.close()
        if process is not None:
            if process.poll() is None:
                process.kill()
            process.wait(timeout=5)
        report['elapsed_seconds'] = time.monotonic() - started
        (args.output / 'supervision.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print(json.dumps(report, indent=2))
    return 0 if report['status'] == 'pass' else 1


def main():
    if len(sys.argv) == 3 and sys.argv[1] == '--_worker':
        return worker(sys.argv[2])
    if sys.argv[1:] == ['--_probe']:
        return 0 if sys.stdin.readline().strip() == 'GO' else 1
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--manifest', type=Path)
    parser.add_argument('--output', type=Path)
    parser.add_argument('--budget-seconds', type=int)
    parser.add_argument('--run', action='store_true')
    parser.add_argument('--contracts-only', action='store_true',
                        help='Run only the bounded and persistent contract tests')
    parser.add_argument('--profiles-only', action='store_true', help='Run only paired loopback profiles')
    parser.add_argument('--profile-seconds', type=int, choices=range(2, 7), default=6)
    parser.add_argument('--baseline-clients', type=Path, help='Reject clients absent from a recorded baseline')
    parser.add_argument('--self-test', action='store_true')
    args = parser.parse_args()
    if args.self_test:
        job = OwnedJob()
        process = subprocess.Popen([sys.executable, '-B', __file__, '--_probe'], stdin=subprocess.PIPE, text=True)
        try:
            job.assign(process)
            if not job.contains(process.pid):
                raise StopRun('Owned process was not assigned to the job')
            process.communicate('GO\n', timeout=10)
            if process.returncode:
                raise StopRun('Probe failed')
        finally:
            job.close()
            if process.poll() is None:
                process.kill()
                process.wait(timeout=5)
        print('Windows owned-job supervision self-test passed')
        return 0
    if args.contracts_only and args.profiles_only:
        parser.error('--contracts-only and --profiles-only are mutually exclusive')
    if not args.run or not args.manifest or not args.output or not args.budget_seconds or not 1 <= args.budget_seconds <= 150:
        parser.error('--run, manifest, output and a budget of 1..150 seconds are required')
    return supervise(args)


if __name__ == '__main__':
    sys.exit(main())
