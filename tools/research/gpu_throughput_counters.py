#!/usr/bin/env python3
"""Prepare or supervise a bounded, offline Nsight Compute comparison."""

import argparse
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import subprocess
import sys
import time

from gpu_throughput_loopback import OwnedJob
from gpu_throughput_manifest import sha256
from gpu_throughput_run import ROOT, StopRun, clients, gpu_sample
from test_cuda_hoohash_digest import HEADER_NONCE6


NCU = Path(r'D:\AI\Apps\nsight-compute-2026.2.1.5\prefix\Library\nsight-compute\2026.2.1\target\windows-desktop-win7-x64\ncu.exe')
BIN_DIR = ROOT / 'build/gpu-throughput-20261223/cuda-contract-msvc'
BINARIES = {'strict': BIN_DIR / 'pepepow-cuda-hoohash-search.exe',
            'candidate': BIN_DIR / 'pepepow-cuda-hoohash-search-exact-lut.exe'}
ORACLE = ROOT / 'build/gpu-throughput-20261223/cuda-search-build/pepepow-hoohash-digest-core-oracle.exe'
EVIDENCE = ROOT / 'docs/VALIDATION_EVIDENCE/G4'
PREVIOUS_PLAN = EVIDENCE / 'gpu-throughput-stage4-profile-proposal-revised-20261224.json'
PREVIOUS_STOP = EVIDENCE / 'gpu-throughput-stage4-preflight-stopped-20261224.json'
PLAN = EVIDENCE / 'gpu-throughput-stage4-profile-proposal-retry-20261224.json'
STOP_RECEIPT = EVIDENCE / 'gpu-throughput-stage4-preflight-retry-stopped-20261224.json'
SASS = EVIDENCE / 'gpu-throughput-stage4-sass-20261224.json'
SECTIONS = ('Occupancy', 'WarpStateStats', 'MemoryWorkloadAnalysis')
NONCES = 4096


def write_new(path, value):
    with path.open('x', encoding='utf-8', newline='\n') as stream:
        json.dump(value, stream, indent=2, sort_keys=True)
        stream.write('\n')


def sample_baseline():
    samples = []
    for index in range(5):
        uuid, name, utilization = gpu_sample()
        samples.append({'gpu_uuid': uuid, 'gpu_name': name,
                        'utilization_percent': utilization, 'client_ids': sorted(clients())})
        if index < 4:
            time.sleep(1)
    first = samples[0]
    if any(s['gpu_uuid'] != first['gpu_uuid'] or s['client_ids'] != first['client_ids']
           for s in samples):
        raise StopRun('GPU identity or client set changed during the five samples')
    return {'gpu_uuid': first['gpu_uuid'], 'gpu_name': first['gpu_name'],
            'client_ids': first['client_ids'],
            'utilization_percent': max(s['utilization_percent'] for s in samples),
            'samples': samples}


def identities():
    sass = json.loads(SASS.read_text(encoding='utf-8'))['variants']
    binaries = {name: sha256(path) for name, path in BINARIES.items()}
    if any(binaries[name] != sass[name]['binary']['sha256'] for name in binaries):
        raise StopRun('Search helper differs from the disassembled binary')
    dependencies = ('gpu_throughput_loopback.py', 'gpu_throughput_manifest.py',
                    'gpu_throughput_run.py')
    return {'script_sha256': sha256(Path(__file__)), 'ncu_sha256': sha256(NCU),
            'oracle_sha256': sha256(ORACLE),
            'dependency_sha256': {name: sha256(Path(__file__).parent / name)
                                  for name in dependencies},
            'header_hex': HEADER_NONCE6.hex(),
            'binary_sha256': binaries, 'sass_sha256': sha256(SASS)}


