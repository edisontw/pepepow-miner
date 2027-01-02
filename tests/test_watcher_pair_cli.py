"""Exercise the paired production adapter entry points with a fake IPC child only."""

import json
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import threading

from test_live_pool_miner_loopback import read_line, send_line


def check_isolation(binary: str, variant: str) -> None:
    help_result = subprocess.run([binary, "--mine", "--help"], capture_output=True,
                                 text=True, timeout=5, check=True)
    assert "Watcher comparison research mode accepts only" in help_result.stdout
    assert f"Watcher variant: {variant}" in help_result.stdout
    common = ["--login", "mock-wallet.worker", "--extranonce2", "00000000",
              "--mode", "POOL", "--threads", "1", "--responses", "1",
              "--max-runtime-seconds", "10"]
    with socket.socket() as reserved:
        reserved.bind(("127.0.0.2", 0))
        rejected = f"stratum+tcp://127.0.0.2:{reserved.getsockname()[1]}"
        for endpoints in (["--endpoint", rejected],
                          ["--endpoint", "stratum+tcp://127.0.0.1:1",
                           "--fallback-endpoint", rejected, "--retries", "1"]):
            result = subprocess.run([binary, "--mine", *endpoints, *common],
                                    capture_output=True, text=True, timeout=5)
            assert result.returncode == 2 and "Invalid live-mining arguments" in result.stderr


def notify(peer: socket.socket, job: str) -> None:
    send_line(peer, {"id": None, "method": "mining.set_difficulty", "params": [1e15]})
    send_line(peer, {"id": None, "method": "mining.notify", "params": [
        job, "00" * 32, "01000000", "ffffffff", [], "20000000",
        "1d00ffff", "65a0bc00", True]})


def check_session(binary: str, helper: str, guard: str) -> None:
    first_result, replacement, finished = (threading.Event() for _ in range(3))
    summaries = []
    errors = []
    with tempfile.TemporaryDirectory(prefix="watcher-pair-", dir=Path(binary).parent) as tmp:
        stop = Path(tmp) / "stop.request"
        with socket.socket() as listener:
            listener.bind(("127.0.0.1", 0))
            listener.listen(1)
            listener.settimeout(8)
            port = listener.getsockname()[1]
            command = [binary, "--mine", "--endpoint", f"stratum+tcp://127.0.0.1:{port}",
                       "--login", "mock-wallet.worker", "--extranonce2", "00000000",
                       "--mode", "POOL", "--threads", "1", "--continuous",
                       "--stop-file", str(stop), "--device", "cuda",
                       "--cuda-engine-mode", "persistent", "--cuda-engine", helper,
                       "--cpu-oracle", binary, "--cuda-batch-size", "256"]
            if os.name != "nt":
                command += ["--cuda-process-guard", guard]
            process = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                       text=True)

            def read_events() -> None:
                try:
                    for line in process.stdout:
                        if not line.startswith("{"):
                            continue
                        event = json.loads(line)
                        if event.get("event") == "search_metrics":
                            first_result.set()
                        if event.get("event") == "search_started" and event.get("job_id") == "second":
                            replacement.set()
                        if event.get("event") == "summary":
                            summaries.append(event)
                except Exception as exc:
                    errors.append(exc)
                finally:
                    finished.set()

            reader = threading.Thread(target=read_events, daemon=True)
            reader.start()
            try:
                peer, _ = listener.accept()
                with peer:
                    peer.settimeout(8)
                    request = read_line(peer)
                    assert request["method"] == "mining.subscribe"
                    send_line(peer, {"id": request["id"], "result": [
                        [["mining.set_difficulty", "mock"], ["mining.notify", "mock"]],
                        "aabbccdd", 4], "error": None})
                    request = read_line(peer)
                    assert request["method"] == "mining.authorize"
                    send_line(peer, {"id": request["id"], "result": True, "error": None})
                    notify(peer, "first")
                    assert first_result.wait(8), "fake persistent search did not complete"
                    notify(peer, "second")
                    assert replacement.wait(8), "replacement did not start"
                    stop.write_text("stop\n", encoding="ascii")
                    process.wait(timeout=8)
            finally:
                if process.poll() is None:
                    process.kill()
                    process.wait()
                reader.join(timeout=3)
                stderr = process.stderr.read()
                process.stdout.close()
                process.stderr.close()
            assert finished.is_set() and not errors, errors
            assert process.returncode == 130, (process.returncode, stderr)
            assert len(summaries) == 1 and summaries[0].get("stop_reason") == "stop_file", summaries


if __name__ == "__main__":
    control, candidate, helper, guard = sys.argv[1:]
    for miner, variant in ((control, "sleep-control"), (candidate, "stop-aware")):
        check_isolation(miner, variant)
        check_session(miner, helper, guard)
