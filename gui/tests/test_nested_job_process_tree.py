import ctypes
import os
import subprocess
import sys
import tempfile
import time
from ctypes import wintypes

CREATE_SUSPENDED = 0x00000004
CREATE_NO_WINDOW = 0x08000000
JOB_OBJECT_EXTENDED_LIMIT_INFORMATION = 9
JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE = 0x00002000
PROCESS_TERMINATE = 0x0001
SYNCHRONIZE = 0x00100000
WAIT_OBJECT_0 = 0
WAIT_TIMEOUT = 0x102


class StartupInfo(ctypes.Structure):
    _fields_ = [
        ("cb", wintypes.DWORD),
        ("lpReserved", wintypes.LPWSTR),
        ("lpDesktop", wintypes.LPWSTR),
        ("lpTitle", wintypes.LPWSTR),
        ("dwX", wintypes.DWORD),
        ("dwY", wintypes.DWORD),
        ("dwXSize", wintypes.DWORD),
        ("dwYSize", wintypes.DWORD),
        ("dwXCountChars", wintypes.DWORD),
        ("dwYCountChars", wintypes.DWORD),
        ("dwFillAttribute", wintypes.DWORD),
        ("dwFlags", wintypes.DWORD),
        ("wShowWindow", wintypes.WORD),
        ("cbReserved2", wintypes.WORD),
        ("lpReserved2", ctypes.POINTER(ctypes.c_ubyte)),
        ("hStdInput", wintypes.HANDLE),
        ("hStdOutput", wintypes.HANDLE),
        ("hStdError", wintypes.HANDLE),
    ]


class ProcessInformation(ctypes.Structure):
    _fields_ = [
        ("hProcess", wintypes.HANDLE),
        ("hThread", wintypes.HANDLE),
        ("dwProcessId", wintypes.DWORD),
        ("dwThreadId", wintypes.DWORD),
    ]


class BasicLimitInformation(ctypes.Structure):
    _fields_ = [
        ("PerProcessUserTimeLimit", ctypes.c_longlong),
        ("PerJobUserTimeLimit", ctypes.c_longlong),
        ("LimitFlags", wintypes.DWORD),
        ("MinimumWorkingSetSize", ctypes.c_size_t),
        ("MaximumWorkingSetSize", ctypes.c_size_t),
        ("ActiveProcessLimit", wintypes.DWORD),
        ("Affinity", ctypes.c_size_t),
        ("PriorityClass", wintypes.DWORD),
        ("SchedulingClass", wintypes.DWORD),
    ]


class IoCounters(ctypes.Structure):
    _fields_ = [(name, ctypes.c_ulonglong) for name in (
        "ReadOperationCount", "WriteOperationCount", "OtherOperationCount",
        "ReadTransferCount", "WriteTransferCount", "OtherTransferCount")]


class ExtendedLimitInformation(ctypes.Structure):
    _fields_ = [
        ("BasicLimitInformation", BasicLimitInformation),
        ("IoInfo", IoCounters),
        ("ProcessMemoryLimit", ctypes.c_size_t),
        ("JobMemoryLimit", ctypes.c_size_t),
        ("PeakProcessMemoryUsed", ctypes.c_size_t),
        ("PeakJobMemoryUsed", ctypes.c_size_t),
    ]


def open_process(pid):
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    kernel32.OpenProcess.restype = wintypes.HANDLE
    handle = kernel32.OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, False, pid)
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


def terminate_owned_process(handle):
    if not is_running(handle):
        return
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.TerminateProcess.argtypes = [wintypes.HANDLE, wintypes.UINT]
    kernel32.TerminateProcess.restype = wintypes.BOOL
    if not kernel32.TerminateProcess(handle, 1) and is_running(handle):
        raise OSError(ctypes.get_last_error(), "could not terminate a test-owned process")
    kernel32.WaitForSingleObject(handle, 3000)


def launch_suspended_in_job(gui, fake_cli, pid_file, job):
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.CreateProcessW.argtypes = [
        wintypes.LPCWSTR, wintypes.LPWSTR, ctypes.c_void_p, ctypes.c_void_p,
        wintypes.BOOL, wintypes.DWORD, ctypes.c_void_p, wintypes.LPCWSTR,
        ctypes.POINTER(StartupInfo), ctypes.POINTER(ProcessInformation)]
    kernel32.CreateProcessW.restype = wintypes.BOOL
    kernel32.AssignProcessToJobObject.argtypes = [wintypes.HANDLE, wintypes.HANDLE]
    kernel32.AssignProcessToJobObject.restype = wintypes.BOOL
    kernel32.ResumeThread.argtypes = [wintypes.HANDLE]
    kernel32.ResumeThread.restype = wintypes.DWORD
    startup = StartupInfo()
    startup.cb = ctypes.sizeof(startup)
    process = ProcessInformation()
    command = ctypes.create_unicode_buffer(subprocess.list2cmdline(
        [gui, "--self-test-cli-orphan", fake_cli, pid_file]))
    if not kernel32.CreateProcessW(gui, command, None, None, False,
                                   CREATE_SUSPENDED | CREATE_NO_WINDOW,
                                   None, os.path.dirname(gui),
                                   ctypes.byref(startup), ctypes.byref(process)):
        raise OSError(ctypes.get_last_error(), "CreateProcessW failed for suspended GUI fixture")
    try:
        if not kernel32.AssignProcessToJobObject(job, process.hProcess):
            raise OSError(ctypes.get_last_error(), "could not place GUI in outer Job Object")
        if kernel32.ResumeThread(process.hThread) == 0xFFFFFFFF:
            raise OSError(ctypes.get_last_error(), "ResumeThread failed for GUI fixture")
        return process
    except Exception:
        kernel32.TerminateProcess(process.hProcess, 1)
        kernel32.WaitForSingleObject(process.hProcess, 3000)
        kernel32.CloseHandle(process.hThread)
        kernel32.CloseHandle(process.hProcess)
        raise


