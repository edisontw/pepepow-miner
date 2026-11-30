"""Parent-side process interface for the GPU-free persistent-engine prototype."""

from __future__ import annotations

from collections import deque
from dataclasses import dataclass
import os
from pathlib import Path
import queue
import re
import subprocess
import sys
import threading
import time
from typing import Any, Callable
import uuid

from .protocol import ProtocolError, read_frame, write_frame

_UINT32_SPACE = 1 << 32
_UINT64_MAX = (1 << 64) - 1
_MAX_TEXT_BYTES = 256
_MAX_STDERR_LINE_BYTES = 2048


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
        byte_buffers = (bytes, bytearray, memoryview)
        if not isinstance(self.header80, byte_buffers) or not isinstance(self.target32, byte_buffers):
            raise ValueError("work snapshot header and target must be byte buffers")
        if (
            not isinstance(self.job_id, str)
            or not self.job_id
            or len(self.job_id.encode("utf-8")) > _MAX_TEXT_BYTES
        ):
            raise ValueError("job_id must be non-empty and bounded")
        for name, value in (
            ("connection_generation", self.connection_generation),
            ("job_generation", self.job_generation),
        ):
            if isinstance(value, bool) or not isinstance(value, int) or not 0 <= value <= _UINT64_MAX:
                raise ValueError(f"{name} must be a bounded nonnegative integer")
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
    if (
        isinstance(nonce_start, bool)
        or not isinstance(nonce_start, int)
        or isinstance(nonce_count, bool)
        or not isinstance(nonce_count, int)
    ):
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
    if isinstance(nonce, bool) or not isinstance(nonce, int):
        raise ValueError("candidate nonce must be an integer")
    if nonce < nonce_start or nonce - nonce_start >= nonce_count:
        raise ValueError("candidate nonce is outside the dispatched range")
    validate_nonce_range(nonce, 1)
    if not isinstance(reported_digest, (bytes, bytearray, memoryview)):
        raise TypeError("reported digest must be a byte buffer")
    reported = bytes(reported_digest)
    if len(reported) != 32:
        raise ValueError("candidate must carry a full 32-byte digest")
    cpu_result = cpu_digest(work.header80, nonce)
    if not isinstance(cpu_result, (bytes, bytearray, memoryview)):
        raise TypeError("CPU verifier must return a byte buffer")
    computed = bytes(cpu_result)
    if len(computed) != 32:
        raise ValueError("CPU verifier must return the full 32-byte digest")
    target_result = meets_target(computed, work.target32)
    if not isinstance(target_result, bool):
        raise TypeError("target predicate must return bool")
    target_match = target_result
    return CandidateRecheck(
        digest_matches=(computed == reported),
        meets_target=target_match,
        cpu_digest=computed,
    )


