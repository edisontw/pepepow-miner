#!/usr/bin/env python3
"""Exercise the Qt QProcess adapter against the real CPU CLI on loopback only."""

import json
import socket
import subprocess
import sys
import threading
import os


LOGIN = "synthetic-public-address"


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


def serve(listener: socket.socket, errors: list[BaseException]) -> None:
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
            while peer.recv(1):
                pass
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
    server_errors: list[BaseException] = []
    server = threading.Thread(target=serve, args=(listener, server_errors), daemon=True)
    server.start()

    environment = os.environ.copy()
    environment["QT_QPA_PLATFORM"] = "offscreen"
    result = subprocess.run(
        [gui_executable, "--self-test-cli-handshake", miner_executable,
         f"stratum+tcp://127.0.0.1:{port}"],
        capture_output=True, text=True, timeout=12, env=environment,
    )
    server.join(timeout=5)
    if server.is_alive():
        listener.close()
        raise AssertionError("loopback Stratum server did not exit after cooperative stop")
    if server_errors:
        raise server_errors[0]
    if result.returncode != 0:
        raise AssertionError(
            f"Qt CLI process loopback failed ({result.returncode})\n"
            f"stdout:\n{result.stdout}\nstderr:\n{result.stderr}"
        )
    print("Qt process launched the real CPU CLI, consumed sanitized JSONL, and stopped via stop-file.")
    print("Transport was 127.0.0.1 only; no public pool or physical GPU was used.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
