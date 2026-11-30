"""Mock persistent child: its command reader stays live during a search."""

from __future__ import annotations

import queue
import sys
import threading
import time
from typing import Any

from protocol import ProtocolError, encode_frame, read_frame


def main() -> int:
    commands: queue.Queue[tuple[str, Any]] = queue.Queue(maxsize=8)
    output_lock = threading.Lock()
    active_cancel: threading.Event | None = None
    active_request: tuple[str, int] | None = None
    search_thread: threading.Thread | None = None
    bound_engine_instance_id: str | None = None
    last_request_id = 0

    def send(message: dict[str, Any]) -> None:
        with output_lock:
            sys.stdout.buffer.write(encode_frame({"protocol_version": 1, **message}))
            sys.stdout.buffer.flush()

    def reader() -> None:
        try:
            while True:
                message = read_frame(sys.stdin.buffer)
                if message is None:
                    commands.put(("eof", None))
                    return
                commands.put(("frame", message))
        except (OSError, ProtocolError) as exc:
            commands.put(("fatal", exc))

    sys.stderr.write("mock-engine: diagnostic channel ready\n")
    sys.stderr.flush()
    send({"type": "ready"})
    reader_thread = threading.Thread(target=reader, daemon=True)
    reader_thread.start()
    running = True
    while running:
        try:
            kind, value = commands.get(timeout=0.02)
        except queue.Empty:
            continue
        if kind == "fatal":
            sys.stderr.write(f"mock-engine: protocol error: {value}\n")
            sys.stderr.flush()
            if active_cancel:
                active_cancel.set()
            return 2
        if kind == "eof":
            if active_cancel:
                active_cancel.set()
            break
        if kind == "search_done":
            if active_request == value:
                active_cancel = None
                active_request = None
                search_thread = None
            continue
        message = value
        operation = message.get("type")
        if operation == "search":
            if active_request is not None:
                send({
                    "type": "protocol_error",
                    "engine_instance_id": message.get("engine_instance_id"),
                    "request_id": message.get("request_id"),
                    "code": "busy",
                })
                continue
            try:
                engine_id = str(message["engine_instance_id"])
                raw_request_id = message["request_id"]
                if isinstance(raw_request_id, bool) or not isinstance(raw_request_id, int):
                    raise ValueError("request ID must be an integer")
                request_id = raw_request_id
                start = int(message["nonce_start"])
                count = int(message["nonce_count"])
                duration = int(message["mock_duration_ms"])
                if not engine_id or len(engine_id.encode("utf-8")) > 256:
                    raise ValueError("engine instance ID is invalid")
                if request_id <= 0 or request_id > ((1 << 64) - 1):
                    raise ValueError("request ID is outside uint64")
                if bound_engine_instance_id not in (None, engine_id):
                    raise ValueError("engine instance ID changed within child lifetime")
                if not (0 <= start < (1 << 32) and 0 < count <= (1 << 32) - start):
                    raise ValueError("invalid nonce range")
                if duration < 0 or duration > 10_000:
                    raise ValueError("invalid mock duration")
                if request_id <= last_request_id:
                    raise ValueError("duplicate or out-of-order request ID")
                if len(bytes.fromhex(message["header80_hex"])) != 80:
                    raise ValueError("invalid header snapshot")
                if len(bytes.fromhex(message["target32_hex"])) != 32:
                    raise ValueError("invalid target snapshot")
            except (KeyError, TypeError, ValueError) as exc:
                send({
                    "type": "protocol_error",
                    "engine_instance_id": message.get("engine_instance_id"),
                    "request_id": message.get("request_id"),
                    "code": "invalid_request",
                })
                sys.stderr.write(f"mock-engine: invalid request: {exc}\n")
                sys.stderr.flush()
                continue
            bound_engine_instance_id = engine_id
            last_request_id = request_id
            cancel_event = threading.Event()
            active_cancel = cancel_event
            active_request = (engine_id, request_id)
            connection_generation = int(message["connection_generation"])
            job_generation = int(message["job_generation"])
            job_id = str(message["job_id"])

            def search() -> None:
                deadline = time.monotonic() + duration / 1000.0
                while time.monotonic() < deadline:
                    if cancel_event.wait(0.005):
                        break
                status = "cancelled" if cancel_event.is_set() else "complete"
                candidates = [] if status == "cancelled" else [{
                    "nonce": start,
                    "digest_hex": "11" * 32,
                }]
                commands.put(("search_done", (engine_id, request_id)))
                send({
                    "type": "search_result",
                    "engine_instance_id": engine_id,
                    "request_id": request_id,
                    "connection_generation": connection_generation,
                    "job_generation": job_generation,
                    "job_id": job_id,
                    "status": status,
                    "candidates": candidates,
                })

            search_thread = threading.Thread(target=search, daemon=True)
            search_thread.start()
        elif operation == "cancel":
            request_key = (str(message.get("engine_instance_id")), int(message.get("request_id", -1)))
            if active_request == request_key and active_cancel is not None:
                active_cancel.set()
                send({
                    "type": "cancel_ack",
                    "engine_instance_id": request_key[0],
                    "request_id": request_key[1],
                })
        elif operation == "shutdown":
            if active_cancel:
                active_cancel.set()
            running = False
        else:
            send({
                "type": "protocol_error",
                "engine_instance_id": message.get("engine_instance_id"),
                "request_id": message.get("request_id"),
                "code": "unknown_operation",
            })

    if active_cancel:
        active_cancel.set()
    if search_thread:
        search_thread.join(timeout=0.5)
    reader_thread.join(timeout=0.5)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
