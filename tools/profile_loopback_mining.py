#!/usr/bin/env python3
"""Collect a bounded timing profile from a localhost-only Stratum session."""

from __future__ import annotations

import argparse
import csv
import datetime
import hashlib
import math
import json
import platform
import random
import socket
import statistics
import subprocess
import shutil
import sys
import tempfile
import threading
import time
from collections import deque
from pathlib import Path
from pathlib import PureWindowsPath


ROOT = Path(__file__).resolve().parents[1]
FIXTURE_DIR = ROOT / "tests" / "vectors" / "stratum"
MAX_PROFILE_SECONDS = 86400
MAX_EVENT_TYPES = 64
MAX_METRIC_SAMPLES = 10000
RSS_SAMPLE_INTERVAL_SECONDS = 10
MAX_STDERR_TAIL_LINES = 100
MAX_DIAGNOSTIC_LINE_CHARS = 4096
CUMULATIVE_TIMING_FIELDS = ("job_wait_us",)
TIMING_UNITS = {"socket_poll_interval_samples": "count"}
PERSISTENT_FIELDS_WITHOUT_ENGINE_TIMINGS = frozenset({
    "cuda_request_prepare_us", "cuda_result_read_decode_us", "cuda_job_prepare_us",
    "gpu_kernel_us", "host_to_device_us", "device_to_host_us",
    "engine_cpu_candidate_recheck_us", "cuda_device_discovery_wall_us",
    "cuda_context_init_wall_us", "device_buffer_allocation_wall_us",
    "cuda_event_creation_wall_us", "job_prepare_wall_us",
    "matrix_prepare_cuda_event_us", "gpu_kernel_cuda_event_us",
    "host_to_device_wall_us", "device_to_host_wall_us",
    "helper_cpu_candidate_recheck_wall_us", "device_buffer_cleanup_wall_us",
    "cuda_event_cleanup_wall_us",
})
CANDIDATE_TIMING_FIELDS = frozenset({
    "engine_cpu_candidate_recheck_us", "parent_cpu_candidate_recheck_us",
    "helper_cpu_candidate_recheck_wall_us",
    "persistent_cuda_request.helper_cpu_candidate_recheck_wall_us",
})
PERSISTENT_TIMING_GROUPS = (
    "persistent_cuda_startup", "persistent_cuda_request", "persistent_cuda_ipc",
)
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
    "cuda_request_prepare_us",
    "cuda_device_discovery_wall_us",
    "cuda_context_init_wall_us",
    "device_buffer_allocation_wall_us",
    "cuda_event_creation_wall_us",
    "job_prepare_wall_us",
    "matrix_prepare_cuda_event_us",
    "gpu_kernel_cuda_event_us",
    "host_to_device_wall_us",
    "device_to_host_wall_us",
    "helper_cpu_candidate_recheck_wall_us",
    "device_buffer_cleanup_wall_us",
    "cuda_event_cleanup_wall_us",
    "persistent_cuda_startup.device_discovery_wall_us",
    "persistent_cuda_startup.context_init_wall_us",
    "persistent_cuda_startup.device_buffer_allocation_wall_us",
    "persistent_cuda_startup.event_creation_wall_us",
    "persistent_cuda_request.job_prepare_wall_us",
    "persistent_cuda_request.matrix_prepare_cuda_event_us",
    "persistent_cuda_request.gpu_kernel_cuda_event_us",
    "persistent_cuda_request.host_to_device_wall_us",
    "persistent_cuda_request.device_to_host_wall_us",
    "persistent_cuda_request.helper_cpu_candidate_recheck_wall_us",
    "persistent_cuda_ipc.request_frame_send_wall_us",
    "persistent_cuda_ipc.terminal_frame_receive_wait_wall_us",
    "persistent_cuda_ipc.response_decode_wall_us",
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


