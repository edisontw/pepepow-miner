#!/usr/bin/env python3
"""Collect a bounded timing profile from a localhost-only Stratum session."""

from __future__ import annotations

import argparse
import csv
import ctypes
import datetime
import hashlib
import math
import json
import os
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
DEFAULT_HEARTBEAT_SECONDS = 30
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


def process_resource_observation(pid: int) -> dict:
    """Return process-attributed memory, handle and thread counters when supported."""
    if os.name == "nt":
        try:
            from ctypes import wintypes

            class ProcessMemoryCountersEx(ctypes.Structure):
                _fields_ = [
                    ("cb", wintypes.DWORD),
                    ("PageFaultCount", wintypes.DWORD),
                    ("PeakWorkingSetSize", ctypes.c_size_t),
                    ("WorkingSetSize", ctypes.c_size_t),
                    ("QuotaPeakPagedPoolUsage", ctypes.c_size_t),
                    ("QuotaPagedPoolUsage", ctypes.c_size_t),
                    ("QuotaPeakNonPagedPoolUsage", ctypes.c_size_t),
                    ("QuotaNonPagedPoolUsage", ctypes.c_size_t),
                    ("PagefileUsage", ctypes.c_size_t),
                    ("PeakPagefileUsage", ctypes.c_size_t),
                    ("PrivateUsage", ctypes.c_size_t),
                ]

            class ThreadEntry32(ctypes.Structure):
                _fields_ = [
                    ("dwSize", wintypes.DWORD), ("cntUsage", wintypes.DWORD),
                    ("th32ThreadID", wintypes.DWORD),
                    ("th32OwnerProcessID", wintypes.DWORD),
                    ("tpBasePri", wintypes.LONG), ("tpDeltaPri", wintypes.LONG),
                    ("dwFlags", wintypes.DWORD),
                ]

            kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
            psapi = ctypes.WinDLL("psapi", use_last_error=True)
            kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
            kernel32.OpenProcess.restype = wintypes.HANDLE
            kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
            kernel32.CloseHandle.restype = wintypes.BOOL
            kernel32.GetProcessHandleCount.argtypes = [wintypes.HANDLE,
                                                       ctypes.POINTER(wintypes.DWORD)]
            kernel32.GetProcessHandleCount.restype = wintypes.BOOL
            kernel32.CreateToolhelp32Snapshot.argtypes = [wintypes.DWORD, wintypes.DWORD]
            kernel32.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
            kernel32.Thread32First.argtypes = [wintypes.HANDLE, ctypes.POINTER(ThreadEntry32)]
            kernel32.Thread32First.restype = wintypes.BOOL
            kernel32.Thread32Next.argtypes = [wintypes.HANDLE, ctypes.POINTER(ThreadEntry32)]
            kernel32.Thread32Next.restype = wintypes.BOOL
            psapi.GetProcessMemoryInfo.argtypes = [wintypes.HANDLE,
                                                   ctypes.POINTER(ProcessMemoryCountersEx),
                                                   wintypes.DWORD]
            psapi.GetProcessMemoryInfo.restype = wintypes.BOOL

            handle = kernel32.OpenProcess(0x1000, False, pid)  # QUERY_LIMITED_INFORMATION
            if not handle:
                return {"available": False, "source": "Win32 process APIs",
                        "reason": f"OpenProcess failed with WinError {ctypes.get_last_error()}"}
            try:
                counters = ProcessMemoryCountersEx()
                counters.cb = ctypes.sizeof(counters)
                memory_ok = bool(psapi.GetProcessMemoryInfo(
                    handle, ctypes.byref(counters), counters.cb))
                handle_count = wintypes.DWORD()
                handles_ok = bool(kernel32.GetProcessHandleCount(
                    handle, ctypes.byref(handle_count)))
                thread_snapshot = kernel32.CreateToolhelp32Snapshot(0x00000004, 0)
                thread_count = None
                if thread_snapshot and thread_snapshot != ctypes.c_void_p(-1).value:
                    try:
                        entry = ThreadEntry32()
                        entry.dwSize = ctypes.sizeof(entry)
                        count = 0
                        if kernel32.Thread32First(thread_snapshot, ctypes.byref(entry)):
                            while True:
                                if entry.th32OwnerProcessID == pid:
                                    count += 1
                                entry.dwSize = ctypes.sizeof(entry)
                                if not kernel32.Thread32Next(thread_snapshot,
                                                             ctypes.byref(entry)):
                                    break
                            thread_count = count
                    finally:
                        kernel32.CloseHandle(thread_snapshot)
                return {
                    "available": memory_ok or handles_ok or thread_count is not None,
                    "source": "Win32 GetProcessMemoryInfo/GetProcessHandleCount/Toolhelp32",
                    "rss_bytes": int(counters.WorkingSetSize) if memory_ok else None,
                    "private_bytes": int(counters.PrivateUsage) if memory_ok else None,
                    "handle_count": int(handle_count.value) if handles_ok else None,
                    "thread_count": thread_count,
                    "errors": {
                        "memory": None if memory_ok else ctypes.get_last_error(),
                        "handles": None if handles_ok else ctypes.get_last_error(),
                        "threads": None if thread_count is not None else "Toolhelp snapshot unavailable",
                    },
                }
            finally:
                kernel32.CloseHandle(handle)
        except (AttributeError, OSError, ValueError) as error:
            return {"available": False, "source": "Win32 process APIs",
                    "reason": str(error)}

    status = Path(f"/proc/{pid}/status")
    values: dict[str, int | None] = {
        "rss_bytes": None, "private_bytes": None,
        "handle_count": None, "thread_count": None,
    }
    try:
        for line in status.read_text(encoding="ascii").splitlines():
            if line.startswith("VmRSS:"):
                values["rss_bytes"] = int(line.split()[1]) * 1024
            elif line.startswith("Threads:"):
                values["thread_count"] = int(line.split()[1])
        fd_path = Path(f"/proc/{pid}/fd")
        values["handle_count"] = len(list(fd_path.iterdir()))
        rollup = Path(f"/proc/{pid}/smaps_rollup")
        private_kib = 0
        found_private = False
        for line in rollup.read_text(encoding="ascii").splitlines():
            if line.startswith(("Private_Clean:", "Private_Dirty:")):
                private_kib += int(line.split()[1])
                found_private = True
        if found_private:
            values["private_bytes"] = private_kib * 1024
    except (OSError, ValueError, IndexError):
        pass
    values.update({"available": any(value is not None for value in values.values()),
                   "source": "/proc/<pid>/status, fd, and smaps_rollup"})
    return values


