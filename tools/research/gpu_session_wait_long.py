#!/usr/bin/env python3
"""Compare session wait paths across CUDA batches after bounded Owner approval."""

import argparse
import json
import math
from pathlib import Path
import statistics
import subprocess
import sys
import time

from gpu_stage41_profile import client_types, now, save
from gpu_stage8_compare import gpu_sample
from gpu_throughput_loopback import OwnedJob
from gpu_throughput_manifest import sha256
from gpu_throughput_run import ROOT, StopRun

BATCHES = (64, 128, 256)
VARIANTS = ('baseline', 'candidate')
SECONDS = 10
UPDATES = 6


def schedule():
    for batch in BATCHES:
        for pair in range(2):
            for variant in (VARIANTS if pair == 0 else reversed(VARIANTS)):
                yield 'profile', batch, pair, variant
    for batch in BATCHES:
        for variant in VARIANTS:
            yield 'latency', batch, 0, variant


def stem(kind, batch, pair, variant):
    return f'{kind}-{batch}-{pair}-{variant}'


def worker(output):
    if sys.stdin.readline().strip() != 'GO':
        return 1
    config = json.loads((output / 'config.json').read_text(encoding='utf-8'))
    for kind, batch, pair, variant in schedule():
        name = stem(kind, batch, pair, variant)
        if kind == 'profile':
            command = [sys.executable, '-B', str(ROOT / 'tools/profile_loopback_mining.py'),
                       '--miner', config[variant], '--device', 'cuda', '--seconds', str(SECONDS),
                       '--threads', '1', '--nonce-count', '512', '--cuda-batch-size', str(batch),
                       '--cuda-engine-mode', 'persistent', '--cuda-engine', config['engine'],
                       '--cpu-oracle', config['oracle']]
        else:
            command = [sys.executable, '-B', str(ROOT / 'tools/research/session_job_latency.py'),
                       '--miner', config[variant], '--device', 'cuda', '--batch', str(batch),
                       '--updates', str(UPDATES), '--engine', config['engine'], '--oracle', config['oracle'],
                       '--owner-approved']
        command += ['--output', str(output / (name + '.json'))]
        with (output / (name + '.log')).open('x', encoding='utf-8') as log:
            subprocess.run(command, stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT, check=True)
    return 0


def positive(value):
    if isinstance(value, bool) or not isinstance(value, (float, int)) or not math.isfinite(value) or value < 0:
        raise StopRun('Invalid measurement')
    return value


def distribution(values):
    ordered = sorted(values)
    if not ordered:
        raise StopRun('Empty measurements')
    return {'count': len(ordered), 'median': statistics.median(ordered),
            'p95': ordered[math.ceil(.95 * len(ordered)) - 1], 'max': ordered[-1]}


