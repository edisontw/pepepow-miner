#!/usr/bin/env python3
"""Require a physical CUDA GUI-to-CLI-to-loopback share, with pinned-Core recheck."""

import json
import os
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import threading


LOGIN = "synthetic-public-address"
JOB_ID = "cuda-gui-loopback-job"
HEADER_FIELDS = [
    JOB_ID,
    "0000000000000000000000000000000000000000000000000000000000000000",
    "01000000",
    "ffffffff",
    [],
    "20000000",
    "1d00ffff",
    "65a0bc00",
    True,
]


def read_message(peer: socket.socket) -> dict:
    data = bytearray()
    while not data.endswith(b"\n"):
        chunk = peer.recv(1)
        if not chunk:
            raise AssertionError("miner closed before completing a Stratum request")
        data.extend(chunk)
    value = json.loads(data)
    if not isinstance(value, dict):
        raise AssertionError("miner sent a non-object Stratum message")
    return value


def send_message(peer: socket.socket, value: dict) -> None:
    peer.sendall(json.dumps(value, separators=(",", ":")).encode("ascii") + b"\n")


def serve_one_share(listener: socket.socket, submissions: list[dict],
                    errors: list[BaseException]) -> None:
    try:
        listener.settimeout(30)
        peer, _ = listener.accept()
        with peer:
            peer.settimeout(30)
            subscribe = read_message(peer)
            if subscribe.get("method") != "mining.subscribe":
                raise AssertionError("CLI did not begin with mining.subscribe")
            send_message(peer, {
                "id": subscribe.get("id"),
                "result": [[
                    ["mining.set_difficulty", "mock"],
                    ["mining.notify", "mock"],
                ], "aabbccdd", 4],
                "error": None,
            })
            authorize = read_message(peer)
            if authorize.get("method") != "mining.authorize":
                raise AssertionError("CLI did not send mining.authorize")
            if authorize.get("params", [None])[0] != LOGIN:
                raise AssertionError("CLI authorization did not use the synthetic fixture")
            send_message(peer, {"id": authorize.get("id"), "result": True, "error": None})
            # This clamps the pool target to all 0xff so a one-nonce CUDA batch
            # deterministically returns a full-digest candidate for CPU recheck.
            send_message(peer, {"id": None, "method": "mining.set_difficulty",
                                "params": [1e-20]})
            send_message(peer, {"id": None, "method": "mining.notify",
                                "params": HEADER_FIELDS})
            submit = read_message(peer)
            if submit.get("method") != "mining.submit":
                raise AssertionError(f"expected one candidate submit, received: {submit}")
            params = submit.get("params")
            if not isinstance(params, list) or len(params) != 5 or params[0] != LOGIN or \
                    params[1] != JOB_ID:
                raise AssertionError(f"submit did not match the authorized GUI fixture: {submit}")
            submissions.append(submit)
            send_message(peer, {"id": submit.get("id"), "result": True, "error": None})
            while peer.recv(1):
                pass
    except BaseException as exc:
        errors.append(exc)
    finally:
        listener.close()


def run_session(command: list[str], timeout: int) -> tuple[subprocess.CompletedProcess[str], dict]:
    listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    listener.bind(("127.0.0.1", 0))
    listener.listen(1)
    port = listener.getsockname()[1]
    endpoint = f"stratum+tcp://127.0.0.1:{port}"
    command.append(endpoint)
    submissions: list[dict] = []
    errors: list[BaseException] = []
    server = threading.Thread(
        target=serve_one_share, args=(listener, submissions, errors), daemon=True,
    )
    server.start()
    environment = os.environ.copy()
    environment["PEPEPOW_GUI_LOGIN"] = LOGIN
    environment["QT_QPA_PLATFORM"] = "offscreen"
    try:
        result = subprocess.run(
            command, capture_output=True, text=True, timeout=timeout, env=environment,
        )
    finally:
        server.join(timeout=5)
        if server.is_alive():
            listener.close()
            server.join(timeout=2)
    if server.is_alive():
        raise AssertionError("loopback Stratum server did not stop after the miner session")
    if errors:
        raise errors[0]
    if result.returncode != 0:
        raise AssertionError(
            f"CUDA loopback process failed ({result.returncode})\n"
            f"stdout:\n{result.stdout}\nstderr:\n{result.stderr}"
        )
    if len(submissions) != 1:
        raise AssertionError(f"expected exactly one accepted mock submit, got {submissions}")
    return result, submissions[0]


