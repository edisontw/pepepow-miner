#!/usr/bin/env python3
"""Run one bounded, offline Stage 8 comparison after Owner approval."""

import argparse
import csv
import json
import os
from pathlib import Path
import shutil
import statistics
import subprocess
import sys
import time

from gpu_stage41_profile import client_types, now, save
from gpu_throughput_loopback import OwnedJob
from gpu_throughput_manifest import sha256
from gpu_throughput_run import ROOT, StopRun, nvidia_query
from test_cuda_hoohash_digest import (HEADER_NONCE6, oracle_digests, read_transcript,
                                      validate_success)

BUILD = ROOT / 'build/stage8-20261225/cuda-128-release'
ORACLE = BUILD / 'pepepow-hoohash-digest-core-oracle.exe'
MINER = ROOT / 'build/gpu-throughput-20261223/miner-build/pepepow-live-miner.exe'
STAGES = {name: BUILD / ('pepepow-cuda-hoohash-digest-' + suffix + '.exe') for name, suffix in
          (('strict', 'stage'), ('lut', 'stage-exact-lut'), ('outline', 'stage8-outline'))}
SEARCH = {name: BUILD / ('pepepow-cuda-hoohash-search' + suffix + '.exe') for name, suffix in
          (('strict', ''), ('lut', '-exact-lut'), ('outline', '-stage8-outline'))}


def gpu_sample():
    rows = list(csv.reader([nvidia_query('--query-gpu=uuid,name,utilization.gpu,temperature.gpu')]))
    if len(rows) != 1 or len(rows[0]) != 4 or 'RTX 3060' not in rows[0][1]:
        raise StopRun('Unexpected GPU identity or telemetry')
    uuid, name, util, temp = (v.strip() for v in rows[0])
    return {'uuid': uuid, 'name': name, 'utilization': int(util), 'temperature_c': int(temp)}


def identities():
    paths = {'oracle': ORACLE, 'miner': MINER, **{'stage_' + k: v for k, v in STAGES.items()},
             **{'search_' + k: v for k, v in SEARCH.items()},
             'source': ROOT / 'tools/gpu/cuda_hoohash_digest_stage.cu',
             'reduction': ROOT / 'tools/gpu/cuda_openlibm_trig_diagnostic.cuh',
             'runner': Path(__file__)}
    return {name: sha256(path) for name, path in paths.items()}


def phase(output, name, command, env=None):
    (output / 'phase.txt').write_text('active', encoding='ascii')
    with (output / (name + '.log')).open('x', encoding='utf-8') as log:
        subprocess.run(command, env=env, stdin=subprocess.DEVNULL, stdout=log,
                       stderr=subprocess.STDOUT, check=True)


def worker(output, resume=None, profile_from=None):
    if sys.stdin.readline().strip() != 'GO':
        return 1
    if profile_from:
        for name in ('kernel-samples.json', 'miner-0-strict.json', 'miner-0-lut.json'):
            shutil.copyfile(profile_from / name, output / name)
        return miner_profiles(output, {('0', 'strict'), ('0', 'lut')})
    completed = set()
    if resume:
        for threads in (64, 128, 256):
            path = resume / f'parity-{threads}/full-digest-report.json'
            if path.exists():
                report = json.loads(path.read_text(encoding='utf-8'))
                if report['full_digest_parity_passed'] and sum(
                        c['complete_digests_compared'] for c in report['cases']) >= 10000:
                    completed.add(threads)
    for threads in (64, 128, 256):
        if threads in completed:
            continue
        env = os.environ.copy()
        env['PEPEPOW_STAGE8_DIGEST_THREADS'] = str(threads)
        env['PEPEPOW_CUDA_REQUIRE_DEVICE'] = '1'
        env.pop('PEPEPOW_CUDA_ALLOW_NO_DEVICE_SKIP', None)
        folder = output / f'parity-{threads}'
        phase(output, f'parity-{threads}', [sys.executable, '-B',
              str(ROOT / 'tests/test_cuda_hoohash_digest.py'), '--oracle', str(ORACLE),
              '--device-stage', str(STAGES['outline']), '--fp64-lut', '--batch-start', '0',
              '--batch-count', '10000', '--batch-template-count', '4', '--evidence-dir', str(folder)], env)
        report = json.loads((folder / 'full-digest-report.json').read_text(encoding='utf-8'))
        if not report['full_digest_parity_passed'] or sum(
                c['complete_digests_compared'] for c in report['cases']) < 10000:
            raise StopRun('Candidate full-digest validation did not complete')
    expected = b''.join(oracle_digests(str(ORACLE), HEADER_NONCE6, 0, 2500, output / 'bench-oracle.bin'))
    samples = []
    for pair in range(2):
        order = ('strict', 'lut', 'outline') if pair == 0 else ('outline', 'lut', 'strict')
        for name in order:
            (output / 'phase.txt').write_text('active', encoding='ascii')
            path = output / f'kernel-{pair}-{name}.bin'
            result = subprocess.run([str(STAGES[name]), '--header-hex', HEADER_NONCE6.hex(),
                '--nonce-start', '0', '--nonce-count', '2500', '--output', str(path)],
                capture_output=True, text=True, check=True, timeout=45)
            payload = validate_success(result, 0, 2500, name != 'strict')
            if b''.join(read_transcript(path, 2500)) != expected:
                raise StopRun(f'Kernel benchmark digest mismatch: {name}')
            ms = payload['kernel_event_intervals_ms']['digest_calculation']
            samples.append({'pair': pair, 'variant': name, 'digest_ms': ms,
                            'digest_hps': 2500000 / ms, 'pipeline_ms': payload['gpu_pipeline_ms'],
                            'pipeline_hps': payload['gpu_pipeline_digests_per_second'],
                            'resources': payload['kernel_resources']['calculateDigests']})
    save(output / 'kernel-samples.json', samples)
    return miner_profiles(output, set())