def timing_distributions(metrics: list[dict], *, engine_mode: str,
                         active_search_timing_status: str,
                         candidate_count: int) -> dict[str, dict]:
    distributions = {}
    for field in TIMING_FIELDS:
        if field in CUMULATIVE_TIMING_FIELDS:
            continue
        if engine_mode == "persistent":
            if field == "cuda_child_cleanup_us":
                continue  # The persistent child is cleaned up once at session shutdown.
            if field in {"cuda_request_prepare_us", "cuda_result_read_decode_us"}:
                continue  # These are one-shot file/process boundaries.
            if (active_search_timing_status != "measured" and
                    field in PERSISTENT_FIELDS_WITHOUT_ENGINE_TIMINGS):
                continue
        if "." in field:
            group, nested_field = field.split(".", 1)
            raw_values = [
                item.get(group, {}).get(nested_field)
                for item in metrics if isinstance(item.get(group), dict)
            ]
        else:
            raw_values = [item.get(field) for item in metrics]
        values = [float(value) for value in raw_values
                  if isinstance(value, (int, float)) and
                  not isinstance(value, bool) and math.isfinite(float(value))]
        if engine_mode == "persistent" and field == "cuda_child_startup_us":
            # Zero means no process launch on a reused request, not a zero-cost launch.
            values = [value for value in values if value > 0.0]
        if field in CANDIDATE_TIMING_FIELDS and candidate_count == 0:
            continue
        if values:
            distributions[field] = {
                "samples": len(values),
                "min": min(values),
                "median": statistics.median(values),
                "p95_nearest_rank": percentile(values, 0.95),
                "max": max(values),
                "unit": TIMING_UNITS.get(field, "microseconds"),
            }
    return distributions


