#!/usr/bin/env python3
"""Exercise Windows miner helper selection with CPU-only child stubs."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
STRICT_SHA = '68ab2422a65e42b3e4b358a54ba8f1760054d79f2264c361a538d25aed087b5e'
CANDIDATE_SHA = '6b6c4837d9762a24bf71155cd71539963697b90ca94c71b4b85c4c4e9d49dd63'
STUB = """\
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    (void)argc;
    const char *path = getenv("PEPEPOW_SELECTION_RECEIPT");
    if (!path) return 87;
    FILE *file = fopen(path, "ab");
    if (!file) return 87;
    fprintf(file, "%s\\n", argv[0]);
    fclose(file);
    return 86;
}
"""


def sha(path):
    digest = hashlib.sha256()
    with Path(path).open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            digest.update(block)
    return digest.hexdigest()


def send(peer, value):
    peer.sendall((json.dumps(value, separators=(',', ':')) + '\n').encode('ascii'))


def read_request(stream, method):
    line = stream.readline(65537)
    if not line or len(line) > 65536:
        raise ValueError('Invalid loopback request')
    request = json.loads(line)
    if request.get('method') != method:
        raise ValueError(f'Unexpected loopback method {request.get("method")}')
    return request


def run_case(args, out, mode, index, kind, stubs, transcript):
    prefix = out / f'{mode}-{index}-{kind}'
    receipt = prefix.with_suffix('.receipt')
    stop = prefix.with_suffix('.stop')
    selected = stubs[kind]
    env = os.environ.copy()
    env['PEPEPOW_SELECTION_RECEIPT'] = str(receipt)
    with socket.socket() as listener, \
            prefix.with_suffix('.stdout').open('xb') as stdout, \
            prefix.with_suffix('.stderr').open('xb') as stderr:
        listener.bind(('127.0.0.1', 0))
        listener.listen(1)
        listener.settimeout(0.2)
        endpoint = f'stratum+tcp://127.0.0.1:{listener.getsockname()[1]}'
        command = [str(args.miner), '--mine', '--endpoint', endpoint,
                   '--login', 'selection-test.worker', '--extranonce2', '00000001',
                   '--mode', 'POOL', '--threads', '1', '--continuous',
                   '--batch-size', '512', '--device', 'cuda', '--cuda-engine', str(selected),
                   '--cpu-oracle', str(args.oracle), '--cuda-batch-size', '128',
                   '--cuda-engine-mode', mode, '--stop-file', str(stop)]
        process = subprocess.Popen(command, env=env, cwd=ROOT, stdin=subprocess.DEVNULL,
                                   stdout=stdout, stderr=stderr)
        forced_stop = False
        try:
            deadline = time.monotonic() + 10
            while True:
                try:
                    peer, address = listener.accept()
                    break
                except socket.timeout:
                    if process.poll() is not None or time.monotonic() >= deadline:
                        raise ValueError(f'Miner failed to connect, exit {process.poll()}')
            if address[0] != '127.0.0.1':
                peer.close()
                raise ValueError('Unexpected loopback peer')
            with peer, peer.makefile('rb') as stream:
                peer.settimeout(5)
                request = read_request(stream, 'mining.subscribe')
                send(peer, {'id': request['id'], **transcript[0]})
                request = read_request(stream, 'mining.authorize')
                send(peer, {'id': request['id'], **transcript[1]})
                send(peer, {'id': None, 'method': 'mining.set_difficulty', 'params': [1e15]})
                notify = transcript[3].copy()
                notify['params'] = list(notify['params'])
                notify['params'][0] = 'selection-test-job'
                send(peer, notify)
                deadline = time.monotonic() + 8
                while not receipt.is_file() or not receipt.read_text(errors='replace').strip():
                    if process.poll() is not None or time.monotonic() >= deadline:
                        raise ValueError(f'Helper was not invoked, miner exit {process.poll()}')
                    time.sleep(0.05)
                stop.touch(exist_ok=False)
                try:
                    process.wait(timeout=8)
                except subprocess.TimeoutExpired:
                    forced_stop = True
                    process.terminate()
                    process.wait(timeout=5)
        finally:
            if process.poll() is None:
                process.terminate()
                process.wait(timeout=5)
    observed = receipt.read_text(encoding='utf-8').splitlines()
    if not observed or any(os.path.normcase(os.path.abspath(path)) !=
                           os.path.normcase(str(selected)) for path in observed):
        raise ValueError(f'Unexpected child executable: {observed}')
    return {'mode': mode, 'selection': kind, 'stub': str(selected),
            'invocations': len(observed), 'miner_exit_code': process.returncode,
            'forced_stop': forced_stop}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('miner', 'oracle', 'compiler', 'strict-helper', 'candidate-helper', 'output-dir'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    if os.name != 'nt':
        parser.error('This dry run exercises the Windows process-launch path')
    for name in ('miner', 'oracle', 'compiler', 'strict_helper', 'candidate_helper'):
        path = getattr(args, name).resolve(strict=True)
        if not path.is_file():
            parser.error(f'Not a file: {path}')
        setattr(args, name, path)
    if sha(args.strict_helper) != STRICT_SHA or sha(args.candidate_helper) != CANDIDATE_SHA:
        parser.error('Recorded helper identity mismatch')
    out = args.output_dir.resolve()
    out.mkdir(parents=True, exist_ok=False)
    source = out / 'selection-stub.c'
    source.write_text(STUB, encoding='ascii')
    strict = out / 'strict-selection-stub.exe'
    candidate = out / 'candidate-selection-stub.exe'
    subprocess.run([str(args.compiler), '-std=c11', '-O2', str(source), '-o', str(strict)],
                   check=True, timeout=60)
    shutil.copyfile(strict, candidate)
    fixture = ROOT / 'tests/vectors/stratum/pool-loopback.jsonl'
    transcript = [json.loads(line) for line in fixture.read_text(encoding='ascii').splitlines()]
    stubs = {'strict': strict, 'candidate': candidate}
    results = []
    try:
        for mode in ('one-shot', 'persistent'):
            for index, kind in enumerate(('strict', 'candidate', 'strict')):
                results.append(run_case(args, out, mode, index, kind, stubs, transcript))
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        (out / 'failure.json').write_text(json.dumps({'error': str(error), 'results': results},
                                                     indent=2) + '\n', encoding='utf-8')
        raise
    report = {'status': 'passed', 'scope': 'Windows helper selection with CPU-only stubs',
              'source_sha256': sha(Path(__file__)), 'miner_sha256': sha(args.miner),
              'oracle_sha256': sha(args.oracle), 'fixture_sha256': sha(fixture),
              'strict_helper_sha256': sha(args.strict_helper),
              'candidate_helper_sha256': sha(args.candidate_helper),
              'stub_source_sha256': sha(source), 'stub_binary_sha256': sha(strict),
              'results': results}
    (out / 'summary.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    try:
        main()
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        print(f'Selection dry run failed: {error}', file=sys.stderr)
        sys.exit(1)