def miner_profiles(output, completed):
    env = os.environ.copy()
    env['PEPEPOW_STAGE8_DIGEST_THREADS'] = '128'
    for pair in range(2):
        order = ('strict', 'lut', 'outline') if pair == 0 else ('outline', 'lut', 'strict')
        for name in order:
            if (str(pair), name) in completed:
                continue
            phase(output, f'miner-{pair}-{name}', [sys.executable, '-B',
                  str(ROOT / 'tools/profile_loopback_mining.py'), '--miner', str(MINER),
                  '--device', 'cuda', '--seconds', '2', '--threads', '1', '--nonce-count', '512',
                  '--cuda-batch-size', '128', '--cuda-engine-mode', 'persistent',
                  '--cuda-engine', str(SEARCH[name]), '--cpu-oracle', str(ORACLE),
                  '--output', str(output / f'miner-{pair}-{name}.json')], env)
    return 0


def compare(output):
    kernels = json.loads((output / 'kernel-samples.json').read_text(encoding='utf-8'))
    miners = []
    for pair in range(2):
        for name in SEARCH:
            data = json.loads((output / f'miner-{pair}-{name}.json').read_text(encoding='utf-8'))
            miners.append({'pair': pair, 'variant': name, **data['summary']})
    gains = {}
    for metric, rows in (('digest_hps', kernels), ('whole_session_hashrate_hps', miners)):
        paired = []
        for pair in range(2):
            values = {r['variant']: r[metric] for r in rows if r['pair'] == pair}
            paired.append(100 * (values['outline'] / values['strict'] - 1))
        gains[metric] = {'paired_percent': paired, 'median_percent': statistics.median(paired)}
    return {'kernel_samples': kernels, 'miner_samples': miners, 'outline_vs_strict': gains}


