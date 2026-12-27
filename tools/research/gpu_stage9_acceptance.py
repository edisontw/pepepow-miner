"""Run one Owner-approved, supervised Windows loopback acceptance window."""

import argparse
import csv
import json
import math
import os
from pathlib import Path
import statistics
import subprocess
import sys
import time

from gpu_stage41_profile import now, save
from gpu_client_attribution import (ClientHistory, ObservationError, complete_identity,
                                    high_too_long, observe, same_identity, sustained_high)
from gpu_throughput_loopback import OwnedJob
from gpu_throughput_manifest import sha256
from gpu_throughput_run import ROOT, StopRun, nvidia_query
from gpu_session_wait_long import distribution, positive

VARIANTS = {'poll256': ('production', 'strict', 'poll', 256),
            'event256': ('production', 'strict', 'event', 256),
            'research256': ('research', 'batch', 'event', 256),
            'event512': ('research', 'batch', 'event', 512),
            'event1024': ('research', 'batch', 'event', 1024)}
PAIRS = (('poll256', 'event256'), ('event256', 'event512'), ('event256', 'event1024'))
FOCUSED_PAIRS = (('research256', 'event512'), ('research256', 'event1024'))
LIMIT = 600
FOCUSED_LIMIT = 450


def schedule(focused=False):
    yield ('probe', 'probe', None, None) if focused else ('parity', 'parity', None, None)
    for comparison, pair in enumerate(FOCUSED_PAIRS if focused else PAIRS):
        for repeat in range(2):
            for variant in (pair if repeat == 0 else reversed(pair)):
                yield 'profile', f'pair-{comparison}-{repeat}-{variant}', variant, 10
    for variant in (('event512', 'event1024') if focused else ('poll256', 'event256')):
        yield 'profile', f'stability-{variant}', variant, 60
    for variant in (('research256', 'event512', 'event1024') if focused else
                    ('poll256', 'event256', 'event512', 'event1024')):
        yield 'burst', f'burst-{variant}', variant, None


def telemetry():
    raw = nvidia_query('--query-gpu=uuid,name,utilization.gpu,temperature.gpu,power.draw,memory.used')
    rows = list(csv.reader([raw]))
    if len(rows) != 1 or len(rows[0]) != 6 or 'RTX 3060' not in rows[0][1]:
        raise StopRun('Unexpected GPU identity or telemetry')
    uuid, name, utilization, temperature, power, memory = (v.strip() for v in rows[0])
    return {'uuid': uuid, 'name': name, 'utilization': int(utilization),
            'temperature_c': int(temperature), 'power_w': float(power) if power != 'N/A' else None,
            'memory_mib': int(memory)}


def worker(output):
    if sys.stdin.readline().strip() != 'GO':
        return 1
    config = json.loads((output / 'config.json').read_text(encoding='utf-8'))
    for kind, name, variant, seconds in schedule(config.get('_focused', False)):
        if kind in ('parity', 'probe'):
            script = 'stage9_persistent_probe.py' if kind == 'probe' else 'stage9_batch_parity.py'
            command = [sys.executable, '-B', str(ROOT / 'tools/research' / script),
                       '--engine', config['batch'], '--oracle', config['oracle'], '--output',
                       str(output / kind), '--owner-approved']
        else:
            miner, engine, wait, batch = VARIANTS[variant]
            if kind == 'profile':
                command = [sys.executable, '-B', str(ROOT / 'tools/profile_loopback_mining.py'),
                           '--miner', config[miner], '--device', 'cuda', '--seconds', str(seconds),
                           '--threads', '1', '--nonce-count', '1024', '--cuda-batch-size', str(batch),
                           '--cuda-engine-mode', 'persistent', '--cuda-engine', config[engine],
                           '--cpu-oracle', config['oracle'], '--socket-wait', wait, '--reject-submissions']
                if batch > 256:
                    command.append('--stage9-batch-research')
            else:
                command = [sys.executable, '-B', str(ROOT / 'tools/research/session_job_latency.py'),
                           '--miner', config[miner], '--device', 'cuda', '--batch', str(batch),
                           '--updates', '30', '--burst-size', '3', '--interval-ms', '10',
                           '--burst-gap-ms', '1', '--engine', config[engine], '--oracle', config['oracle'],
                           '--socket-wait', wait, '--owner-approved']
                if batch > 256:
                    command.append('--stage9-batch-research')
            command += ['--output', str(output / (name + '.json'))]
        with (output / (name + '.log')).open('x', encoding='utf-8') as log:
            subprocess.run(command, stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT, check=True)
        time.sleep(2)
    return 0


