#!/usr/bin/env python3
"""Run one Owner-approved, bounded localhost comparison of session wait paths."""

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


def worker(output):
    if sys.stdin.readline().strip() != 'GO':
        return 1
    config = json.loads((output / 'config.json').read_text(encoding='utf-8'))
    for pair in range(2):
        order = ('baseline', 'notification') if pair == 0 else ('notification', 'baseline')
        for variant in order:
            command = [sys.executable, '-B', str(ROOT / 'tools/profile_loopback_mining.py'),
                       '--miner', config['baseline' if variant == 'baseline' else 'candidate'],
                       '--device', 'cuda', '--seconds', '2',
                       '--threads', '1', '--nonce-count', '512', '--cuda-batch-size', '128',
                       '--cuda-engine-mode', 'persistent', '--cuda-engine', config['engine'],
                       '--cpu-oracle', config['oracle'], '--output', str(output / f'{pair}-{variant}.json')]
            with (output / f'{pair}-{variant}.log').open('x', encoding='utf-8') as log:
                subprocess.run(command, stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT, check=True)
    return 0


def compare(output, artifacts):
    rows = []
    fixture = profiler = None
    for pair in range(2):
        for variant in ('baseline', 'notification'):
            path = output / f'{pair}-{variant}.json'
            data = json.loads(path.read_text(encoding='utf-8'))
            if (data['device'] != 'cuda' or data['cuda_engine_mode'] != 'persistent' or
                    data['cuda_engine_sha256'] != artifacts['engine'] or
                    data['cpu_oracle_sha256'] != artifacts['oracle'] or
                    data['miner_sha256'] != artifacts['baseline' if variant == 'baseline' else 'candidate'] or
                    data['profiler_sha256'] != artifacts['profiler'] or
                    data['nonce_count_per_search'] != 512 or data['cuda_batch_size'] != 128 or
                    data['threads'] != 1 or data['requested_profile_seconds'] != 2 or
                    data['summary']['stop_reason'] != 'stop_file' or data['process_exit_code'] != 130):
                raise StopRun('Profile identity or configuration mismatch')
            if fixture is None:
                fixture, profiler = data['fixture_sha256'], data['source_head']
            if fixture != data['fixture_sha256'] or profiler != data['source_head']:
                raise StopRun('Fixture or source identity changed')
            rates = {name: data['summary'][field] for name, field in (
                ('active_hps', 'average_active_search_rate_hps'), ('whole_hps', 'whole_session_hashrate_hps'))}
            if any(not isinstance(v, (int, float)) or not math.isfinite(v) or v <= 0 for v in rates.values()):
                raise StopRun('Invalid profile rate')
            rows.append({'pair': pair, 'variant': variant, 'profile_sha256': sha256(path),
                         'hashes': data['summary']['hashes'], 'elapsed_s': data['summary']['elapsed_seconds'], **rates})
    gains = {}
    for metric in ('active_hps', 'whole_hps'):
        paired = [100 * (rows[2*i+1][metric] / rows[2*i][metric] - 1) for i in range(2)]
        gains[metric] = {'paired_percent': paired, 'median_percent': statistics.median(paired)}
    return {'profiles': rows, 'notification_vs_baseline': gains}


def recover_analysis(source, output):
    source, output = source.resolve(), output.resolve()
    build = (ROOT / 'build').resolve()
    if not source.is_relative_to(build) or not output.is_relative_to(build) or output.exists():
        raise StopRun('Use existing evidence and a new output file under build')
    receipt = source / 'summary.json'
    report = json.loads(receipt.read_text(encoding='utf-8'))
    if report['status'] != 'stopped' or report.get('reason') != "'notification'":
        raise StopRun('Expected the completed-profile analysis failure receipt')
    result = {'status': 'analysis_recovered', 'receipt_sha256': sha256(receipt),
              'artifacts': report['artifacts'], 'elapsed_seconds': report['elapsed_seconds'],
              'prior_elapsed_seconds': report.get('prior_elapsed_seconds', 0),
              'comparison': compare(source, report['artifacts'])}
    save(output, result)
    return 0


