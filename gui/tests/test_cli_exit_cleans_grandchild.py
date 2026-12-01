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
WAIT_TIMEOUT = 258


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
        raise OSError(ctypes.get_last_error(), f"OpenProcess failed for fixture PID {pid}")
    return handle


def is_running(handle):
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
    kernel32.WaitForSingleObject.restype = wintypes.DWORD
    result = kernel32.WaitForSingleObject(handle, 0)
    if result == WAIT_OBJECT_0:
        return False
    if result == WAIT_TIMEOUT:
        return True
    raise OSError("WaitForSingleObject returned an unexpected status")


def terminate_fixture_process(handle):
    if not is_running(handle):
        return
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.TerminateProcess.argtypes = [wintypes.HANDLE, wintypes.UINT]
    kernel32.TerminateProcess.restype = wintypes.BOOL
    kernel32.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
    kernel32.WaitForSingleObject.restype = wintypes.DWORD
    if not kernel32.TerminateProcess(handle, 1):
        if not is_running(handle):
            return
        raise OSError(ctypes.get_last_error(), "could not terminate the owned fake fixture process")
    if kernel32.WaitForSingleObject(handle, 3000) != WAIT_OBJECT_0:
        raise TimeoutError("owned fake fixture process did not exit after termination")


def read_fixture_pid(path):
    try:
        with open(path, "r", encoding="ascii") as stream:
            pid = int(stream.read().strip())
    except (OSError, ValueError):
        return None
    return pid if pid > 0 else None


def main():
    if os.name != "nt" or len(sys.argv) != 3:
        return 2
    gui_executable, fake_cli = sys.argv[1:]
    handles = []
    runner = None
    with tempfile.TemporaryDirectory(prefix="pepepow-cli-exit-child-") as directory:
        cli_pid_file = os.path.join(directory, "fake-cli.pid")
        grandchild_pid_file = cli_pid_file + ".grandchild"
        environment = os.environ.copy()
        environment["QT_QPA_PLATFORM"] = "offscreen"
        runner = subprocess.Popen(
            [gui_executable, "--self-test-cli-orphan", fake_cli, cli_pid_file],
            env=environment,
            stdin=subprocess.DEVNULL,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        )
        try:
            deadline = time.monotonic() + 8.0
            pids = None
            while time.monotonic() < deadline:
                if runner.poll() is not None:
                    raise RuntimeError(f"GUI exited before fake process tree started: {runner.returncode}")
                candidate_pids = [
                    read_fixture_pid(cli_pid_file),
                    read_fixture_pid(grandchild_pid_file),
                ]
                if all(pid is not None for pid in candidate_pids):
                    pids = candidate_pids
                    break
                time.sleep(0.05)
            if pids is None:
                raise RuntimeError("timed out waiting for fake CLI and grandchild PID files")
            if pids[0] == pids[1]:
                raise RuntimeError("fake CLI and grandchild unexpectedly share one PID")
            for pid in pids:
                handles.append(open_tracked_process(pid))

            # Only terminate the fake CLI started by this test. Its GUI remains alive;
            # the backend must close its kill-on-close job and reap the fake grandchild.
            terminate_fixture_process(handles[0])
            deadline = time.monotonic() + 5.0
            while time.monotonic() < deadline and is_running(handles[1]):
                time.sleep(0.05)
            if is_running(handles[1]):
                raise RuntimeError(f"fake grandchild survived its CLI parent exit: {pids[1]}")
            if runner.poll() is not None:
                raise RuntimeError("GUI exited while the CLI child-exit cleanup case was running")
            print("CLI exit cleaned its fake grandchild while the GUI remained alive")
            return 0
        finally:
            if runner.poll() is None:
                runner.kill()
                runner.wait(timeout=5.0)
            for handle in handles:
                if is_running(handle):
                    terminate_fixture_process(handle)
            kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
            kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
            for handle in handles:
                kernel32.CloseHandle(handle)


if __name__ == "__main__":
    raise SystemExit(main())
