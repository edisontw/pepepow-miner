#!/usr/bin/env python3
"""Bounded batch-256 stability and burst-update comparison on Windows."""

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
from gpu_session_wait_long import distribution, positive
from gpu_throughput_loopback import OwnedJob
from gpu_throughput_manifest import sha256
from gpu_throughput_run import ROOT, StopRun

SECONDS = 60
ROUNDS = 100
BURST = 3
INTERVAL_MS = 10
GAP_MS = 1


def schedule():
    for pair, order in enumerate((('baseline', 'candidate'), ('candidate', 'baseline'))):
        for variant in order:
            yield 'profile', pair, variant
    for variant in ('baseline', 'candidate'):
        yield 'burst', 0, variant


def worker(output):
    if sys.stdin.readline().strip() != 'GO':
        return 1
    config = json.loads((output / 'config.json').read_text(encoding='utf-8'))
    for kind, pair, variant in schedule():
        name = f'{kind}-{pair}-{variant}'
        if kind == 'profile':
            command = [sys.executable, '-B', str(ROOT / 'tools/profile_loopback_mining.py'),
                       '--miner', config[variant], '--device', 'cuda', '--seconds', str(SECONDS),
                       '--threads', '1', '--nonce-count', '512', '--cuda-batch-size', '256',
                       '--cuda-engine-mode', 'persistent', '--cuda-engine', config['engine'],
                       '--cpu-oracle', config['oracle']]
        else:
            command = [sys.executable, '-B', str(ROOT / 'tools/research/session_job_latency.py'),
                       '--miner', config[variant], '--device', 'cuda', '--batch', '256',
                       '--updates', str(ROUNDS), '--burst-size', str(BURST), '--interval-ms', str(INTERVAL_MS),
                       '--burst-gap-ms', str(GAP_MS), '--engine', config['engine'], '--oracle', config['oracle'],
                       '--owner-approved']
        command += ['--output', str(output / (name + '.json'))]
        with (output / (name + '.log')).open('x', encoding='utf-8') as log:
            subprocess.run(command, stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT, check=True)
    return 0


def compare(output, artifacts):
    profiles, bursts = {}, {}
    fixture = head = None
    for kind, pair, variant in schedule():
        path = output / f'{kind}-{pair}-{variant}.json'
        data = json.loads(path.read_text(encoding='utf-8'))
        if kind == 'profile':
            if (data['device'] != 'cuda' or data['cuda_engine_mode'] != 'persistent' or
                    data['miner_sha256'] != artifacts[variant] or data['cuda_engine_sha256'] != artifacts['engine'] or
                    data['cpu_oracle_sha256'] != artifacts['oracle'] or data['profiler_sha256'] != artifacts['profiler'] or
                    data['cuda_batch_size'] != 256 or data['nonce_count_per_search'] != 512 or data['threads'] != 1 or
                    data['requested_profile_seconds'] != SECONDS or data['process_exit_code'] != 130 or
                    data['summary']['stop_reason'] != 'stop_file'):
                raise StopRun('Profile identity or configuration mismatch')
            if fixture is None:
                fixture, head = data['fixture_sha256'], data['source_head']
            if fixture != data['fixture_sha256'] or head != data['source_head']:
                raise StopRun('Profile fixture or source changed')
            summary = data['summary']
            active, whole = (positive(summary[k]) for k in ('average_active_search_rate_hps', 'whole_session_hashrate_hps'))
            hashes, elapsed = positive(summary['hashes']), positive(summary['elapsed_seconds'])
            if not active or not whole or not elapsed or not math.isclose(whole, hashes / elapsed, rel_tol=1e-6):
                raise StopRun('Invalid session rate')
            profiles[(pair, variant)] = {'active_hps': active, 'whole_hps': whole, 'hashes': hashes,
                'elapsed_s': elapsed, 'sha256': sha256(path)}
        else:
            if (data['status'] != 'pass' or data['device'] != 'cuda' or data['cuda_batch_size'] != 256 or
                    data['miner_sha256'] != artifacts[variant] or data['engine_sha256'] != artifacts['engine'] or
                    data['oracle_sha256'] != artifacts['oracle'] or len(data['updates']) != ROUNDS or
                    data['burst_size'] != BURST or data['interval_ms'] != INTERVAL_MS or data['burst_gap_ms'] != GAP_MS or
                    data['notifications_sent'] != 1 + ROUNDS * BURST):
                raise StopRun('Burst identity or configuration mismatch')
            for update in data['updates']:
                cancel, stale, restart = (positive(update[k]) for k in
                    ('cancel_observed_ms', 'stale_observed_ms', 'replacement_started_ms'))
                if not cancel <= stale <= restart:
                    raise StopRun('Invalid burst event ordering')
                positive(update['last_notify_to_restart_ms'])
            bursts[variant] = {'sha256': sha256(path), 'notifications_sent': data['notifications_sent'],
                'stop_to_exit_ms': positive(data['stop_to_exit_ms']),
                'latency': {k: distribution([u[k] for u in data['updates']]) for k in
                    ('cancel_observed_ms', 'stale_observed_ms', 'replacement_started_ms', 'last_notify_to_restart_ms')}}
    gains = {}
    for metric in ('active_hps', 'whole_hps'):
        values = [100 * (profiles[(i, 'candidate')][metric] / profiles[(i, 'baseline')][metric] - 1)
                  for i in range(2)]
        gains[metric] = {'paired_percent': values, 'median_percent': statistics.median(values)}
    return {'profiles': [{'pair': i, 'variant': v, **profiles[(i, v)]} for i in range(2)
                         for v in ('baseline', 'candidate')], 'gains': gains, 'bursts': bursts,
            'fixture_sha256': fixture, 'source_head': head}