def run(output, paths, prior_run=None):
    output = output.resolve()
    build = (ROOT / 'build').resolve()
    if not output.is_relative_to(build) or output.exists():
        raise StopRun('Use a new output directory under build')
    for path in paths.values():
        if not path.is_relative_to(build) or not path.is_file():
            raise StopRun('All binaries must be existing files under build')
    paths['profiler'] = ROOT / 'tools/profile_loopback_mining.py'
    artifacts = {key: sha256(path) for key, path in paths.items()}
    prior_seconds = 0.0
    if prior_run:
        prior_run = prior_run.resolve()
        if not prior_run.is_relative_to(build):
            raise StopRun('Prior evidence must be under build')
        prior = json.loads((prior_run / 'summary.json').read_text(encoding='utf-8'))
        log = (prior_run / 'worker.log').read_text(encoding='utf-8')
        if (prior['status'] != 'stopped' or prior.get('reason') != 'Worker failed with exit 1; see worker.log' or
                "KeyError: 'notification'" not in log or prior['artifacts'] != artifacts or
                'prior_elapsed_seconds' in prior):
            raise StopRun('Only the unchanged-artifact configuration failure may be retried once')
        prior_seconds = float(prior['elapsed_seconds'])
        if not math.isfinite(prior_seconds) or not 0 < prior_seconds < 80:
            raise StopRun('Insufficient remaining approved time')
    output.mkdir(parents=True)
    report = {'status': 'stopped', 'approved_seconds': 150, 'started_utc': now(),
              'artifacts': artifacts, 'samples': []}
    if prior_run:
        report['prior_elapsed_seconds'] = prior_seconds
    started = time.monotonic()
    job = process = None
    try:
        high_since = None
        idle_started = time.monotonic()
        while time.monotonic() - idle_started < 30:
            sample = gpu_sample()
            clients = client_types()
            if report['samples'] and sample['uuid'] != report['samples'][0]['uuid']:
                raise StopRun('GPU identity changed')
            report['samples'].append({**sample, 'client_kinds': sorted({c['kind'] for c in clients.values()})})
            if any(c['kind'] == 'compute_or_unknown' for c in clients.values()):
                raise StopRun('Other compute or unidentified GPU client detected')
            high_since = None if sample['utilization'] <= 35 else (high_since or time.monotonic())
            if high_since and time.monotonic() - high_since >= 5:
                raise StopRun('Idle utilization remained above 35%')
            time.sleep(0.5)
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
            high_since = None
            while process.poll() is None:
                if time.monotonic() - started + prior_seconds >= 135:
                    raise StopRun('150-second budget approached')
                sample = gpu_sample()
                if sample['uuid'] != uuid:
                    raise StopRun('GPU identity changed')
                owned_gpu = False
                for pid, client in client_types().items():
                    if job.contains(pid):
                        owned_gpu = True
                    elif client['kind'] == 'compute_or_unknown':
                        raise StopRun('Other compute or unidentified GPU client detected')
                high_since = ((high_since or time.monotonic())
                              if not owned_gpu and sample['utilization'] > 35 else None)
                if high_since and time.monotonic() - high_since >= 5:
                    raise StopRun('Unowned GPU utilization remained above 35%')
                report['samples'].append({**sample, 'owned_gpu': owned_gpu})
                time.sleep(0.5)
            if process.returncode:
                raise StopRun(f'Worker failed with exit {process.returncode}; see worker.log')
        if artifacts != {key: sha256(path) for key, path in paths.items()}:
            raise StopRun('An artifact changed')
        report['comparison'] = compare(output, artifacts)
        report['status'] = 'pass'
    except (OSError, ValueError, KeyError, StopRun, subprocess.SubprocessError, KeyboardInterrupt) as error:
        report['reason'] = str(error) or type(error).__name__
    finally:
        if job:
            job.close()  # Kill only processes assigned to this job.
        if process and process.poll() is None:
            process.kill()
            process.wait(timeout=5)
        report['elapsed_seconds'] = time.monotonic() - started
        save(output / 'summary.json', report)
    print(json.dumps({k: v for k, v in report.items() if k != 'samples'}, indent=2))
    return 0 if report['status'] == 'pass' else 1


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--worker', type=Path)
    parser.add_argument('--output', type=Path)
    parser.add_argument('--baseline', type=Path)
    parser.add_argument('--candidate', type=Path)
    parser.add_argument('--engine', type=Path)
    parser.add_argument('--oracle', type=Path)
    parser.add_argument('--prior-run', type=Path)
    parser.add_argument('--analyze', type=Path, help='recover completed profiles without GPU execution')
    parser.add_argument('--owner-approved', action='store_true')
    args = parser.parse_args()
    if args.analyze:
        if not args.output:
            parser.error('--analyze requires a new --output file')
        return recover_analysis(args.analyze, args.output)
    if args.worker:
        return worker(args.worker.resolve())
    if not args.owner_approved or not all((args.output, args.baseline, args.candidate, args.engine, args.oracle)):
        parser.error('An explicit Owner approval and all artifact paths are required')
    paths = {key: getattr(args, key).resolve() for key in ('baseline', 'candidate', 'engine', 'oracle')}
    return run(args.output, paths, args.prior_run)


if __name__ == '__main__':
    sys.exit(main())
