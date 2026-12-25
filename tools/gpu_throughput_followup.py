#!/usr/bin/env python3
"""Run the approved corrected-helper profiles with a bounded Windows supervisor."""

import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
RESEARCH = ROOT / 'tools/research'
sys.path.insert(0, str(RESEARCH))


def bounded_sample(sample, baseline):
    def checked():
        uuid, name, utilization = sample()
        ceiling = baseline['utilization_percent'] + 10
        if uuid != baseline['gpu_uuid'] or utilization > ceiling:
            raise ValueError(f'GPU identity or idle utilization changed ({utilization}%)')
        return uuid, name, utilization
    return checked


def run_with_deadline(command, log, seconds):
    process = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=log,
                               stderr=subprocess.STDOUT)
    try:
        try:
            return process.wait(timeout=seconds), False
        except subprocess.TimeoutExpired:
            process.kill()
            return process.wait(timeout=5), True
    except BaseException:
        if process.poll() is None:
            process.kill()
            process.wait(timeout=5)
        raise


def supervisor_command(manifest, output):
    return [sys.executable, '-B', str(RESEARCH / 'gpu_throughput_loopback.py'),
            '--manifest', str(manifest), '--output', str(output),
            '--budget-seconds', '110', '--run', '--profiles-only', '--profile-seconds', '6',
            '--baseline-clients', '']


def supervise(manifest, output):
    import gpu_throughput_loopback as loopback
    data = json.loads(manifest.read_text(encoding='utf-8'))
    baseline_path = data['artifacts']['baseline']['path']
    baseline = json.loads(Path(baseline_path).read_text(encoding='utf-8'))
    loopback.gpu_sample = bounded_sample(loopback.gpu_sample, baseline)
    command = supervisor_command(manifest, output)
    command[-1] = baseline_path
    sys.argv = command[2:]
    return loopback.main()


def main():
    if len(sys.argv) == 4 and sys.argv[1] == '--_supervise':
        return supervise(Path(sys.argv[2]), Path(sys.argv[3]))
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--manifest', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--execute', action='store_true')
    parser.add_argument('--authorized-seconds', type=int)
    args = parser.parse_args()
    if os.name != 'nt':
        parser.error('The GPU supervisor requires Windows')
    manifest = args.manifest.resolve(strict=True)
    output = args.output.resolve()
    if not output.is_relative_to(ROOT / 'build') or not output.parent.is_dir():
        parser.error('Output must be under the repository build directory')
    data = json.loads(manifest.read_text(encoding='utf-8'))
    artifacts = data['artifacts']
    for name in ('strict', 'candidate', 'miner', 'oracle', 'baseline', 'watchdog'):
        if name not in artifacts:
            parser.error(f'Missing artifact {name}')
    if Path(artifacts['watchdog']['path']).resolve() != Path(__file__).resolve():
        parser.error('Manifest identifies a different watchdog')
    subprocess.run([sys.executable, '-B', str(RESEARCH / 'gpu_throughput_manifest.py'),
                    'verify', '--repo', str(ROOT), '--manifest', str(manifest)], check=True)
    baseline = json.loads(Path(artifacts['baseline']['path']).read_text(encoding='utf-8'))
    if baseline.get('status') != 'proposal_only' or not baseline.get('client_ids'):
        parser.error('Expected the recorded background proposal')
    if not args.execute:
        print('Prepared only. Execution requires --execute --authorized-seconds 150.')
        return 0
    if args.authorized_seconds != 150:
        parser.error('This profile requires the explicitly agreed 150-second budget')
    log_path = output.with_suffix('.supervisor.log')
    receipt = output.with_suffix('.watchdog.json')
    if output.exists() or log_path.exists() or receipt.exists():
        parser.error('Output or receipts already exist')
    started = time.monotonic()
    with log_path.open('xb') as log:
        code, timed_out = run_with_deadline(
            [sys.executable, '-B', str(Path(__file__).resolve()), '--_supervise',
             str(manifest), str(output)], log, 140)
    result = {'exit_code': code, 'watchdog_timeout': timed_out,
              'elapsed_seconds': time.monotonic() - started,
              'authorized_seconds': 150, 'supervisor_budget_seconds': 110}
    with receipt.open('x', encoding='utf-8') as stream:
        json.dump(result, stream, indent=2)
        stream.write('\n')
    print(json.dumps(result, indent=2))
    return 1 if timed_out else code


if __name__ == '__main__':
    try:
        sys.exit(main())
    except (OSError, ValueError, KeyError, subprocess.SubprocessError) as error:
        print(f'Follow-up stopped: {error}', file=sys.stderr)
        sys.exit(1)
