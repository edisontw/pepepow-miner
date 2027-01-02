"""Capture a read-only Windows GPU client audit. Never starts a miner or CUDA search."""

import argparse
import csv
from datetime import datetime, timezone
import json
import ntpath
import os
from pathlib import Path
import re
import subprocess
import sys
import time

from gpu_client_attribution import classify, query_clients, windows_identity
from gpu_client_policy_audit import evaluate, expected_publisher, normalized
from gpu_dxgi_adapters import adapters, target_luid
from gpu_stage41_profile import DESKTOP, MONITORS, process_names

ROOT = Path(__file__).resolve().parents[2]
HELPER = Path(__file__).with_name('gpu_readonly_counters.ps1')


def run_readonly(command, payload=None, timeout=12):
    try:
        p = subprocess.run(command, input=payload, capture_output=True, text=True,
                           encoding='utf-8', errors='replace', timeout=timeout)
        return {'command': command, 'exit_code': p.returncode, 'stdout': p.stdout,
                'stderr': p.stderr, 'error': None}
    except (OSError, subprocess.SubprocessError) as error:
        return {'command': command, 'exit_code': None, 'stdout': None,
                'stderr': None, 'error': str(error)}


def checked(result):
    if result['error'] or result['exit_code'] != 0 or (result['stderr'] or '').strip():
        raise ValueError('read-only query failed')
    return (result['stdout'] or '').strip()


def parse_clients(csv_result, pids_result):
    rows = list(csv.reader(checked(csv_result).splitlines(), strict=True))
    if rows == [['No running processes found']]:
        rows = []
    names = {}
    for row in rows:
        if len(row) != 2 or int(row[0]) <= 0 or int(row[0]) in names:
            raise ValueError('invalid NVIDIA client row')
        names[int(row[0])] = row[1].strip()
    detail = checked(pids_result)
    types, detail_names, current = {}, {}, None
    for line in detail.splitlines():
        match = re.match(r'\s*Process ID\s*:\s*(\d+)\s*$', line)
        if match:
            current = int(match.group(1))
            if current in types:
                raise ValueError('duplicate NVIDIA PID')
            types[current] = None
        match = re.match(r'\s*Type\s*:\s*(\S+)\s*$', line)
        if match and current is not None:
            types[current] = match.group(1)
        match = re.match(r'\s*Name\s*:\s*(.+?)\s*$', line)
        if match and current is not None:
            detail_names[current] = match.group(1)
    if not types and 'no running processes found' not in detail.casefold():
        raise ValueError('missing NVIDIA process detail')
    if set(names) != set(types) or any(t not in ('G', 'C', 'C+G') for t in types.values()):
        raise ValueError('NVIDIA PID lists or context types disagree')
    for pid, detail_name in detail_names.items():
        a, b = (ntpath.basename(v).casefold() for v in (names[pid], detail_name))
        if a != '[insufficient permissions]' and b != '[insufficient permissions]' and a != b:
            raise ValueError('NVIDIA process names disagree')
    return {pid: (name, types[pid]) for pid, name in names.items()}


