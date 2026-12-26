#!/usr/bin/env python3
"""Measure local job replacement and cooperative stop latency for one miner."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import queue
import socket
import statistics
import subprocess
import sys
import tempfile
import threading
import time

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools'))
from profile_loopback_mining import cuda_engine_arguments, read_line, write_line


def run(miner, device, batch, engine, oracle, directory, updates=6,
        burst_size=1, interval_ms=100, burst_gap_ms=0, socket_wait='poll'):
    events = queue.Queue(maxsize=10000)
    observations = []
    errors = []
    process = None
    started = time.monotonic()
    with tempfile.TemporaryDirectory(prefix='job-latency-', dir=directory) as temporary:
        stop = Path(temporary) / 'stop.request'
        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as listener:
            listener.bind(('127.0.0.1', 0))
            listener.listen(1)
            listener.settimeout(6)
            port = listener.getsockname()[1]
            command = [str(miner), '--mine', '--endpoint', f'stratum+tcp://127.0.0.1:{port}',
                       '--login', 'local-latency.worker', '--extranonce2', '00000001', '--mode', 'POOL',
                       '--threads', '1', '--continuous', '--batch-size', '100000', '--stop-file', str(stop)]
            if socket_wait != 'poll':
                command.extend(('--socket-wait', socket_wait))
            if device == 'cuda':
                command.extend(cuda_engine_arguments(engine, oracle, batch, 'persistent', None,
                                                     windows=sys.platform == 'win32'))
            process = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                       text=True, encoding='utf-8', errors='replace')

            def read_events():
                try:
                    for line in process.stdout:
                        event = json.loads(line)
                        if event.get('event') in ('candidate', 'submit_sent'):
                            signal = os.environ.get('PEPEPOW_STAGE9_STOP_SIGNAL')
                            if signal:
                                Path(signal).write_text(str(event.get('event')), encoding='utf-8')
                        events.put_nowait((time.monotonic_ns(), event))
                except (ValueError, queue.Full) as error:
                    errors.append(str(error))
                finally:
                    try:
                        events.put_nowait((time.monotonic_ns(), {'event': 'eof'}))
                    except queue.Full:
                        errors.append('Event queue overflow')

            def read_errors():
                for line in process.stderr:
                    errors.append(line[:1024].strip())

            reader = threading.Thread(target=read_events, daemon=True)
            stderr = threading.Thread(target=read_errors, daemon=True)
            reader.start()
            stderr.start()
            failure = None

            def await_event(kind, job=None, timeout=6):
                deadline = time.monotonic() + timeout
                while time.monotonic() < deadline:
                    try:
                        stamp, event = events.get(timeout=max(0.001, deadline - time.monotonic()))
                    except queue.Empty:
                        break
                    name = event.get('event')
                    observations.append(name)
                    if name in ('candidate', 'submit_sent', 'eof'):
                        raise RuntimeError(f'Unexpected {name} while waiting for {kind}: {errors}')
                    if name == kind and (job is None or event.get('job_id') == job):
                        return stamp, event
                raise RuntimeError(f'Timed out waiting for {kind} / {job}: {errors}')

            def notify(peer, job):
                stamp = time.monotonic_ns()
                write_line(peer, {'id': None, 'method': 'mining.notify', 'params': [job, '00' * 32,
                    '01000000', 'ffffffff', [], '20000000', '1d00ffff', '65a0bc00', True]})
                return stamp

            try:
                peer, address = listener.accept()
                if address[0] != '127.0.0.1':
                    raise RuntimeError('Non-loopback peer')
                with peer:
                    peer.settimeout(5)
                    peer.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                    subscribe = json.loads(read_line(peer))
                    if subscribe.get('method') != 'mining.subscribe':
                        raise RuntimeError('Expected subscribe')
                    write_line(peer, {'id': subscribe['id'], 'result': [[['mining.set_difficulty', 'mock'],
                               ['mining.notify', 'mock']], 'aabbccdd', 4], 'error': None})
                    authorize = json.loads(read_line(peer))
                    if authorize.get('method') != 'mining.authorize':
                        raise RuntimeError('Expected authorize')
                    write_line(peer, {'id': authorize['id'], 'result': True, 'error': None})
                    write_line(peer, {'id': None, 'method': 'mining.set_difficulty', 'params': [1e15]})
                    notify(peer, 'job-0')
                    await_event('search_started', 'job-0')
                    timings = []
                    for index in range(1, updates + 1):
                        time.sleep(interval_ms / 1000)
                        old = f'job-{(index-1) * burst_size}'
                        new = f'job-{index * burst_size}'
                        sent = last_sent = None
                        for offset in range(1, burst_size + 1):
                            if offset > 1:
                                time.sleep(burst_gap_ms / 1000)
                            stamp = notify(peer, f'job-{(index-1) * burst_size + offset}')
                            if sent is None:
                                sent = stamp
                            last_sent = stamp
                        cancel, _ = await_event('search_cancel_requested', old)
                        stale, event = await_event('stale_candidate', old)
                        if event.get('search_status') != 'cancelled':
                            raise RuntimeError('Replaced search was not cancelled')
                        restart, _ = await_event('search_started', new)
                        timings.append({'cancel_observed_ms': (cancel-sent)/1e6,
                                        'stale_observed_ms': (stale-sent)/1e6,
                                        'replacement_started_ms': (restart-sent)/1e6,
                                        'last_notify_to_restart_ms': (restart-last_sent)/1e6})
                    time.sleep(0.1)
                    stop_at = time.monotonic_ns()
                    stop.touch()
                    code = process.wait(timeout=10)
                    stop_ms = (time.monotonic_ns()-stop_at)/1e6
                    if code != 130:
                        raise RuntimeError(f'Unexpected exit {code}: {errors}')
            except (OSError, ValueError, RuntimeError) as error:
                failure = error
            finally:
                if process.poll() is None:
                    process.kill()
                    process.wait(timeout=5)
                reader.join(timeout=2)
                stderr.join(timeout=2)
            if failure:
                raise RuntimeError(f'{failure}; stderr={errors}; exit={process.returncode}') from failure
    if errors:
        raise RuntimeError(f'Miner output errors: {errors}')
    while not events.empty():
        _, event = events.get_nowait()
        if event.get('event') in ('candidate', 'submit_sent'):
            raise RuntimeError('Unexpected submission during shutdown')
    def identity(path):
        return hashlib.sha256(path.read_bytes()).hexdigest() if path else None

    return {'status': 'pass', 'device': device, 'cuda_batch_size': batch if device == 'cuda' else None,
            'miner_sha256': identity(miner), 'engine_sha256': identity(engine), 'oracle_sha256': identity(oracle),
            'burst_size': burst_size, 'interval_ms': interval_ms, 'burst_gap_ms': burst_gap_ms,
            'notifications_sent': 1 + updates * burst_size,
            'updates': timings, 'stop_to_exit_ms': stop_ms, 'elapsed_s': time.monotonic()-started,
            'events_observed': len(observations), 'clock': 'external monotonic receipt time'}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--miner', type=Path, required=True)
    parser.add_argument('--device', choices=('cpu', 'cuda'), required=True)
    parser.add_argument('--batch', type=int, choices=(64, 128, 256, 512, 1024), default=128)
    parser.add_argument('--stage9-batch-research', action='store_true')
    parser.add_argument('--production-batch-optin', action='store_true')
    parser.add_argument('--socket-wait', choices=('poll', 'event'), default='poll')
    parser.add_argument('--updates', type=int, default=6)
    parser.add_argument('--burst-size', type=int, default=1)
    parser.add_argument('--interval-ms', type=int, default=100)
    parser.add_argument('--burst-gap-ms', type=int, default=0)
    parser.add_argument('--engine', type=Path)
    parser.add_argument('--oracle', type=Path)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--owner-approved', action='store_true')
    args = parser.parse_args()
    if args.production_batch_optin and (sys.platform != 'win32' or args.stage9_batch_research or
            args.device != 'cuda' or args.batch not in (512, 1024)):
        parser.error('Production batch opt-in requires Windows CUDA at 512 or 1024')
    if args.batch > 256 and not (args.production_batch_optin or
                                  (args.stage9_batch_research and args.device == 'cuda')):
        parser.error('Larger batches require explicit Stage 9 CUDA research')
    if not 1 <= args.updates <= 200 or not 1 <= args.burst_size <= 8:
        parser.error('--updates must be in 1..200 and --burst-size in 1..8')
    if not 0 <= args.interval_ms <= 1000 or not 0 <= args.burst_gap_ms <= 50:
        parser.error('Invalid update interval or burst gap')
    if args.device == 'cuda' and not (args.owner_approved and args.engine and args.oracle):
        parser.error('CUDA requires Owner approval, engine and oracle')
    if args.device == 'cpu' and (args.engine or args.oracle):
        parser.error('CPU mode does not accept CUDA artifacts')
    output = args.output.resolve()
    if not output.is_relative_to((ROOT/'build').resolve()) or output.exists():
        parser.error('Use a new output file under the repository build directory')
    output.parent.mkdir(parents=True, exist_ok=True)
    try:
        result = run(args.miner.resolve(), args.device, args.batch,
                     args.engine.resolve() if args.engine else None,
                     args.oracle.resolve() if args.oracle else None, output.parent, args.updates,
                     args.burst_size, args.interval_ms, args.burst_gap_ms, args.socket_wait)
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
        result = {'status': 'failed', 'reason': str(error)}
    with output.open('x', encoding='utf-8') as stream:
        json.dump(result, stream, indent=2)
        stream.write('\n')
    print(json.dumps(result))
    return 0 if result['status'] == 'pass' else 1


if __name__ == '__main__':
    sys.exit(main())
