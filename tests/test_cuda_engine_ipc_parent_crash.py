import os
import re
import signal
import subprocess
import sys
import time

if os.name == "nt":
    import ctypes
    from ctypes import wintypes

    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    kernel32.OpenProcess.restype = wintypes.HANDLE
    kernel32.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
    kernel32.WaitForSingleObject.restype = wintypes.DWORD
    kernel32.TerminateProcess.argtypes = [wintypes.HANDLE, wintypes.UINT]
    kernel32.TerminateProcess.restype = wintypes.BOOL
    kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
    kernel32.CloseHandle.restype = wintypes.BOOL


def pid_is_running(pid):
    if os.name == "nt":
        process = kernel32.OpenProcess(0x00100000, False, pid)
        if not process:
            return False
        try:
            return kernel32.WaitForSingleObject(process, 0) != 0
        finally:
            kernel32.CloseHandle(process)
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return False
    except PermissionError:
        return True
    try:
        with open(f"/proc/{pid}/stat", encoding="ascii") as process_stat:
            stat = process_stat.read()
        closing_name = stat.rfind(")")
        if closing_name < 0 or closing_name + 2 >= len(stat):
            return True
        return stat[closing_name + 2] not in {"Z", "X"}
    except (FileNotFoundError, ProcessLookupError):
        return False


def stop_own_processes(pids):
    if os.name == "nt":
        for pid in pids:
            process = kernel32.OpenProcess(0x0001, False, pid)
            if process:
                try:
                    kernel32.TerminateProcess(process, 1)
                finally:
                    kernel32.CloseHandle(process)
        return
    for pid in pids:
        if pid > 0:
            try:
                os.kill(pid, signal.SIGKILL)
            except ProcessLookupError:
                pass


def main():
    probe, child, guard = sys.argv[1:4]
    completed = subprocess.run(
        [probe, "--crash-parent-probe", child, guard],
        check=False,
        capture_output=True,
        text=True,
        timeout=8,
    )
    if completed.returncode != 0:
        raise RuntimeError(
            f"parent-crash probe exited {completed.returncode}: {completed.stderr}"
        )
    values = {
        key: int(value)
        for key, value in re.findall(r"(guard_pid|engine_pid|grandchild_pid)=(\d+)", completed.stdout)
    }
    if set(values) != {"guard_pid", "engine_pid", "grandchild_pid"}:
        raise RuntimeError(f"parent-crash probe omitted process IDs: {completed.stdout!r}")

    pids = list(values.values())
    deadline = time.monotonic() + 4.0
    while time.monotonic() < deadline and any(pid_is_running(pid) for pid in pids):
        time.sleep(0.02)
    alive = [pid for pid in pids if pid_is_running(pid)]
    if alive:
        stop_own_processes(pids)
        raise RuntimeError(f"processes survived unexpected parent exit: {alive}")
    print("parent-crash process-tree cleanup passed")


if __name__ == "__main__":
    main()