def compare(output, artifacts, focused=False):
    if focused:
        parity = json.loads((output / 'probe/summary.json').read_text(encoding='utf-8'))
        if (parity['status'] != 'pass' or parity['engine_sha256'] != artifacts['batch'] or
                parity['oracle_sha256'] != artifacts['oracle'] or
                [c['batch'] for c in parity['cases']] != [512, 1024]):
            raise StopRun('Persistent probe identity or result mismatch')
    else:
        parity = json.loads((output / 'parity/summary.json').read_text(encoding='utf-8'))
        if parity['status'] != 'pass' or parity['full_digests_per_batch'] != 10000:
            raise StopRun('Full digest parity did not pass')
    profiles, bursts = {}, {}
    fixture = head = None
    for kind, name, variant, seconds in schedule(focused):
        if kind in ('parity', 'probe'):
            continue
        data = json.loads((output / (name + '.json')).read_text(encoding='utf-8'))
        miner, engine, wait, batch = VARIANTS[variant]
        if kind == 'profile':
            if (data['device'] != 'cuda' or data['cuda_engine_mode'] != 'persistent' or
                    data['miner_sha256'] != artifacts[miner] or data['cuda_engine_sha256'] != artifacts[engine] or
                    data['cpu_oracle_sha256'] != artifacts['oracle'] or data['cuda_batch_size'] != batch or
                    data['socket_wait'] != wait or data['nonce_count_per_search'] != 1024 or
                    data['requested_profile_seconds'] != seconds or data['process_exit_code'] != 130 or
                    data['summary']['stop_reason'] != 'stop_file'):
                raise StopRun(f'Profile identity or configuration mismatch: {name}')
            fixture = fixture or data['fixture_sha256']
            head = head or data['source_head']
            if fixture != data['fixture_sha256'] or head != data['source_head']:
                raise StopRun('Profile source or fixture changed')
            summary = data['summary']
            if any(summary[k] != 0 for k in ('stale_candidates', 'invalid', 'pool_errors', 'rejected')):
                raise StopRun('Profile reported invalid or stale work')
            active, whole = (positive(summary[k]) for k in ('average_active_search_rate_hps', 'whole_session_hashrate_hps'))
            if not active or not whole or not math.isclose(whole, positive(summary['hashes']) /
                                                            positive(summary['elapsed_seconds']), rel_tol=1e-6):
                raise StopRun('Invalid throughput')
            profiles[name] = {'active_hps': active, 'whole_hps': whole,
                              'timings': {k: data['timing_distributions'].get(k) for k in
                                          ('worker_execution_us', 'worker_socket_poll_wait_us',
                                           'persistent_cuda_request.gpu_kernel_cuda_event_us')},
                              'sha256': sha256(output / (name + '.json'))}
        else:
            if (data['status'] != 'pass' or data['device'] != 'cuda' or data['cuda_batch_size'] != batch or
                    data['miner_sha256'] != artifacts[miner] or data['engine_sha256'] != artifacts[engine] or
                    data['oracle_sha256'] != artifacts['oracle'] or len(data['updates']) != 30 or
                    data['notifications_sent'] != 91):
                raise StopRun(f'Burst identity or configuration mismatch: {name}')
            bursts[variant] = {k: distribution([u[k] for u in data['updates']]) for k in
                               ('cancel_observed_ms', 'replacement_started_ms', 'last_notify_to_restart_ms')}
            bursts[variant]['stop_to_exit_ms'] = positive(data['stop_to_exit_ms'])
    gains = {}
    for index, pair in enumerate(FOCUSED_PAIRS if focused else PAIRS):
        gains['/'.join(pair)] = {}
        for metric in ('active_hps', 'whole_hps'):
            values = [100 * (profiles[f'pair-{index}-{r}-{pair[1]}'][metric] /
                             profiles[f'pair-{index}-{r}-{pair[0]}'][metric] - 1) for r in range(2)]
            gains['/'.join(pair)][metric] = {'paired_percent': values, 'median_percent': statistics.median(values),
                                           'paired_stddev_percent': statistics.pstdev(values)}
    return {'parity': parity, 'profiles': profiles, 'gains': gains, 'bursts': bursts,
            'fixture_sha256': fixture, 'source_head': head}