def compare(output, artifacts):
    profiles, latency = {}, {}
    fixture = head = None
    for kind, batch, pair, variant in schedule():
        name = stem(kind, batch, pair, variant)
        path = output / (name + '.json')
        data = json.loads(path.read_text(encoding='utf-8'))
        if kind == 'profile':
            if (data['device'] != 'cuda' or data['cuda_engine_mode'] != 'persistent' or
                    data['miner_sha256'] != artifacts[variant] or data['cuda_engine_sha256'] != artifacts['engine'] or
                    data['cpu_oracle_sha256'] != artifacts['oracle'] or data['profiler_sha256'] != artifacts['profiler'] or
                    data['cuda_batch_size'] != batch or data['nonce_count_per_search'] != 512 or data['threads'] != 1 or
                    data['requested_profile_seconds'] != SECONDS or data['process_exit_code'] != 130 or
                    data['summary']['stop_reason'] != 'stop_file'):
                raise StopRun('Profile identity or configuration mismatch')
            if fixture is None:
                fixture, head = data['fixture_sha256'], data['source_head']
            if fixture != data['fixture_sha256'] or head != data['source_head']:
                raise StopRun('Profile fixture or source changed')
            summary = data['summary']
            active = positive(summary['average_active_search_rate_hps'])
            whole = positive(summary['whole_session_hashrate_hps'])
            if not active or not whole:
                raise StopRun('Empty profile')
            profiles[(batch, pair, variant)] = {'active_hps': active, 'whole_hps': whole,
                'hashes': positive(summary['hashes']), 'elapsed_s': positive(summary['elapsed_seconds']),
                'sha256': sha256(path)}
        else:
            if (data['status'] != 'pass' or data['device'] != 'cuda' or data['cuda_batch_size'] != batch or
                    data['miner_sha256'] != artifacts[variant] or data['engine_sha256'] != artifacts['engine'] or
                    data['oracle_sha256'] != artifacts['oracle'] or len(data['updates']) != UPDATES):
                raise StopRun('Latency identity or configuration mismatch')
            for update in data['updates']:
                cancel, stale, restart = (positive(update[k]) for k in
                    ('cancel_observed_ms', 'stale_observed_ms', 'replacement_started_ms'))
                if not cancel <= stale <= restart:
                    raise StopRun('Invalid event ordering')
            latency[(batch, variant)] = {'updates': data['updates'],
                'stop_to_exit_ms': positive(data['stop_to_exit_ms']), 'sha256': sha256(path)}
    results = []
    for batch in BATCHES:
        gains = {}
        for metric in ('active_hps', 'whole_hps'):
            values = [100 * (profiles[(batch, i, 'candidate')][metric] /
                             profiles[(batch, i, 'baseline')][metric] - 1) for i in range(2)]
            gains[metric] = {'paired_percent': values, 'median_percent': statistics.median(values)}
        waits = {}
        for variant in VARIANTS:
            row = latency[(batch, variant)]
            waits[variant] = {key: distribution([u[key] for u in row['updates']]) for key in
                ('cancel_observed_ms', 'stale_observed_ms', 'replacement_started_ms')}
            waits[variant]['stop_to_exit_ms'] = row['stop_to_exit_ms']
        results.append({'batch': batch, 'gains': gains, 'latency': waits,
            'profiles': [{'pair': i, 'variant': v, **profiles[(batch, i, v)]} for i in range(2) for v in VARIANTS],
            'latency_sha256': {v: latency[(batch, v)]['sha256'] for v in VARIANTS}})
    return {'batches': results, 'fixture_sha256': fixture, 'source_head': head}


