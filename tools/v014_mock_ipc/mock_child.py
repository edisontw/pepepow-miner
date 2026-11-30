"""Mock persistent child: the command reader stays live during a search."""

from __future__ import annotations

import queue
import sys
import threading
import time
from typing import Any

from protocol import ProtocolError, read_frame, write_frame

_UINT32_SPACE = 1 << 32
_UINT64_MAX = (1 << 64) - 1
_MAX_TEXT_BYTES = 256


def _bounded_int(value: Any, name: str, minimum: int, maximum: int) -> int:
    if isinstance(value, bool) or not isinstance(value, int) or not minimum <= value <= maximum:
        raise ValueError(f"{name} is outside its permitted integer range")
    return value


def main() -> int:
    commands: queue.Queue[tuple[str, Any]] = queue.Queue(maxsize=8)
    active_cancel: threading.Event | None = None
    active_request: tuple[str, int] | None = None
    search_thread: threading.Thread | None = None
    bound_engine_instance_id: str | None = None
    last_request_id = 0

    def send(message: dict[str, Any]) -> None:
        write_frame(sys.stdout.buffer, {"protocol_version": 1, **message})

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

        if kind == "search_finished":
            request_key, response = value
            if active_request == request_key:
                active_cancel = None
                active_request = None
                search_thread = None
                send(response)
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
                engine_id = message.get("engine_instance_id")
                if not isinstance(engine_id, str) or not engine_id or len(engine_id.encode("utf-8")) > _MAX_TEXT_BYTES:
                    raise ValueError("engine instance ID is invalid")
                request_id = _bounded_int(message.get("request_id"), "request ID", 1, _UINT64_MAX)
                connection_generation = _bounded_int(message.get("connection_generation"), "connection generation", 0, _UINT64_MAX)
                job_generation = _bounded_int(message.get("job_generation"), "job generation", 0, _UINT64_MAX)
                nonce_start = _bounded_int(message.get("nonce_start"), "nonce_start", 0, _UINT32_SPACE - 1)
                nonce_count = _bounded_int(message.get("nonce_count"), "nonce_count", 1, _UINT32_SPACE - nonce_start)
                duration = _bounded_int(message.get("mock_duration_ms"), "mock duration", 0, 10_000)
                job_id = message.get("job_id")
                if not isinstance(job_id, str) or not job_id or len(job_id.encode("utf-8")) > _MAX_TEXT_BYTES:
                    raise ValueError("job ID is invalid")
                if bound_engine_instance_id not in (None, engine_id):
                    raise ValueError("engine instance ID changed within child lifetime")
                if request_id <= last_request_id:
                    raise ValueError("duplicate or out-of-order request ID")
                header = bytes.fromhex(message.get("header80_hex", ""))
                target = bytes.fromhex(message.get("target32_hex", ""))
                if len(header) != 80 or len(target) != 32:
                    raise ValueError("invalid immutable work snapshot")
            except (UnicodeError, TypeError, ValueError) as exc:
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
            request_key = (engine_id, request_id)
            active_request = request_key

            def search(
                engine: str = engine_id,
                request: int = request_id,
                connection: int = connection_generation,
                generation: int = job_generation,
                job: str = job_id,
                start: int = nonce_start,
                duration_ms: int = duration,
                cancelled: threading.Event = cancel_event,
                key: tuple[str, int] = request_key,
            ) -> None:
                deadline = time.monotonic() + duration_ms / 1000.0
                while time.monotonic() < deadline:
                    if cancelled.wait(0.005):
                        break
                status = "cancelled" if cancelled.is_set() else "complete"
                candidates = [] if status == "cancelled" else [{
                    "nonce": start,
                    "digest_hex": "11" * 32,
                }]
                response = {
                    "protocol_version": 1,
                    "type": "search_result",
                    "engine_instance_id": engine,
                    "request_id": request,
                    "connection_generation": connection,
                    "job_generation": generation,
                    "job_id": job,
                    "status": status,
                    "candidates": candidates,
                }
                commands.put(("search_finished", (key, response)))

            search_thread = threading.Thread(target=search, daemon=True)
            search_thread.start()

        elif operation == "cancel":
            engine_id = message.get("engine_instance_id")
            request_id = message.get("request_id")
            if (
                isinstance(engine_id, str)
                and not isinstance(request_id, bool)
                and isinstance(request_id, int)
                and active_request == (engine_id, request_id)
                and active_cancel is not None
            ):
                active_cancel.set()
                send({
                    "type": "cancel_ack",
                    "engine_instance_id": engine_id,
                    "request_id": request_id,
                })
            elif not isinstance(engine_id, str) or isinstance(request_id, bool) or not isinstance(request_id, int):
                send({
                    "type": "protocol_error",
                    "engine_instance_id": engine_id,
                    "request_id": request_id,
                    "code": "invalid_cancel",
                })

        elif operation == "diagnostic_flood_test":
            count = _bounded_int(message.get("count"), "diagnostic count", 1, 200)
            width = _bounded_int(message.get("width"), "diagnostic width", 1, 8192)
            for index in range(count):
                sys.stderr.write(f"mock-engine: flood {index} " + ("x" * width) + "\n")
            sys.stderr.flush()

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
