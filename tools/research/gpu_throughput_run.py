#!/usr/bin/env python3
"""Run a bounded, supervised offline FP64 lookup comparison."""

import argparse
import csv
import hashlib
import json
from pathlib import Path
import statistics
import struct
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tests'))
import test_cuda_hoohash_digest as digest_test
from gpu_throughput_manifest import sha256

MAX_NONCE = (1 << 32) - 1


class StopRun(RuntimeError):
    pass


def nvidia_query(*arguments):
    result = subprocess.run(['nvidia-smi', *arguments, '--format=csv,noheader,nounits'],
                            capture_output=True, text=True, timeout=5, check=True)
    return result.stdout.strip()


def clients():
    output = nvidia_query('--query-compute-apps=pid')
    if not output or output == 'No running processes found':
        return set()
    try:
        return {int(line.strip()) for line in output.splitlines()}
    except ValueError as error:
        raise StopRun(f'Unrecognized GPU client list: {output!r}') from error


def gpu_sample():
    rows = list(csv.reader([nvidia_query('--query-gpu=uuid,name,utilization.gpu')]))
    if len(rows) != 1 or len(rows[0]) != 3:
        raise StopRun('Expected exactly one NVIDIA GPU')
    uuid, name, utilization = (item.strip() for item in rows[0])
    if 'RTX 3060' not in name:
        raise StopRun(f'Unexpected GPU: {name}')
    return uuid, name, int(utilization)


def ranges_for(row):
    count = int(row['nonce_count'])
    if count != 2500:
        raise StopRun('Unexpected corpus template count')
    nonces = list(range(count - 2)) + [MAX_NONCE - 1, MAX_NONCE]
    pinned = row['pinned_nonce'].strip()
    if pinned:
        pinned = int(pinned)
        if not 0 <= pinned <= MAX_NONCE:
            raise StopRun('Invalid pinned nonce')
        if pinned not in nonces:
            nonces[count - 3] = pinned
    if len(set(nonces)) != count:
        raise StopRun('Duplicate corpus nonce')
    if nonces[:-3] != list(range(count - 3)):
        raise StopRun('Unsupported corpus schedule')
    if nonces[count - 3] == count - 3:
        return [(0, count - 2), (MAX_NONCE - 1, 2)]
    return [(0, count - 3), (nonces[count - 3], 1), (MAX_NONCE - 1, 2)]


