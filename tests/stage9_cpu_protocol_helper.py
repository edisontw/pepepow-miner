"""CPU-only framed IPC fixture for the Stage 9 probe. No CUDA access."""

import hashlib
import json
import struct
import sys


def send(value):
    data = json.dumps(value, separators=(',', ':')).encode()
    sys.stdout.buffer.write(struct.pack('>I', len(data)) + data)
    sys.stdout.buffer.flush()


def receive():
    prefix = sys.stdin.buffer.read(4)
    if not prefix:
        return None
    if len(prefix) != 4:
        raise ValueError('Truncated frame')
    size, = struct.unpack('>I', prefix)
    if not 0 < size <= 1_048_576:
        raise ValueError('Invalid frame size')
    body = sys.stdin.buffer.read(size)
    if len(body) != size:
        raise ValueError('Truncated body')
    return json.loads(body)


def main():
    batch = int(sys.argv[sys.argv.index('--batch-size') + 1])
    if batch not in (512, 1024):
        return 2
    send({'type': 'ready'})
    while request := receive():
        kind = request['type']
        if kind == 'shutdown':
            send({'type': 'shutdown_ack'})
            return 0
        ident = request['request_id']
        common = {'engine_instance_id': request['engine_instance_id'], 'request_id': ident}
        if kind == 'cancel':
            send({**common, 'type': 'cancel_ack'})
            send({**common, 'type': 'search_result', 'status': 'cancelled',
                  'processed_nonce_count': batch, 'candidates': []})
        elif kind == 'search' and ident == 1:
            send({**common, 'type': 'search_result', 'status': 'complete',
                  'processed_nonce_count': request['nonce_count'], 'candidates': []})
        elif kind == 'search' and ident in (2, 3):
            nonce = request['nonce_start']
            digest = hashlib.sha256(nonce.to_bytes(4, 'little')).hexdigest()
            if request['target32_hex'] != digest:
                raise ValueError('Unexpected target')
            timings = dict.fromkeys(('job_prepare_wall_us', 'matrix_prepare_cuda_event_us',
                'gpu_kernel_cuda_event_us', 'host_to_device_wall_us', 'device_to_host_wall_us',
                'helper_cpu_candidate_recheck_wall_us'), 0)
            timings.update(matrix_cache_hit=True, helper_verified_candidate_count=1)
            send({**common, 'type': 'search_result', 'status': 'complete', 'processed_nonce_count': 1,
                  'candidates': [{'nonce': nonce, 'digest_hex': digest}], 'persistent_cuda_timings': timings})
        elif kind != 'search' or ident != 4:
            raise ValueError('Unexpected request')
    return 1


if __name__ == '__main__':
    sys.exit(main())