def main():
    if os.name != "nt" or len(sys.argv) != 3:
        return 2
    gui, fake_cli = sys.argv[1:]
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.CreateJobObjectW.argtypes = [ctypes.c_void_p, wintypes.LPCWSTR]
    kernel32.CreateJobObjectW.restype = wintypes.HANDLE
    kernel32.SetInformationJobObject.argtypes = [
        wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.DWORD]
    kernel32.SetInformationJobObject.restype = wintypes.BOOL
    kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
    kernel32.CloseHandle.restype = wintypes.BOOL
    kernel32.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
    kernel32.WaitForSingleObject.restype = wintypes.DWORD
    job = kernel32.CreateJobObjectW(None, None)
    if not job:
        raise OSError(ctypes.get_last_error(), "CreateJobObjectW failed for outer fixture")
    process = None
    tracked = []
    try:
        limits = ExtendedLimitInformation()
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
        if not kernel32.SetInformationJobObject(
                job, JOB_OBJECT_EXTENDED_LIMIT_INFORMATION,
                ctypes.byref(limits), ctypes.sizeof(limits)):
            raise OSError(ctypes.get_last_error(), "could not configure outer Job Object")
        with tempfile.TemporaryDirectory(prefix="pepepow-nested-job-") as directory:
            pid_file = os.path.join(directory, "fake-cli.pid")
            process = launch_suspended_in_job(gui, fake_cli, pid_file, job)
            deadline = time.monotonic() + 8.0
            # The grandchild publishes its PID before the fake CLI publishes its
            # own. Wait for both files so the startup assertion cannot race the
            # second write on a loaded Windows runner.
            while time.monotonic() < deadline and not (
                    os.path.exists(pid_file) and
                    os.path.exists(pid_file + ".grandchild")):
                if kernel32.WaitForSingleObject(process.hProcess, 0) == WAIT_OBJECT_0:
                    raise RuntimeError("GUI exited before nested-job process tree started")
                time.sleep(0.05)
            if not os.path.exists(pid_file) or not os.path.exists(pid_file + ".grandchild"):
                raise RuntimeError("nested Job Object did not allow the contained CLI process tree")
            for path in (pid_file, pid_file + ".grandchild"):
                deadline = time.monotonic() + 1.0
                while time.monotonic() < deadline:
                    try:
                        with open(path, "r", encoding="ascii") as stream:
                            pid = int(stream.read().strip())
                        if pid > 0:
                            tracked.append((pid, open_process(pid)))
                            break
                    except (OSError, ValueError):
                        time.sleep(0.02)
                if len(tracked) < (1 if path == pid_file else 2):
                    raise RuntimeError("nested-job fixture PID file was incomplete")

            # Closing the outer kill-on-close job terminates the GUI. Its non-inherited
            # inner job handle must then clean up both CLI descendants.
            if not kernel32.CloseHandle(job):
                raise OSError(ctypes.get_last_error(), "could not close outer Job Object")
            job = None
            deadline = time.monotonic() + 5.0
            while time.monotonic() < deadline:
                gui_running = kernel32.WaitForSingleObject(process.hProcess, 0) == WAIT_TIMEOUT
                children_running = any(is_running(handle) for _, handle in tracked)
                if not gui_running and not children_running:
                    print("nested Job Object containment cleaned the GUI and fake process tree")
                    return 0
                time.sleep(0.05)
            remaining = [pid for pid, handle in tracked if is_running(handle)]
            raise RuntimeError(f"processes survived outer-job close: {remaining}")
    finally:
        if job:
            kernel32.CloseHandle(job)
        if process:
            if kernel32.WaitForSingleObject(process.hProcess, 0) == WAIT_TIMEOUT:
                terminate_owned_process(process.hProcess)
            kernel32.CloseHandle(process.hThread)
            kernel32.CloseHandle(process.hProcess)
        for _, handle in tracked:
            if is_running(handle):
                terminate_owned_process(handle)
            kernel32.CloseHandle(handle)


if __name__ == "__main__":
    raise SystemExit(main())