def process_child_pids_from_tasks(task_root: Path) -> tuple[list[int], bool]:
    """Read child lists from every Linux task, not just the thread-group leader."""
    try:
        task_paths = sorted(path for path in task_root.iterdir()
                            if path.is_dir() and path.name.isdecimal())
    except OSError:
        return [], False
    if not task_paths:
        return [], False

    child_pids: set[int] = set()
    complete = True
    for task_path in task_paths:
        try:
            child_pids.update(
                int(item) for item in
                (task_path / "children").read_text(encoding="ascii").split())
        except (OSError, ValueError):
            complete = False
    return sorted(child_pids), complete


def select_process_tree_pids(entries: dict[int, dict], root_pid: int,
                             explicit_child_traversal: bool) -> set[int]:
    """Select descendants from task-child traversal or a global parent-ID snapshot."""
    if explicit_child_traversal:
        # A Linux child may report its creating worker TID as PPID. The recursive
        # per-task children walk already proves membership in this process tree.
        return set(entries)
    selected = {root_pid}
    changed = True
    while changed:
        changed = False
        for pid, entry in entries.items():
            if pid not in selected and entry["parent_pid"] in selected:
                selected.add(pid)
                changed = True
    return selected


def process_tree_resource_observation(root_pid: int) -> dict:
    """Sample the miner and its current descendants without process-name guessing."""
    entries: dict[int, dict] = {}
    explicit_child_traversal = os.name != "nt"
    children_observation_available = True
    if os.name == "nt":
        try:
            from ctypes import wintypes

            class ProcessEntry32W(ctypes.Structure):
                _fields_ = [
                    ("dwSize", wintypes.DWORD), ("cntUsage", wintypes.DWORD),
                    ("th32ProcessID", wintypes.DWORD),
                    ("th32DefaultHeapID", ctypes.c_size_t),
                    ("th32ModuleID", wintypes.DWORD),
                    ("cntThreads", wintypes.DWORD),
                    ("th32ParentProcessID", wintypes.DWORD),
                    ("pcPriClassBase", wintypes.LONG), ("dwFlags", wintypes.DWORD),
                    ("szExeFile", wintypes.WCHAR * 260),
                ]

            kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
            kernel32.CreateToolhelp32Snapshot.argtypes = [wintypes.DWORD, wintypes.DWORD]
            kernel32.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
            kernel32.Process32FirstW.argtypes = [wintypes.HANDLE,
                                                 ctypes.POINTER(ProcessEntry32W)]
            kernel32.Process32FirstW.restype = wintypes.BOOL
            kernel32.Process32NextW.argtypes = [wintypes.HANDLE,
                                                ctypes.POINTER(ProcessEntry32W)]
            kernel32.Process32NextW.restype = wintypes.BOOL
            kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
            kernel32.CloseHandle.restype = wintypes.BOOL
            snapshot = kernel32.CreateToolhelp32Snapshot(0x00000002, 0)  # SNAPPROCESS
            if not snapshot or snapshot == ctypes.c_void_p(-1).value:
                return {"available": False, "source": "Win32 Toolhelp32 process snapshot",
                        "reason": f"CreateToolhelp32Snapshot failed with WinError {ctypes.get_last_error()}",
                        "scope_available": False, "children_observation_available": False,
                        "root_pid": root_pid, "processes": []}
            try:
                entry = ProcessEntry32W()
                entry.dwSize = ctypes.sizeof(entry)
                if kernel32.Process32FirstW(snapshot, ctypes.byref(entry)):
                    while True:
                        entries[int(entry.th32ProcessID)] = {
                            "pid": int(entry.th32ProcessID),
                            "parent_pid": int(entry.th32ParentProcessID),
                            "executable": str(entry.szExeFile),
                        }
                        entry.dwSize = ctypes.sizeof(entry)
                        if not kernel32.Process32NextW(snapshot, ctypes.byref(entry)):
                            break
            finally:
                kernel32.CloseHandle(snapshot)
        except (AttributeError, OSError, ValueError) as error:
            return {"available": False, "source": "Win32 Toolhelp32 process snapshot",
                    "reason": str(error), "scope_available": False,
                    "children_observation_available": False,
                    "root_pid": root_pid, "processes": []}
    else:
        pending = [root_pid]
        seen: set[int] = set()
        while pending:
            pid = pending.pop()
            if pid in seen:
                continue
            seen.add(pid)
            process_path = Path(f"/proc/{pid}")
            try:
                executable = (process_path / "comm").read_text(encoding="utf-8").strip()
                parent_pid = int((process_path / "stat").read_text(encoding="ascii")
                                 .rsplit(")", 1)[1].split()[1])
            except (OSError, ValueError, IndexError):
                if process_liveness_observation(pid).get("status") != "dead":
                    children_observation_available = False
                continue
            child_pids, task_children_complete = process_child_pids_from_tasks(
                process_path / "task")
            if not task_children_complete:
                children_observation_available = False
            entries[pid] = {"pid": pid, "parent_pid": parent_pid,
                            "executable": executable}
            pending.extend(child_pids)

    root_alive = root_pid in entries
    selected = select_process_tree_pids(
        entries, root_pid, explicit_child_traversal=explicit_child_traversal)
    processes = []
    for pid in sorted(selected.intersection(entries)):
        entry = entries[pid]
        resources = process_resource_observation(pid)
        processes.append({**entry, "resources": resources})
    scope_available = bool(root_alive and children_observation_available and processes)
    return {
        "available": (scope_available and all(
            item["resources"].get("available") for item in processes)),
        "scope_available": scope_available,
        "children_observation_available": children_observation_available,
        "source": "Win32 Toolhelp32 + per-process Win32 APIs" if os.name == "nt"
                  else "/proc per-task child lists + per-process /proc counters",
        "root_pid": root_pid,
        "root_alive": root_alive,
        "process_count": len(processes),
        "descendant_count": len([pid for pid in processes if pid["pid"] != root_pid]),
        "processes": processes,
    }


