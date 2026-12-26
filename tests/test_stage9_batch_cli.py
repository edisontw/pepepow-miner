"""CPU-only parsing and loopback isolation checks. No Stratum work is issued."""

from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time


def check(miner, batch, mode, accepted, host='127.0.0.1'):
    with tempfile.TemporaryDirectory(dir=Path(miner).parent) as directory:
        stop = Path(directory) / 'stop.request'
        with socket.socket() as listener:
            listener.bind(('127.0.0.1', 0))
            listener.listen(1)
            listener.settimeout(4)
            port = listener.getsockname()[1]
            command = [str(miner), '--mine', '--endpoint', f'stratum+tcp://{host}:{port}',
                       '--login', 'local-test.worker', '--extranonce2', '00000001', '--mode', 'POOL',
                       '--threads', '1', '--continuous', '--stop-file', str(stop), '--device', 'cuda',
                       '--cuda-engine', str(miner), '--cpu-oracle', str(miner),
                       '--cuda-engine-mode', mode, '--cuda-batch-size', str(batch)]
            process = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            try:
                if accepted:
                    peer, _ = listener.accept()
                    with peer:
                        stop.touch()
                        process.communicate(timeout=5)
                    if process.returncode != 130:
                        raise AssertionError(f'accepted miner exited {process.returncode}')
                else:
                    process.communicate(timeout=4)
                    if process.returncode == 0:
                        raise AssertionError('invalid configuration accepted')
            finally:
                if process.poll() is None:
                    process.kill()
                    process.wait(timeout=5)


if __name__ == '__main__':
    production, research = map(Path, sys.argv[1:3])
    for miner, batch, mode, accepted, host in (
        (production, 256, 'persistent', True, '127.0.0.1'),
        (production, 257, 'persistent', False, '127.0.0.1'),
        (research, 512, 'persistent', True, '127.0.0.1'),
        (research, 1024, 'persistent', True, '127.0.0.1'),
        (research, 1025, 'persistent', False, '127.0.0.1'),
        (research, 512, 'one-shot', False, '127.0.0.1'),
        (research, 512, 'persistent', False, 'localhost'),
    ):
        check(miner, batch, mode, accepted, host)
    print('Stage 9 batch CLI isolation passed without issuing work')
