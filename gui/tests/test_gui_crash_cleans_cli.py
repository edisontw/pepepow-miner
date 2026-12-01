import ctypes
import os
import subprocess
import sys
import tempfile
import time
from ctypes import wintypes


SYNCHRONIZE = 0x00100000
PROCESS_QUERY_LIMITED_INFORMATION = 0x1000
PROCESS_TERMINATE = 0x0001
WAIT_OBJECT_0 = 0
WAIT_TIMEOUT = 0x102


def open_tracked_process(pid):
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    kernel32.OpenProcess.restype = wintypes.HANDLE
    handle = kernel32.OpenProcess(
        SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE,
        False,
        pid,
    )
    if not handle:
        error = ctypes.get_last_error()
        raise OSError(error, f"OpenProcess failed for fixture PID {pid}")
    return handle


def process_handle_is_running(handle):
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
    kernel32.WaitForSingleObject.restype = wintypes.DWORD
    result = kernel32.WaitForSingleObject(handle, 0)
    if result == WAIT_OBJECT_0:
        return False
    if result == WAIT_TIMEOUT:
        return True
    raise OSError("WaitForSingleObject returned an unexpected status")


def terminate_tracked_process(handle):
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.TerminateProcess.argtypes = [wintypes.HANDLE, wintypes.UINT]
    kernel32.TerminateProcess.restype = wintypes.BOOL
    kernel32.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
    kernel32.WaitForSingleObject.restype = wintypes.DWORD
    if process_handle_is_running(handle):
        if not kernel32.TerminateProcess(handle, 1) and process_handle_is_running(handle):
            raise OSError(ctypes.get_last_error(), "could not terminate the owned fake fixture process")
        if kernel32.WaitForSingleObject(handle, 3000) != WAIT_OBJECT_0:
            raise TimeoutError("owned fake fixture process did not exit after termination")


def main():
    if os.name != "nt" or len(sys.argv) != 3:
        return 2
    gui_executable, fake_cli = sys.argv[1:]
    tracked_processes = []
    runner = None
    with tempfile.TemporaryDirectory(prefix="pepepow-gui-orphan-") as directory:
        pid_file = os.path.join(directory, "fake-cli.pid")
        grandchild_pid_file = pid_file + ".grandchild"
        environment = os.environ.copy()
        environment["QT_QPA_PLATFORM"] = "offscreen"
        runner = subprocess.Popen(
            [gui_executable, "--self-test-cli-orphan", fake_cli, pid_file],
            env=environment,
            stdin=subprocess.DEVNULL,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        )
        try:
            deadline = time.monotonic() + 8.0
            while time.monotonic() < deadline and not os.path.exists(pid_file):
                if runner.poll() is not None:
                    raise RuntimeError(
                        f"GUI exited before the fake miner started (exit {runner.returncode})"
                    )
                time.sleep(0.05)
            deadline = time.monotonic() + 5.0
            while time.monotonic() < deadline and not os.path.exists(grandchild_pid_file):
                if runner.poll() is not None:
                    raise RuntimeError(
                        f"GUI exited before the fake grandchild started (exit {runner.returncode})"
                    )
                time.sleep(0.05)
            if not os.path.exists(pid_file) or not os.path.exists(grandchild_pid_file):
                raise RuntimeError("timed out waiting for fake miner process-tree PIDs")
            for path in (pid_file, grandchild_pid_file):
                with open(path, "r", encoding="ascii") as stream:
                    pid = int(stream.read().strip())
                if pid <= 0:
                    raise RuntimeError("fake miner process-tree PID was invalid")
                tracked_processes.append((pid, open_tracked_process(pid)))

            runner.kill()
            runner.wait(timeout=5.0)
            deadline = time.monotonic() + 5.0
            while time.monotonic() < deadline and any(
                process_handle_is_running(handle) for _, handle in tracked_processes
            ):
                time.sleep(0.05)
            remaining = [
                pid for pid, handle in tracked_processes
                if process_handle_is_running(handle)
            ]
            if remaining:
                raise RuntimeError(
                    f"fake miner process tree survived forced GUI termination: {remaining}"
                )
            print("forced GUI termination cleaned up the fake miner process tree")
            return 0
        finally:
            if runner.poll() is None:
                runner.kill()
                runner.wait(timeout=5.0)
            for _, handle in tracked_processes:
                if process_handle_is_running(handle):
                    terminate_tracked_process(handle)
            kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
            kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
            for _, handle in tracked_processes:
                kernel32.CloseHandle(handle)


if __name__ == "__main__":
    raise SystemExit(main())