def process_liveness_observation(pid: int) -> dict:
    """Check a retained PID after its original parent has exited.

    PID reuse can conservatively report a surviving process, but an unavailable
    liveness probe is never treated as proof that a child was cleaned up.
    """
    if os.name == "nt":
        try:
            from ctypes import wintypes

            kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
            kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL,
                                             wintypes.DWORD]
            kernel32.OpenProcess.restype = wintypes.HANDLE
            kernel32.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
            kernel32.WaitForSingleObject.restype = wintypes.DWORD
            kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
            kernel32.CloseHandle.restype = wintypes.BOOL
            handle = kernel32.OpenProcess(0x00100000, False, pid)  # SYNCHRONIZE
            if not handle:
                error = ctypes.get_last_error()
                status = "dead" if error in (87, 1168) else "unknown"
                return {"pid": pid, "status": status,
                        "source": "Win32 OpenProcess/WaitForSingleObject",
                        "error": error}
            try:
                result = kernel32.WaitForSingleObject(handle, 0)
                if result == 0:
                    status = "dead"  # WAIT_OBJECT_0
                elif result == 0x102:
                    status = "alive"  # WAIT_TIMEOUT
                else:
                    status = "unknown"  # WAIT_FAILED or an unexpected result
                return {"pid": pid, "status": status,
                        "source": "Win32 OpenProcess/WaitForSingleObject",
                        "wait_result": int(result)}
            finally:
                kernel32.CloseHandle(handle)
        except (AttributeError, OSError, ValueError) as error:
            return {"pid": pid, "status": "unknown",
                    "source": "Win32 OpenProcess/WaitForSingleObject",
                    "reason": str(error)}

    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        status = "dead"
    except PermissionError:
        status = "alive"
    except OSError as error:
        return {"pid": pid, "status": "unknown",
                "source": "POSIX kill(pid, 0)", "reason": str(error)}
    else:
        status = "alive"
    return {"pid": pid, "status": status, "source": "POSIX kill(pid, 0)"}


