"""Compare every digest in two bounded templates for each research batch size.

Device execution is intended only under the Stage 9 acceptance supervisor.
"""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tests'))
from test_cuda_bounded_search import make_command, oracle_digests
from test_cuda_blake3_stage import HEADER_NONCE6


def cases():
    first = bytearray(HEADER_NONCE6)
    second = bytearray(first)
    second[0] ^= 0x41
    second[36] ^= 0x80
    return ((bytes(first), 0, 5000), (bytes(second), (1 << 32) - 5000, 5000))


def check_result(payload, start, count, batch, expected):
    if (payload.get('status') != 'ok' or payload.get('search_status') != 'found' or
            payload.get('nonce_start') != start or payload.get('nonce_count') != count or
            payload.get('processed_count') != count or payload.get('batch_size') != batch):
        raise ValueError('Unexpected bounded search result')
    candidates = payload.get('candidates', [])
    if len(candidates) != count:
        raise ValueError('Incomplete digest result')
    for offset, candidate in enumerate(candidates):
        if candidate != {'nonce': start + offset, 'digest_hex': expected[offset].hex()}:
            raise ValueError(f'Full digest mismatch at nonce {start + offset}')


def run(engine, oracle, output):
    output.mkdir(parents=True, exist_ok=False)
    records = []
    for index, (header, start, count) in enumerate(cases()):
        folder = output / f'template-{index}'
        folder.mkdir()
        expected = oracle_digests(str(oracle), header, start, count, folder)
        for batch in (512, 1024):
            transcript_hash = hashlib.sha256()
            for offset in range(0, count, batch):
                size = min(batch, count - offset)
                nonce = start + offset
                patched = bytearray(header)
                patched[76:80] = nonce.to_bytes(4, 'little')
                command = make_command(engine, oracle, patched, nonce, size, bytes([255]) * 32,
                                       folder / 'cancel.request', batch_size=batch)
                result = subprocess.run(command, capture_output=True, text=True, timeout=45, check=True)
                payload = json.loads(result.stdout)
                check_result(payload, nonce, size, batch, expected[offset:offset + size])
                for candidate in payload['candidates']:
                    transcript_hash.update(bytes.fromhex(candidate['digest_hex']))
            records.append({'template': index, 'batch': batch, 'count': count,
                            'digest_sha256': transcript_hash.hexdigest()})
    report = {'status': 'pass', 'cases': records, 'full_digests_per_batch': 10000}
    (output / 'summary.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('engine', 'oracle', 'output'):
        parser.add_argument('--' + key, type=Path, required=True)
    parser.add_argument('--owner-approved', action='store_true')
    args = parser.parse_args()
    if not args.owner_approved:
        parser.error('Explicit Owner approval is required')
    run(args.engine.resolve(), args.oracle.resolve(), args.output.resolve())
