#!/usr/bin/env python3
"""Tests bounded event and timing collection for the loopback profiler."""

from __future__ import annotations

import sys
import json
import os
import subprocess
import tempfile
import threading
from unittest import mock
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import profile_loopback_mining as profile_module  # noqa: E402
from profile_loopback_mining import (  # noqa: E402
    ACTIVE_EVIDENCE,
    BoundedProfileCollector,
    IncrementalProfileEvidence,
    cuda_engine_arguments,
    gpu_observation,
    process_liveness_observation,
    process_child_pids_from_tasks,
    process_resource_observation,
    select_process_tree_pids,
    process_tree_resource_observation,
    process_tree_teardown_observation,
    timing_distributions,
)


def main() -> int:
    assert ACTIVE_EVIDENCE is None
    guard_file = Path(__file__).resolve()
    posix_persistent_args = cuda_engine_arguments(
        Path("engine"), Path("oracle"), 128, "persistent", guard_file,
        windows=False)
    assert posix_persistent_args[-2:] == [
        "--cuda-process-guard", str(guard_file)]
    posix_one_shot_args = cuda_engine_arguments(
        Path("engine"), Path("oracle"), 128, "one-shot", None,
        windows=False)
    assert "--cuda-process-guard" not in posix_one_shot_args
    windows_persistent_args = cuda_engine_arguments(
        Path("engine"), Path("oracle"), 128, "persistent", None,
        windows=True)
    assert "--cuda-process-guard" not in windows_persistent_args
    try:
        cuda_engine_arguments(Path("engine"), Path("oracle"), 128,
                              "persistent", None, windows=False)
    except ValueError as error:
        assert "requires --cuda-process-guard" in str(error)
    else:
        raise AssertionError("POSIX persistent profiling must require its process guard")

    def collect() -> BoundedProfileCollector:
        collector = BoundedProfileCollector(metric_capacity=7, event_type_capacity=4, seed=19)
        collector.record({"event": "run_started", "process_startup_us": 11})
        collector.record({"event": "connected", "connection_setup_us": 13})
        collector.record({"event": "search_started"})
        for index in range(1000):
            collector.record({"event": "search_metrics", "active_search_us": index,
                              "backend_wall_us": index + 1})
        collector.record({"event": "summary", "accepted": 0, "stop_reason": "stop_file"})
        for index in range(200):
            collector.record({"event": f"unexpected_{index}"})
        return collector

    first = collect()
    second = collect()
    for index in range(200):
        first.record_stderr(f"stderr-{index}\n")
    assert first.search_started.is_set()
    assert first.process_startup_us == 11
    assert first.connection_setup_us == 13
    assert first.summary == {"event": "summary", "accepted": 0, "stop_reason": "stop_file"}
    assert first.metric_samples_seen == 1000
    assert first.last_metrics["active_search_us"] == 999
    assert len(first.metric_samples) == 7
    assert first.metric_samples == second.metric_samples
    assert all(0 <= item["active_search_us"] < 1000 for item in first.metric_samples)
    assert len(first.event_counts) == 5
    assert first.event_counts["other"] == 201
    assert sum(first.event_counts.values()) == 1204
    assert first.stderr_line_count == 200
    assert len(first.stderr_tail) == 100
    assert first.stderr_tail[0] == "stderr-100"
    assert first.stderr_tail[-1] == "stderr-199"
    long_stderr = BoundedProfileCollector()
    long_stderr.record_stderr("x" * 5000)
    assert len(long_stderr.stderr_tail) == 1
    assert len(long_stderr.stderr_tail[0]) < 4200
    assert "truncated from 5000 chars" in long_stderr.stderr_tail[0]
    persistent = timing_distributions(
        [
            {"cuda_child_startup_us": 78000, "cuda_child_wait_us": 103000,
             "cuda_child_cleanup_us": 0, "gpu_kernel_us": 0,
             "parent_cpu_candidate_recheck_us": 0},
            {"cuda_child_startup_us": 0, "cuda_child_wait_us": 102000,
             "cuda_child_cleanup_us": 0, "gpu_kernel_us": 0,
             "parent_cpu_candidate_recheck_us": 0},
        ], engine_mode="persistent", active_search_timing_status="unavailable",
        candidate_count=0)
    assert persistent["cuda_child_startup_us"]["samples"] == 1
    assert persistent["cuda_child_startup_us"]["median"] == 78000
    assert persistent["cuda_child_wait_us"]["samples"] == 2
    assert "cuda_child_cleanup_us" not in persistent
    assert "gpu_kernel_us" not in persistent
    assert "parent_cpu_candidate_recheck_us" not in persistent

    persistent_nested = timing_distributions(
        [
            {"persistent_cuda_startup": {"context_init_wall_us": 31},
             "persistent_cuda_request": {"matrix_cache_hit": False,
                                         "gpu_kernel_cuda_event_us": 41},
             "persistent_cuda_ipc": {"request_frame_send_wall_us": 5,
                                     "terminal_frame_receive_wait_wall_us": 70}},
            {"persistent_cuda_request": {"matrix_cache_hit": True,
                                         "gpu_kernel_cuda_event_us": 39},
             "persistent_cuda_ipc": {"request_frame_send_wall_us": 4,
                                     "terminal_frame_receive_wait_wall_us": 66}},
        ], engine_mode="persistent", active_search_timing_status="unavailable",
        candidate_count=0)
    assert persistent_nested["persistent_cuda_startup.context_init_wall_us"]["median"] == 31
    assert persistent_nested["persistent_cuda_request.gpu_kernel_cuda_event_us"]["samples"] == 2
    assert persistent_nested["persistent_cuda_ipc.request_frame_send_wall_us"]["median"] == 4.5
    assert "persistent_cuda_request.matrix_cache_hit" not in persistent_nested

    persistent_active = timing_distributions(
        [{"cuda_request_prepare_us": 0, "cuda_result_read_decode_us": 0,
          "cuda_child_cleanup_us": 0, "gpu_kernel_us": 92,
          "persistent_cuda_request": {"gpu_kernel_cuda_event_us": 92}}],
        engine_mode="persistent", active_search_timing_status="measured",
        candidate_count=0)
    assert persistent_active["gpu_kernel_us"]["median"] == 92
    assert "cuda_request_prepare_us" not in persistent_active
    assert "cuda_result_read_decode_us" not in persistent_active
    assert "cuda_child_cleanup_us" not in persistent_active

    nested_collector = BoundedProfileCollector(metric_capacity=2, seed=3)
    nested_collector.record({
        "event": "search_metrics",
        "persistent_cuda_request": {"matrix_cache_hit": False,
                                     "gpu_kernel_cuda_event_us": 41},
    })
    nested_collector.record({
        "event": "search_metrics",
        "persistent_cuda_request": {"matrix_cache_hit": True,
                                     "gpu_kernel_cuda_event_us": 39},
    })
    assert nested_collector.persistent_matrix_cache_hits == 1
    assert nested_collector.persistent_matrix_cache_misses == 1
    assert nested_collector.metric_samples[0]["persistent_cuda_request"][
        "gpu_kernel_cuda_event_us"] == 41
    nested_collector.record({
        "event": "persistent_cuda_teardown",
        "persistent_cuda_teardown_timings": {
            "device_buffer_cleanup_wall_us": 17,
            "cuda_event_cleanup_wall_us": 3,
        },
    })
    assert nested_collector.persistent_cuda_teardown == {
        "device_buffer_cleanup_wall_us": 17,
        "cuda_event_cleanup_wall_us": 3,
    }

    one_shot = timing_distributions(
        [{"cuda_child_cleanup_us": 120, "gpu_kernel_us": 101000,
          "parent_cpu_candidate_recheck_us": 85}],
        engine_mode="one-shot", active_search_timing_status="measured",
        candidate_count=1)
    assert one_shot["cuda_child_cleanup_us"]["median"] == 120
    assert one_shot["gpu_kernel_us"]["median"] == 101000
    assert one_shot["parent_cpu_candidate_recheck_us"]["median"] == 85
    gpu = gpu_observation([{
        "timestamp": "2026/12/02 10:00:00.000",
        "memory_used_mib": 900.0,
        "temperature_c": 32.0,
        "power_w": 10.0,
        "graphics_clock_mhz": 210.0,
        "memory_clock_mhz": 405.0,
    }])
    assert gpu["available"] is True
    assert gpu["fields"]["memory_used_mib"]["max"] == 900.0
    assert len(gpu["samples"]) == 1

    resources = process_resource_observation(os.getpid())
    if os.name == "nt":
        assert resources["available"] is True, resources
        assert resources["rss_bytes"] > 0
        assert resources["handle_count"] > 0
        assert resources["thread_count"] > 0
    process_tree = process_tree_resource_observation(os.getpid())
    assert process_tree["root_pid"] == os.getpid()
    assert process_tree["process_count"] >= 1
    assert any(item["pid"] == os.getpid() for item in process_tree["processes"])
    with mock.patch.object(profile_module, "process_resource_observation",
                           return_value={"available": False}):
        resource_race = process_tree_resource_observation(os.getpid())
    assert resource_race["available"] is False
    assert resource_race["scope_available"] is True
    if os.name != "nt":
        spawned = threading.Event()
        release_worker = threading.Event()
        child_processes = []
        spawn_errors = []

        def spawn_from_worker() -> None:
            try:
                child_processes.append(subprocess.Popen(
                    [sys.executable, "-c", "import time; time.sleep(10)"]))
            except OSError as error:
                spawn_errors.append(error)
            finally:
                spawned.set()
            release_worker.wait(timeout=5)

        worker = threading.Thread(target=spawn_from_worker)
        worker.start()
        try:
            assert spawned.wait(timeout=5), "worker did not start child process"
            assert not spawn_errors, spawn_errors
            assert child_processes, "worker did not retain child process handle"
            worker_tree = process_tree_resource_observation(os.getpid())
            worker_child_pid = child_processes[0].pid
            assert worker_tree["children_observation_available"] is True, worker_tree
            assert worker_child_pid in {
                item["pid"] for item in worker_tree["processes"]
            }, worker_tree
        finally:
            release_worker.set()
            worker.join(timeout=5)
            for child in child_processes:
                if child.poll() is None:
                    child.terminate()
                child.wait(timeout=5)

    # Descendants are retained from live samples because the process tree cannot
    # be walked from the root after wait() reaps it. Unknown probes fail closed.
    own_liveness = process_liveness_observation(os.getpid())
    assert own_liveness["status"] == "alive", own_liveness
    with tempfile.TemporaryDirectory(prefix="pepepow-task-children-") as temporary:
        task_root = Path(temporary)
        (task_root / "100").mkdir()
        (task_root / "100" / "children").write_text("301 302", encoding="ascii")
        (task_root / "200").mkdir()
        (task_root / "200" / "children").write_text("303", encoding="ascii")
        child_pids, complete = process_child_pids_from_tasks(task_root)
        assert child_pids == [301, 302, 303]
        assert complete is True
        (task_root / "200" / "children").unlink()
        child_pids, complete = process_child_pids_from_tasks(task_root)
        assert child_pids == [301, 302]
        assert complete is False
    thread_parent_entries = {
        900: {"pid": 900, "parent_pid": 1, "executable": "miner"},
        901: {"pid": 901, "parent_pid": 910, "executable": "cuda-child"},
    }
    assert select_process_tree_pids(
        thread_parent_entries, 900, explicit_child_traversal=True) == {900, 901}
    assert select_process_tree_pids(
        thread_parent_entries, 900, explicit_child_traversal=False) == {900}
    observed_tree = {
        "available": True, "scope_available": True,
        "root_alive": True, "root_pid": 900,
        "processes": [
            {"pid": 900, "parent_pid": 1, "executable": "miner"},
            {"pid": 901, "parent_pid": 900, "executable": "cuda-child"},
        ],
    }
    final_root_only = {
        "available": True, "scope_available": True,
        "root_alive": True, "root_pid": 900,
        "processes": [{"pid": 900, "parent_pid": 1, "executable": "miner"}],
    }
    dead_children = process_tree_teardown_observation(
        [observed_tree, final_root_only],
        liveness_probe=lambda pid: {"pid": pid, "status": "dead"})
    assert dead_children["observed_descendant_count"] == 1
    assert dead_children["descendant_count"] == 0
    assert dead_children["cleanup_confirmed"] is True
    child_counter_race = {
        "available": False, "scope_available": True,
        "root_alive": True, "root_pid": 900,
        "processes": [
            {"pid": 900, "parent_pid": 1, "executable": "miner",
             "resources": {"available": True}},
            {"pid": 901, "parent_pid": 900, "executable": "cuda-child",
             "resources": {"available": False}},
        ],
    }
    cleanup_after_counter_race = process_tree_teardown_observation(
        [observed_tree, child_counter_race],
        liveness_probe=lambda pid: {"pid": pid, "status": "dead"})
    assert cleanup_after_counter_race["available"] is True
    assert cleanup_after_counter_race["cleanup_confirmed"] is True
    incomplete_latest_scope = {
        **child_counter_race, "scope_available": False,
    }
    cleanup_after_scope_failure = process_tree_teardown_observation(
        [observed_tree, incomplete_latest_scope],
        liveness_probe=lambda pid: {"pid": pid, "status": "dead"})
    assert cleanup_after_scope_failure["cleanup_confirmed"] is False
    surviving_child = process_tree_teardown_observation(
        [observed_tree],
        liveness_probe=lambda pid: {"pid": pid, "status": "alive"})
    assert surviving_child["descendant_count"] == 1
    assert surviving_child["cleanup_confirmed"] is False
    unknown_child = process_tree_teardown_observation(
        [observed_tree],
        liveness_probe=lambda pid: {"pid": pid, "status": "unknown"})
    assert unknown_child["available"] is False
    assert unknown_child["cleanup_confirmed"] is False
    missing_scope = process_tree_teardown_observation(
        [], liveness_probe=lambda pid: {"pid": pid, "status": "dead"})
    assert missing_scope["cleanup_confirmed"] is False
    with tempfile.TemporaryDirectory(prefix="pepepow-profile-evidence-") as temporary:
        evidence_root = Path(temporary)
        event_path = evidence_root / "events.jsonl"
        heartbeat_path = evidence_root / "heartbeat.jsonl"
        checkpoint_path = evidence_root / "checkpoint.json"
        writer = IncrementalProfileEvidence(event_path, heartbeat_path, checkpoint_path)
        writer.record_event({"event": "search_started", "job_id": "fixture"})
        writer.record_heartbeat({"state": "running", "metric_samples": 2})
        writer.close()
        event = json.loads(event_path.read_text(encoding="utf-8").splitlines()[0])
        heartbeat = json.loads(heartbeat_path.read_text(encoding="utf-8").splitlines()[0])
        checkpoint = json.loads(checkpoint_path.read_text(encoding="utf-8"))
        assert event["event"] == "search_started" and event["observed_utc"].endswith("Z")
        assert heartbeat["state"] == checkpoint["state"] == "running"
        assert checkpoint["metric_samples"] == 2
        try:
            IncrementalProfileEvidence(event_path, heartbeat_path, checkpoint_path)
        except FileExistsError:
            pass
        else:
            raise AssertionError("incremental evidence must refuse to overwrite prior runs")
    print("PASS bounded deterministic loopback profile collector")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