def process_tree_teardown_observation(samples: list[dict],
                                      liveness_probe=None) -> dict:
    """Verify every descendant seen during the run after the root is reaped."""
    latest = samples[-1] if samples else {}
    scope_known = bool(latest.get("scope_available", latest.get("available")) and
                       latest.get("root_alive"))
    root_pid = latest.get("root_pid")
    observed: dict[int, dict] = {}
    for sample in samples:
        for process in sample.get("processes", []):
            pid = process.get("pid")
            if isinstance(pid, int) and pid != root_pid:
                observed[pid] = {
                    "pid": pid,
                    "parent_pid": process.get("parent_pid"),
                    "executable": process.get("executable"),
                }

    probe = liveness_probe or process_liveness_observation
    descendants = []
    for pid, identity in sorted(observed.items()):
        liveness = probe(pid)
        descendants.append({**identity, "liveness": liveness})
    remaining = [item for item in descendants
                 if item["liveness"].get("status") != "dead"]
    cleanup_confirmed = (
        scope_known and all(item["liveness"].get("status") == "dead"
                            for item in descendants))
    return {
        "available": scope_known and all(
            item["liveness"].get("status") != "unknown" for item in descendants),
        "source": "retained process-tree descendants plus post-exit PID liveness",
        "root_pid": root_pid,
        "root_alive": False,
        "observed_descendant_count": len(descendants),
        "descendant_count": len(remaining),
        "descendants": descendants,
        "cleanup_confirmed": cleanup_confirmed,
        "post_exit_observation": True,
    }


