#!/usr/bin/env python3
"""Exercise GUI status, submit, accepted count, and safe stop with the real CPU CLI."""

import json
import socket
import subprocess
import sys
import threading
import os


LOGIN = "synthetic-public-address"
JOB_ID = "cpu-gui-loopback-job"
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


def serve(listener: socket.socket, submissions: list[dict],
          errors: list[BaseException]) -> None:
    try:
        listener.settimeout(10)
        peer, _ = listener.accept()
        with peer:
            peer.settimeout(10)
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
            params = authorize.get("params")
            if not isinstance(params, list) or not params or params[0] != LOGIN:
                raise AssertionError("CLI authorization login did not match the test fixture")
            send_message(peer, {"id": authorize.get("id"), "result": True, "error": None})
            # Clamp the target so the real CPU CLI finds a candidate quickly.
            send_message(peer, {"id": None, "method": "mining.set_difficulty",
                                "params": [1e-20]})
            send_message(peer, {"id": None, "method": "mining.notify",
                                "params": HEADER_FIELDS})
            submit = read_message(peer)
            if submit.get("method") != "mining.submit":
                raise AssertionError("CPU CLI did not submit a candidate share")
            submit_params = submit.get("params")
            if not isinstance(submit_params, list) or len(submit_params) != 5 or \
                    submit_params[0] != LOGIN or submit_params[1] != JOB_ID:
                raise AssertionError("CPU CLI submit did not match the local fixture")
            submissions.append(submit)
            send_message(peer, {"id": submit.get("id"), "result": True, "error": None})
            trailing_data = bytearray()
            while True:
                chunk = peer.recv(4096)
                if not chunk:
                    break
                trailing_data.extend(chunk)
            if trailing_data:
                raise AssertionError("CLI sent another Stratum request before cooperative stop")
    except BaseException as exc:  # Surface server assertions after the child exits.
        errors.append(exc)
    finally:
        listener.close()


def main() -> int:
    if len(sys.argv) != 3:
        raise SystemExit("usage: test_live_cli_process_loopback.py GUI_EXECUTABLE CPU_MINER_EXECUTABLE")
    gui_executable, miner_executable = sys.argv[1:]
    listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    listener.bind(("127.0.0.1", 0))
    listener.listen(1)
    port = listener.getsockname()[1]
    submissions: list[dict] = []
    server_errors: list[BaseException] = []
    server = threading.Thread(target=serve, args=(listener, submissions, server_errors), daemon=True)
    server.start()

    environment = os.environ.copy()
    result = subprocess.run(
        [gui_executable, "--self-test-cli-share-loopback", miner_executable,
         f"stratum+tcp://127.0.0.1:{port}"],
        capture_output=True, text=True, timeout=12, env=environment,
    )
    server.join(timeout=5)
    if server.is_alive():
        listener.close()
        raise AssertionError("loopback Stratum server did not exit after cooperative stop")
    if server_errors:
        raise server_errors[0]
    if len(submissions) != 1:
        raise AssertionError(f"expected exactly one accepted local submit, got {submissions}")
    if not isinstance(submissions[0].get("params"), list) or \
            submissions[0]["params"][1] != JOB_ID:
        raise AssertionError("submitted share did not match the fixture job")
    if LOGIN in result.stdout or LOGIN in result.stderr:
        raise AssertionError("GUI output exposed the synthetic payout login")
    if result.returncode != 0:
        raise AssertionError(
            f"Qt CLI process loopback failed ({result.returncode})\n"
            f"stdout:\n{result.stdout}\nstderr:\n{result.stderr}"
        )
    print("Qt launched the real CPU CLI; the local fixture received and accepted one submitted candidate.")
    print("The GUI displayed one accepted share and stopped the CLI through its stop-file control.")
    print("Transport was 127.0.0.1 only; no public pool or physical GPU was used.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