def meets_target(digest, bits):
    return all((digest[31 - bit // 8] & (1 << (7 - bit % 8))) == 0
               for bit in range(bits))


class Supervisor:
    def __init__(self, manifest, output, budget):
        self.artifacts = manifest['artifacts']
        self.output = output
        self.deadline = time.monotonic() + budget
        self.baseline_clients = None
        self.device_uuid = None
        self.baseline_max = 0
        self.last_owned = None
        self.sequence = 0
        self.telemetry = (output / 'telemetry.jsonl').open('x', encoding='utf-8')
        self.results = (output / 'segments.jsonl').open('x', encoding='utf-8')

    def remaining(self):
        if time.monotonic() >= self.deadline:
            raise StopRun('Offline time budget exhausted')

    def check_clients(self, owned=None):
        self.remaining()
        current = clients()
        allowed = self.baseline_clients | {pid for pid in (owned, self.last_owned)
                                            if pid is not None}
        unexpected = current - allowed
        if unexpected:
            raise StopRun(f'New GPU client IDs detected: {sorted(unexpected)}')
        return current

    def idle_check(self):
        # Allow the driver's utilization sample to settle after our process exits.
        time.sleep(2)
        for _ in range(2):
            self.check_clients()
            uuid, _, utilization = gpu_sample()
            self.telemetry.write(json.dumps({'kind': 'idle', 'utilization': utilization}) + '\n')
            self.telemetry.flush()
            if uuid != self.device_uuid or utilization > self.baseline_max + 10:
                raise StopRun(f'GPU identity or idle utilization changed: {utilization}%')
            time.sleep(0.5)

    def start(self):
        samples = []
        for _ in range(5):
            self.remaining()
            current = clients()
            if self.baseline_clients is None:
                self.baseline_clients = current
            elif current - self.baseline_clients:
                raise StopRun('A new GPU client appeared during preflight')
            uuid, name, utilization = gpu_sample()
            if self.device_uuid is None:
                self.device_uuid = uuid
            if uuid != self.device_uuid:
                raise StopRun('GPU identity changed during preflight')
            samples.append(utilization)
            time.sleep(1)
        self.baseline_max = max(samples)
        self.telemetry.write(json.dumps({'kind': 'baseline', 'device': name,
            'utilization_samples': samples, 'client_count': len(self.baseline_clients)}) + '\n')
        self.telemetry.flush()

    def artifact(self, name):
        item = self.artifacts[name]
        if sha256(item['path']) != item['sha256']:
            raise StopRun(f'Artifact changed: {name}')
        return item['path']

    def gpu(self, kind, header, start, count, case):
        self.check_clients()
        executable = self.artifact(kind)
        self.sequence += 1
        path = self.output / f'{self.sequence:04d}-{case}-{kind}.bin'
        command = [executable, '--header-hex', header.hex(), '--nonce-start', str(start),
                   '--nonce-count', str(count), '--output', str(path)]
        process = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                   text=True)
        self.last_owned = process.pid
        try:
            while True:
                self.check_clients(process.pid)
                try:
                    stdout, stderr = process.communicate(timeout=0.3)
                    break
                except subprocess.TimeoutExpired:
                    continue
        finally:
            if process.poll() is None:
                process.terminate()
                try:
                    process.communicate(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.communicate()
        self.check_clients(process.pid)
        self.artifact(kind)
        completed = subprocess.CompletedProcess(command, process.returncode, stdout, stderr)
        if process.returncode:
            raise StopRun(f'{kind} exited {process.returncode}: {stdout} {stderr}')
        metadata = digest_test.validate_success(completed, start, count, kind == 'candidate')
        if 'RTX 3060' not in metadata['device']['name'] or metadata['device']['compute_capability'] != '8.6':
            raise StopRun('Unexpected CUDA device identity')
        return digest_test.read_transcript(path, count), metadata, path

    def oracle(self, header, start, count, case):
        self.remaining()
        path = self.output / f'cpu-{case}.bin'
        result = digest_test.oracle_digests(self.artifact('oracle'), header, start, count, path)
        self.artifact('oracle')
        return result

    def compare(self, kind, header, start, count, case, expected):
        actual, metadata, path = self.gpu(kind, header, start, count, case)
        for offset, (left, right) in enumerate(zip(expected, actual)):
            if left != right:
                raise StopRun(f'Full digest mismatch {case} nonce={start + offset} '
                              f'header={header.hex()} core={left.hex()} gpu={right.hex()} file={path}')
        record = {'kind': kind, 'case': case, 'start': start, 'count': count,
                  'transcript_sha256': sha256(path), 'pipeline_ms': metadata['gpu_pipeline_ms'],
                  'digest_ms': metadata['kernel_event_intervals_ms']['digest_calculation'],
                  'kernel_resources': metadata['kernel_resources']}
        self.results.write(json.dumps(record) + '\n')
        self.results.flush()
        return metadata, actual

    def close(self):
        self.telemetry.close()
        self.results.close()


def run(args):
    manifest = json.loads(args.manifest.read_text(encoding='utf-8'))
    subprocess.run([sys.executable, '-B', str(ROOT / 'tools/research/gpu_throughput_manifest.py'),
                    'verify', '--repo', str(ROOT), '--manifest', str(args.manifest)], check=True)
    corpus = Path(manifest['artifacts']['r08_templates']['path'])
    if sha256(corpus) != '4b2b6763f2e08dfbce58d751af2768b869c3a84c638de0e7a2463ddb1fae8a35':
        raise StopRun('Unexpected R08 corpus identity')
    args.output.mkdir(parents=True, exist_ok=False)
    supervisor = Supervisor(manifest, args.output, args.budget_seconds)
    report = {'status': 'incomplete', 'budget_seconds': args.budget_seconds,
              'paired': [], 'corpus_count': 0, 'target_ladder': {}}
    started = time.monotonic()
    try:
        supervisor.start()
        header = digest_test.HEADER_NONCE6
        for start, count in [(0, 1), (6, 3), (MAX_NONCE, 1)]:
            case = f'fixed-{start}'
            expected = supervisor.oracle(header, start, count, case)
            digest_test.validate_pinned_digests(start, expected)
            for kind in ('strict', 'candidate'):
                supervisor.compare(kind, header, start, count, case, expected)
        for index, template in enumerate(digest_test.make_batch_headers(header, 4)):
            case = f'template-{index}'
            expected = supervisor.oracle(template, 0, 2500, case)
            for kind in ('strict', 'candidate'):
                supervisor.compare(kind, template, 0, 2500, case, expected)
        supervisor.idle_check()
        if args.phase in ('pairs', 'all'):
            expected = supervisor.oracle(header, 0, 10000, 'paired')
            for pair in range(8):
                order = ('strict', 'candidate') if pair % 2 == 0 else ('candidate', 'strict')
                timings = {}
                for kind in order:
                    metadata, _ = supervisor.compare(kind, header, 0, 10000,
                                                     f'pair-{pair}', expected)
                    timings[kind] = metadata['gpu_pipeline_ms']
                report['paired'].append({'pair': pair, 'pipeline_ms': timings,
                    'gain_percent': 100 * (timings['strict'] / timings['candidate'] - 1)})
            supervisor.idle_check()
            gains = [pair['gain_percent'] for pair in report['paired']]
            if statistics.median(gains) < 3 or sum(gain > 0 for gain in gains) < 6:
                raise StopRun('Paired performance did not meet the stage 2 threshold')
        if args.phase == 'all':
            schedule_hash = hashlib.sha256()
            core_hash = hashlib.sha256()
            gpu_hash = hashlib.sha256()
            ladder = {bits: {'positive': 0, 'false_negative': 0, 'false_positive': 0}
                      for bits in (4, 8, 12)}
            with corpus.open(newline='', encoding='utf-8') as stream:
                for row in csv.DictReader(stream):
                    job = int(row['job'])
                    template = bytes.fromhex(row['header_nonce_zero'])
                    if len(template) != 80:
                        raise StopRun('Invalid corpus header')
                    for segment, (start, count) in enumerate(ranges_for(row)):
                        case = f'job-{job:04d}-{segment}'
                        expected = supervisor.oracle(template, start, count, case)
                        _, actual = supervisor.compare('candidate', template, start, count,
                                                       case, expected)
                        for offset, (left, right) in enumerate(zip(expected, actual)):
                            schedule_hash.update(struct.pack('<I', job) + template +
                                                 struct.pack('<I', start + offset))
                            core_hash.update(left)
                            gpu_hash.update(right)
                            for bits, counts in ladder.items():
                                a, b = meets_target(left, bits), meets_target(right, bits)
                                counts['positive'] += int(a)
                                counts['false_negative'] += int(a and not b)
                                counts['false_positive'] += int(b and not a)
                        report['corpus_count'] += count
                    if (job + 1) % 10 == 0:
                        supervisor.idle_check()
                        print(f'Compared {report["corpus_count"]} full digests', flush=True)
            if report['corpus_count'] != 1000000 or schedule_hash.hexdigest() != \
                    '6845c2952ffb5f666814ecc2f8bf380a2785b2a4be418a60bdf4c5c8399ce821':
                raise StopRun('Expanded corpus schedule identity changed')
            if core_hash.digest() != gpu_hash.digest():
                raise StopRun('Corpus stream identities differ')
            report.update(corpus_schedule_sha256=schedule_hash.hexdigest(),
                          corpus_digest_sha256=core_hash.hexdigest(), target_ladder=ladder)
        supervisor.idle_check()
        subprocess.run([sys.executable, '-B', str(ROOT / 'tools/research/gpu_throughput_manifest.py'),
                        'verify', '--repo', str(ROOT), '--manifest', str(args.manifest)], check=True)
        report['status'] = 'pass'
    except (Exception, KeyboardInterrupt) as error:
        report['status'] = 'stopped'
        report['reason'] = str(error) or type(error).__name__
    finally:
        report['elapsed_seconds'] = time.monotonic() - started
        if report['paired']:
            gains = [pair['gain_percent'] for pair in report['paired']]
            report['median_paired_gain_percent'] = statistics.median(gains)
            report['positive_pairs'] = sum(gain > 0 for gain in gains)
        supervisor.close()
        (args.output / 'report.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print(json.dumps(report, indent=2))
    return 0 if report['status'] == 'pass' else 1


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--manifest', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    parser.add_argument('--budget-seconds', type=int, required=True)
    parser.add_argument('--phase', choices=('smoke', 'pairs', 'all'), default='smoke')
    parser.add_argument('--run', action='store_true', help='Explicitly start the offline GPU workload')
    args = parser.parse_args()
    if not args.run or not 1 <= args.budget_seconds <= 900:
        parser.error('--run and a budget of 1 to 900 seconds are required')
    try:
        return run(args)
    except (OSError, ValueError, KeyError, StopRun, subprocess.SubprocessError) as error:
        print(f'Offline GPU run not started: {error}', file=sys.stderr)
        return 1


if __name__ == '__main__':
    sys.exit(main())