def digest(path: Path) -> str:
    hasher = hashlib.sha256()
    with path.open("rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            hasher.update(block)
    return hasher.hexdigest()


def process_rss_bytes(pid: int) -> int | None:
    """Read Linux resident-set size when /proc is available."""
    status = Path(f"/proc/{pid}/status")
    try:
        for line in status.read_text(encoding="ascii").splitlines():
            if line.startswith("VmRSS:"):
                return int(line.split()[1]) * 1024
    except (OSError, ValueError, IndexError):
        return None
    return None


def numeric_or_none(value: str) -> float | None:
    try:
        parsed = float(value.strip())
    except ValueError:
        return None
    return parsed if math.isfinite(parsed) else None


def query_gpu_metadata() -> dict | None:
    executable = shutil.which("nvidia-smi")
    if executable is None:
        return None
    try:
        result = subprocess.run(
            [executable, "--query-gpu=name,driver_version,memory.total",
             "--format=csv,noheader,nounits"],
            check=True, capture_output=True, text=True, encoding="utf-8",
            errors="replace", timeout=5)
    except (OSError, subprocess.SubprocessError):
        return None
    row = next(csv.reader(result.stdout.splitlines()), [])
    if len(row) < 3:
        return None
    return {"name": row[0].strip(), "driver_version": row[1].strip(),
            "memory_total_mib": numeric_or_none(row[2])}


class NvidiaSmiSampler:
    """Sample device-wide GPU load without changing clocks or power policy."""

    def __init__(self, executable: str):
        self.samples: list[dict] = []
        self._lock = threading.Lock()
        self._process = subprocess.Popen(
            [executable,
             "--query-gpu=timestamp,memory.used,temperature.gpu,power.draw,clocks.gr,clocks.mem",
             "--format=csv,noheader,nounits", "-l", "1"],
            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
            text=True, encoding="utf-8", errors="replace", bufsize=1)
        self._thread = threading.Thread(target=self._drain, daemon=True)
        self._thread.start()

    @classmethod
    def start(cls) -> "NvidiaSmiSampler | None":
        executable = shutil.which("nvidia-smi")
        if executable is None:
            return None
        try:
            return cls(executable)
        except OSError:
            return None

    def _drain(self) -> None:
        assert self._process.stdout is not None
        for line in self._process.stdout:
            row = next(csv.reader([line]), [])
            if len(row) < 6:
                continue
            sample = {
                "timestamp": row[0].strip(),
                "memory_used_mib": numeric_or_none(row[1]),
                "temperature_c": numeric_or_none(row[2]),
                "power_w": numeric_or_none(row[3]),
                "graphics_clock_mhz": numeric_or_none(row[4]),
                "memory_clock_mhz": numeric_or_none(row[5]),
            }
            with self._lock:
                self.samples.append(sample)

    def stop(self) -> list[dict]:
        if self._process.poll() is None:
            self._process.terminate()
            try:
                self._process.wait(timeout=2)
            except subprocess.TimeoutExpired:
                self._process.kill()
                self._process.wait(timeout=2)
        self._thread.join(timeout=2)
        with self._lock:
            return list(self.samples)


def gpu_observation(samples: list[dict] | None) -> dict:
    if samples is None:
        return {"available": False, "reason": "profile GPU sampling did not start"}
    fields = ("memory_used_mib", "temperature_c", "power_w",
              "graphics_clock_mhz", "memory_clock_mhz")
    summary = {}
    for field in fields:
        values = [float(sample[field]) for sample in samples
                  if sample[field] is not None]
        summary[field] = {
            "samples": len(values),
            "min": min(values) if values else None,
            "median": statistics.median(values) if values else None,
            "p95_nearest_rank": percentile(values, 0.95),
            "max": max(values) if values else None,
            "last": values[-1] if values else None,
        }
    return {
        "available": bool(samples),
        "scope": "device-wide nvidia-smi samples; includes baseline and other GPU processes",
        "sample_interval_seconds": 1,
        "sample_count": len(samples),
        "samples": samples,
        "fields": summary,
    }


def source_head() -> str:
    git_marker = ROOT / ".git"
    if platform.system() == "Linux" and git_marker.is_file():
        marker = git_marker.read_text(encoding="utf-8").strip()
        if marker.startswith("gitdir:"):
            raw_git_dir = marker[len("gitdir:"):].strip()
            if len(raw_git_dir) >= 3 and raw_git_dir[1] == ":":
                windows_path = PureWindowsPath(raw_git_dir)
                git_dir = Path("/mnt") / windows_path.drive[0].lower()
                git_dir = git_dir.joinpath(*windows_path.parts[1:])
            else:
                git_dir = Path(raw_git_dir)
                if not git_dir.is_absolute():
                    git_dir = (ROOT / git_dir).resolve()
            return subprocess.run(
                ["git", f"--git-dir={git_dir}", f"--work-tree={ROOT}", "rev-parse", "HEAD"],
                check=True, capture_output=True, text=True,
            ).stdout.strip()
    return subprocess.run(
        ["git", "-C", str(ROOT), "rev-parse", "HEAD"],
        check=True, capture_output=True, text=True,
    ).stdout.strip()


class BoundedProfileCollector:
    """Keep exact event counts and a deterministic bounded metric reservoir."""

    def __init__(self, metric_capacity: int = MAX_METRIC_SAMPLES,
                 event_type_capacity: int = MAX_EVENT_TYPES, seed: int = 0) -> None:
        if metric_capacity < 1 or event_type_capacity < 1:
            raise ValueError("collector capacities must be positive")
        self.metric_capacity = metric_capacity
        self.event_type_capacity = event_type_capacity
        self._random = random.Random(seed)
        self.event_counts: dict[str, int] = {}
        self.metric_samples: list[dict[str, int | float]] = []
        self.metric_samples_seen = 0
        self.last_metrics: dict[str, int | float] = {}
        self.process_startup_us: int | float | None = None
        self.connection_setup_us: int | float | None = None
        self.summary: dict | None = None
        self.search_started = threading.Event()
        self.stderr_line_count = 0
        self.stderr_tail: deque[str] = deque(maxlen=MAX_STDERR_TAIL_LINES)
        self.persistent_matrix_cache_hits = 0
        self.persistent_matrix_cache_misses = 0
        self.persistent_cuda_teardown: dict[str, int] | None = None

    def record_stderr(self, line: str) -> None:
        self.stderr_line_count += 1
        value = line.rstrip("\r\n")
        if len(value) > MAX_DIAGNOSTIC_LINE_CHARS:
            value = value[:MAX_DIAGNOSTIC_LINE_CHARS] + f"... [truncated from {len(value)} chars]"
        self.stderr_tail.append(value)

    def record(self, item: dict) -> None:
        event_name = item.get("event")
        if not isinstance(event_name, str) or len(event_name) > 64:
            event_name = "unknown"
        if event_name in self.event_counts:
            self.event_counts[event_name] += 1
        elif len(self.event_counts) < self.event_type_capacity:
            self.event_counts[event_name] = 1
        else:
            self.event_counts["other"] = self.event_counts.get("other", 0) + 1

        if event_name == "run_started" and self.process_startup_us is None:
            self.process_startup_us = item.get("process_startup_us")
        elif event_name == "connected" and self.connection_setup_us is None:
            self.connection_setup_us = item.get("connection_setup_us")
        elif event_name == "search_started":
            self.search_started.set()
        elif event_name == "summary":
            self.summary = item
        elif event_name == "persistent_cuda_teardown":
            value = item.get("persistent_cuda_teardown_timings")
            if isinstance(value, dict):
                fields = ("device_buffer_cleanup_wall_us", "cuda_event_cleanup_wall_us")
                if all(isinstance(value.get(field), int) and
                       not isinstance(value.get(field), bool) and value[field] >= 0
                       for field in fields):
                    self.persistent_cuda_teardown = {
                        field: value[field] for field in fields
                    }
        elif event_name == "search_metrics":
            row = {
                field: value for field in TIMING_FIELDS
                if "." not in field and
                isinstance((value := item.get(field)), (int, float)) and
                not isinstance(value, bool) and math.isfinite(float(value))
            }
            for group in PERSISTENT_TIMING_GROUPS:
                nested = item.get(group)
                if isinstance(nested, dict):
                    row[group] = nested
            request_timing = item.get("persistent_cuda_request")
            if isinstance(request_timing, dict):
                cache_hit = request_timing.get("matrix_cache_hit")
                if cache_hit is True:
                    self.persistent_matrix_cache_hits += 1
                elif cache_hit is False:
                    self.persistent_matrix_cache_misses += 1
            self.last_metrics = row
            self.metric_samples_seen += 1
            if len(self.metric_samples) < self.metric_capacity:
                self.metric_samples.append(row)
            else:
                replacement = self._random.randrange(self.metric_samples_seen)
                if replacement < self.metric_capacity:
                    self.metric_samples[replacement] = row


def cuda_engine_arguments(
    engine: Path,
    oracle: Path,
    batch_size: int,
    engine_mode: str,
    process_guard: Path | None,
    *,
    windows: bool,
) -> list[str]:
    arguments = [
        "--device", "cuda", "--cuda-engine", str(engine),
        "--cpu-oracle", str(oracle), "--cuda-batch-size", str(batch_size),
        "--cuda-engine-mode", engine_mode,
    ]
    if windows:
        if process_guard is not None:
            raise ValueError("--cuda-process-guard applies only to POSIX persistent profiles")
    elif engine_mode == "persistent":
        if process_guard is None:
            raise ValueError("POSIX persistent CUDA profiling requires --cuda-process-guard")
        guard = Path(process_guard).resolve()
        if not guard.is_file():
            raise ValueError(f"CUDA process guard does not exist: {guard}")
        arguments.extend(("--cuda-process-guard", str(guard)))
    elif process_guard is not None:
        raise ValueError("--cuda-process-guard applies only to POSIX persistent profiles")
    return arguments


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--miner", required=True, type=Path)
    parser.add_argument("--device", required=True, choices=("cpu", "cuda"))
    parser.add_argument("--seconds", type=float, default=12.0)
    parser.add_argument("--nonce-count", type=int, default=512)
    parser.add_argument("--threads", type=int, default=1)
    parser.add_argument("--cuda-engine", type=Path)
    parser.add_argument("--cuda-engine-mode", choices=("one-shot", "persistent"),
                        default="one-shot")
    parser.add_argument("--cuda-process-guard", type=Path,
                        help="required child process guard for POSIX persistent CUDA")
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
    if not 2.0 <= args.seconds <= MAX_PROFILE_SECONDS:
        parser.error(f"--seconds must be in 2..{MAX_PROFILE_SECONDS}")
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
    if args.device == "cpu" and args.cuda_engine_mode != "one-shot":
        parser.error("--cuda-engine-mode applies only to --device cuda")
    if args.cuda_process_guard is not None and (
            args.device != "cuda" or args.cuda_engine_mode != "persistent" or
            sys.platform == "win32"):
        parser.error("--cuda-process-guard applies only to POSIX persistent CUDA profiles")
    if output.exists():
        parser.error(f"refusing to overwrite profile output: {output}")
    profiler_sha256 = digest(Path(__file__).resolve())

    transcript = [json.loads(line) for line in
                  (FIXTURE_DIR / "pool-loopback.jsonl").read_text(encoding="ascii").splitlines()]
    subscribe_reply = transcript[0]
    authorize_reply = transcript[1]
    notify = transcript[3]
    notify["params"][0] = "loopback-profile-job"
    difficulty = {"id": None, "method": "mining.set_difficulty", "params": [1e15]}
    collector = BoundedProfileCollector()
    gpu_metadata = query_gpu_metadata()
    gpu_sampler = None
    gpu_samples = None
    stdout_error: list[str] = []
    stdout_error_event = threading.Event()

    run_args = [
        str(miner), "--mine", "--endpoint", "stratum+tcp://127.0.0.1:PORT",
        "--login", "loopback-profile.worker", "--extranonce2", "00000001",
        "--mode", "POOL", "--threads", str(args.threads), "--continuous",
        "--batch-size", str(args.nonce_count),
    ]
    if args.device == "cuda" and engine is not None and oracle is not None:
        try:
            run_args.extend(cuda_engine_arguments(
                engine, oracle, args.cuda_batch_size, args.cuda_engine_mode,
                args.cuda_process_guard, windows=sys.platform == "win32"))
        except ValueError as error:
            parser.error(str(error))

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
                        if not isinstance(item, dict):
                            raise RuntimeError("miner JSONL event is not an object")
                        collector.record(item)
                    except json.JSONDecodeError as error:
                        preview = line[:MAX_DIAGNOSTIC_LINE_CHARS]
                        if len(line) > MAX_DIAGNOSTIC_LINE_CHARS:
                            preview += f"... [truncated from {len(line)} chars]"
                        stdout_error.append(f"invalid miner JSONL: {error}: {preview!r}")
                        stdout_error_event.set()
                        return
                    except RuntimeError as error:
                        stdout_error.append(str(error))
                        stdout_error_event.set()
                        return

            def drain_stderr() -> None:
                assert process.stderr is not None
                for line in process.stderr:
                    collector.record_stderr(line)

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
                                f"miner exited before connecting ({process.returncode}): "
                                f"{list(collector.stderr_tail)}")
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
                    while not collector.search_started.is_set() and time.monotonic() < ready_deadline:
                        if stdout_error_event.wait(0.25):
                            raise RuntimeError(stdout_error[0])
                        if process.poll() is not None:
                            raise RuntimeError(
                                f"miner exited before search started: {list(collector.stderr_tail)}")
                    if not collector.search_started.is_set():
                        raise RuntimeError("miner did not start a search within five seconds")

                    gpu_sampler = NvidiaSmiSampler.start()
                    profile_started = time.monotonic()
                    profile_deadline = profile_started + args.seconds
                    next_rss_sample = profile_started
                    rss_samples: list[int] = []
                    while time.monotonic() < profile_deadline:
                        remaining = profile_deadline - time.monotonic()
                        if stdout_error_event.wait(min(0.25, remaining)):
                            raise RuntimeError(stdout_error[0])
                        if process.poll() is not None:
                            raise RuntimeError(
                                f"miner exited during profile: {list(collector.stderr_tail)}")
                        now = time.monotonic()
                        if now >= next_rss_sample:
                            rss = process_rss_bytes(process.pid)
                            if rss is not None:
                                rss_samples.append(rss)
                            next_rss_sample += RSS_SAMPLE_INTERVAL_SECONDS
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
                if gpu_sampler is not None:
                    gpu_samples = gpu_sampler.stop()

    if process.returncode != 130:
        raise RuntimeError(
            f"expected cooperative stop exit 130, got {process.returncode}: "
            f"{list(collector.stderr_tail)}")
    if stdout_error:
        raise RuntimeError(stdout_error[0])
    metrics = collector.metric_samples
    summary = collector.summary
    if not metrics or summary is None:
        raise RuntimeError(
            "profile did not produce search metrics and summary: "
            f"{list(collector.stderr_tail)}")

    event_counts: dict[str, int] = {}
    event_counts.update(collector.event_counts)
    engine_mode = args.cuda_engine_mode if args.device == "cuda" else "one-shot"
    distributions = timing_distributions(
        metrics, engine_mode=engine_mode,
        active_search_timing_status=str(summary.get("active_search_timing_status", "unavailable")),
        candidate_count=event_counts.get("candidate", 0))
    record = {
        "profile_version": 2,
        "scope": "localhost-only deterministic high-difficulty Stratum session; no public pool",
        "run_started_utc": run_started_utc,
        "host_os": platform.platform(),
        "host_cpu": platform.processor() or platform.machine(),
        "gpu_device": gpu_metadata,
        "gpu_usage_observation": gpu_observation(gpu_samples),
        "device": args.device,
        "cuda_engine_mode": args.cuda_engine_mode if args.device == "cuda" else None,
        "threads": args.threads,
        "nonce_count_per_search": args.nonce_count,
        "cuda_batch_size": args.cuda_batch_size if args.device == "cuda" else None,
        "requested_profile_seconds": args.seconds,
        "miner_sha256": digest(miner),
        "profiler_sha256": profiler_sha256,
        "fixture_sha256": digest(FIXTURE_DIR / "pool-loopback.jsonl"),
        "cuda_engine_sha256": digest(engine) if engine else None,
        "cpu_oracle_sha256": digest(oracle) if oracle else None,
        "source_head": source_head(),
        "process_exit_code": process.returncode,
        "stderr_line_count": collector.stderr_line_count,
        "stderr_tail": list(collector.stderr_tail),
        "stderr_tail_limit_lines": MAX_STDERR_TAIL_LINES,
        "summary": {key: summary.get(key) for key in (
            "accepted", "rejected", "pool_errors", "stale_candidates", "invalid",
            "hashes", "local_hashrate_hps", "average_active_search_rate_hps",
            "whole_session_hashrate_hps", "active_search_timing_status",
            "elapsed_seconds", "stop_reason",
        )},
        "session_setup_timing": {
            "process_startup_us": collector.process_startup_us,
            "connection_setup_us": collector.connection_setup_us,
            "process_lifetime_wall_seconds": time.monotonic() - started,
            "stop_file_to_process_exit_us": (
                int((process_exited_at - stop_requested_at) * 1_000_000)
                if process_exited_at is not None and stop_requested_at is not None else None
            ),
            "shutdown_measurement": "The external wall interval ends when the CLI process exits after a cooperative stop-file request. The GUI lifecycle separately emits process_teardown_us.",
        },
        "process_lifetime_wall_seconds": time.monotonic() - started,
        "profile_window_wall_seconds": time.monotonic() - profile_started,
        "process_rss_observation": {
            "source": "/proc/<pid>/status VmRSS when available",
            "sample_interval_seconds": RSS_SAMPLE_INTERVAL_SECONDS,
            "sample_count": len(rss_samples),
            "first_bytes": rss_samples[0] if rss_samples else None,
            "median_bytes": statistics.median(rss_samples) if rss_samples else None,
            "p95_nearest_rank_bytes": percentile(rss_samples, 0.95) if rss_samples else None,
            "max_bytes": max(rss_samples) if rss_samples else None,
            "last_bytes": rss_samples[-1] if rss_samples else None,
            "last_minus_first_bytes": (rss_samples[-1] - rss_samples[0]) if rss_samples else None,
        },
        "event_counts": event_counts,
        "event_count_policy": {
            "max_named_event_types": collector.event_type_capacity,
            "overflow_bucket": "other",
            "event_name_limit_characters": 64,
        },
        "search_metrics_samples": len(metrics),
        "search_metrics_samples_observed": collector.metric_samples_seen,
        "sampled_search_metrics": metrics,
        "persistent_matrix_cache_outcomes": {
            "hits": collector.persistent_matrix_cache_hits,
            "misses": collector.persistent_matrix_cache_misses,
        },
        "persistent_cuda_teardown": collector.persistent_cuda_teardown,
        "search_metrics_sampling": {
            "method": "deterministic_reservoir",
            "capacity": collector.metric_capacity,
            "seed": 0,
        },
        "timing_distributions": distributions,
        "cumulative_timing_snapshots": {
            field: {
                "value": collector.last_metrics.get(field),
                "unit": "microseconds",
                "meaning": "Cumulative session time waiting for Stratum frames outside search calls.",
            }
            for field in CUMULATIVE_TIMING_FIELDS
            if field in collector.last_metrics
        },
        "timing_interpretation": {
            "active_search_us": "CPU search time or GPU kernel time; unavailable values are omitted.",
            "backend_wall_us": "One search call wall time, including cancellation/child process work.",
            "job_wait_us": "Cumulative session timing; emitted separately from per-search distributions.",
            "worker_socket_poll_wait_us": "Wait intervals overlapping worker execution.",
            "unclassified_search_window_us": "Search wall time outside the interval union of worker and socket waits.",
            "measured_overlap_us": "Overlap between worker execution and socket polling; do not add timing categories as if exclusive.",
            "device_to_host_us": "May include waiting for queued GPU kernels; compare with GPU kernel time as an overlapping interval.",
            "cuda_request_prepare_us": "Parent host wall to create bounded temporary paths and build child request arguments before process creation; does not measure per-byte transport time.",
            "cuda_device_discovery_wall_us": "Host steady-clock wall time around cudaGetDeviceCount; can include CUDA runtime/device-discovery initialization.",
            "cuda_context_init_wall_us": "Host steady-clock wall time around cudaSetDevice(0); on this CUDA runtime it includes primary-context initialization/current-device selection when needed.",
            "device_buffer_allocation_wall_us": "Host steady-clock wall time for the helper's bounded device-buffer allocations.",
            "cuda_event_creation_wall_us": "Host steady-clock wall time to create the two CUDA timing events.",
            "job_prepare_wall_us": "Host steady-clock wall interval around matrix seed/build launch and completion; it encloses CUDA work also measured by matrix_prepare_cuda_event_us.",
            "matrix_prepare_cuda_event_us": "CUDA event elapsed time around matrix seed and matrix generation work; nested inside job_prepare_wall_us.",
            "gpu_kernel_cuda_event_us": "CUDA event elapsed time around each bounded search batch, including hash preparation and candidate collection; overlaps host transfer wall intervals.",
            "host_to_device_wall_us": "Host steady-clock wall time spent in synchronous header/target copies; may overlap queued device work.",
            "device_to_host_wall_us": "Host steady-clock wall time for candidate count and candidate copies; may include waiting for queued kernels.",
            "helper_cpu_candidate_recheck_wall_us": "Host steady-clock wall time for helper-side pinned-Core candidate verification.",
            "device_buffer_cleanup_wall_us": "Host steady-clock wall time for explicit cudaFree calls at the end of the helper request.",
            "cuda_event_cleanup_wall_us": "Host steady-clock wall time for explicit timing-event destruction.",
        },
    }
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(json.dumps(record, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    print(json.dumps({
        "output": str(output),
        "device": args.device,
        "search_metrics_samples": len(metrics),
        "search_metrics_samples_observed": collector.metric_samples_seen,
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