def run(output, paths, focused=False, runner_script=None, compare_fn=None):
    output = output.resolve()
    build = (ROOT / 'build').resolve()
    if not output.is_relative_to(build) or output.exists() or any(
            not p.is_relative_to(build) or not p.is_file() for p in paths.values()):
        raise StopRun('Use new output and existing binaries under build')
    runner_script = runner_script or Path(__file__).resolve()
    paths.update(profiler=ROOT / 'tools/profile_loopback_mining.py',
                 parity=ROOT / 'tools/research/stage9_batch_parity.py',
                 latency=ROOT / 'tools/research/session_job_latency.py', runner=runner_script)
    if compare_fn:
        paths.update(persistent_parity=ROOT / 'tools/research/stage10_persistent_parity.py',
                     supervisor=Path(__file__).resolve(),
                     cuda_source=ROOT / 'tools/gpu/cuda_hoohash_digest_stage.cu',
                     cuda_build=ROOT / 'tools/gpu/CMakeLists.txt',
                     adapter_source=ROOT / 'include/pepepow/cuda_persistent_search_engine.hpp',
                     batch_policy=ROOT / 'include/pepepow/cuda_batch_policy.hpp')
    if focused:
        prior = ROOT / 'docs/VALIDATION_EVIDENCE/G4/stage9-batch-acceptance-20261226.json'
        previous = json.loads(prior.read_text(encoding='utf-8'))
        if (previous['status'] != 'stopped_after_partial_results' or
                previous['parity']['status'] != 'pass' or
                previous['parity']['full_digests_per_batch'] != 10000):
            raise StopRun('Prior one-shot parity evidence is missing')
        paths.update(probe=ROOT / 'tools/research/stage9_persistent_probe.py', prior_evidence=prior)
    artifacts = {key: sha256(path) for key, path in paths.items()}
    output.mkdir(parents=True)
    limit = FOCUSED_LIMIT if focused else LIMIT
    report = {'status': 'stopped', 'approved_seconds': limit, 'focused': focused,
              'started_utc': now(), 'artifacts': artifacts, 'samples': []}
    started = time.monotonic()
    job = process = None
    history = ClientHistory()
    identities = {}

    def observed_clients():
        try:
            observation = observe()
        except ObservationError as error:
            report['stop_observation'] = error.evidence
            raise StopRun(str(error)) from error
        history.record(observation)
        for pid, client in observation['clients'].items():
            previous = identities.get(pid)
            if (not complete_identity(client) or client.get('identity_status') != 'present' or
                    (previous is not None and not same_identity(previous, client))):
                report['stop_observation'] = observation
                raise StopRun('Incomplete, conflicting or reused GPU client identity')
            identities[pid] = client
        return observation

    signal = output / 'safety-stop'
    try:
        high = None
        while time.monotonic() - started < 30:
            sample = telemetry()
            observation = observed_clients()
            clients = observation['clients']
            if report['samples'] and sample['uuid'] != report['samples'][0]['uuid']:
                raise StopRun('GPU identity changed')
            report['samples'].append({**sample, 'client_kinds': sorted({c['kind'] for c in clients.values()})})
            # This query reports compute clients. No non-owned client is authorized
            # by a desktop name or by an audit-only classification.
            if clients:
                report['stop_clients'] = clients
                report['stop_observation'] = observation
                raise StopRun('Other compute or unidentified GPU client detected')
            if sample['temperature_c'] >= 85:
                raise StopRun('GPU temperature reached 85 C')
            high = sustained_high(high, sample['utilization'], time.monotonic())
            if high_too_long(high, time.monotonic()):
                raise StopRun('Idle utilization remained above 35%')
            time.sleep(.5)
        report['idle_average_percent'] = statistics.mean(s['utilization'] for s in report['samples'])
        if report['idle_average_percent'] > 20:
            raise StopRun('30-second idle average exceeds 20%')
        uuid = report['samples'][0]['uuid']
        save(output / 'config.json', {**{key: str(path) for key, path in paths.items()}, '_focused': focused})
        job = OwnedJob()
        env = os.environ.copy()
        env['PEPEPOW_STAGE9_STOP_SIGNAL'] = str(signal)
        with (output / 'worker.log').open('x', encoding='utf-8') as log:
            process = subprocess.Popen([sys.executable, '-B', str(runner_script), '--worker', str(output)],
                                       stdin=subprocess.PIPE, stdout=log, stderr=subprocess.STDOUT, text=True, env=env)
            job.assign(process)
            process.stdin.write('GO\n')
            process.stdin.close()
            high = None
            while process.poll() is None:
                if time.monotonic() - started >= limit - 20:
                    raise StopRun('Approved time budget approaching; stopping owned work')
                if signal.exists():
                    raise StopRun('Safety event: ' + signal.read_text(encoding='utf-8'))
                sample = telemetry()
                record = {**sample, 'owned_gpu': None, 'unowned_utilization': None}
                report['samples'].append(record)
                if sample['uuid'] != uuid or sample['temperature_c'] >= 85:
                    raise StopRun('GPU identity or temperature safety limit')
                owned = False
                observation = observed_clients()
                clients = observation['clients']
                for pid, client in clients.items():
                    try:
                        is_owned = job.contains_identity(pid, client)
                    except OSError:
                        report['stop_observation'] = observation
                        raise
                    if is_owned:
                        owned = True
                    else:
                        report['stop_clients'] = clients
                        report['stop_observation'] = observation
                        raise StopRun('Other compute or unidentified GPU client detected')
                # Global utilization cannot be attributed while owned work is active.
                # Every reported client is still checked independently above.
                high = (None if owned else
                        sustained_high(high, sample['utilization'], time.monotonic()))
                if high_too_long(high, time.monotonic()):
                    raise StopRun('GPU utilization remained above 35% without a verified owned client')
                record.update(owned_gpu=owned,
                              unowned_utilization=None)
                time.sleep(.5)
            if process.returncode:
                raise StopRun('Worker failed; see worker.log and phase logs')
        if artifacts != {key: sha256(path) for key, path in paths.items()}:
            raise StopRun('Artifact changed during measurement')
        report['comparison'] = (compare_fn or compare)(output, artifacts, focused)
        report['status'] = 'pass'
    except (OSError, ValueError, KeyError, StopRun, subprocess.SubprocessError, KeyboardInterrupt) as error:
        report['reason'] = str(error) or type(error).__name__
    finally:
        report['client_history'] = history.events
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
    for key in ('production', 'research', 'strict', 'batch', 'oracle'):
        parser.add_argument('--' + key, type=Path)
    parser.add_argument('--owner-approved', action='store_true')
    parser.add_argument('--focused', action='store_true',
                        help='Use the 450-second persistent-only follow-up schedule')
    args = parser.parse_args()
    if args.worker:
        return worker(args.worker.resolve())
    keys = ('production', 'research', 'strict', 'batch', 'oracle')
    if not args.owner_approved or not args.output or not all(getattr(args, k) for k in keys):
        parser.error('Explicit Owner approval and all artifact paths are required')
    return run(args.output, {key: getattr(args, key).resolve() for key in keys}, args.focused)


if __name__ == '__main__':
    sys.exit(main())
