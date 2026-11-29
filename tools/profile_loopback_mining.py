#!/usr/bin/env python3
"""Collect a bounded timing profile from a localhost-only Stratum session."""

from __future__ import annotations

import argparse
import datetime
import hashlib
import math
import json
import platform
import queue
import socket
import statistics
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
FIXTURE_DIR = ROOT / "tests" / "vectors" / "stratum"
TIMING_FIELDS = (
    "active_search_us",
    "backend_wall_us",
    "worker_execution_us",
    "job_prepare_us",
    "job_wait_us",
    "worker_socket_poll_wait_us",
    "socket_poll_interval_samples",
    "unclassified_search_window_us",
    "measured_overlap_us",
    "cpu_search_us",
    "cuda_child_startup_us",
    "cuda_process_wall_us",
    "cuda_child_wait_us",
    "cuda_child_cleanup_us",
    "cuda_result_read_decode_us",
    "cuda_job_prepare_us",
    "gpu_kernel_us",
    "host_to_device_us",
    "device_to_host_us",
    "engine_cpu_candidate_recheck_us",
    "parent_cpu_candidate_recheck_us",
)


def read_line(peer: socket.socket, limit: int = 65536) -> bytes:
    data = bytearray()
    while len(data) < limit:
        chunk = peer.recv(1)
        if not chunk:
            raise RuntimeError("miner closed the loopback socket during handshake")
        data += chunk
        if chunk == b"\n":
            return bytes(data)
    raise RuntimeError("miner sent an oversized Stratum frame")


def write_line(peer: socket.socket, value: dict) -> None:
    peer.sendall(json.dumps(value, separators=(",", ":")).encode("ascii") + b"\n")


def percentile(values: list[float], fraction: float) -> float | None:
    if not values:
        return None
    ordered = sorted(values)
    index = max(0, min(len(ordered) - 1, math.ceil(len(ordered) * fraction) - 1))
    return ordered[index]