class PersistentMockEngine:
    """One-child, one-in-flight process boundary; no CUDA code is loaded."""

    def __init__(self, startup_timeout: float = 3.0) -> None:
        self.engine_instance_id = str(uuid.uuid4())
        self._next_request_id = 1
        self._in_flight: SearchTicket | None = None
        self._cancel_requested: SearchTicket | None = None
        self._events: queue.Queue[tuple[str, Any]] = queue.Queue(maxsize=16)
        self._stderr_tail: deque[str] = deque(maxlen=32)
        self._stderr_lock = threading.Lock()
        self._write_lock = threading.Lock()
        self._late_responses_discarded = 0
        self._failed_reason: str | None = None
        self._closed = False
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
        with self._stderr_lock:
            return tuple(self._stderr_tail)

    @property
    def late_responses_discarded(self) -> int:
        return self._late_responses_discarded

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
        except (OSError, ValueError) as exc:
            self._events.put(("error", exc))

    def _append_stderr_line(self, line: bytearray, truncated: bool) -> None:
        raw = bytes(line)
        if truncated:
            suffix = b"...[truncated]"
            raw = raw[:_MAX_STDERR_LINE_BYTES - len(suffix)] + suffix
        text = raw.decode("utf-8", errors="replace").rstrip()
        with self._stderr_lock:
            self._stderr_tail.append(text)

    def _read_stderr(self) -> None:
        assert self._process.stderr
        line = bytearray()
        truncated = False
        while True:
            try:
                chunk = self._process.stderr.read(1024)
            except (OSError, ValueError):
                break
            if not chunk:
                break
            for byte in chunk:
                if byte == 10:
                    self._append_stderr_line(line, truncated)
                    line.clear()
                    truncated = False
                elif len(line) < _MAX_STDERR_LINE_BYTES:
                    line.append(byte)
                else:
                    truncated = True
        if line or truncated:
            self._append_stderr_line(line, truncated)

    def _take_event(self, timeout: float) -> dict[str, Any]:
        try:
            kind, value = self._events.get(timeout=timeout)
        except queue.Empty as exc:
            raise TimeoutError("timed out waiting for mock-engine frame") from exc
        if kind == "error":
            raise EngineError(f"mock-engine protocol error: {value}") from value
        if kind == "eof":
            raise EngineError("mock engine closed stdout")
        if not isinstance(value, dict):
            raise EngineError("mock engine event is not a JSON object")
        return value

    def _send(self, message: dict[str, Any]) -> None:
        if self._closed:
            raise EngineError("mock engine is closed")
        if self._process.poll() is not None:
            raise EngineError("mock engine process is not running")
        assert self._process.stdin
        frame = {"protocol_version": 1, **message}
        with self._write_lock:
            write_frame(self._process.stdin, frame)

    def start_search(
        self,
        work: WorkSnapshot,
        nonce_start: int,
        nonce_count: int,
        *,
        mock_duration_ms: int = 500,
    ) -> SearchTicket:
        if not isinstance(work, WorkSnapshot):
            raise TypeError("work must be an immutable WorkSnapshot")
        if self._failed_reason is not None:
            raise EngineError(f"mock engine is failed: {self._failed_reason}")
        if self._closed:
            raise EngineError("mock engine is closed")
        validate_nonce_range(nonce_start, nonce_count)
        if (
            isinstance(mock_duration_ms, bool)
            or not isinstance(mock_duration_ms, int)
            or mock_duration_ms < 0
            or mock_duration_ms > 10_000
        ):
            raise ValueError("mock duration outside 0..10000 ms")
        if self._in_flight is not None:
            raise BackpressureError("one search request is already in flight")
        if self._next_request_id > _UINT64_MAX:
            raise EngineError("mock engine request ID space exhausted")
        ticket = SearchTicket(
            self.engine_instance_id, self._next_request_id, work, nonce_start, nonce_count
        )
        self._next_request_id += 1
        self._in_flight = ticket
        self._cancel_requested = None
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
        if self._cancel_requested == ticket:
            raise EngineError("cancellation was already requested for this search")
        self._send({
            "type": "cancel",
            "engine_instance_id": ticket.engine_instance_id,
            "request_id": ticket.request_id,
        })
        self._cancel_requested = ticket

    def _fail(self, reason: str, cause: Exception | None = None) -> EngineError:
        self._failed_reason = reason
        error = EngineError(reason)
        if cause is not None:
            error.__cause__ = cause
        return error

    def _validate_result(self, message: dict[str, Any], ticket: SearchTicket) -> None:
        if message.get("protocol_version") != 1:
            raise self._fail("mock engine response has an unsupported protocol version")
        if message.get("type") != "search_result":
            raise self._fail("unexpected response type for in-flight search")
        for key, expected in (
            ("connection_generation", ticket.work.connection_generation),
            ("job_generation", ticket.work.job_generation),
        ):
            value = message.get(key)
            if isinstance(value, bool) or not isinstance(value, int) or value != expected:
                raise self._fail(f"response {key} does not match")
        if message.get("job_id") != ticket.work.job_id:
            raise self._fail("response job ID does not match")
        status = message.get("status")
        candidates = message.get("candidates")
        if status not in ("complete", "cancelled") or not isinstance(candidates, list):
            raise self._fail("search result status or candidate list is malformed")
        if len(candidates) > ticket.nonce_count:
            raise self._fail("search result contains more candidates than requested nonces")
        if status == "cancelled" and candidates:
            raise self._fail("cancelled search result contains candidates")
        for candidate in candidates:
            if not isinstance(candidate, dict):
                raise self._fail("search result candidate is malformed")
            nonce = candidate.get("nonce")
            digest_hex = candidate.get("digest_hex")
            if (
                isinstance(nonce, bool)
                or not isinstance(nonce, int)
                or nonce < ticket.nonce_start
                or nonce - ticket.nonce_start >= ticket.nonce_count
                or not isinstance(digest_hex, str)
                or re.fullmatch(r"[0-9a-fA-F]{64}", digest_hex) is None
            ):
                raise self._fail("search result candidate is outside the request contract")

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
            try:
                message = self._take_event(remaining)
            except EngineError as exc:
                self._failed_reason = str(exc)
                raise

            if message.get("engine_instance_id") != ticket.engine_instance_id:
                raise self._fail("response engine instance does not match")
            request_id = message.get("request_id")
            if isinstance(request_id, bool) or not isinstance(request_id, int):
                raise self._fail("response request ID is malformed")
            if request_id < ticket.request_id:
                self._late_responses_discarded = min(
                    _UINT64_MAX, self._late_responses_discarded + 1
                )
                continue
            if request_id > ticket.request_id:
                raise self._fail("response request correlation does not match")
            if message.get("type") == "cancel_ack":
                continue
            if message.get("type") == "protocol_error":
                self._in_flight = None
                self._cancel_requested = None
                raise self._fail(f"mock engine rejected the request: {message.get('code', 'unknown')}")
            self._validate_result(message, ticket)
            self._in_flight = None
            self._cancel_requested = None
            generation_is_current = (
                message["connection_generation"] == current_connection_generation
                and message["job_generation"] == current_job_generation
            )
            if not generation_is_current:
                message["stale"] = True
                message["candidates"] = []
            else:
                message["stale"] = False
            return message

    def close(self, timeout: float = 1.0) -> None:
        if self._closed:
            return
        try:
            if self._process.poll() is None:
                try:
                    if (
                        self._in_flight is not None
                        and self._failed_reason is None
                        and self._cancel_requested != self._in_flight
                    ):
                        self.cancel(self._in_flight)
                    self._send({"type": "shutdown"})
                    # EOF unblocks the child's dedicated command-reader thread;
                    # otherwise it can remain stuck in a pipe read while the
                    # child interpreter shuts down.
                    if self._process.stdin and not self._process.stdin.closed:
                        self._process.stdin.close()
                    self._process.wait(timeout=timeout)
                except (OSError, EngineError, ProtocolError, subprocess.TimeoutExpired):
                    self._process.terminate()
                    try:
                        self._process.wait(timeout=timeout)
                    except subprocess.TimeoutExpired:
                        self._process.kill()
                        self._process.wait()
        finally:
            for pipe in (self._process.stdin, self._process.stdout, self._process.stderr):
                if pipe:
                    pipe.close()
            self._stdout_thread.join(timeout=timeout)
            self._stderr_thread.join(timeout=timeout)
            self._in_flight = None
            self._closed = True

    def kill_for_test(self) -> None:
        """Deterministic child-death injection used only by contract tests."""
        self._process.kill()
        self._process.wait(timeout=2)


class RestartBudget:
    """Bounded, explicit restart counter used by the prototype supervisor tests."""

    def __init__(self, max_restarts: int) -> None:
        if isinstance(max_restarts, bool) or not isinstance(max_restarts, int) or max_restarts < 0:
            raise ValueError("max_restarts must be a nonnegative integer")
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
