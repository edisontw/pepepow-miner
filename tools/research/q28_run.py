#!/usr/bin/env python3
"""Run CPU-only Q28 certificate checks against the pinned strict Core."""

import argparse
import csv
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import time

import gpu_throughput_manifest as identities

ROOT = Path(__file__).resolve().parents[2]
CORPUS_SHA256 = '4b2b6763f2e08dfbce58d751af2768b869c3a84c638de0e7a2463ddb1fae8a35'
SCHEDULE_SHA256 = '6845c2952ffb5f666814ecc2f8bf380a2785b2a4be418a60bdf4c5c8399ce821'
DIGEST_SHA256 = '9f4c8b7660b5cb055097fac83aa63fe64caf7111b0d92af745602084314a08b8'
MAX_NONCE = (1 << 32) - 1
FIELDS = ('count', 'certified', 'branch_fallback', 'row_fallback', 'range_fallback',
          'mismatches')


def ranges_for(row):
    if int(row['nonce_count']) != 2500:
        raise ValueError('Unexpected corpus count')
    pinned_text = row['pinned_nonce'].strip()
    pinned = None
    if pinned_text:
        pinned = int(pinned_text)
        if not 0 <= pinned <= MAX_NONCE:
            raise ValueError('Invalid pinned nonce')
    if pinned is not None and 2498 <= pinned < MAX_NONCE - 1:
        return [(0, 2497), (pinned, 1), (MAX_NONCE - 1, 2)]
    return [(0, 2498), (MAX_NONCE - 1, 2)]


def header_bytes(value):
    header = bytes.fromhex(value)
    if len(header) != 80 or header[76:] != bytes(4):
        raise ValueError('Expected an 80-byte zero-nonce template')
    return header


def cases(mode, rows):
    if len(rows) != 400:
        raise ValueError('Expected 400 frozen templates')
    frozen = [header_bytes(row['header_nonce_zero']) for row in rows]
    for job, row in enumerate(rows):
        if int(row['job']) != job:
            raise ValueError('Unexpected corpus order')
        ranges_for(row)
    if mode == 'smoke':
        for job, header in enumerate(frozen[:2]):
            for start, count in ((0, 8), (MAX_NONCE - 1, 2)):
                yield job, 'smoke', header, start, count, True
    elif mode == 'frozen':
        for job, (row, header) in enumerate(zip(rows, frozen)):
            for segment, (start, count) in enumerate(ranges_for(row)):
                sample = (job % 25 == 0 and segment == 0) or (job == 399 and segment == 1)
                yield job, 'frozen', header, start, count, sample
    elif mode == 'holdout':
        for job in range(32):
            prefix = hashlib.shake_256(
                b'PEPEPOW-Q28-HOLDOUT-v1' + struct.pack('<I', job)).digest(76)
            header = prefix + bytes(4)
            if header in frozen:
                raise ValueError('Holdout overlaps the frozen corpus')
            for start, count in ((0, 64), (0x7fffffff, 2), (MAX_NONCE - 1, 2)):
                yield job, 'generated_holdout', header, start, count, start == 0
        failures = [(int(row['job']), header, row['pinned_nonce'])
                    for row, header in zip(rows, frozen)
                    if row['category'] == 'known_q22_failure']
        if len(failures) != 5:
            raise ValueError('Expected five historical Q22 failure templates')
        for job, header, pinned in failures:
            nonce = int(pinned)
            start = max(0, min(nonce - 1, MAX_NONCE - 2))
            yield job, 'historical_q22_neighbors', header, start, 3, True
    else:
        raise ValueError('Unknown mode')


def invoke(command, timeout):
    options = {'creationflags': subprocess.BELOW_NORMAL_PRIORITY_CLASS} if os.name == 'nt' else {}
    return subprocess.run(command, capture_output=True, timeout=timeout, check=False, **options)


def validate_report(report, count):
    if set(report) != set(FIELDS) | {'target_positives'}:
        raise ValueError('Unexpected probe report fields')
    if any(type(report[key]) is not int or report[key] < 0 for key in FIELDS):
        raise ValueError('Invalid probe counts')
    if (report['count'] != count or report['mismatches'] != 0 or
            sum(report[key] for key in FIELDS[1:5]) != count):
        raise ValueError('Inconsistent probe counts')
    positives = report['target_positives']
    if (not isinstance(positives, list) or len(positives) != 3 or
            any(type(n) is not int or not 0 <= n <= count for n in positives) or
            positives != sorted(positives, reverse=True)):
        raise ValueError('Invalid target ladder')


def oracle_sample(executable, header, start, count, path, actual):
    result = invoke([executable, '--header-hex', header.hex(), '--nonce-start', str(start),
                     '--nonce-count', str(count), '--output', str(path)], 120)
    if result.returncode:
        raise ValueError(f'Independent oracle failed: {result.stderr.decode(errors="replace")}')
    data = path.read_bytes()
    if (len(data) != 12 + count * 32 or data[:8] != b'PPWDIG1\0' or
            struct.unpack_from('<I', data, 8)[0] != count or data[12:] != actual[:count * 32]):
        raise ValueError('Independent oracle sample mismatch')


