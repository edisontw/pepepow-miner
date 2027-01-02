"""Compare all strict persistent diagnostic digests with pinned Core under supervision."""

import argparse
import hashlib
import json
from pathlib import Path
import queue
import subprocess
import sys
import threading

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tests'))
from test_cuda_bounded_search import oracle_digests
from test_cuda_blake3_stage import HEADER_NONCE6
from test_cuda_persistent_search import ENGINE_ID, make_search, output_reader, receive, write_frame


def check_batch(response, request_id, generation, start, expected):
    if (response.get('type') != 'search_result' or response.get('status') != 'complete' or
            response.get('engine_instance_id') != ENGINE_ID or
            response.get('request_id') != request_id or response.get('job_generation') != generation or
            response.get('connection_generation') != 1 or
            response.get('processed_nonce_count') != len(expected)):
        raise ValueError('Persistent response correlation or coverage mismatch')
    candidates = response.get('candidates')
    if not isinstance(candidates, list) or len(candidates) != len(expected):
        raise ValueError('Incomplete diagnostic candidate list')
    for offset, (candidate, digest) in enumerate(zip(candidates, expected)):
        if candidate != {'nonce': start + offset, 'digest_hex': digest.hex()}:
            raise ValueError(f'Full digest mismatch at nonce {start + offset}')


def run(engine, oracle, output):
    output.mkdir(parents=True, exist_ok=False)
    results = []
    for batch in (512, 1024):
        folder = output / str(batch)
        folder.mkdir()
        with (folder / 'helper.log').open('xb') as log:
            process = subprocess.Popen([str(engine), '--persistent-stdio', '--batch-size', str(batch),
                '--cpu-oracle', str(oracle), '--timing-telemetry'], stdin=subprocess.PIPE,
                stdout=subprocess.PIPE, stderr=log, bufsize=0)
            messages = queue.Queue(maxsize=4)
            reader = threading.Thread(target=output_reader, args=(process, messages), daemon=True)
            reader.start()
            try:
                if receive(messages).get('type') != 'ready':
                    raise ValueError('Diagnostic helper did not initialize')
                request_id = 0
                for generation, start in ((1, 0), (2, (1 << 32) - 5000)):
                    header = bytearray(HEADER_NONCE6)
                    header[0] ^= generation
                    header[36] ^= generation << 4
                    expected = oracle_digests(str(oracle), header, start, 5000, folder)
                    digest_hash = hashlib.sha256()
                    for offset in range(0, 5000, batch):
                        part = expected[offset:offset + batch]
                        request_id += 1
                        write_frame(process.stdin, make_search(request_id, header, bytes([255]) * 32,
                                    start + offset, generation, len(part)))
                        response = receive(messages)
                        check_batch(response, request_id, generation, start + offset, part)
                        for digest in part:
                            digest_hash.update(digest)
                    results.append({'batch': batch, 'generation': generation, 'start': start,
                                    'count': len(expected), 'sha256': digest_hash.hexdigest()})
                write_frame(process.stdin, {'protocol_version': 1, 'type': 'shutdown',
                                           'engine_instance_id': ENGINE_ID})
                if receive(messages).get('type') != 'shutdown_ack':
                    raise ValueError('Diagnostic helper shutdown failed')
                if process.wait(timeout=5) != 0:
                    raise ValueError('Diagnostic helper exited abnormally')
            finally:
                if process.poll() is None:
                    process.kill()
                    process.wait(timeout=5)
                reader.join(timeout=2)
                process.stdin.close()
                process.stdout.close()
    report = {'status': 'pass', 'full_digests_per_batch': 10000, 'cases': results,
              'engine_sha256': hashlib.sha256(engine.read_bytes()).hexdigest(),
              'oracle_sha256': hashlib.sha256(oracle.read_bytes()).hexdigest()}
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
