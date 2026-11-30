"""Parent-side process interface for the GPU-free persistent-engine prototype."""

from __future__ import annotations

from collections import deque
from dataclasses import dataclass
import os
from pathlib import Path
import queue
import subprocess
import sys
import threading
import time
from typing import Any, Callable
import uuid

from .protocol import ProtocolError, encode_frame, read_frame

_UINT32_SPACE = 1 << 32
_MAX_TEXT_BYTES = 256


class EngineError(RuntimeError):
    pass


class BackpressureError(EngineError):
    pass


@dataclass(frozen=True)
class WorkSnapshot:
    job_id: str
    connection_generation: int
    job_generation: int
    header80: bytes
    target32: bytes

    def __post_init__(self) -> None:
        if not isinstance(self.job_id, str) or not self.job_id or len(self.job_id.encode("utf-8")) > _MAX_TEXT_BYTES:
            raise ValueError("job_id must be non-empty and bounded")
        if self.connection_generation < 0 or self.job_generation < 0:
            raise ValueError("work generations must be nonnegative")
        header = bytes(self.header80)
        target = bytes(self.target32)
        if len(header) != 80 or len(target) != 32:
            raise ValueError("work snapshot requires an 80-byte header and 32-byte target")
        object.__setattr__(self, "header80", header)
        object.__setattr__(self, "target32", target)


@dataclass(frozen=True)
class SearchTicket:
    engine_instance_id: str
    request_id: int
    work: WorkSnapshot
    nonce_start: int
    nonce_count: int


def validate_nonce_range(nonce_start: int, nonce_count: int) -> None:
    if not isinstance(nonce_start, int) or not isinstance(nonce_count, int):
        raise ValueError("nonce range must use integers")
    if nonce_start < 0 or nonce_start >= _UINT32_SPACE:
        raise ValueError("nonce_start is outside uint32")
    if nonce_count <= 0 or nonce_count > _UINT32_SPACE - nonce_start:
        raise ValueError("nonce range is empty or wraps uint32")


@dataclass(frozen=True)
class CandidateRecheck:
    digest_matches: bool
    meets_target: bool
    cpu_digest: bytes

    @property
    def admitted(self) -> bool:
        return self.digest_matches and self.meets_target


def recheck_full_digest(
    work: WorkSnapshot,
    nonce: int,
    nonce_start: int,
    nonce_count: int,
    reported_digest: bytes,
    cpu_digest: Callable[[bytes, int], bytes],
    meets_target: Callable[[bytes, bytes], bool],
) -> CandidateRecheck:
    """Require complete 32-byte CPU digest and target checks before admission."""
    validate_nonce_range(nonce_start, nonce_count)
    if nonce < nonce_start or nonce - nonce_start >= nonce_count:
        raise ValueError("candidate nonce is outside the dispatched range")
    validate_nonce_range(nonce, 1)
    reported = bytes(reported_digest)
    if len(reported) != 32:
        raise ValueError("candidate must carry a full 32-byte digest")
    computed = bytes(cpu_digest(work.header80, nonce))
    if len(computed) != 32:
        raise ValueError("CPU verifier must return the full 32-byte digest")
    return CandidateRecheck(
        digest_matches=(computed == reported),
        meets_target=bool(meets_target(computed, work.target32)),
        cpu_digest=computed,
    )


