"""Check the repaired persistent helper against pinned Core digests.

Run only inside the Owner-approved Stage 9 supervisor.
"""

import argparse
import json
from pathlib import Path
import queue
import subprocess
import sys
import threading
import time

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tests'))
from test_cuda_bounded_search import oracle_digests
from test_cuda_persistent_search import (ENGINE_ID, check_response, make_search, output_reader,
                                        receive, write_frame)
from test_cuda_blake3_stage import HEADER_NONCE6
from gpu_throughput_manifest import sha256


def check_exhausted(response, request_id, count):
    if (response.get('type') != 'search_result' or response.get('status') != 'complete' or
            response.get('engine_instance_id') != ENGINE_ID or response.get('request_id') != request_id or
            response.get('processed_nonce_count') != count or response.get('candidates') != []):
        raise ValueError('Persistent no-hit range was not exhausted')


def run(engine, oracle, output):
    output.mkdir(parents=True, exist_ok=False)
    results = []
    for batch in (512, 1024):
        folder = output / str(batch)
        folder.mkdir()
        header = bytearray(HEADER_NONCE6)
        header[0] ^= 1 if batch == 512 else 2
        start = (1 << 32) - 2048
        expected = oracle_digests(str(oracle), header, start, 2048, folder)
        if any(d == bytes(32) for d in expected):
            raise ValueError('Unexpected zero digest in reference range')
        log = (folder / 'helper.log').open('xb')
        try:
            process = subprocess.Popen([str(engine), '--persistent-stdio', '--batch-size', str(batch),
                                        '--cpu-oracle', str(oracle), '--timing-telemetry'],
                                       stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                       stderr=log, bufsize=0)
        except BaseException:
            log.close()
            raise
        messages = queue.Queue()
        reader = threading.Thread(target=output_reader, args=(process, messages), daemon=True)
        reader.start()
        try:
            ready = receive(messages)
            if ready.get('type') != 'ready':
                raise ValueError('Persistent helper did not initialize')
            write_frame(process.stdin, make_search(1, header, bytes(32), start, 1, count=2048))
            check_exhausted(receive(messages), 1, 2048)
            for request_id, offset in ((2, 0), (3, 2047)):
                write_frame(process.stdin, make_search(request_id, header, expected[offset], start + offset, 2))
                check_response(receive(messages), request_id, start + offset, expected[offset])
            write_frame(process.stdin, make_search(4, header, bytes(32), 0, 3, count=10_000_000))
            time.sleep(.1)
            write_frame(process.stdin, {'protocol_version': 1, 'type': 'cancel',
                                       'engine_instance_id': ENGINE_ID, 'request_id': 4})
            ack, terminal = receive(messages), receive(messages)
            if (ack.get('type') != 'cancel_ack' or ack.get('request_id') != 4 or
                    terminal.get('type') != 'search_result' or terminal.get('status') != 'cancelled' or
                    terminal.get('request_id') != 4 or terminal.get('candidates') or
                    not 0 <= terminal.get('processed_nonce_count', -1) < 10_000_000 or
                    terminal['processed_nonce_count'] % batch != 0):
                raise ValueError('Persistent cancellation failed')
            write_frame(process.stdin, {'protocol_version': 1, 'type': 'shutdown', 'engine_instance_id': ENGINE_ID})
            if receive(messages).get('type') != 'shutdown_ack':
                raise ValueError('Persistent shutdown failed')
            process.wait(timeout=5)
            if process.returncode != 0:
                raise ValueError('Persistent helper exited abnormally')
            results.append({'batch': batch, 'exhausted_nonces': 2048, 'full_digest_hits_checked': 2,
                            'cancelled': True, 'shutdown': True})
        finally:
            if process.poll() is None:
                process.kill()
                process.wait(timeout=5)
            reader.join(timeout=2)
            for stream in (process.stdin, process.stdout):
                if stream:
                    try:
                        stream.close()
                    except OSError:
                        pass
            log.close()
    (output / 'summary.json').write_text(json.dumps({'status': 'pass', 'cases': results,
        'engine_sha256': sha256(engine), 'oracle_sha256': sha256(oracle)}, indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('engine', 'oracle', 'output'):
        parser.add_argument('--' + key, type=Path, required=True)
    parser.add_argument('--owner-approved', action='store_true')
    args = parser.parse_args()
    if not args.owner_approved:
        parser.error('Explicit Owner approval is required')
    run(args.engine.resolve(), args.oracle.resolve(), args.output.resolve())
