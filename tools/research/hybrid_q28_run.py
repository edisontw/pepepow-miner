#!/usr/bin/env python3
"""Check the CPU hybrid probe against complete pinned-Core digest streams."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tests'))
from test_cuda_hoohash_digest import HEADER_NONCE6, PINNED_DIGESTS, oracle_digests
from gpu_throughput_manifest import sha256

MAX_NONCE = (1 << 32) - 1


def probe(executable, header, start, count):
    command = [str(executable), '--header-hex', header.hex(), '--nonce-start', str(start),
               '--nonce-count', str(count), '--output', '-']
    options = {'creationflags': subprocess.BELOW_NORMAL_PRIORITY_CLASS} if os.name == 'nt' else {}
    result = subprocess.run(command, capture_output=True, timeout=300, **options)
    if result.returncode or len(result.stdout) != 32 * count:
        raise ValueError(f'Probe failed for {header.hex()} {start} {count}: '
                         f'{result.stderr.decode(errors="replace")}')
    report = json.loads(result.stderr)
    fields = ('certified', 'branch_fallback', 'row_fallback', 'range_fallback')
    if (report['count'] != count or report['mismatches'] != 0 or
            any(type(report[k]) is not int or report[k] < 0 for k in fields) or
            sum(report[k] for k in fields) != count):
        raise ValueError('Invalid probe report')
    return result.stdout, report


def run(args):
    args.output.mkdir(parents=True, exist_ok=False)
    before = {key: sha256(getattr(args, key)) for key in ('probe', 'oracle')}
    started = time.monotonic()
    records, totals = [], dict.fromkeys(('count', 'certified', 'branch_fallback',
                                         'row_fallback', 'range_fallback', 'mismatches'), 0)
    stream_hash = hashlib.sha256()
    try:
        for nonce, expected in PINNED_DIGESTS.items():
            data, _ = probe(args.probe, HEADER_NONCE6, nonce, 1)
            if data.hex() != expected:
                raise ValueError(f'Pinned KAT mismatch for nonce {nonce}: {data.hex()}')
        for template in range(4):
            prefix = hashlib.shake_256(b'PEPEPOW-STAGE8-HYBRID-v1' +
                                       struct.pack('<I', template)).digest(76)
            header = prefix + bytes(4)
            for start, count in ((0, 2496), (0x7fffffff, 2), (MAX_NONCE - 1, 2)):
                data, report = probe(args.probe, header, start, count)
                oracle = oracle_digests(str(args.oracle), header, start, count,
                                        args.output / f'oracle-{template}-{start}.bin')
                if data != b''.join(oracle):
                    (args.output / 'failure-actual.bin').write_bytes(data)
                    raise ValueError(f'Independent digest mismatch: {header.hex()} {start}')
                stream_hash.update(data)
                for key in totals:
                    totals[key] += report[key]
                records.append({'template': template, 'header': header.hex(), 'start': start,
                                **report, 'sha256': hashlib.sha256(data).hexdigest()})
        if before != {key: sha256(getattr(args, key)) for key in before}:
            raise ValueError('Executable identity changed')
        summary = {'status': 'pass', 'cpu_only': True, 'pinned_kats': len(PINNED_DIGESTS),
                   'artifacts': before, 'totals': totals, 'digest_sha256': stream_hash.hexdigest(),
                   'records': records, 'elapsed_seconds': time.monotonic() - started}
        (args.output / 'summary.json').write_text(json.dumps(summary, indent=2) + '\n', encoding='utf-8')
        print(json.dumps({k: v for k, v in summary.items() if k != 'records'}, indent=2))
    except (ValueError, OSError, subprocess.SubprocessError) as error:
        (args.output / 'failure.json').write_text(json.dumps({'error': str(error),
            'completed': records}, indent=2) + '\n', encoding='utf-8')
        raise


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('probe', 'oracle', 'output'):
        parser.add_argument('--' + name, required=True, type=Path)
    args = parser.parse_args()
    try:
        run(args)
    except (ValueError, OSError, subprocess.SubprocessError) as error:
        print(error, file=sys.stderr)
        sys.exit(1)