def main() -> int:
    if len(sys.argv) != 5:
        raise SystemExit(
            "usage: test_cuda_live_cli_loopback.py GUI_EXE CUDA_CLI_EXE ENGINE_EXE CORE_ORACLE_EXE"
        )
    gui_executable, miner_executable, engine_executable, oracle_executable = sys.argv[1:]
    if os.name == "nt":
        nvidia_smi = shutil.which("nvidia-smi.exe") or r"C:\Windows\System32\nvidia-smi.exe"
        gpu = subprocess.run(
            [nvidia_smi, "--query-gpu=name,driver_version", "--format=csv,noheader"],
            capture_output=True, text=True, timeout=10,
        )
        if gpu.returncode != 0 or "RTX 3060" not in gpu.stdout:
            raise AssertionError(f"physical RTX 3060 is required for this test: {gpu.stdout}\n{gpu.stderr}")
        gpu_details = gpu.stdout.strip()
    else:
        raise AssertionError("this physical CUDA GUI loopback requires the native Windows RTX 3060 host")

    gui_result, gui_submit = run_session(
        [gui_executable, "--self-test-cuda-cli-handshake", miner_executable,
         engine_executable, oracle_executable],
        timeout=50,
    )
    if LOGIN in gui_result.stdout or LOGIN in gui_result.stderr:
        raise AssertionError("GUI process output leaked its synthetic login fixture")
    if gui_submit["params"][4] != "00000000":
        raise AssertionError(f"GUI submitted the wrong CUDA candidate nonce: {gui_submit}")

    cli_result, cli_submit = run_session(
        [
            miner_executable, "--mine", "--login-env", "PEPEPOW_GUI_LOGIN",
            "--extranonce2", "00000000", "--mode", "POOL", "--threads", "1",
            "--responses", "1", "--max-runtime-seconds", "30",
            "--submit-interval-ms", "1000", "--device", "cuda",
            "--cuda-engine", engine_executable, "--cpu-oracle", oracle_executable,
            "--cuda-batch-size", "1", "--endpoint",
        ],
        timeout=40,
    )
    if LOGIN in cli_result.stdout or LOGIN in cli_result.stderr:
        raise AssertionError("CLI output leaked its synthetic login fixture")
    events = [json.loads(line) for line in cli_result.stdout.splitlines()
              if line.startswith("{")]
    candidate = next((item for item in events if item.get("event") == "candidate"), None)
    accepted = next((item for item in events if item.get("event") == "share_accepted"), None)
    summary = next((item for item in events if item.get("event") == "summary"), None)
    if not candidate or candidate.get("device") != "cuda" or \
            candidate.get("cpu_recheck") != "passed":
        raise AssertionError(f"physical CUDA candidate was not CPU-rechecked: {candidate}")
    if len(candidate.get("digest_raw", "")) != 64 or \
            any(ch not in "0123456789abcdefABCDEF" for ch in candidate["digest_raw"]):
        raise AssertionError(f"candidate did not carry a complete 32-byte digest: {candidate}")
    if not accepted or accepted.get("count") != 1 or not summary or \
            summary.get("accepted") != 1 or summary.get("stop_reason") != "response_goal":
        raise AssertionError(f"CUDA loopback did not complete its single accepted response: {events}")
    nonce = int(candidate["nonce"], 16)
    if cli_submit["params"][4].lower() != candidate["nonce"].lower():
        raise AssertionError(f"submitted nonce differs from the CPU-rechecked candidate: {cli_submit}")
    with tempfile.TemporaryDirectory(prefix="pepepow-cuda-gui-recheck-") as temporary:
        output = os.path.join(temporary, "digest.bin")
        recheck = subprocess.run(
            [oracle_executable, "--header-hex", candidate["header_hex"],
             "--nonce-start", str(nonce), "--nonce-count", "1", "--output", output],
            capture_output=True, text=True, timeout=10,
        )
        if recheck.returncode != 0:
            raise AssertionError(f"independent pinned-Core recheck failed: {recheck.stderr}")
        with open(output, "rb") as digest_file:
            transcript = digest_file.read()
        if transcript[:8] != b"PPWDIG1\0" or len(transcript) != 44 or \
                struct.unpack("<I", transcript[8:12])[0] != 1 or \
                transcript[12:].hex() != candidate["digest_raw"].lower():
            raise AssertionError("full CUDA candidate digest did not match an independent Core recheck")

    print(f"PASS: {gpu_details}; Qt GUI launched CUDA CLI and stopped at one accepted response.")
    print(f"PASS: CUDA nonce={candidate['nonce']}; full 32-byte digest={candidate['digest_raw']}")
    print("PASS: CLI CPU recheck and independent pinned-Core digest recheck matched.")
    print("Transport was 127.0.0.1 only; this was not a public-pool acceptance test.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