def run(output, paths):
    output = output.resolve()
    build = (ROOT / 'build').resolve()
    if not output.is_relative_to(build) or output.exists():
        raise StopRun('Use a new output directory under build')
    if any(not p.is_relative_to(build) or not p.is_file() for p in paths.values()):
        raise StopRun('Binaries must be existing files under build')
    paths['profiler'] = ROOT / 'tools/profile_loopback_mining.py'
    paths['latency_tool'] = ROOT / 'tools/research/session_job_latency.py'
    paths['runner'] = Path(__file__).resolve()
    artifacts = {k: sha256(p) for k, p in paths.items()}
    output.mkdir(parents=True)
    report = {'status': 'stopped', 'approved_seconds': 300, 'started_utc': now(), 'artifacts': artifacts, 'samples': []}
    started = time.monotonic()
    job = process = None
    try:
        high = None
        while time.monotonic() - started < 30:
            sample, clients = gpu_sample(), client_types()
            if report['samples'] and sample['uuid'] != report['samples'][0]['uuid']:
                raise StopRun('GPU identity changed')
            report['samples'].append({**sample, 'client_kinds': sorted({c['kind'] for c in clients.values()})})
            if any(c['kind'] == 'compute_or_unknown' for c in clients.values()):
                raise StopRun('Other compute or unidentified GPU client detected')
            high = None if sample['utilization'] <= 35 else (high or time.monotonic())
            if high and time.monotonic() - high >= 5:
                raise StopRun('Idle utilization remained above 35%')
            time.sleep(.5)
        report['idle_average_percent'] = statistics.mean(s['utilization'] for s in report['samples'])
        if report['idle_average_percent'] > 20:
            raise StopRun('30-second idle average exceeds 20%')
        uuid = report['samples'][0]['uuid']
        save(output / 'config.json', {k: str(p) for k, p in paths.items()})
        job = OwnedJob()
        with (output / 'worker.log').open('x', encoding='utf-8') as log:
            process = subprocess.Popen([sys.executable, '-B', str(Path(__file__).resolve()), '--worker', str(output)],
                                       stdin=subprocess.PIPE, stdout=log, stderr=subprocess.STDOUT, text=True)
            job.assign(process)
            process.stdin.write('GO\n')
            process.stdin.close()
            high = None
            while process.poll() is None:
                if time.monotonic() - started >= 285:
                    raise StopRun('300-second budget approached')
                sample = gpu_sample()
                if sample['uuid'] != uuid:
                    raise StopRun('GPU identity changed')
                owned = False
                for pid, client in client_types().items():
                    if job.contains(pid):
                        owned = True
                    elif client['kind'] == 'compute_or_unknown':
                        raise StopRun('Other compute or unidentified GPU client detected')
                high = (high or time.monotonic()) if not owned and sample['utilization'] > 35 else None
                if high and time.monotonic() - high >= 5:
                    raise StopRun('Unowned GPU utilization remained above 35%')
                report['samples'].append({**sample, 'owned_gpu': owned})
                time.sleep(.5)
            if process.returncode:
                raise StopRun('Worker failed; see worker.log')
        if artifacts != {k: sha256(p) for k, p in paths.items()}:
            raise StopRun('Artifact changed')
        report['comparison'] = compare(output, artifacts)
        report['status'] = 'pass'
    except (OSError, ValueError, KeyError, StopRun, subprocess.SubprocessError, KeyboardInterrupt) as error:
        report['reason'] = str(error) or type(error).__name__
    finally:
        if job:
            job.close()
        if process and process.poll() is None:
            process.kill()
            process.wait(timeout=5)
        report['elapsed_seconds'] = time.monotonic() - started
        save(output / 'summary.json', report)
    print(json.dumps({k: v for k, v in report.items() if k not in ('samples', 'comparison')}, indent=2))
    return 0 if report['status'] == 'pass' else 1


def analyze_saved(source, output):
    source, output = source.resolve(), output.resolve()
    build = (ROOT / 'build').resolve()
    if not source.is_relative_to(build) or not output.is_relative_to(build) or output.exists():
        raise StopRun('Use saved evidence and a new output file under build')
    receipt = source / 'summary.json'
    report = json.loads(receipt.read_text(encoding='utf-8'))
    if report['status'] not in ('pass', 'stopped') or 'artifacts' not in report:
        raise StopRun('Invalid supervision receipt')
    result = {'status': 'offline_analysis', 'receipt_sha256': sha256(receipt),
              'original_status': report['status'], 'original_reason': report.get('reason'),
              'comparison': compare(source, report['artifacts'])}
    save(output, result)
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--worker', type=Path)
    parser.add_argument('--analyze', type=Path, help='analyze saved profiles without GPU execution')
    parser.add_argument('--output', type=Path)
    for key in ('baseline', 'candidate', 'engine', 'oracle'):
        parser.add_argument('--' + key, type=Path)
    parser.add_argument('--owner-approved', action='store_true')
    args = parser.parse_args()
    if args.analyze:
        if not args.output:
            parser.error('--analyze requires a new output file')
        return analyze_saved(args.analyze, args.output)
    if args.worker:
        return worker(args.worker.resolve())
    if not args.owner_approved or not args.output or not all(getattr(args, k) for k in VARIANTS + ('engine', 'oracle')):
        parser.error('Explicit Owner approval and all artifact paths are required')
    return run(args.output, {k: getattr(args, k).resolve() for k in VARIANTS + ('engine', 'oracle')})


if __name__ == '__main__':
    sys.exit(main())
