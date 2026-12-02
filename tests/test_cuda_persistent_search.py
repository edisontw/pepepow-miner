#!/usr/bin/env python3
"""Validate persistent CUDA KAT, digest parity, and cache invalidation."""

import json
import os
import queue
import re
import shutil
import struct
import subprocess
import sys
import threading
import time
from pathlib import Path

from cuda_device_policy import should_skip_device_execution
from test_cuda_bounded_search import (
    DEVICE_UNAVAILABLE,
    make_command,
    oracle_digests,
    run_engine,
    test_core_candidate_guard,
    validate_candidates_with_python_oracle,
    validate_search_error,
    validate_success,
)
from test_cuda_blake3_stage import HEADER_NONCE6
from test_cuda_hoohash_digest import PINNED_DIGESTS


PREFIX = struct.Struct(">I")
MAX_FRAME = 1_048_576
ENGINE_ID = "pepepow-persistent-cuda-validation"


class PersistentSearchError(AssertionError):
    pass


def require(condition, message):
    if not condition:
        raise PersistentSearchError(message)


def read_exact(stream, length, allow_initial_eof=False):
    chunks = bytearray()
    while len(chunks) < length:
        data = stream.read(length - len(chunks))
        if not data:
            if allow_initial_eof and not chunks:
                return None
            raise PersistentSearchError("persistent child closed a partial IPC frame")
        chunks.extend(data)
    return bytes(chunks)


def read_frame(stream):
    prefix = read_exact(stream, PREFIX.size, allow_initial_eof=True)
    if prefix is None:
        return None
    (length,) = PREFIX.unpack(prefix)
    require(0 < length <= MAX_FRAME, "persistent frame length is outside its bound")
    body = read_exact(stream, length)
    return json.loads(body.decode("utf-8"))