class PersistentMockEngine:
    """One-child, one-in-flight process boundary; no CUDA code is loaded."""

    def __init__(self, startup_timeout: float = 3.0) -> None:
        self.engine_instance_id = str(uuid.uuid4())
        self._next_request_id = 1
        self._in_flight: SearchTicket | None = None
        self._events: queue.Queue[tuple[str, Any]] = queue.Queue(maxsize=16)
        self._stderr_tail: deque[str] = deque(maxlen=32)
        self._write_lock = threading.Lock()
        child = Path(__file__).with_name("mock_child.py")
        self._process = subprocess.Popen(
            [sys.executable, "-u", os.fspath(child)],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            bufsize=0,
        )
        assert self._process.stdin and self._process.stdout and self._process.stderr
        self._stdout_thread = threading.Thread(target=self._read_stdout, daemon=True)
        self._stderr_thread = threading.Thread(target=self._read_stderr, daemon=True)
        self._stdout_thread.start()
        self._stderr_thread.start()
        try:
            ready = self._take_event(startup_timeout)
        except Exception:
            self.close()
            raise
        if ready.get("type") != "ready":
            self.close()
            raise EngineError("mock engine did not send a ready frame")

    @property
    def stderr_tail(self) -> tuple[str, ...]:
        return tuple(self._stderr_tail)

    @property
    def child_pid(self) -> int:
        return self._process.pid

    def _read_stdout(self) -> None:
        assert self._process.stdout
        try:
            while True:
                message = read_frame(self._process.stdout)
                if message is None:
                    self._events.put(("eof", None))
                    return
                self._events.put(("frame", message))
        except (OSError, ProtocolError) as exc:
            self._events.put(("error", exc))

    def _read_stderr(self) -> None:
        assert self._process.stderr
        for raw in iter(self._process.stderr.readline, b""):
            self._stderr_tail.append(raw[:2048].decode("utf-8", errors="replace").rstrip())

    def _take_event(self, timeout: float) -> dict[str, Any]:
        try:
            kind, value = self._events.get(timeout=timeout)
        except queue.Empty as exc:
            raise TimeoutError("timed out waiting for mock-engine frame") from exc
        if kind == "error":
            raise EngineError(f"mock-engine protocol error: {value}") from value
        if kind == "eof":
            raise EngineError("mock engine closed stdout")
        return value

    def _send(self, message: dict[str, Any]) -> None:
        if self._process.poll() is not None:
            raise EngineError("mock engine process is not running")
        assert self._process.stdin
        frame = encode_frame({"protocol_version": 1, **message})
        with self._write_lock:
            self._process.stdin.write(frame)
            self._process.stdin.flush()

    def start_search(
        self,
        work: WorkSnapshot,
        nonce_start: int,
        nonce_count: int,
        *,
        mock_duration_ms: int = 500,
    ) -> SearchTicket:
        validate_nonce_range(nonce_start, nonce_count)
        if mock_duration_ms < 0 or mock_duration_ms > 10_000:
            raise ValueError("mock duration outside 0..10000 ms")
        if self._in_flight is not None:
            raise BackpressureError("one search request is already in flight")
        ticket = SearchTicket(
            self.engine_instance_id, self._next_request_id, work, nonce_start, nonce_count
        )
        self._next_request_id += 1
        self._in_flight = ticket
        try:
            self._send({
                "type": "search",
                "engine_instance_id": ticket.engine_instance_id,
                "request_id": ticket.request_id,
                "connection_generation": work.connection_generation,
                "job_generation": work.job_generation,
                "job_id": work.job_id,
                "header80_hex": work.header80.hex(),
                "target32_hex": work.target32.hex(),
                "nonce_start": nonce_start,
                "nonce_count": nonce_count,
                "mock_duration_ms": mock_duration_ms,
            })
        except Exception:
            self._in_flight = None
            raise
        return ticket

    def cancel(self, ticket: SearchTicket) -> None:
        if self._in_flight != ticket:
            raise EngineError("cancel does not identify the in-flight request")
        self._send({
            "type": "cancel",
            "engine_instance_id": ticket.engine_instance_id,
            "request_id": ticket.request_id,
        })

    def wait_result(
        self,
        ticket: SearchTicket,
        timeout: float,
        *,
        current_connection_generation: int,
        current_job_generation: int,
    ) -> dict[str, Any]:
        if self._in_flight != ticket:
            raise EngineError("result does not identify the in-flight request")
        deadline = time.monotonic() + timeout
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise TimeoutError("timed out waiting for search result")
            message = self._take_event(remaining)
            if message.get("engine_instance_id") != ticket.engine_instance_id:
                raise EngineError("response engine instance does not match")
            if message.get("request_id") != ticket.request_id:
                raise EngineError("response request correlation does not match")
            if message.get("type") == "cancel_ack":
                continue
            if message.get("type") == "protocol_error":
                self._in_flight = None
                raise EngineError(f"mock engine rejected the request: {message.get('code', 'unknown')}")
            if message.get("type") != "search_result":
                raise EngineError("unexpected response type for in-flight search")
            if (
                message.get("connection_generation") != ticket.work.connection_generation
                or message.get("job_generation") != ticket.work.job_generation
                or message.get("job_id") != ticket.work.job_id
            ):
                raise EngineError("response work snapshot correlation does not match")
            self._in_flight = None
            generation_is_current = (
                message.get("connection_generation") == current_connection_generation
                and message.get("job_generation") == current_job_generation
            )
            if not generation_is_current:
                message["stale"] = True
                message["candidates"] = []
            else:
                message["stale"] = False
            return message

    def close(self, timeout: float = 1.0) -> None:
        if self._process.poll() is None:
            try:
                if self._in_flight is not None:
                    self.cancel(self._in_flight)
                self._send({"type": "shutdown"})
                self._process.wait(timeout=timeout)
            except (OSError, EngineError, subprocess.TimeoutExpired):
                self._process.terminate()
                try:
                    self._process.wait(timeout=timeout)
                except subprocess.TimeoutExpired:
                    self._process.kill()
                    self._process.wait()
        for pipe in (self._process.stdin, self._process.stdout, self._process.stderr):
            if pipe:
                pipe.close()
        self._stdout_thread.join(timeout=timeout)
        self._stderr_thread.join(timeout=timeout)
        self._in_flight = None

    def kill_for_test(self) -> None:
        """Deterministic child-death injection used only by contract tests."""
        self._process.kill()
        self._process.wait(timeout=2)


class RestartBudget:
    """Bounded, explicit restart counter used by the prototype supervisor tests."""

    def __init__(self, max_restarts: int) -> None:
        if max_restarts < 0:
            raise ValueError("max_restarts must be nonnegative")
        self.max_restarts = max_restarts
        self.restarts = 0

    def consume(self) -> None:
        if self.restarts >= self.max_restarts:
            raise EngineError("mock engine restart limit reached")
        self.restarts += 1


class MockEngineSupervisor:
    """Small explicit supervisor demonstrating an opt-in bounded restart policy."""

    def __init__(self, max_restarts: int) -> None:
        self._budget = RestartBudget(max_restarts)
        self.engine: PersistentMockEngine | None = None

    def start(self) -> PersistentMockEngine:
        if self.engine is not None:
            raise EngineError("mock engine supervisor already started")
        self.engine = PersistentMockEngine()
        return self.engine

    def restart_after_exit(self) -> PersistentMockEngine:
        if self.engine is None or self.engine._process.poll() is None:
            raise EngineError("restart requires an exited mock child")
        self.engine.close()
        self._budget.consume()
        self.engine = PersistentMockEngine()
        return self.engine

    def close(self) -> None:
        if self.engine is not None:
            self.engine.close()
            self.engine = None