def run(output, paths):
    output = output.resolve()
    build = (ROOT / 'build').resolve()
    if not output.is_relative_to(build) or output.exists():
        raise StopRun('Use a new output directory under build')
    if any(not p.is_relative_to(build) or not p.is_file() for p in paths.values()):
        raise StopRun('Binaries must be existing files under build')
    previous = json.loads((ROOT / 'docs/VALIDATION_EVIDENCE/G4/socket-event-wait-gpu-20261225.json').read_text(encoding='utf-8'))
    for key, path in paths.items():
        if sha256(path) != previous['artifacts'][key]:
            raise StopRun(f'{key} differs from the validated artifact')
    paths.update(profiler=ROOT / 'tools/profile_loopback_mining.py',
                 latency_tool=ROOT / 'tools/research/session_job_latency.py', runner=Path(__file__).resolve())
    artifacts = {key: sha256(path) for key, path in paths.items()}
    output.mkdir(parents=True)
    report = {'status': 'stopped', 'approved_seconds': 450, 'started_utc': now(), 'artifacts': artifacts, 'samples': []}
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
        save(output / 'config.json', {key: str(path) for key, path in paths.items()})
        job = OwnedJob()
        with (output / 'worker.log').open('x', encoding='utf-8') as log:
            process = subprocess.Popen([sys.executable, '-B', str(Path(__file__).resolve()), '--worker', str(output)],
                                       stdin=subprocess.PIPE, stdout=log, stderr=subprocess.STDOUT, text=True)
            job.assign(process)
            process.stdin.write('GO\n')
            process.stdin.close()
            high = None
            while process.poll() is None:
                if time.monotonic() - started >= 435:
                    raise StopRun('450-second budget approached')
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
        if artifacts != {key: sha256(path) for key, path in paths.items()}:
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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--worker', type=Path)
    parser.add_argument('--output', type=Path)
    for key in ('baseline', 'candidate', 'engine', 'oracle'):
        parser.add_argument('--' + key, type=Path)
    parser.add_argument('--owner-approved', action='store_true')
    args = parser.parse_args()
    if args.worker:
        return worker(args.worker.resolve())
    keys = ('baseline', 'candidate', 'engine', 'oracle')
    if not args.owner_approved or not args.output or not all(getattr(args, k) for k in keys):
        parser.error('Explicit Owner approval and all artifact paths are required')
    return run(args.output, {key: getattr(args, key).resolve() for key in keys})


if __name__ == '__main__':
    sys.exit(main())
