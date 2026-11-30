"""Focused deterministic submit-delay fixture for the offline Stratum miner.

Run after building the offline miner:
    python tests/test_submit_latency_loopback.py path/to/offline_stratum_miner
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


def main() -> int:
    if len(sys.argv) != 2:
        raise SystemExit("usage: test_submit_latency_loopback.py OFFLINE_MINER")
    binary = str(Path(sys.argv[1]).resolve())
    transcript = (FIXTURE_DIR / "pool-loopback.jsonl").read_text(encoding="ascii").splitlines()
    expected = json.loads((FIXTURE_DIR / "pool-loopback-expected.json").read_text(encoding="utf-8"))
    extranonce2 = expected["extranonce2"]

    listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    listener.bind(("127.0.0.1", 0))
    if listener.getsockname()[0] != "127.0.0.1":
        raise AssertionError("fixture must bind only to IPv4 localhost")
    listener.listen(1)
    listener.settimeout(5)
    command = [
        binary, str(listener.getsockname()[1]), "mock.worker", "0", "10000", extranonce2,
        "--responses", "1", "--max-ms", "10000", "--threads", "1",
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
    peer = None

    def until(predicate, timeout: float = 5.0) -> dict:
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
        peer, address = listener.accept()
        if address[0] != "127.0.0.1":
            raise AssertionError(f"unexpected peer address: {address!r}")
        peer.settimeout(5)
        subscribe = json.loads(read_line(peer))
        if subscribe != {"id": 1, "method": "mining.subscribe", "params": []}:
            raise AssertionError(f"unexpected subscribe request: {subscribe!r}")
        peer.sendall((transcript[0] + "\n").encode("ascii"))
        authorize = json.loads(read_line(peer))
        if authorize.get("method") != "mining.authorize":
            raise AssertionError(f"unexpected authorize request: {authorize!r}")
        peer.sendall((transcript[1] + "\n").encode("ascii"))
        peer.sendall((
            transcript[2] + "\n" + notify_for(transcript[3], "delayed-submit-job").decode("ascii")
        ).encode("ascii"))

        candidate = until(lambda item: item.get("event") == "candidate" and
                           item.get("job_id") == "delayed-submit-job")
        submit = json.loads(read_line(peer))
        if submit.get("method") != "mining.submit":
            raise AssertionError(f"unexpected submit request: {submit!r}")
        if submit["params"][-1] != f"{expected['expected_nonce']:08x}":
            raise AssertionError(f"submit nonce did not match the independent fixture: {submit!r}")
        sent = until(lambda item: item.get("event") == "submit_sent" and
                      item.get("share_correlation_id") == candidate.get("share_correlation_id"))

        delay_ms = 100
        delay_started = time.monotonic_ns()
        time.sleep(delay_ms / 1000.0)
        peer.sendall((json.dumps(
            {"id": submit["id"], "result": True, "error": None},
            separators=(",", ":"),
        ) + "\n").encode())
        response = until(lambda item: item.get("event") == "submit_response" and
                          item.get("share_correlation_id") == sent.get("share_correlation_id"))
        metrics = until(lambda item: item.get("event") == "submit_metrics" and
                        item.get("share_correlation_id") == sent.get("share_correlation_id"))
        if response.get("outcome") != "accepted":
            raise AssertionError(f"delayed fixture response was not accepted: {response!r}")
        if metrics.get("submit_schedule_wait_us") != 0:
            raise AssertionError(f"non-live fixture unexpectedly waited at submit gate: {metrics!r}")
        response_wait_us = metrics.get("submit_response_wait_us")
        if not isinstance(response_wait_us, int) or not 80_000 <= response_wait_us <= 1_000_000:
            raise AssertionError(f"100 ms fixture delay was not charged to response wait: {metrics!r}")
        measured_after_send_ms = (time.monotonic_ns() - delay_started) / 1_000_000
        if measured_after_send_ms < delay_ms:
            raise AssertionError("fixture's monotonic delayed-response schedule was violated")

        if process.wait(timeout=5) != 0:
            raise AssertionError(f"miner exited {process.returncode}: {''.join(captured_stderr)}")
        stdout_thread.join(timeout=2)
        stderr_thread.join(timeout=2)
        summary = next(item for item in captured_events if item.get("event") == "summary")
        if summary.get("accepted") != 1 or summary.get("rejected") != 0:
            raise AssertionError(f"unexpected final accounting: {summary!r}")
        print(
            "PASS: localhost-only fixed 100 ms submit delay; "
            f"schedule_wait_us={metrics['submit_schedule_wait_us']}, "
            f"response_wait_us={response_wait_us}"
        )
        return 0
    finally:
        listener.close()
        if peer is not None:
            peer.close()
        if process.poll() is None:
            process.kill()
            process.wait(timeout=5)
        if process.stdout:
            process.stdout.close()
        if process.stderr:
            process.stderr.close()


if __name__ == "__main__":
    raise SystemExit(main())