def digest(path: Path) -> str:
    hasher = hashlib.sha256()
    with path.open("rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            hasher.update(block)
    return hasher.hexdigest()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--miner", required=True, type=Path)
    parser.add_argument("--device", required=True, choices=("cpu", "cuda"))
    parser.add_argument("--seconds", type=float, default=12.0)
    parser.add_argument("--nonce-count", type=int, default=512)
    parser.add_argument("--threads", type=int, default=1)
    parser.add_argument("--cuda-engine", type=Path)
    parser.add_argument("--cpu-oracle", type=Path)
    parser.add_argument("--cuda-batch-size", type=int, default=128)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()

    miner = args.miner.resolve()
    output = args.output.resolve()
    engine = args.cuda_engine.resolve() if args.cuda_engine else None
    oracle = args.cpu_oracle.resolve() if args.cpu_oracle else None
    if not miner.is_file():
        parser.error(f"miner executable does not exist: {miner}")
    if not 2.0 <= args.seconds <= 120.0:
        parser.error("--seconds must be in 2..120")
    if not 1 <= args.nonce_count <= 10000:
        parser.error("--nonce-count must be in 1..10000")
    if not 1 <= args.threads <= 256:
        parser.error("--threads must be in 1..256")
    if not 1 <= args.cuda_batch_size <= 256:
        parser.error("--cuda-batch-size must be in 1..256")
    if args.device == "cuda":
        if engine is None or oracle is None or not engine.is_file() or not oracle.is_file():
            parser.error("CUDA profiling requires existing --cuda-engine and --cpu-oracle files")
    elif engine is not None or oracle is not None:
        parser.error("--cuda-engine and --cpu-oracle apply only to --device cuda")
    if output.exists():
        parser.error(f"refusing to overwrite profile output: {output}")

    transcript = [json.loads(line) for line in
                  (FIXTURE_DIR / "pool-loopback.jsonl").read_text(encoding="ascii").splitlines()]
    subscribe_reply = transcript[0]
    authorize_reply = transcript[1]
    notify = transcript[3]
    notify["params"][0] = "loopback-profile-job"
    difficulty = {"id": None, "method": "mining.set_difficulty", "params": [1e15]}
    event_queue: queue.Queue[dict | BaseException] = queue.Queue()
    events: list[dict] = []
    stderr_lines: list[str] = []
    run_args = [
        str(miner), "--mine", "--endpoint", "stratum+tcp://127.0.0.1:PORT",
        "--login", "loopback-profile.worker", "--extranonce2", "00000001",
        "--mode", "POOL", "--threads", str(args.threads), "--continuous",
        "--batch-size", str(args.nonce_count),
    ]
    if args.device == "cuda" and engine is not None and oracle is not None:
        run_args.extend(("--device", "cuda", "--cuda-engine", str(engine),
                         "--cpu-oracle", str(oracle), "--cuda-batch-size",
                         str(args.cuda_batch_size)))

    with tempfile.TemporaryDirectory(prefix="pepepow-v013-profile-") as temporary:
        stop_file = Path(temporary) / "stop.request"
        profile_started = None
        stop_requested_at = None
        process_exited_at = None
        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as listener:
            listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            listener.bind(("127.0.0.1", 0))
            listener.listen(1)
            listener.settimeout(0.2)
            port = listener.getsockname()[1]
            run_args[3] = f"stratum+tcp://127.0.0.1:{port}"
            run_args.extend(("--stop-file", str(stop_file)))
            run_started_utc = datetime.datetime.now(datetime.timezone.utc) \
                .isoformat(timespec="seconds").replace("+00:00", "Z")
            started = time.monotonic()
            process = subprocess.Popen(
                run_args, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                text=True, encoding="utf-8", errors="replace", bufsize=1,
            )

            def drain_stdout() -> None:
                assert process.stdout is not None
                for line in process.stdout:
                    try:
                        item = json.loads(line)
                        events.append(item)
                        event_queue.put(item)
                    except json.JSONDecodeError as error:
                        event_queue.put(RuntimeError(f"invalid miner JSONL: {error}: {line!r}"))
                        return
                event_queue.put(EOFError("miner closed stdout"))

            def drain_stderr() -> None:
                assert process.stderr is not None
                stderr_lines.extend(process.stderr)

            stdout_thread = threading.Thread(target=drain_stdout, daemon=True)
            stderr_thread = threading.Thread(target=drain_stderr, daemon=True)
            stdout_thread.start()
            stderr_thread.start()

            try:
                accept_deadline = time.monotonic() + 8
                while True:
                    try:
                        peer, address = listener.accept()
                        break
                    except socket.timeout:
                        if process.poll() is not None:
                            raise RuntimeError(
                                f"miner exited before connecting ({process.returncode}): {stderr_lines}")
                        if time.monotonic() >= accept_deadline:
                            raise RuntimeError("miner did not connect to its local loopback listener")
                if address[0] != "127.0.0.1":
                    raise RuntimeError(f"unexpected peer address: {address[0]}")
                with peer:
                    peer.settimeout(5)
                    subscribe = json.loads(read_line(peer))
                    if subscribe.get("method") != "mining.subscribe":
                        raise RuntimeError(f"unexpected first request: {subscribe}")
                    write_line(peer, {"id": subscribe["id"], **subscribe_reply})
                    authorize = json.loads(read_line(peer))
                    if authorize.get("method") != "mining.authorize":
                        raise RuntimeError(f"unexpected authorize request: {authorize}")
                    write_line(peer, {"id": authorize["id"], **authorize_reply})
                    peer.sendall((json.dumps(difficulty, separators=(",", ":")) + "\n" +
                                  json.dumps(notify, separators=(",", ":")) + "\n").encode("ascii"))

                    ready_deadline = time.monotonic() + 5
                    while time.monotonic() < ready_deadline and not any(
                            item.get("event") == "search_started" for item in events):
                        try:
                            item = event_queue.get(timeout=0.25)
                        except queue.Empty:
                            if process.poll() is not None:
                                raise RuntimeError(f"miner exited before search started: {stderr_lines}")
                            continue
                        if isinstance(item, BaseException):
                            raise RuntimeError(str(item))
                    if not any(item.get("event") == "search_started" for item in events):
                        raise RuntimeError("miner did not start a search within five seconds")

                    profile_started = time.monotonic()
                    time.sleep(args.seconds)
                    stop_file.touch()
                    stop_requested_at = time.monotonic()
                    try:
                        process.wait(timeout=20)
                        process_exited_at = time.monotonic()
                    except subprocess.TimeoutExpired:
                        process.kill()
                        process.wait(timeout=5)
                        raise RuntimeError("miner did not stop after the local stop file")
            finally:
                if process.poll() is None:
                    process.kill()
                    process.wait(timeout=5)
                stdout_thread.join(timeout=3)
                stderr_thread.join(timeout=3)

    if process.returncode != 130:
        raise RuntimeError(f"expected cooperative stop exit 130, got {process.returncode}: {stderr_lines}")
    metrics = [item for item in events if item.get("event") == "search_metrics"]
    summary = next((item for item in reversed(events) if item.get("event") == "summary"), None)
    if not metrics or summary is None:
        raise RuntimeError(f"profile did not produce search metrics and summary: {stderr_lines}")

    distributions = {}
    for field in TIMING_FIELDS:
        values = [float(item[field]) for item in metrics
                  if isinstance(item.get(field), (int, float))]
        if values:
            distributions[field] = {
                "samples": len(values),
                "min": min(values),
                "median": statistics.median(values),
                "p95_nearest_rank": percentile(values, 0.95),
                "max": max(values),
                "unit": "microseconds",
            }

    event_counts: dict[str, int] = {}
    for item in events:
        name = item.get("event", "unknown")
        event_counts[name] = event_counts.get(name, 0) + 1
    record = {
        "profile_version": 1,
        "scope": "localhost-only deterministic high-difficulty Stratum session; no public pool",
        "run_started_utc": run_started_utc,
        "host_os": platform.platform(),
        "device": args.device,
        "threads": args.threads,
        "nonce_count_per_search": args.nonce_count,
        "cuda_batch_size": args.cuda_batch_size if args.device == "cuda" else None,
        "requested_profile_seconds": args.seconds,
        "miner_sha256": digest(miner),
        "cuda_engine_sha256": digest(engine) if engine else None,
        "cpu_oracle_sha256": digest(oracle) if oracle else None,
        "source_head": subprocess.run(
            ["git", "-C", str(ROOT), "rev-parse", "HEAD"],
            check=True, capture_output=True, text=True,
        ).stdout.strip(),
        "process_exit_code": process.returncode,
        "summary": {key: summary.get(key) for key in (
            "accepted", "rejected", "pool_errors", "stale_candidates", "invalid",
            "hashes", "local_hashrate_hps", "average_active_search_rate_hps",
            "whole_session_hashrate_hps", "active_search_timing_status",
            "elapsed_seconds", "stop_reason",
        )},
        "session_setup_timing": {
            "process_startup_us": next((item.get("process_startup_us") for item in events
                                         if item.get("event") == "run_started"), None),
            "connection_setup_us": next((item.get("connection_setup_us") for item in events
                                          if item.get("event") == "connected"), None),
            "process_lifetime_wall_seconds": time.monotonic() - started,
            "stop_file_to_process_exit_us": (
                int((process_exited_at - stop_requested_at) * 1_000_000)
                if process_exited_at is not None and stop_requested_at is not None else None
            ),
            "shutdown_measurement": "The external wall interval ends when the CLI process exits after a cooperative stop-file request. The GUI lifecycle separately emits process_teardown_us.",
        },
        "process_lifetime_wall_seconds": time.monotonic() - started,
        "profile_window_wall_seconds": time.monotonic() - profile_started,
        "event_counts": event_counts,
        "search_metrics_samples": len(metrics),
        "timing_distributions": distributions,
        "timing_interpretation": {
            "active_search_us": "CPU search time or GPU kernel time; unavailable values are omitted.",
            "backend_wall_us": "One search call wall time, including cancellation/child process work.",
            "job_wait_us": "Cumulative wait for Stratum frames outside search calls.",
            "worker_socket_poll_wait_us": "Wait intervals overlapping worker execution.",
            "unclassified_search_window_us": "Search wall time outside the interval union of worker and socket waits.",
            "measured_overlap_us": "Overlap between worker execution and socket polling; do not add timing categories as if exclusive.",
            "device_to_host_us": "May include waiting for queued GPU kernels; compare with GPU kernel time as an overlapping interval.",
        },
    }
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(json.dumps(record, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    print(json.dumps({
        "output": str(output),
        "device": args.device,
        "search_metrics_samples": len(metrics),
        "summary": record["summary"],
        "timing_distributions": distributions,
    }, indent=2, sort_keys=True))
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, RuntimeError, subprocess.SubprocessError) as error:
        print(f"profile failed: {error}", file=sys.stderr)
        raise SystemExit(1)
