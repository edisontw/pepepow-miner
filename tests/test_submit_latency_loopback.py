"""Measure separate submit-gate and reply waits against a localhost Stratum peer.

Run after building the opt-in live CPU executable:
    python tests/test_submit_latency_loopback.py path/to/pepepow-live-cpu-miner
"""

from __future__ import annotations

import json
import queue
from pathlib import Path
import socket
import subprocess
import sys
import threading
import time

TESTS_DIR = Path(__file__).resolve().parent
FIXTURE_DIR = TESTS_DIR / "vectors" / "stratum"
sys.path.insert(0, str(TESTS_DIR))

from test_offline_stratum_miner_e2e import notify_for, read_line  # noqa: E402


SUBMIT_INTERVAL_MS = 450
FIRST_RESPONSE_DELAY_MS = 100
SECOND_RESPONSE_DELAY_MS = 60


def serve(listener: socket.socket, submissions: list[tuple[int, dict]],
          errors: list[BaseException]) -> None:
    peer = None
    try:
        listener.settimeout(8)
        peer, address = listener.accept()
        if address[0] != "127.0.0.1":
            raise AssertionError(f"unexpected peer address: {address!r}")
        peer.settimeout(5)
        subscribe = json.loads(read_line(peer))
        if subscribe.get("method") != "mining.subscribe":
            raise AssertionError(f"unexpected subscribe request: {subscribe!r}")
        peer.sendall((json.dumps({
            "id": subscribe["id"],
            "result": [[
                ["mining.set_difficulty", "fixture-difficulty"],
                ["mining.notify", "fixture-job"],
            ], "aabbccdd", 4],
            "error": None,
        }, separators=(",", ":")) + "\n").encode("ascii"))

        authorize = json.loads(read_line(peer))
        if authorize.get("method") != "mining.authorize":
            raise AssertionError(f"unexpected authorize request: {authorize!r}")
        peer.sendall((json.dumps({
            "id": authorize["id"], "result": True, "error": None,
        }, separators=(",", ":")) + "\n").encode("ascii"))

        transcript = (FIXTURE_DIR / "pool-loopback.jsonl").read_text(
            encoding="ascii").splitlines()
        peer.sendall((
            '{"id":null,"method":"mining.set_difficulty","params":[0.0000015]}\n'
            + notify_for(transcript[3], "submit-spacing-job").decode("ascii")
        ).encode("ascii"))

        delays = (FIRST_RESPONSE_DELAY_MS, SECOND_RESPONSE_DELAY_MS)
        for index, delay_ms in enumerate(delays):
            submit = json.loads(read_line(peer))
            received_ns = time.monotonic_ns()
            if submit.get("method") != "mining.submit":
                raise AssertionError(f"unexpected Stratum request: {submit!r}")
            if submit.get("id") is None:
                raise AssertionError(f"submit request has no request ID: {submit!r}")
            submissions.append((received_ns, submit))
            time.sleep(delay_ms / 1000.0)
            peer.sendall((json.dumps({
                "id": submit["id"], "result": True, "error": None,
            }, separators=(",", ":")) + "\n").encode("ascii"))
    except BaseException as exc:  # Preserve fixture-thread assertions for the caller.
        errors.append(exc)
    finally:
        if peer is not None:
            peer.close()
        listener.close()