def run(output, resume=None, profile_from=None):
    output = output.resolve()
    if not output.is_relative_to((ROOT / 'build').resolve()) or output.exists():
        raise StopRun('Use a new output directory under build')
    output.mkdir(parents=True)
    report = {'status': 'stopped', 'approved_seconds': 150, 'started_utc': now(), 'samples': []}
    started = time.monotonic()
    job = process = None
    try:
        report['artifacts'] = identities()
        budget = 140
        if resume:
            resume = resume.resolve()
            if not resume.is_relative_to((ROOT / 'build').resolve()):
                raise StopRun('Resume evidence must be under build')
            prior = json.loads((resume / 'summary.json').read_text(encoding='utf-8'))
            if (prior['status'] != 'stopped' or 'prior_elapsed_seconds' in prior or
                    prior.get('reason') != 'Other compute or unidentified GPU client detected'):
                raise StopRun('Only one continuation of an interrupted run is permitted')
            if any(prior['artifacts'].get(k) != v for k, v in report['artifacts'].items() if k != 'runner'):
                raise StopRun('A prior artifact changed')
            report['prior_elapsed_seconds'] = prior['elapsed_seconds']
            budget = min(105, int(145 - prior['elapsed_seconds']))
        if profile_from:
            profile_from = profile_from.resolve()
            if not profile_from.is_relative_to((ROOT / 'build').resolve()):
                raise StopRun('Profile evidence must be under build')
            prior = json.loads((profile_from / 'summary.json').read_text(encoding='utf-8'))
            archive = ROOT / ('build/stage8-20261225/archive-before-id-fix/'
                              'pepepow-cuda-hoohash-search-stage8-outline.exe')
            if (prior['status'] != 'stopped' or prior.get('reason') != 'Worker failed with exit 1' or
                    'prior_elapsed_seconds' not in prior or 'reused_evidence_sha256' in prior or
                    sha256(archive) != prior['artifacts']['search_outline']):
                raise StopRun('The failed profile or original helper identity does not match')
            if any(prior['artifacts'].get(k) != v for k, v in report['artifacts'].items()
                   if k not in ('runner', 'search_outline', 'oracle')):
                raise StopRun('A prior comparison artifact changed')
            if prior['artifacts']['oracle'] != report['artifacts']['oracle']:
                # The CMake regeneration can relink the oracle. Verify the
                # complete benchmark stream before reusing earlier measurements.
                oracle_digests(str(ORACLE), HEADER_NONCE6, 0, 2500, output / 'oracle-recheck.bin')
                if (output / 'oracle-recheck.bin').read_bytes() != (profile_from / 'bench-oracle.bin').read_bytes():
                    raise StopRun('Rebuilt oracle differs from the prior benchmark stream')
                report['rebuilt_oracle_matches_prior_benchmark'] = True
            report['prior_elapsed_seconds'] = prior['elapsed_seconds'] + prior['prior_elapsed_seconds']
            report['reused_evidence_sha256'] = {name: sha256(profile_from / name) for name in
                ('kernel-samples.json', 'miner-0-strict.json', 'miner-0-lut.json')}
            budget = min(65, int(145 - report['prior_elapsed_seconds']))
        if budget < 35:
            raise StopRun('Insufficient remaining budget for the 30-second idle check')
        high_since = None
        for _ in range(30):
            if time.monotonic() - started >= budget:
                raise StopRun('Time budget reached')
            sample = gpu_sample()
            clients = client_types()
            report['samples'].append({**sample, 'client_kinds': sorted({c['kind'] for c in clients.values()})})
            if any(c['kind'] == 'compute_or_unknown' for c in clients.values()):
                raise StopRun('Other compute or unidentified GPU client detected')
            if sample['uuid'] != report['samples'][0]['uuid']:
                raise StopRun('GPU identity changed')
            high_since = None if sample['utilization'] <= 35 else (high_since or time.monotonic())
            if high_since and time.monotonic() - high_since >= 5:
                raise StopRun('Idle utilization remained above 35%')
            time.sleep(1)
        report['idle_average_percent'] = statistics.mean(s['utilization'] for s in report['samples'])
        if report['idle_average_percent'] > 20:
            raise StopRun('30-second idle average exceeds 20%')
        job = OwnedJob()
        with (output / 'worker.log').open('x', encoding='utf-8') as log:
            command = [sys.executable, '-B', str(Path(__file__).resolve()), '--worker', str(output)]
            if resume:
                command += ['--resume-from', str(resume)]
            if profile_from:
                command += ['--profile-from', str(profile_from)]
            process = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=log,
                stderr=subprocess.STDOUT, text=True)
            job.assign(process)
            process.stdin.write('GO\n')
            process.stdin.close()
            high_since = None
            while process.poll() is None:
                if time.monotonic() - started >= budget:
                    raise StopRun('150-second budget approached')
                sample = gpu_sample()
                if sample['uuid'] != report['samples'][0]['uuid']:
                    raise StopRun('GPU identity changed')
                owned_gpu = False
                for pid, client in client_types().items():
                    owned = job.contains(pid)
                    owned_gpu |= owned
                    if not owned and client['kind'] == 'compute_or_unknown':
                        report['interfering_client'] = {'pid': pid, **client}
                        raise StopRun('Other compute or unidentified GPU client detected')
                high_since = ((high_since or time.monotonic())
                              if not owned_gpu and sample['utilization'] > 35 else None)
                if high_since and time.monotonic() - high_since >= 5:
                    raise StopRun('Unowned GPU utilization remained above 35%')
                report['samples'].append(sample)
                time.sleep(0.5)
            if process.returncode:
                raise StopRun(f'Worker failed with exit {process.returncode}')
        if report['artifacts'] != identities():
            raise StopRun('Artifact identity changed')
        report['comparison'] = compare(output)
        report['status'] = 'pass'
    except (OSError, ValueError, KeyError, StopRun, subprocess.SubprocessError, KeyboardInterrupt) as error:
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
    print(json.dumps({k: v for k, v in report.items() if k not in ('samples', 'comparison')}, indent=2))
    return 0 if report['status'] == 'pass' else 1


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument('--output', type=Path)
    group.add_argument('--worker', type=Path)
    parser.add_argument('--owner-approved', action='store_true')
    parser.add_argument('--resume-from', type=Path)
    parser.add_argument('--profile-from', type=Path)
    args = parser.parse_args()
    if args.output and not args.owner_approved:
        parser.error('An explicit Owner approval is required')
    if args.resume_from and args.profile_from:
        parser.error('Choose one continuation mode')
    sys.exit(worker(args.worker, args.resume_from, args.profile_from) if args.worker else
             run(args.output, args.resume_from, args.profile_from))