def prepare():
    if PLAN.exists() or STOP_RECEIPT.exists():
        raise StopRun('This plan already exists or stopped. Choose a new plan path first.')
    baseline = sample_baseline()
    previous = json.loads((ROOT / 'build/gpu-throughput-20261223/followup-current-20261223'
                           / 'background-baseline-v2.json').read_text(encoding='utf-8'))
    previous_plan = json.loads(PREVIOUS_PLAN.read_text(encoding='utf-8'))
    unexpected = set(baseline['client_ids']) - set(previous_plan['baseline']['client_ids']) - {4}
    if unexpected:
        raise StopRun(f'Additional GPU clients appeared during retry preparation: {sorted(unexpected)}')
    baseline['added_since_previous'] = sorted(set(baseline['client_ids']) - set(previous['client_ids']))
    baseline['exited_since_previous'] = sorted(set(previous['client_ids']) - set(baseline['client_ids']))
    baseline['added_since_previous_proposal'] = sorted(
        set(baseline['client_ids']) - set(previous_plan['baseline']['client_ids']))
    baseline['exited_since_previous_proposal'] = sorted(
        set(previous_plan['baseline']['client_ids']) - set(baseline['client_ids']))
    idle_limit = previous['utilization_percent'] + 10
    plan = {'status': 'proposal_only', 'captured_utc': datetime.now(timezone.utc).isoformat(),
            'identities': identities(), 'baseline': baseline, 'maximum_seconds': 150,
            'supersedes_sha256': sha256(PREVIOUS_PLAN),
            'previous_stop_sha256': sha256(PREVIOUS_STOP),
            'idle_utilization_limit_percent': idle_limit,
            'idle_limit_met_at_capture': baseline['utilization_percent'] <= idle_limit,
            'nonce_count': NONCES, 'sections': list(SECTIONS), 'clock_control': 'none',
            'cache_control': 'none', 'kernel': 'calculateDigests', 'launches_per_variant': 1}
    write_new(PLAN, plan)
    print(json.dumps({'plan': str(PLAN), 'sha256': sha256(PLAN),
                      'clients': len(baseline['client_ids']),
                      'added_since_previous': baseline['added_since_previous'],
                      'utilization_max': baseline['utilization_percent']}, indent=2))


def environment(output):
    env = os.environ.copy()
    env['HOME'] = str(output / 'home')
    return env


def profile_command(binary, name, output):
    command = [str(NCU), '--target-processes', 'application-only',
               '--clock-control', 'none', '--cache-control', 'none',
               '--kernel-name', 'regex:.*calculateDigests.*', '--launch-count', '1',
               '--export', str(output / name), '--page', 'raw', '--csv']
    for section in SECTIONS:
        command.extend(['--section', section])
    command.extend([str(binary), '--header-hex', HEADER_NONCE6.hex(),
                    '--nonce-start', '0', '--nonce-count', str(NONCES),
                    '--target-hex', '00' * 32, '--batch-size', '256',
                    '--timeout-ms', '30000', '--cpu-oracle', str(ORACLE),
                    '--cancel-file', str(output / 'cancel')])
    return command


def profile_result(stdout):
    results = []
    for line in stdout.splitlines():
        try:
            value = json.loads(line)
        except json.JSONDecodeError:
            continue
        if isinstance(value, dict) and value.get('engine') == 'cuda_hoohash_v110_bounded_search':
            results.append(value)
    if len(results) != 1:
        raise StopRun('Expected one bounded-search response from Nsight')
    result = results[0]
    if (result.get('schema_version') != 1 or result.get('status') != 'ok' or
            result.get('search_status') != 'exhausted' or result.get('error') is not None or
            result.get('nonce_start') != 0 or result.get('nonce_count') != NONCES or
            result.get('processed_count') != NONCES or result.get('next_nonce') != NONCES or
            result.get('target_encoding') != 'little_endian_uint256' or
            result.get('cpu_recheck') != 'pinned_core_full_digest_and_target' or
            result.get('candidates') != []):
        raise StopRun('Profiled search did not exhaust the requested zero-target range')
    return {key: result[key] for key in ('nonce_start', 'nonce_count', 'processed_count',
                                        'next_nonce', 'search_status', 'candidates')}


def worker(output):
    if sys.stdin.readline().strip() != 'GO':
        return 1
    state = output / 'state.json'

    def set_state(phase, name):
        temporary = output / 'state.tmp'
        temporary.write_text(json.dumps({'phase': phase, 'name': name}), encoding='utf-8')
        temporary.replace(state)

    results = []
    for name, binary in BINARIES.items():
        set_state('active', name)
        command = profile_command(binary, name, output)
        with (output / (name + '.log')).open('xb') as log:
            completed = subprocess.run(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                       stderr=log, text=True, env=environment(output), check=True)
            log.write(completed.stdout.encode('utf-8'))
        results.append(profile_result(completed.stdout))
        set_state('idle', name)
        time.sleep(3)
    if results[0] != results[1]:
        raise StopRun('Profiled search outcomes differ')
    for name in BINARIES:
        if not (output / (name + '.ncu-rep')).is_file():
            raise StopRun(f'Missing Nsight report for {name}')
    return 0