def main() -> int:
    if len(sys.argv) != 2:
        raise SystemExit("usage: test_submit_latency_loopback.py LIVE_CPU_MINER")
    binary = str(Path(sys.argv[1]).resolve())
    transcript = (FIXTURE_DIR / "pool-loopback.jsonl").read_text(
        encoding="ascii").splitlines()
    listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    listener.bind(("127.0.0.1", 0))
    if listener.getsockname()[0] != "127.0.0.1":
        raise AssertionError("fixture must bind only to IPv4 localhost")
    listener.listen(1)
    port = listener.getsockname()[1]
    submissions: list[tuple[int, dict]] = []
    server_errors: list[BaseException] = []
    server = threading.Thread(target=serve,
                              args=(listener, submissions, server_errors), daemon=True)
    server.start()

    command = [
        binary, "--mine", "--endpoint", f"stratum+tcp://127.0.0.1:{port}",
        "--login", "synthetic.worker", "--extranonce2", "00000000",
        "--mode", "POOL", "--threads", "1", "--responses", "2",
        "--max-runtime-seconds", "10", "--batch-size", "10001",
        "--submit-interval-ms", str(SUBMIT_INTERVAL_MS), "--retries", "0",
    ]
    process = subprocess.Popen(
        command,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        encoding="utf-8",
        bufsize=1,
    )
    events: queue.Queue[dict | BaseException] = queue.Queue()
    captured_events: list[dict] = []
    captured_stderr: list[str] = []

    def drain_stdout() -> None:
        assert process.stdout
        for line in process.stdout:
            try:
                event = json.loads(line)
                captured_events.append(event)
                events.put(event)
            except json.JSONDecodeError as exc:
                events.put(AssertionError(f"invalid CLI JSONL: {exc}: {line!r}"))
                return
        events.put(EOFError("miner closed its event stream"))

    def drain_stderr() -> None:
        assert process.stderr
        captured_stderr.extend(process.stderr.readlines())

    stdout_thread = threading.Thread(target=drain_stdout, daemon=True)
    stderr_thread = threading.Thread(target=drain_stderr, daemon=True)
    stdout_thread.start()
    stderr_thread.start()
    peer_closed = False

    def until(predicate, timeout: float = 6.0) -> dict:
        deadline = time.monotonic() + timeout
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise TimeoutError(f"timed out waiting for event; events={captured_events!r}")
            item = events.get(timeout=remaining)
            if isinstance(item, BaseException):
                raise AssertionError(f"event stream failed: {item}")
            if predicate(item):
                return item

    try:
        correlated: list[dict] = []
        for index, nonce in enumerate(("00000000", "00000001")):
            candidate = until(lambda item: item.get("event") == "candidate" and
                              item.get("job_id") == "submit-spacing-job")
            correlation = candidate.get("share_correlation_id")
            request = until(lambda item: item.get("event") == "submit_request" and
                            item.get("share_correlation_id") == correlation)
            sent = until(lambda item: item.get("event") == "submit_sent" and
                         item.get("share_correlation_id") == correlation)
            response = until(lambda item: item.get("event") == "submit_response" and
                             item.get("share_correlation_id") == correlation)
            metrics = until(lambda item: item.get("event") == "submit_metrics" and
                            item.get("share_correlation_id") == correlation)
            if candidate.get("nonce") != nonce or sent.get("nonce") != nonce:
                raise AssertionError(f"unexpected sequential candidate nonce: {candidate!r}; {sent!r}")
            if request.get("job_generation") != candidate.get("job_generation") or \
               sent.get("connection_generation") != candidate.get("connection_generation"):
                raise AssertionError(f"submit lost its candidate generation: {candidate!r}; {sent!r}")
            if response.get("outcome") != "accepted":
                raise AssertionError(f"fixture response was not accepted: {response!r}")
            if request.get("share_correlation_id") != sent.get("share_correlation_id") or \
               metrics.get("share_correlation_id") != correlation:
                raise AssertionError("submit events lost their share correlation ID")
            if index == 0 and request.get("submit_schedule_wait_us") != 0:
                raise AssertionError(f"first submit unexpectedly waited at the gate: {request!r}")
            correlated.append(metrics)

        status = process.wait(timeout=8)
        stdout_thread.join(timeout=2)
        stderr_thread.join(timeout=2)
        server.join(timeout=2)
        peer_closed = True
        if server.is_alive():
            raise AssertionError("localhost Stratum fixture did not stop")
        if server_errors:
            raise server_errors[0]
        if status != 0:
            raise AssertionError(f"miner exited {status}: {''.join(captured_stderr)}")
        if len(submissions) != 2:
            raise AssertionError(f"expected exactly two submit requests, received {len(submissions)}")

        nonces = [submit["params"][-1] for _, submit in submissions]
        request_ids = [submit["id"] for _, submit in submissions]
        correlations = [metrics.get("share_correlation_id") for metrics in correlated]
        if nonces != ["00000000", "00000001"]:
            raise AssertionError(f"submit nonce cursor did not advance sequentially: {nonces}")
        if len(set(request_ids)) != 2 or len(set(correlations)) != 2:
            raise AssertionError("duplicate submit request or share correlation ID")
        if any(item.get("event") == "duplicate_candidate" for item in captured_events):
            raise AssertionError("fixture unexpectedly produced a duplicate candidate")

        interval_us = (submissions[1][0] - submissions[0][0]) // 1000
        schedule_wait_us = correlated[1].get("submit_schedule_wait_us")
        response_wait_us = [item.get("submit_response_wait_us") for item in correlated]
        if interval_us < (SUBMIT_INTERVAL_MS - 30) * 1000:
            raise AssertionError(f"submit interval was shorter than its gate: {interval_us} us")
        if not isinstance(schedule_wait_us, int) or not 150_000 <= schedule_wait_us <= 700_000:
            raise AssertionError(f"nonzero submit schedule wait was not measured: {correlated[1]!r}")
        if any(not isinstance(value, int) for value in response_wait_us) or \
           not 70_000 <= response_wait_us[0] <= 700_000 or \
           not 40_000 <= response_wait_us[1] <= 700_000:
            raise AssertionError(f"delayed response wait was not measured separately: {correlated!r}")

        summary = next(item for item in captured_events if item.get("event") == "summary")
        if summary.get("accepted") != 2 or summary.get("rejected") != 0:
            raise AssertionError(f"unexpected final share accounting: {summary!r}")
        print(
            "PASS: localhost-only spacing/delay fixture; "
            f"interval_us={interval_us}, schedule_wait_us={schedule_wait_us}, "
            f"response_wait_us={response_wait_us}"
        )
        return 0
    finally:
        if not peer_closed:
            listener.close()
        if process.poll() is None:
            process.kill()
            process.wait(timeout=5)
        if process.stdout:
            process.stdout.close()
        if process.stderr:
            process.stderr.close()
        server.join(timeout=2)


if __name__ == "__main__":
    raise SystemExit(main())
