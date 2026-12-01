import ctypes
import os
import subprocess
import sys
import tempfile
import time
from ctypes import wintypes

SYNCHRONIZE = 0x00100000
PROCESS_TERMINATE = 0x0001
WAIT_OBJECT_0 = 0
WAIT_TIMEOUT = 0x102


def open_process(pid):
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    kernel32.OpenProcess.restype = wintypes.HANDLE
    handle = kernel32.OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, False, pid)
    if not handle:
        raise OSError(ctypes.get_last_error(), f"OpenProcess failed for fixture PID {pid}")
    return handle


def running(handle):
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
    kernel32.WaitForSingleObject.restype = wintypes.DWORD
    result = kernel32.WaitForSingleObject(handle, 0)
    if result == WAIT_OBJECT_0:
        return False
    if result == WAIT_TIMEOUT:
        return True
    raise OSError("WaitForSingleObject returned an unexpected status")


def terminate_fixture(handle):
    if not running(handle):
        return
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.TerminateProcess.argtypes = [wintypes.HANDLE, wintypes.UINT]
    kernel32.TerminateProcess.restype = wintypes.BOOL
    if not kernel32.TerminateProcess(handle, 1):
        if not running(handle):
            return
        raise OSError(ctypes.get_last_error(), "could not terminate the owned fake fixture")
    kernel32.WaitForSingleObject(handle, 3000)


def run_case(gui, fake_cli, variable):
    handles = []
    runner = None
    with tempfile.TemporaryDirectory(prefix="pepepow-job-fail-closed-") as directory:
        pid_file = os.path.join(directory, "fake-cli.pid")
        environment = os.environ.copy()
        environment["QT_QPA_PLATFORM"] = "offscreen"
        environment[variable] = "1"
        runner = subprocess.Popen(
            [gui, "--self-test-cli-orphan", fake_cli, pid_file],
            env=environment,
            stdin=subprocess.DEVNULL,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        )
        try:
            try:
                exit_code = runner.wait(timeout=4.0)
            except subprocess.TimeoutExpired as error:
                raise RuntimeError(f"GUI did not fail closed for {variable}") from error
            if exit_code == 0:
                raise RuntimeError(f"GUI reported success despite injected {variable} failure")
            if os.path.exists(pid_file):
                deadline = time.monotonic() + 0.5
                while time.monotonic() < deadline:
                    try:
                        with open(pid_file, "r", encoding="ascii") as stream:
                            pid = int(stream.read().strip())
                        if pid > 0:
                            handles.append(open_process(pid))
                    except (OSError, ValueError):
                        pass
                    if handles:
                        break
                    time.sleep(0.02)
                if handles:
                    raise RuntimeError(f"child started despite injected {variable} failure")
            print(f"{variable}: GUI refused startup before creating the fake miner")
            return 0
        finally:
            if runner.poll() is None:
                runner.kill()
                runner.wait(timeout=5.0)
            for handle in handles:
                if running(handle):
                    terminate_fixture(handle)
            kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
            kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
            for handle in handles:
                kernel32.CloseHandle(handle)


def main():
    if os.name != "nt" or len(sys.argv) != 3:
        return 2
    gui, fake_cli = sys.argv[1:]
    run_case(gui, fake_cli, "PEPEPOW_TEST_FAIL_JOB_CREATE")
    run_case(gui, fake_cli, "PEPEPOW_TEST_FAIL_JOB_ATTRIBUTE")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