def execute(plan_sha256, seconds, output):
    if STOP_RECEIPT.exists():
        raise StopRun('This single-use plan stopped at preflight. A new plan is required.')
    if seconds != 150 or sha256(PLAN) != plan_sha256:
        raise StopRun('The approved plan hash and 150-second budget are required')
    plan = json.loads(PLAN.read_text(encoding='utf-8'))
    if plan['identities'] != identities() or plan['maximum_seconds'] != seconds:
        raise StopRun('A planned artifact changed')
    output = output.resolve()
    if not output.is_relative_to((ROOT / 'build').resolve()):
        raise StopRun('Output must be under the repository build directory')
    if output.exists():
        raise StopRun('Output already exists')
    claim = PLAN.with_name(PLAN.stem + '-execution-claim.json')
    if claim.exists():
        raise StopRun('This plan has already been claimed')
    write_new(claim, {'status': 'claimed', 'plan_sha256': plan_sha256,
                      'claimed_utc': datetime.now(timezone.utc).isoformat(),
                      'budget_seconds': seconds, 'output': str(output.relative_to(ROOT))})
    output.mkdir(parents=True, exist_ok=False)
    (output / 'home').mkdir()
    started = time.monotonic()
    report = {'status': 'stopped', 'plan_sha256': plan_sha256, 'budget_seconds': seconds}
    job = None
    process = None
    try:
        query = subprocess.run([str(NCU), '--devices', '0', '--query-metrics'],
                               env=environment(output), capture_output=True, text=True, timeout=15)
        if query.returncode or '==ERROR==' in query.stdout + query.stderr:
            raise StopRun('Nsight counter query failed: ' + (query.stdout + query.stderr)[-500:])
        approved = set(plan['baseline']['client_ids'])
        uuid = plan['baseline']['gpu_uuid']
        limit = plan['idle_utilization_limit_percent']
        fresh = sample_baseline()
        if (fresh['gpu_uuid'] != uuid or set(fresh['client_ids']) - approved or
                fresh['utilization_percent'] > limit):
            raise StopRun('GPU baseline changed since plan approval')
        report['preflight'] = fresh
        job = OwnedJob()
        with (output / 'worker.log').open('xb') as log:
            process = subprocess.Popen([sys.executable, '-B', str(Path(__file__).resolve()),
                                        '--worker', str(output)], stdin=subprocess.PIPE,
                                       stdout=log, stderr=subprocess.STDOUT, text=True)
            job.assign(process)
            process.stdin.write('GO\n')
            process.stdin.close()
            idle_since = None
            while process.poll() is None:
                if time.monotonic() - started >= seconds - 10:
                    raise StopRun('GPU budget exhausted')
                for pid in clients() - approved:
                    if not job.contains(pid) and pid in clients():
                        raise StopRun(f'New GPU client outside the owned job: {pid}')
                try:
                    state = json.loads((output / 'state.json').read_text(encoding='utf-8'))
                except (OSError, json.JSONDecodeError):
                    state = {}
                idle_name = state.get('name') if state.get('phase') == 'idle' else None
                if idle_name != (idle_since[0] if idle_since else None):
                    idle_since = (idle_name, time.monotonic()) if idle_name else None
                if idle_since and time.monotonic() - idle_since[1] >= 1.5:
                    current_uuid, _, utilization = gpu_sample()
                    if current_uuid != uuid or utilization > limit:
                        raise StopRun('Idle GPU identity or utilization changed')
                time.sleep(0.3)
            if process.returncode:
                raise StopRun(f'Worker exited {process.returncode}; see worker.log')
        if plan['identities'] != identities():
            raise StopRun('An artifact changed during profiling')
        report['status'] = 'pass'
    except (Exception, KeyboardInterrupt) as error:
        report['reason'] = str(error) or type(error).__name__
        if job:
            job.stop()
    finally:
        if job:
            job.close()
        if process is not None and process.poll() is None:
            process.kill()
            process.wait(timeout=5)
        report['elapsed_seconds'] = time.monotonic() - started
        write_new(output / 'supervision.json', report)
    print(json.dumps(report, indent=2))
    return 0 if report['status'] == 'pass' else 1


def main():
    if len(sys.argv) == 3 and sys.argv[1] == '--worker':
        return worker(Path(sys.argv[2]))
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest='action', required=True)
    sub.add_parser('prepare')
    run = sub.add_parser('run')
    run.add_argument('--plan-sha256', required=True)
    run.add_argument('--authorized-seconds', type=int, required=True)
    run.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    if args.action == 'prepare':
        prepare()
        return 0
    return execute(args.plan_sha256, args.authorized_seconds, args.output)


if __name__ == '__main__':
    try:
        sys.exit(main())
    except (StopRun, OSError, subprocess.SubprocessError, ValueError) as error:
        print(error, file=sys.stderr)
        sys.exit(1)