def process_resource_summary(samples: list[dict]) -> dict:
    fields = ("rss_bytes", "private_bytes", "handle_count", "thread_count")
    summaries = {}
    for field in fields:
        values = [sample[field] for sample in samples
                  if isinstance(sample.get(field), (int, float)) and
                  not isinstance(sample.get(field), bool)]
        summaries[field] = {
            "samples": len(values),
            "first": values[0] if values else None,
            "median": statistics.median(values) if values else None,
            "p95_nearest_rank": percentile(values, 0.95),
            "max": max(values) if values else None,
            "last": values[-1] if values else None,
            "last_minus_first": values[-1] - values[0] if values else None,
        }
    return {
        "available": any(sample.get("available") for sample in samples),
        "source": samples[0].get("source") if samples else None,
        "sample_interval_seconds": RSS_SAMPLE_INTERVAL_SECONDS,
        "sample_count": len(samples),
        "fields": summaries,
    }


def process_tree_resource_summary(samples: list[dict]) -> dict:
    by_identity: dict[str, list[dict]] = {}
    for sample in samples:
        for process in sample.get("processes", []):
            identity = f"{process.get('pid')}:{process.get('executable')}"
            by_identity.setdefault(identity, []).append(process)
    process_summaries = {}
    for identity, observations in by_identity.items():
        fields = {}
        for field in ("rss_bytes", "private_bytes", "handle_count", "thread_count"):
            values = [item.get("resources", {}).get(field) for item in observations
                      if isinstance(item.get("resources", {}).get(field), (int, float)) and
                      not isinstance(item.get("resources", {}).get(field), bool)]
            fields[field] = {
                "samples": len(values),
                "first": values[0] if values else None,
                "median": statistics.median(values) if values else None,
                "max": max(values) if values else None,
                "last": values[-1] if values else None,
            }
        process_summaries[identity] = {
            "parent_pid": observations[0].get("parent_pid"),
            "executable": observations[0].get("executable"),
            "fields": fields,
        }
    return {
        "available": bool(samples) and any(sample.get("available") for sample in samples),
        "source": samples[0].get("source") if samples else None,
        "sample_count": len(samples),
        "max_process_count": max((sample.get("process_count", 0)
                                   for sample in samples), default=0),
        "max_descendant_count": max((sample.get("descendant_count", 0)
                                     for sample in samples), default=0),
        "processes": process_summaries,
    }


def utc_now() -> str:
    return datetime.datetime.now(datetime.timezone.utc).isoformat(
        timespec="seconds").replace("+00:00", "Z")


class IncrementalProfileEvidence:
    """Durably append JSONL events and heartbeats with a replace-safe checkpoint."""

    def __init__(self, events_path: Path, heartbeat_path: Path,
                 checkpoint_path: Path) -> None:
        self.events_path = events_path
        self.heartbeat_path = heartbeat_path
        self.checkpoint_path = checkpoint_path
        self._lock = threading.Lock()
        self._events = events_path.open("x", encoding="utf-8", newline="\n")
        try:
            self._heartbeats = heartbeat_path.open("x", encoding="utf-8", newline="\n")
        except BaseException:
            self._events.close()
            raise
        self._heartbeat_sequence = 0

    def record_event(self, item: dict) -> None:
        row = dict(item)
        row["observed_utc"] = utc_now()
        with self._lock:
            self._events.write(json.dumps(row, separators=(",", ":"), sort_keys=True) + "\n")
            self._events.flush()

    def record_heartbeat(self, snapshot: dict) -> None:
        with self._lock:
            self._heartbeat_sequence += 1
            row = {"sequence": self._heartbeat_sequence, "observed_utc": utc_now(),
                   **snapshot}
            encoded = json.dumps(row, separators=(",", ":"), sort_keys=True) + "\n"
            self._heartbeats.write(encoded)
            self._heartbeats.flush()
            os.fsync(self._heartbeats.fileno())
            self._events.flush()
            os.fsync(self._events.fileno())
            temporary = self.checkpoint_path.with_name(
                self.checkpoint_path.name + f".{os.getpid()}.tmp")
            with temporary.open("w", encoding="utf-8", newline="\n") as checkpoint:
                checkpoint.write(json.dumps(row, indent=2, sort_keys=True) + "\n")
                checkpoint.flush()
                os.fsync(checkpoint.fileno())
            os.replace(temporary, self.checkpoint_path)

    def close(self) -> None:
        with self._lock:
            for stream in (self._events, self._heartbeats):
                if not stream.closed:
                    stream.flush()
                    stream.close()