def run(args):
    subprocess.run([sys.executable, '-B', str(ROOT / 'tools/research/gpu_throughput_manifest.py'),
                    'verify', '--repo', str(ROOT), '--manifest', str(args.manifest)], check=True)
    manifest = json.loads(args.manifest.read_text(encoding='utf-8'))
    artifacts = manifest['artifacts']
    probe, oracle, corpus = (artifacts[name]['path'] for name in ('probe', 'oracle', 'corpus'))
    if identities.sha256(corpus) != CORPUS_SHA256:
        raise ValueError('Frozen corpus identity changed')
    with open(corpus, newline='', encoding='utf-8') as stream:
        rows = list(csv.DictReader(stream))
    args.output_dir.mkdir(parents=True, exist_ok=False)
    started = time.monotonic()
    digest_hash, schedule_hash = hashlib.sha256(), hashlib.sha256()
    totals = dict.fromkeys(FIELDS, 0)
    positives = [0, 0, 0]
    groups, samples, segments = {}, 0, 0
    current = None
    try:
        with (args.output_dir / 'digest-stream.bin').open('xb') as digests, \
                (args.output_dir / 'segments.jsonl').open('x', encoding='utf-8') as records:
            for job, group, header, start, count, sample in cases(args.mode, rows):
                current = {'job': job, 'group': group, 'header': header.hex(),
                           'start': start, 'count': count}
                result = invoke([probe, '--header-hex', header.hex(), '--nonce-start', str(start),
                                 '--nonce-count', str(count), '--output', '-'], 300)
                if result.returncode or len(result.stdout) != count * 32:
                    (args.output_dir / 'failure-stdout.bin').write_bytes(result.stdout)
                    (args.output_dir / 'failure-stderr.txt').write_bytes(result.stderr)
                    raise ValueError(f'Probe failed with exit {result.returncode}')
                report = json.loads(result.stderr)
                validate_report(report, count)
                if sample:
                    n = min(3, count)
                    oracle_sample(oracle, header, start, n,
                                  args.output_dir / f'oracle-sample-{samples:04d}.bin',
                                  result.stdout)
                    samples += 1
                for key in FIELDS:
                    totals[key] += report[key]
                for i, value in enumerate(report['target_positives']):
                    positives[i] += value
                groups[group] = groups.get(group, 0) + count
                digest_hash.update(result.stdout)
                digests.write(result.stdout)
                for nonce in range(start, start + count):
                    schedule_hash.update(struct.pack('<I', job) + header + struct.pack('<I', nonce))
                records.write(json.dumps({**current, **report,
                                          'digest_sha256': hashlib.sha256(result.stdout).hexdigest()}) + '\n')
                segments += 1
                if args.mode == 'frozen' and job % 25 == 24 and start == MAX_NONCE - 1:
                    print(f'Checked {totals["count"]} CPU digests', flush=True)
        if args.mode == 'frozen' and (totals['count'] != 1000000 or
                                      schedule_hash.hexdigest() != SCHEDULE_SHA256 or
                                      digest_hash.hexdigest() != DIGEST_SHA256):
            raise ValueError('Frozen schedule or strict digest stream identity mismatch')
        subprocess.run([sys.executable, '-B', str(ROOT / 'tools/research/gpu_throughput_manifest.py'),
                        'verify', '--repo', str(ROOT), '--manifest', str(args.manifest)], check=True)
        summary = {'status': 'passed', 'mode': args.mode, 'cpu_only': True, 'totals': totals,
                   'groups': groups, 'target_bits': [4, 8, 12], 'target_positives': positives,
                   'independent_oracle_samples': samples, 'segments': segments,
                   'schedule_sha256': schedule_hash.hexdigest(),
                   'digest_sha256': digest_hash.hexdigest(),
                   'elapsed_seconds': time.monotonic() - started}
        (args.output_dir / 'summary.json').write_text(
            json.dumps(summary, indent=2) + '\n', encoding='utf-8')
        print(json.dumps(summary, indent=2), flush=True)
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        (args.output_dir / 'failure.json').write_text(
            json.dumps({'error': str(error), 'case': current, 'totals': totals}, indent=2) + '\n',
            encoding='utf-8')
        raise


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--mode', choices=('smoke', 'frozen', 'holdout'), required=True)
    parser.add_argument('--manifest', type=Path, required=True)
    parser.add_argument('--output-dir', type=Path, required=True)
    args = parser.parse_args()
    try:
        run(args)
    except (OSError, ValueError, KeyError, subprocess.SubprocessError) as error:
        print(f'Q28 check failed: {error}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