def capture(roots):
    sample = {'utc': datetime.now(timezone.utc).isoformat(), 'ok': False, 'clients': {},
              'unmatched_engines': [], 'raw': {}}
    try:
        raw = sample['raw']
        raw['compute'] = query_clients()
        raw['pids'] = run_readonly(['nvidia-smi', '-q', '-d', 'PIDS'])
        raw['gpu'] = run_readonly(['nvidia-smi', '--query-gpu=uuid,name,utilization.gpu',
                                  '--format=csv,noheader,nounits'])
        rows = list(csv.reader(checked(raw['gpu']).splitlines(), strict=True))
        if len(rows) != 1 or len(rows[0]) != 3 or 'RTX 3060' not in rows[0][1]:
            raise ValueError('unexpected GPU identity')
        sample['gpu_uuid'] = rows[0][0].strip()
        sample['utilization'] = int(rows[0][2].strip())
        raw['dxgi_adapters'] = adapters()
        sample['target_luid'] = target_luid(rows[0][1].strip(), raw['dxgi_adapters'])
        clients = parse_clients(raw['compute'], raw['pids'])
        names = process_names()
        before = {pid: windows_identity(pid) for pid in clients}
        paths = set()
        for pid, info in before.items():
            path = info.get('path')
            if expected_publisher(names.get(pid), path, roots):
                paths.add(path)
        request = json.dumps({'pids': list(clients), 'paths': sorted(paths)}, ensure_ascii=False)
        raw['windows'] = run_readonly(['pwsh', '-NoProfile', '-NonInteractive',
                                      '-File', str(HELPER)], request)
        windows = json.loads(checked(raw['windows']))
        if not windows['engine_ok'] or windows['engine_count'] <= 0 or windows['errors']:
            raise ValueError('GPU Engine query failed')
        signatures = {normalized(s['path']): s for s in windows['signatures']}
        engines = {}
        for entry in windows['engines']:
            match = re.fullmatch(r'pid_(\d+)_luid_(0x[0-9a-fA-F]+_0x[0-9a-fA-F]+)'
                                 r'_phys_\d+_eng_\d+_engtype_[A-Za-z0-9_]+', entry['instance'])
            if not match or type(entry['utilization']) is not int or not 0 <= entry['utilization'] <= 100:
                raise ValueError('invalid GPU Engine counter')
            entry['adapter_luid'] = match.group(2).lower()
            engines.setdefault(int(match.group(1)), []).append(entry)
        after_names = process_names()
        for pid, (raw_name, kind) in clients.items():
            identity = before[pid]
            after = windows_identity(pid)
            name = names.get(pid)
            legacy, status = classify(raw_name, name, DESKTOP, MONITORS)
            errors = list(identity['errors']) + list(after['errors'])
            if (not name or after_names.get(pid) != name or identity != after or
                    status != 'present' or ntpath.basename(identity.get('path') or '').lower() != name):
                errors.append('process identity changed or conflicts')
            if identity.get('created_utc'):
                try:
                    if datetime.fromisoformat(identity['created_utc']) > datetime.fromisoformat(sample['utc']):
                        errors.append('process created after observation began')
                except (ValueError, TypeError):
                    errors.append('invalid process creation time')
            path = identity.get('path')
            resolved = os.path.realpath(path) if path and path in paths else None
            sample['clients'][pid] = {
                'name': name, 'path': path, 'created_utc': identity.get('created_utc'),
                'resolved_path': resolved, 'identity_errors': errors, 'nvidia_name': raw_name,
                'nvidia_type': kind, 'legacy_kind': legacy,
                'signature': signatures.get(normalized(path)) if path else None,
                'engines': engines.pop(pid, []),
            }
        sample['unmatched_engines'] = [e for values in engines.values() for e in values]
        sample['ok'] = True
    except (OSError, ValueError, KeyError, TypeError, csv.Error) as error:
        sample['error'] = str(error)
    return sample


def collect_window(get_sample, clock=time.monotonic, sleep=time.sleep):
    """Bound read-only collection; an incomplete window can only produce a hold."""
    samples = []
    started = clock()
    while clock() - started < 75:
        sample = get_sample()
        sample['at'] = clock() - started
        samples.append(sample)
        if len(samples) > 1 and sample['at'] - samples[0]['at'] >= 30:
            break
        remaining = 75 - (clock() - started)
        if remaining > 0:
            sleep(min(1, remaining))
    return samples


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True, help='New JSON file under repository build')
    args = parser.parse_args()
    output = args.output.resolve()
    if not output.is_relative_to((ROOT / 'build').resolve()) or output.exists():
        parser.error('output must be a new file under the repository build directory')
    if os.name != 'nt':
        parser.error('Windows is required for read-only host capture')
    roots = {k: os.environ[v] for k, v in {'windows': 'SystemRoot',
             'common_files': 'CommonProgramFiles', 'local_app_data': 'LOCALAPPDATA'}.items()}
    samples = collect_window(lambda: capture(roots))
    report = {'mode': 'audit_only', 'authorizes_gpu': False, 'samples': samples,
              'evaluation': evaluate(samples, roots)}
    with output.open('x', encoding='utf-8') as stream:
        json.dump(report, stream, indent=2)
        stream.write('\n')
    print(json.dumps({k: v for k, v in report['evaluation'].items() if k != 'events'}, indent=2))


if __name__ == '__main__':
    sys.exit(main())