ACTIVE_EVIDENCE: IncrementalProfileEvidence | None = None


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
    parser.add_argument("--stage9-batch-research", action="store_true",
                        help="Allow the separate loopback research miner's larger physical batches")
    parser.add_argument("--production-batch-optin", action="store_true",
                        help="Allow explicit Windows persistent production batches 512 or 1024")
    parser.add_argument("--socket-wait", choices=("poll", "event"), default="poll")
    parser.add_argument("--reject-submissions", action="store_true",
                        help="Stop this local profile on a candidate or submission")
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--events-jsonl", type=Path,
                        help="append each miner event as it arrives")
    parser.add_argument("--heartbeat-jsonl", type=Path,
                        help="append bounded-run progress and resource heartbeats")
    parser.add_argument("--checkpoint-json", type=Path,
                        help="atomically replace the latest run checkpoint")
    parser.add_argument("--heartbeat-seconds", type=float,
                        default=DEFAULT_HEARTBEAT_SECONDS)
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
    if args.production_batch_optin and (sys.platform != "win32" or args.stage9_batch_research or
            args.device != "cuda" or args.cuda_engine_mode != "persistent" or
            args.cuda_batch_size not in (512, 1024)):
        parser.error("Production batch opt-in requires Windows persistent CUDA at 512 or 1024")
    if not 1 <= args.cuda_batch_size <= (1024 if args.stage9_batch_research or
                                          args.production_batch_optin else 256):
        parser.error("--cuda-batch-size exceeds the selected limit")
    if args.stage9_batch_research and (args.device != "cuda" or args.cuda_engine_mode != "persistent"):
        parser.error("Stage 9 batch research requires persistent CUDA")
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
    evidence_arguments = (args.events_jsonl, args.heartbeat_jsonl, args.checkpoint_json)
    if any(path is not None for path in evidence_arguments) and not all(
            path is not None for path in evidence_arguments):
        parser.error("--events-jsonl, --heartbeat-jsonl, and --checkpoint-json must be used together")
    if not 5.0 <= args.heartbeat_seconds <= 300.0:
        parser.error("--heartbeat-seconds must be in 5..300")
    evidence_paths = [output.resolve()]
    evidence_paths.extend(path.resolve() for path in evidence_arguments if path is not None)
    if len(set(evidence_paths)) != len(evidence_paths):
        parser.error("profile summary, JSONL, and checkpoint paths must be distinct")
    for path in evidence_paths[1:]:
        if path.exists():
            parser.error(f"refusing to overwrite incremental evidence: {path}")
    for path in evidence_paths:
        path.parent.mkdir(parents=True, exist_ok=True)
    profiler_sha256 = digest(Path(__file__).resolve())

    global ACTIVE_EVIDENCE
    ACTIVE_EVIDENCE = None
    if all(path is not None for path in evidence_arguments):
        ACTIVE_EVIDENCE = IncrementalProfileEvidence(
            args.events_jsonl.resolve(), args.heartbeat_jsonl.resolve(),
            args.checkpoint_json.resolve())

    transcript = [json.loads(line) for line in
                  (FIXTURE_DIR / "pool-loopback.jsonl").read_text(encoding="ascii").splitlines()]
    subscribe_reply = transcript[0]
    authorize_reply = transcript[1]
    notify = transcript[3]
    notify["params"][0] = "loopback-profile-job"
    difficulty = {"id": None, "method": "mining.set_difficulty", "params": [1e15]}
    collector = BoundedProfileCollector()
    gpu_metadata = query_gpu_metadata() if args.device == "cuda" else None
    gpu_sampler = None
    gpu_samples = None
    resource_samples: list[dict] = []
    process_tree_samples: list[dict] = []
    stdout_error: list[str] = []
    stdout_error_event = threading.Event()

    run_args = [
        str(miner), "--mine", "--endpoint", "stratum+tcp://127.0.0.1:PORT",
        "--login", "loopback-profile.worker", "--extranonce2", "00000001",
        "--mode", "POOL", "--threads", str(args.threads), "--continuous",
        "--batch-size", str(args.nonce_count),
    ]
    if args.socket_wait != "poll":
        run_args.extend(("--socket-wait", args.socket_wait))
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
        process_tree_teardown = None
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
                        if args.reject_submissions and item.get("event") in (
                                "candidate", "submit_sent", "stale_candidate", "invalid"):
                            signal = os.environ.get("PEPEPOW_STAGE9_STOP_SIGNAL")
                            if signal:
                                Path(signal).write_text(str(item.get("event")), encoding="utf-8")
                            raise RuntimeError("Unexpected candidate or submission in local profile")
                        if ACTIVE_EVIDENCE is not None:
                            ACTIVE_EVIDENCE.record_event(item)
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

                    gpu_sampler = NvidiaSmiSampler.start() if args.device == "cuda" else None
                    profile_started = time.monotonic()
                    profile_deadline = profile_started + args.seconds
                    next_rss_sample = profile_started + RSS_SAMPLE_INTERVAL_SECONDS
                    next_heartbeat = profile_started + args.heartbeat_seconds
                    last_resources = process_resource_observation(process.pid)
                    resource_samples.append(last_resources)
                    last_process_tree = process_tree_resource_observation(process.pid)
                    process_tree_samples.append(last_process_tree)

                    def write_heartbeat(state: str) -> None:
                        if ACTIVE_EVIDENCE is None:
                            return
                        ACTIVE_EVIDENCE.record_heartbeat({
                            "state": state,
                            "source_head": source_head(),
                            "miner_pid": process.pid,
                            "miner_exit_code": process.poll(),
                            "elapsed_profile_seconds": round(
                                time.monotonic() - profile_started, 3),
                            "event_counts": dict(collector.event_counts),
                            "search_metrics_samples_observed": collector.metric_samples_seen,
                            "persistent_matrix_cache_outcomes": {
                                "hits": collector.persistent_matrix_cache_hits,
                                "misses": collector.persistent_matrix_cache_misses,
                            },
                            "persistent_cuda_teardown": collector.persistent_cuda_teardown,
                            "latest_search_metrics": collector.last_metrics,
                            "process_resources": last_resources,
                            "process_tree_resources": last_process_tree,
                            "process_attributed_vram": {
                                "available": False,
                                "reason": "Per-process VRAM attribution is unavailable in this WDDM run; device-wide samples are reported separately.",
                            },
                        })

                    write_heartbeat("running")
                    while time.monotonic() < profile_deadline:
                        remaining = profile_deadline - time.monotonic()
                        if stdout_error_event.wait(min(0.25, remaining)):
                            raise RuntimeError(stdout_error[0])
                        if process.poll() is not None:
                            raise RuntimeError(
                                f"miner exited during profile: {list(collector.stderr_tail)}")
                        now = time.monotonic()
                        if now >= next_rss_sample:
                            last_resources = process_resource_observation(process.pid)
                            resource_samples.append(last_resources)
                            last_process_tree = process_tree_resource_observation(process.pid)
                            process_tree_samples.append(last_process_tree)
                            next_rss_sample += RSS_SAMPLE_INTERVAL_SECONDS
                        if now >= next_heartbeat:
                            write_heartbeat("running")
                            next_heartbeat = now + args.heartbeat_seconds
                    # Retain one complete pre-stop tree as the scope for the
                    # post-exit liveness check; a tree walk from the root is no
                    # longer possible after wait() reaps it.
                    last_process_tree = process_tree_resource_observation(process.pid)
                    process_tree_samples.append(last_process_tree)
                    stop_file.touch()
                    stop_requested_at = time.monotonic()
                    write_heartbeat("stop_requested")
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

            cleanup_deadline = time.monotonic() + 5.0
            process_tree_teardown = process_tree_teardown_observation(
                process_tree_samples)
            while (not process_tree_teardown["cleanup_confirmed"] and
                   time.monotonic() < cleanup_deadline):
                time.sleep(0.1)
                process_tree_teardown = process_tree_teardown_observation(
                    process_tree_samples)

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

    process_resources = process_resource_summary(resource_samples)
    process_tree_resources = process_tree_resource_summary(process_tree_samples)
    rss = process_resources["fields"]["rss_bytes"]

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
        "socket_wait": args.socket_wait,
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
            "source": process_resources["source"],
            "sample_interval_seconds": RSS_SAMPLE_INTERVAL_SECONDS,
            "sample_count": rss["samples"],
            "first_bytes": rss["first"],
            "median_bytes": rss["median"],
            "p95_nearest_rank_bytes": rss["p95_nearest_rank"],
            "max_bytes": rss["max"],
            "last_bytes": rss["last"],
            "last_minus_first_bytes": rss["last_minus_first"],
        },
        "process_resource_observation": process_resources,
        "process_tree_resource_observation": process_tree_resources,
        "process_tree_teardown_observation": {
            **process_tree_teardown,
        },
        "process_attributed_vram_observation": {
            "available": False,
            "reason": "Windows WDDM process-attributed VRAM was unavailable; device-wide nvidia-smi memory is kept separate.",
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
    if ACTIVE_EVIDENCE is not None:
        ACTIVE_EVIDENCE.record_heartbeat({
            "state": "completed" if process_tree_teardown["cleanup_confirmed"]
                     else "cleanup_failed",
            "source_head": record["source_head"],
            "miner_pid": process.pid,
            "miner_exit_code": process.returncode,
            "elapsed_profile_seconds": record["profile_window_wall_seconds"],
            "event_counts": event_counts,
            "search_metrics_samples_observed": collector.metric_samples_seen,
            "persistent_matrix_cache_outcomes": record["persistent_matrix_cache_outcomes"],
            "persistent_cuda_teardown": collector.persistent_cuda_teardown,
            "process_resources": process_resources,
            "process_tree_resources": process_tree_resources,
            "process_tree_teardown_observation": record[
                "process_tree_teardown_observation"],
            "process_attributed_vram": record["process_attributed_vram_observation"],
            "summary": record["summary"],
        })
        ACTIVE_EVIDENCE.close()
        ACTIVE_EVIDENCE = None
    print(json.dumps({
        "output": str(output),
        "device": args.device,
        "search_metrics_samples": len(metrics),
        "search_metrics_samples_observed": collector.metric_samples_seen,
        "summary": record["summary"],
        "timing_distributions": distributions,
    }, indent=2, sort_keys=True))
    return 0 if process_tree_teardown["cleanup_confirmed"] else 1


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, RuntimeError, subprocess.SubprocessError) as error:
        print(f"profile failed: {error}", file=sys.stderr)
        if ACTIVE_EVIDENCE is not None:
            try:
                ACTIVE_EVIDENCE.record_heartbeat({
                    "state": "failed", "observed_error": str(error)[:2048],
                })
            except (OSError, ValueError):
                pass
            ACTIVE_EVIDENCE.close()
            ACTIVE_EVIDENCE = None
        raise SystemExit(1)
