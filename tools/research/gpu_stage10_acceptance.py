"""One Owner-approved, 600-second local production-adapter acceptance window."""

import argparse
import json
import math
from pathlib import Path
import statistics
import subprocess
import sys
import time

import gpu_stage9_acceptance as supervision
from gpu_session_wait_long import distribution, positive
from gpu_throughput_manifest import sha256
from gpu_throughput_run import ROOT, StopRun


def schedule():
    yield 'parity', 'parity', None, None
    for candidate in (512, 1024):
        for repeat in range(2):
            for batch in ((256, candidate) if repeat == 0 else (candidate, 256)):
                yield 'profile', f'pair-{candidate}-{repeat}-{batch}', batch, 10
    for batch in (256, 512, 1024):
        yield 'profile', f'stability-{batch}', batch, 60
    for batch in (256, 512, 1024):
        yield 'burst', f'burst-{batch}', batch, None


def worker(output):
    if sys.stdin.readline().strip() != 'GO':
        return 1
    config = json.loads((output / 'config.json').read_text(encoding='utf-8'))
    for kind, name, batch, seconds in schedule():
        if kind == 'parity':
            command = [sys.executable, '-B', str(ROOT / 'tools/research/stage10_persistent_parity.py'),
                       '--engine', config['diagnostic'], '--oracle', config['oracle'],
                       '--output', str(output / 'parity'), '--owner-approved']
        elif kind == 'profile':
            command = [sys.executable, '-B', str(ROOT / 'tools/profile_loopback_mining.py'),
                       '--miner', config['production'], '--device', 'cuda', '--seconds', str(seconds),
                       '--threads', '1', '--nonce-count', '1024', '--cuda-batch-size', str(batch),
                       '--cuda-engine-mode', 'persistent', '--cuda-engine', config['strict'],
                       '--cpu-oracle', config['oracle'], '--socket-wait', 'event', '--reject-submissions']
            if batch > 256:
                command.append('--production-batch-optin')
        else:
            command = [sys.executable, '-B', str(ROOT / 'tools/research/session_job_latency.py'),
                       '--miner', config['production'], '--device', 'cuda', '--batch', str(batch),
                       '--updates', '30', '--burst-size', '3', '--interval-ms', '10',
                       '--burst-gap-ms', '1', '--engine', config['strict'], '--oracle', config['oracle'],
                       '--socket-wait', 'event', '--owner-approved']
            if batch > 256:
                command.append('--production-batch-optin')
        if kind != 'parity':
            command += ['--output', str(output / (name + '.json'))]
        with (output / (name + '.log')).open('x', encoding='utf-8') as log:
            subprocess.run(command, stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT, check=True)
        time.sleep(2)
    return 0


def compare(output, artifacts, _focused=False):
    parity = json.loads((output / 'parity/summary.json').read_text(encoding='utf-8'))
    if (parity['status'] != 'pass' or parity['full_digests_per_batch'] != 10000 or
            parity['engine_sha256'] != artifacts['diagnostic'] or
            parity['oracle_sha256'] != artifacts['oracle'] or
            [(c['batch'], c['count']) for c in parity['cases']] !=
            [(512, 5000), (512, 5000), (1024, 5000), (1024, 5000)]):
        raise StopRun('Persistent parity identity or result mismatch')
    profiles, bursts = {}, {}
    fixture = source = None
    for kind, name, batch, seconds in schedule():
        if kind == 'parity':
            continue
        data = json.loads((output / (name + '.json')).read_text(encoding='utf-8'))
        if kind == 'profile':
            if (data['device'] != 'cuda' or data['cuda_engine_mode'] != 'persistent' or
                    data['miner_sha256'] != artifacts['production'] or
                    data['cuda_engine_sha256'] != artifacts['strict'] or
                    data['cpu_oracle_sha256'] != artifacts['oracle'] or data['cuda_batch_size'] != batch or
                    data['socket_wait'] != 'event' or data['nonce_count_per_search'] != 1024 or
                    data['requested_profile_seconds'] != seconds or data['process_exit_code'] != 130 or
                    data['summary']['stop_reason'] != 'stop_file'):
                raise StopRun(f'Profile identity or configuration mismatch: {name}')
            fixture = fixture or data['fixture_sha256']
            source = source or data['source_head']
            if fixture != data['fixture_sha256'] or source != data['source_head']:
                raise StopRun('Profile source or fixture changed')
            summary = data['summary']
            if any(summary[k] for k in ('stale_candidates', 'invalid', 'pool_errors', 'rejected')):
                raise StopRun(f'Unsafe profile result: {name}')
            active, whole = (positive(summary[k]) for k in ('average_active_search_rate_hps',
                                                           'whole_session_hashrate_hps'))
            if not active or not whole or not math.isclose(whole, summary['hashes'] / summary['elapsed_seconds'], rel_tol=1e-6):
                raise StopRun('Invalid throughput denominator')
            profiles[name] = {'active_hps': active, 'whole_hps': whole,
                              'worker_us': data['timing_distributions'].get('worker_execution_us'),
                              'event_us': data['timing_distributions'].get(
                                  'persistent_cuda_request.gpu_kernel_cuda_event_us'),
                              'sha256': sha256(output / (name + '.json'))}
        else:
            if (data['status'] != 'pass' or data['device'] != 'cuda' or data['cuda_batch_size'] != batch or
                    data['miner_sha256'] != artifacts['production'] or data['engine_sha256'] != artifacts['strict'] or
                    data['oracle_sha256'] != artifacts['oracle'] or len(data['updates']) != 30 or
                    data['notifications_sent'] != 91):
                raise StopRun(f'Burst identity or configuration mismatch: {name}')
            bursts[str(batch)] = {k: distribution([u[k] for u in data['updates']]) for k in
                                 ('cancel_observed_ms', 'replacement_started_ms', 'last_notify_to_restart_ms')}
            bursts[str(batch)]['stop_to_exit_ms'] = positive(data['stop_to_exit_ms'])
    gains = {}
    for batch in (512, 1024):
        gains[str(batch)] = {}
        for metric in ('active_hps', 'whole_hps'):
            values = [100 * (profiles[f'pair-{batch}-{r}-{batch}'][metric] /
                             profiles[f'pair-{batch}-{r}-256'][metric] - 1) for r in range(2)]
            gains[str(batch)][metric] = {'paired_percent': values, 'median_percent': statistics.median(values),
                                         'paired_stddev_percent': statistics.pstdev(values)}
    return {'parity': parity, 'profiles': profiles, 'gains': gains, 'bursts': bursts,
            'fixture_sha256': fixture, 'source_head': source}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--worker', type=Path)
    parser.add_argument('--output', type=Path)
    for key in ('production', 'strict', 'diagnostic', 'oracle'):
        parser.add_argument('--' + key, type=Path)
    parser.add_argument('--owner-approved', action='store_true')
    args = parser.parse_args()
    if args.worker:
        return worker(args.worker.resolve())
    keys = ('production', 'strict', 'diagnostic', 'oracle')
    if not args.owner_approved or not args.output or not all(getattr(args, k) for k in keys):
        parser.error('Explicit Owner approval and all artifact paths are required')
    return supervision.run(args.output, {k: getattr(args, k).resolve() for k in keys},
                           runner_script=Path(__file__).resolve(), compare_fn=compare)


if __name__ == '__main__':
    sys.exit(main())