def write_frame(stream, value):
    body = json.dumps(value, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
    require(0 < len(body) <= MAX_FRAME, "test frame length is outside its bound")
    stream.write(PREFIX.pack(len(body)))
    stream.write(body)
    stream.flush()


def output_reader(process, messages):
    try:
        while True:
            message = read_frame(process.stdout)
            messages.put(message)
            if message is None:
                return
    except BaseException as error:  # forward a bounded reader failure to the test thread
        messages.put(error)


def receive(messages):
    try:
        value = messages.get(timeout=30)
    except queue.Empty as error:
        raise PersistentSearchError("timed out waiting for a persistent CUDA frame") from error
    if isinstance(value, BaseException):
        raise PersistentSearchError(f"could not read persistent CUDA frame: {value}")
    require(value is not None, "persistent CUDA child closed stdout before a response")
    return value


def no_device_skip(completed, payload):
    if payload.get("status") != "error":
        return False
    code = validate_search_error(completed, payload, DEVICE_UNAVAILABLE)
    allow_skip = os.environ.get("PEPEPOW_CUDA_ALLOW_NO_DEVICE_SKIP") == "1"
    require_device = os.environ.get("PEPEPOW_CUDA_REQUIRE_DEVICE") == "1"
    return should_skip_device_execution(
        code, allow_no_device_skip=allow_skip, require_device=require_device)


def make_search(request_id, header, target, start, job_generation, count=1):
    header = bytearray(header)
    header[76:80] = start.to_bytes(4, "little")
    return {
        "protocol_version": 1,
        "type": "search",
        "engine_instance_id": ENGINE_ID,
        "request_id": request_id,
        "connection_generation": 1,
        "job_generation": job_generation,
        "job_id": f"persistent-kat-{job_generation}",
        "header80_hex": bytes(header).hex(),
        "target32_hex": target.hex(),
        "nonce_start": start,
        "nonce_count": count,
    }


def check_response(response, request_id, start, expected_digest):
    require(response.get("type") == "search_result" and
            response.get("status") == "complete" and
            response.get("engine_instance_id") == ENGINE_ID and
            response.get("request_id") == request_id and
            response.get("processed_nonce_count") == 1,
            f"persistent search response correlation or coverage failed: {response}")
    candidates = response.get("candidates")
    require(candidates == [{"nonce": start, "digest_hex": expected_digest.hex()}],
            "persistent CUDA candidate did not match the pinned 32-byte Core digest")
    timings = response.get("persistent_cuda_timings")
    required_timing_fields = {
        "matrix_cache_hit", "job_prepare_wall_us",
        "matrix_prepare_cuda_event_us", "gpu_kernel_cuda_event_us",
        "host_to_device_wall_us", "device_to_host_wall_us",
        "helper_cpu_candidate_recheck_wall_us",
        "helper_verified_candidate_count",
    }
    require(isinstance(timings, dict) and required_timing_fields <= timings.keys(),
            "persistent search result omitted measured request timing extension")
    require(timings["helper_verified_candidate_count"] == 1 and
            isinstance(timings["matrix_cache_hit"], bool),
            "persistent helper timing did not report its full-digest recheck count/cache state")


def query_compute_processes():
    executable = shutil.which("nvidia-smi")
    if executable is None:
        return None
    try:
        result = subprocess.run(
            [executable, "--query-compute-apps=pid,used_memory",
             "--format=csv,noheader,nounits"],
            capture_output=True, text=True, encoding="utf-8", errors="replace",
            timeout=5, check=False)
    except (OSError, subprocess.SubprocessError):
        return None
    if result.returncode != 0:
        return None
    pids = set()
    for line in result.stdout.splitlines():
        try:
            pids.add(int(line.split(",", 1)[0].strip()))
        except (ValueError, IndexError):
            continue
    return pids


def terminate_initialized_child(engine, oracle):
    process = subprocess.Popen(
        [str(engine), "--persistent-stdio", "--batch-size", "128",
         "--cpu-oracle", str(oracle), "--timing-telemetry"],
        stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
        bufsize=0)
    messages = queue.Queue()
    reader = threading.Thread(target=output_reader, args=(process, messages), daemon=True)
    reader.start()
    try:
        ready = receive(messages)
        require(ready.get("type") == "ready" and
                isinstance(ready.get("persistent_startup_timings"), dict),
                f"crash-cleanup child did not allocate CUDA resources: {ready}")
        processes_before = query_compute_processes()
        write_frame(process.stdin, make_search(
            1, HEADER_NONCE6, bytes(32), 0, 1, count=10_000_000))
        time.sleep(0.2)
        process.kill()
        process.wait(timeout=5)
        require(process.returncode != 0,
                "forced persistent CUDA child termination unexpectedly exited cleanly")
        stderr = process.stderr.read().decode("utf-8", errors="replace")
        processes_after = query_compute_processes()
        if processes_after is not None:
            deadline = time.monotonic() + 3
            while process.pid in processes_after and time.monotonic() < deadline:
                time.sleep(0.1)
                processes_after = query_compute_processes()
        reader.join(timeout=2)
        reader_stopped = not reader.is_alive()
        require(reader_stopped,
                "stdout reader remained blocked after persistent child termination")
        if processes_before is not None and process.pid in processes_before:
            require(processes_after is not None and process.pid not in processes_after,
                    "terminated CUDA child remained visible in nvidia-smi process accounting")
        return {
            "child_pid": process.pid,
            "forced_exit_code": process.returncode,
            "stdout_reader_stopped": reader_stopped,
            "stderr_tail": stderr.strip().splitlines()[-8:],
            "nvidia_smi_query_available": processes_after is not None,
            "nvidia_smi_child_visible_before_kill": (
                process.pid in processes_before if processes_before is not None else None),
            "nvidia_smi_child_visible_after_exit": (
                process.pid in processes_after if processes_after is not None else None),
            "nvidia_smi_observation_note": (
                "Windows WDDM may not expose per-process compute memory; process exit and subsequent CUDA reinitialization are checked independently."),
        }
    finally:
        if process.poll() is None:
            process.kill()
            process.wait(timeout=5)
        if process.stdin and not process.stdin.closed:
            process.stdin.close()
        process.stdout.close()
        process.stderr.close()
        reader.join(timeout=2)


def check_legacy_protocol_shape(engine, oracle, expected_digest):
    process = subprocess.Popen(
        [str(engine), "--persistent-stdio", "--batch-size", "128",
         "--cpu-oracle", str(oracle)],
        stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
        bufsize=0)
    messages = queue.Queue()
    reader = threading.Thread(target=output_reader, args=(process, messages), daemon=True)
    reader.start()
    try:
        ready = receive(messages)
        require(ready == {"protocol_version": 1, "type": "ready"},
                f"legacy persistent protocol ready shape changed: {ready}")
        write_frame(process.stdin, make_search(
            1, HEADER_NONCE6, expected_digest, 6, 1))
        result = receive(messages)
        require(result.get("type") == "search_result" and
                result.get("status") == "complete" and
                result.get("candidates") == [{
                    "nonce": 6, "digest_hex": expected_digest.hex()}] and
                "persistent_cuda_timings" not in result,
                f"legacy persistent terminal shape changed: {result}")
        write_frame(process.stdin, {
            "protocol_version": 1, "type": "shutdown",
            "engine_instance_id": ENGINE_ID,
        })
        shutdown = receive(messages)
        require(shutdown == {"protocol_version": 1, "type": "shutdown_ack",
                             "engine_instance_id": ENGINE_ID},
                f"legacy persistent shutdown shape changed: {shutdown}")
        process.stdin.close()
        require(process.wait(timeout=10) == 0,
                "legacy-shape persistent child did not shut down cleanly")
        return {"ready": list(ready), "result": list(result),
                "shutdown": list(shutdown)}
    finally:
        if process.poll() is None:
            process.kill()
            process.wait(timeout=5)
        if process.stdin and not process.stdin.closed:
            process.stdin.close()
        process.stdout.close()
        process.stderr.close()
        reader.join(timeout=2)


def run_persistent(engine, oracle, evidence_dir):
    test_core_candidate_guard(oracle, HEADER_NONCE6, evidence_dir)
    expected = bytes.fromhex(PINNED_DIGESTS[6])
    one_shot, payload = run_engine(make_command(
        engine, oracle, HEADER_NONCE6, 6, 1, expected,
        evidence_dir / "persistent-readiness-cancel.request", batch_size=128))
    if no_device_skip(one_shot, payload):
        print("NO GPU: persistent CUDA device checks skipped; pinned-Core KAT ran")
        return
    candidates = validate_success(one_shot, payload, 6, 1)
    require(candidates == [{"nonce": 6, "digest_hex": expected.hex()}],
            "one-shot fixed KAT did not produce its pinned digest")
    validate_candidates_with_python_oracle(oracle, HEADER_NONCE6, 6,
                                           candidates, evidence_dir)

    legacy_protocol = check_legacy_protocol_shape(engine, oracle, expected)
    process = subprocess.Popen(
        [str(engine), "--persistent-stdio", "--batch-size", "128",
         "--cpu-oracle", str(oracle), "--timing-telemetry"],
        stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
        bufsize=0)
    messages = queue.Queue()
    reader = threading.Thread(target=output_reader, args=(process, messages), daemon=True)
    reader.start()
    evidence = {"schema_version": 1, "engine": "cuda-persistent-stdio",
                "one_shot_kat_digest_hex": expected.hex(), "requests": [],
                "legacy_protocol_compatibility": legacy_protocol}
    try:
        ready = receive(messages)
        startup_timings = ready.get("persistent_startup_timings")
        require(ready.get("protocol_version") == 1 and ready.get("type") == "ready" and
                isinstance(startup_timings, dict) and {
                    "device_discovery_wall_us", "context_init_wall_us",
                    "device_buffer_allocation_wall_us", "event_creation_wall_us",
                } <= startup_timings.keys(),
                f"persistent CUDA readiness/timing handshake failed: {ready}")

        request1 = make_search(1, HEADER_NONCE6, expected, 6, 1)
        write_frame(process.stdin, request1)
        response1 = receive(messages)
        check_response(response1, 1, 6, expected)
        require(response1["persistent_cuda_timings"]["matrix_cache_hit"] is False,
                "first persistent request did not build the matrix cache")
        evidence["requests"].append(response1)

        digest7 = bytes.fromhex(PINNED_DIGESTS[7])
        request2 = make_search(2, HEADER_NONCE6, bytes([0xff]) * 32, 7, 1)
        write_frame(process.stdin, request2)
        response2 = receive(messages)
        check_response(response2, 2, 7, digest7)
        require(response2["persistent_cuda_timings"]["matrix_cache_hit"] is True,
                "target-only change unnecessarily rebuilt the matrix cache")
        expected7 = oracle_digests(oracle, HEADER_NONCE6, 7, 1, evidence_dir)[0]
        require(expected7 == digest7, "pinned Core nonce-7 KAT changed")
        evidence["requests"].append(response2)

        # Send each next request immediately after consuming the previous
        # terminal frame. This covers the child active-state/response handoff.
        rapid_request_count = 16
        for request_id in range(10, 10 + rapid_request_count):
            write_frame(process.stdin, make_search(
                request_id, HEADER_NONCE6, bytes([0xff]) * 32, 7, 1))
            rapid_response = receive(messages)
            check_response(rapid_response, request_id, 7, digest7)
            require(rapid_response["persistent_cuda_timings"]["matrix_cache_hit"] is True,
                    "rapid sequential request lost its persistent matrix cache")
        evidence["rapid_sequential_request_count"] = rapid_request_count

        changed_header = bytearray(HEADER_NONCE6)
        changed_header[0] ^= 1
        digest8 = oracle_digests(oracle, changed_header, 8, 1, evidence_dir)[0]
        request3 = make_search(3, changed_header, bytes([0xff]) * 32, 8, 2)
        write_frame(process.stdin, request3)
        response3 = receive(messages)
        check_response(response3, 3, 8, digest8)
        require(response3["persistent_cuda_timings"]["matrix_cache_hit"] is False,
                "header change did not invalidate the matrix cache")
        evidence["requests"].append(response3)

        cancel_count = 10_000_000
        write_frame(process.stdin, make_search(
            4, changed_header, bytes(32), 1000, 2, count=cancel_count))
        threading.Event().wait(0.5)
        cancel_send_started_ns = time.perf_counter_ns()
        write_frame(process.stdin, {
            "protocol_version": 1, "type": "cancel",
            "engine_instance_id": ENGINE_ID, "request_id": 4,
        })
        cancel_frame_written_ns = time.perf_counter_ns()
        cancellation_ack = receive(messages)
        cancel_ack_received_ns = time.perf_counter_ns()
        require(cancellation_ack == {
            "protocol_version": 1, "type": "cancel_ack",
            "engine_instance_id": ENGINE_ID, "request_id": 4,
        }, f"persistent cancellation acknowledgement failed: {cancellation_ack}")
        cancelled = receive(messages)
        cancel_terminal_received_ns = time.perf_counter_ns()
        require(cancelled.get("type") == "search_result" and
                cancelled.get("status") == "cancelled" and
                cancelled.get("request_id") == 4 and
                0 < cancelled.get("processed_nonce_count", 0) < cancel_count and
                cancelled["processed_nonce_count"] % 128 == 0 and
                not cancelled.get("candidates"),
                f"persistent cancellation was not bounded to a batch boundary: {cancelled}")
        cancelled_timings = cancelled.get("persistent_cuda_timings")
        require(isinstance(cancelled_timings, dict) and
                cancelled_timings.get("helper_verified_candidate_count") == 0,
                "cancelled request omitted helper-side digest verification telemetry")
        evidence["bounded_cancellation_timing"] = {
            "method": "Python perf_counter_ns; one live RTX 3060 persistent IPC cancellation sample",
            "pre_cancel_workload_wait_ms": 500,
            "cancel_frame_write_us": (cancel_frame_written_ns - cancel_send_started_ns) / 1000.0,
            "cancel_write_to_ack_us": (cancel_ack_received_ns - cancel_frame_written_ns) / 1000.0,
            "cancel_write_to_terminal_us": (cancel_terminal_received_ns - cancel_frame_written_ns) / 1000.0,
            "processed_nonce_count": cancelled["processed_nonce_count"],
            "requested_nonce_count": cancel_count,
            "batch_size": 128,
        }
        evidence["requests"].append(cancelled)

        digest_max = bytes.fromhex(PINNED_DIGESTS[(1 << 32) - 1])
        request5 = make_search(
            5, HEADER_NONCE6, bytes([0xff]) * 32, (1 << 32) - 1, 3)
        write_frame(process.stdin, request5)
        response5 = receive(messages)
        check_response(response5, 5, (1 << 32) - 1, digest_max)
        expected_max = oracle_digests(
            oracle, HEADER_NONCE6, (1 << 32) - 1, 1, evidence_dir)[0]
        require(expected_max == digest_max, "pinned Core UINT32_MAX KAT changed")
        evidence["requests"].append(response5)

        write_frame(process.stdin, {
            "protocol_version": 1, "type": "shutdown",
            "engine_instance_id": ENGINE_ID,
        })
        shutdown = receive(messages)
        teardown_timings = shutdown.get("persistent_cuda_teardown_timings")
        require(shutdown.get("protocol_version") == 1 and
                shutdown.get("type") == "shutdown_ack" and
                shutdown.get("engine_instance_id") == ENGINE_ID and
                isinstance(teardown_timings, dict) and {
                    "device_buffer_cleanup_wall_us", "cuda_event_cleanup_wall_us",
                } <= teardown_timings.keys(),
                f"persistent CUDA shutdown handshake failed: {shutdown}")
        process.stdin.close()
        exit_code = process.wait(timeout=10)
        require(exit_code == 0, f"persistent CUDA child exited with {exit_code}")
        stderr = process.stderr.read().decode("utf-8", errors="replace")
        cache_outcomes = re.findall(r"persistent_cuda_request request_id=\d+ matrix_cache=(hit|miss)",
                                    stderr)
        expected_cache_outcomes = (["miss", "hit"] +
                                   ["hit"] * rapid_request_count +
                                   ["miss", "hit", "miss"])
        require(cache_outcomes == expected_cache_outcomes,
                f"persistent matrix cache hit/invalidation sequence was {cache_outcomes}")
        evidence["matrix_cache_outcomes"] = cache_outcomes
        evidence["child_stderr"] = stderr.strip().splitlines()
        evidence["crash_cleanup"] = terminate_initialized_child(engine, oracle)
        (evidence_dir / "persistent-cuda-search.json").write_text(
            json.dumps(evidence, sort_keys=True, indent=2) + "\n", encoding="utf-8")
        print("LIVE CUDA DEVICE: persistent KAT, complete 32-byte digest parity, "
              "cache hit/miss, bounded cancellation, nonce boundary, and cleanup PASS")
    finally:
        if process.poll() is None:
            process.kill()
            process.wait(timeout=5)
        child_stderr = process.stderr.read().decode("utf-8", errors="replace")
        if child_stderr or process.returncode not in (0, None):
            print(f"persistent CUDA child stderr (exit={process.returncode}):\n"
                  f"{child_stderr or '<empty>'}", file=sys.stderr)
        if process.stdin and not process.stdin.closed:
            process.stdin.close()
        process.stdout.close()
        process.stderr.close()
        reader.join(timeout=2)

    invalid_range = subprocess.Popen(
        [str(engine), "--persistent-stdio", "--batch-size", "128",
         "--cpu-oracle", str(oracle), "--timing-telemetry"],
        stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
        bufsize=0)
    invalid_messages = queue.Queue()
    invalid_reader = threading.Thread(
        target=output_reader, args=(invalid_range, invalid_messages), daemon=True)
    invalid_reader.start()
    try:
        ready = receive(invalid_messages)
        require(ready.get("protocol_version") == 1 and ready.get("type") == "ready" and
                isinstance(ready.get("persistent_startup_timings"), dict),
                "nonce-wrap child did not complete its CUDA startup handshake")
        write_frame(invalid_range.stdin, make_search(
            1, HEADER_NONCE6, bytes([0xff]) * 32, (1 << 32) - 1, 1, count=2))
        invalid_range.stdin.close()
        exit_code = invalid_range.wait(timeout=10)
        stderr = invalid_range.stderr.read().decode("utf-8", errors="replace")
        require(exit_code == 2 and "nonce range is empty or wraps" in stderr,
                "wrapping nonce request was not rejected with fail-closed cleanup")
        (evidence_dir / "persistent-cuda-invalid-nonce-range.txt").write_text(
            stderr, encoding="utf-8")
        print("LIVE CUDA DEVICE: UINT32_MAX+1 nonce range rejected and child cleaned up PASS")
    finally:
        if invalid_range.poll() is None:
            invalid_range.kill()
            invalid_range.wait(timeout=5)
        if invalid_range.stdin and not invalid_range.stdin.closed:
            invalid_range.stdin.close()
        invalid_range.stdout.close()
        invalid_range.stderr.close()
        invalid_reader.join(timeout=2)


def main():
    import argparse

    parser = argparse.ArgumentParser()
    parser.add_argument("--engine", required=True)
    parser.add_argument("--oracle", required=True)
    parser.add_argument("--evidence-dir", required=True)
    args = parser.parse_args()
    evidence_dir = Path(args.evidence_dir)
    evidence_dir.mkdir(parents=True, exist_ok=True)
    run_persistent(args.engine, args.oracle, evidence_dir)


if __name__ == "__main__":
    try:
        main()
    except (PersistentSearchError, OSError, subprocess.SubprocessError) as error:
        print(f"persistent CUDA search contract FAIL: {error}", file=sys.stderr)
        sys.exit(1)
