"""CPU-only loopback tests for the live CLI's socket wait selection and fallback."""

import json
import os
from pathlib import Path
import queue
import socket
import subprocess
import sys
import tempfile
import threading
import time


def send(peer, message):
    peer.sendall((json.dumps(message) + "\n").encode())


def read(peer_file):
    line = peer_file.readline(65537)
    if not line or len(line) > 65536:
        raise AssertionError("Missing or oversized mock frame")
    return json.loads(line)


def notify(peer, job):
    send(peer, {"id": None, "method": "mining.notify", "params": [job, "00" * 32,
         "01000000", "ffffffff", [], "20000000", "1d00ffff", "65a0bc00", True]})


def handshake(peer, stream):
    subscribe = read(stream)
    assert subscribe["method"] == "mining.subscribe"
    send(peer, {"id": subscribe["id"], "result": [[['mining.set_difficulty', 'mock'],
         ['mining.notify', 'mock']], "aabbccdd", 4], "error": None})
    authorize = read(stream)
    assert authorize["method"] == "mining.authorize"
    send(peer, {"id": authorize["id"], "result": True, "error": None})
    send(peer, {"id": None, "method": "mining.set_difficulty", "params": [1e15]})


def exercise(binary, directory, mode=None, fault=None, expected=None):
    events = queue.Queue()
    observed = []
    process = None
    reader = None
    with tempfile.TemporaryDirectory(prefix="socket-wait-", dir=directory) as temporary:
        stop = Path(temporary) / "stop"
        with socket.socket() as listener:
            listener.bind(("127.0.0.1", 0))
            listener.listen(1)
            listener.settimeout(8)
            port = listener.getsockname()[1]
            command = [binary, "--mine", "--endpoint", f"stratum+tcp://127.0.0.1:{port}",
                       "--login", "mock-wallet.worker", "--extranonce2", "00000000", "--mode", "POOL",
                       "--threads", "1", "--continuous", "--batch-size", "10000000", "--stop-file", str(stop),
                       "--retries", "1"]
            if mode:
                command += ["--socket-wait", mode]
            env = os.environ.copy()
            env.pop("PEPEPOW_TEST_SOCKET_WAIT_FAIL", None)
            if fault:
                env["PEPEPOW_TEST_SOCKET_WAIT_FAIL"] = fault
            process = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                       text=True, encoding="utf-8", env=env)

            def collect():
                try:
                    for line in process.stdout:
                        events.put(json.loads(line))
                finally:
                    events.put({"event": "eof"})

            reader = threading.Thread(target=collect, daemon=True)
            reader.start()

            def until(kind, job=None):
                deadline = time.monotonic() + 8
                while time.monotonic() < deadline:
                    item = events.get(timeout=max(0.001, deadline - time.monotonic()))
                    observed.append(item)
                    if item["event"] == "eof":
                        raise AssertionError(f"Miner exited while waiting for {kind}: {observed}")
                    if item["event"] == kind and (job is None or item.get("job_id") == job):
                        return
                raise AssertionError(f"Missing {kind}: {observed}")

            try:
                peer, _ = listener.accept()
                with peer, peer.makefile("rb") as stream:
                    peer.settimeout(8)
                    handshake(peer, stream)
                    notify(peer, "first")
                    until("search_started", "first")
                    notify(peer, "second")
                    until("search_cancel_requested", "first")
                    until("stale_candidate", "first")
                    until("search_started", "second")
                peer, _ = listener.accept()
                with peer, peer.makefile("rb") as stream:
                    peer.settimeout(8)
                    handshake(peer, stream)
                    notify(peer, "third")
                    until("search_started", "third")
                    stop.touch()
                    if process.wait(timeout=8) != 130:
                        raise AssertionError(f"Unexpected exit: {process.returncode}")
            finally:
                if process.poll() is None:
                    process.kill()
                    process.wait(timeout=5)
                reader.join(timeout=2)
            while not events.empty():
                observed.append(events.get_nowait())
            stderr = process.stderr.read()
            if stderr:
                raise AssertionError(f"Unexpected stderr: {stderr}")
    selections = [e for e in observed if e["event"] == "socket_wait_selected"]
    fallbacks = [e for e in observed if e["event"] == "socket_wait_fallback"]
    if expected == "event":
        assert len(selections) == 2 and not fallbacks, observed
    elif expected:
        assert not selections and len(fallbacks) == 2 and all(
            e["stage"] == expected and (expected == "unsupported_platform" or e["error_code"] != 0)
            for e in fallbacks), observed
    else:
        assert not selections and not fallbacks, observed
    assert not any(e["event"] in ("candidate", "submit_sent") for e in observed), observed


def check_restriction(binary):
    with socket.socket() as allowed, socket.socket() as rejected:
        allowed.bind(("127.0.0.1", 0))
        rejected.bind(("127.0.0.2", 0))
        good = f"stratum+tcp://127.0.0.1:{allowed.getsockname()[1]}"
        bad = f"stratum+tcp://127.0.0.2:{rejected.getsockname()[1]}"
        common = ["--login", "mock-wallet.worker", "--extranonce2", "00000000", "--mode", "POOL",
                  "--threads", "1", "--responses", "1", "--max-runtime-seconds", "10", "--socket-wait", "event"]
        for args in (["--endpoint", bad], ["--endpoint", good, "--fallback-endpoint", bad, "--retries", "1"]):
            result = subprocess.run([binary, "--mine", *args, *common], capture_output=True, timeout=4)
            assert result.returncode == 2 and b"Invalid live-mining arguments" in result.stderr, result


def check_handshake_failure(binary, stage):
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        listener.listen(1)
        listener.settimeout(8)
        port = listener.getsockname()[1]
        command = [binary, "--mine", "--endpoint", f"stratum+tcp://127.0.0.1:{port}",
                   "--login", "mock-wallet.worker", "--extranonce2", "00000000", "--mode", "POOL",
                   "--threads", "1", "--responses", "1", "--max-runtime-seconds", "10", "--socket-wait", "event"]
        process = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        try:
            peer, _ = listener.accept()
            with peer, peer.makefile("rb") as stream:
                peer.settimeout(8)
                request = read(stream)
                assert request["method"] == "mining.subscribe"
                if stage == "authorize":
                    send(peer, {"id": request["id"], "result": [[['mining.set_difficulty', 'mock'],
                         ['mining.notify', 'mock']], "aabbccdd", 4], "error": None})
                    request = read(stream)
                    assert request["method"] == "mining.authorize"
                send(peer, {"id": request["id"], "result": False, "error": [20, "mock failure", None]})
                stdout, stderr = process.communicate(timeout=8)
                assert process.returncode != 0 and f"{stage} handshake failed" in stderr, (stdout, stderr)
                assert '"event":"socket_wait_selected"' not in stdout, stdout
        finally:
            if process.poll() is None:
                process.kill()
                process.wait(timeout=5)


if __name__ == "__main__":
    binary, fault_binary, directory = sys.argv[1:]
    check_restriction(binary)
    for stage in ("subscribe", "authorize"):
        check_handshake_failure(binary, stage)
    exercise(binary, directory)
    exercise(binary, directory, mode="poll")
    exercise(binary, directory, mode="event", expected="event" if sys.platform == "win32" else "unsupported_platform")
    if fault_binary != "none":
        for stage in ("create_completion", "create_read", "register", "reset"):
            exercise(fault_binary, directory, mode="event", fault=stage, expected=stage)
    print("PASS: CPU loopback wait selection, cancellation, shutdown and fallback")
