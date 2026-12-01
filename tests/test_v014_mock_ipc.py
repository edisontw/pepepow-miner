from __future__ import annotations

from io import BytesIO
from pathlib import Path
import subprocess
import sys
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from tools.v014_mock_ipc.engine import (  # noqa: E402
    BackpressureError,
    EngineError,
    MockEngineSupervisor,
    PersistentMockEngine,
    WorkSnapshot,
    recheck_full_digest,
    validate_nonce_range,
)
from tools.v014_mock_ipc.protocol import (  # noqa: E402
    MAX_FRAME_BYTES,
    PROTOCOL_VERSION,
    ProtocolError,
    encode_frame,
    read_frame,
    write_frame,
)


def snapshot(connection_generation: int = 1, job_generation: int = 1) -> WorkSnapshot:
    mutable_header = bytearray(80)
    mutable_target = bytearray(b"\xff" * 32)
    work = WorkSnapshot("job-alpha", connection_generation, job_generation, mutable_header, mutable_target)
    mutable_header[0] = 255
    mutable_target[0] = 0
    return work


class PartialReader:
    def __init__(self, data: bytes, maximum_chunk: int = 2) -> None:
        self._stream = BytesIO(data)
        self.maximum_chunk = maximum_chunk

    def read(self, count: int = -1) -> bytes:
        if count < 0:
            count = self.maximum_chunk
        return self._stream.read(min(count, self.maximum_chunk))


class PartialWriter:
    def __init__(self, maximum_chunk: int = 3) -> None:
        self.data = bytearray()
        self.maximum_chunk = maximum_chunk
        self.flush_count = 0

    def write(self, data: bytes | memoryview) -> int:
        chunk = bytes(data[: self.maximum_chunk])
        self.data.extend(chunk)
        return len(chunk)

    def flush(self) -> None:
        self.flush_count += 1


class FrameTests(unittest.TestCase):
    def test_round_trip_and_duplicate_json_key_rejected(self) -> None:
        message = {"protocol_version": PROTOCOL_VERSION, "type": "ping", "text": "λ"}
        self.assertEqual(read_frame(BytesIO(encode_frame(message))), message)
        body = b'{"protocol_version":1,"type":"one","type":"two"}'
        raw = len(body).to_bytes(4, "big") + body
        with self.assertRaises(ProtocolError):
            read_frame(BytesIO(raw))

    def test_partial_frame_reads_and_writes_are_completed(self) -> None:
        message = {"protocol_version": PROTOCOL_VERSION, "type": "partial", "body": "x" * 100}
        writer = PartialWriter(maximum_chunk=3)
        total = write_frame(writer, message)
        self.assertEqual(total, len(writer.data))
        self.assertGreater(writer.flush_count, 0)
        self.assertEqual(read_frame(PartialReader(bytes(writer.data), maximum_chunk=2)), message)

    def test_malformed_zero_truncated_oversized_and_unsupported_frames_rejected(self) -> None:
        with self.assertRaises(ProtocolError):
            read_frame(BytesIO(b"\x00\x00"))
        with self.assertRaises(ProtocolError):
            read_frame(BytesIO(b"\x00\x00\x00\x00"))
        with self.assertRaises(ProtocolError):
            read_frame(BytesIO((MAX_FRAME_BYTES + 1).to_bytes(4, "big")))
        with self.assertRaises(ProtocolError):
            read_frame(BytesIO(b"\x00\x00\x00\x05{}"))
        with self.assertRaises(ProtocolError):
            read_frame(BytesIO(b"\x00\x00\x00\x01{"))
        with self.assertRaises(ProtocolError):
            encode_frame({"protocol_version": 99, "type": "ping"})
        with self.assertRaises(ProtocolError):
            encode_frame({"protocol_version": True, "type": "ping"})
        with self.assertRaises(ProtocolError):
            encode_frame({"protocol_version": PROTOCOL_VERSION, "type": "large", "body": "x" * MAX_FRAME_BYTES})
        body = b'{"protocol_version":1,"type":"ping","value":NaN}'
        with self.assertRaises(ProtocolError):
            read_frame(BytesIO(len(body).to_bytes(4, "big") + body))
        body = b'{"protocol_version":1,"type":"ping","value":' + (b"9" * 5000) + b"}"
        with self.assertRaises(ProtocolError):
            read_frame(BytesIO(len(body).to_bytes(4, "big") + body))


class ContractTests(unittest.TestCase):
    @staticmethod
    def _response(ticket, **overrides):
        message = {
            "protocol_version": PROTOCOL_VERSION,
            "type": "search_result",
            "engine_instance_id": ticket.engine_instance_id,
            "request_id": ticket.request_id,
            "connection_generation": ticket.work.connection_generation,
            "job_generation": ticket.work.job_generation,
            "job_id": ticket.work.job_id,
            "status": "complete",
            "candidates": [],
        }
        message.update(overrides)
        return message

    def test_immutable_snapshot_nonce_bounds_and_one_in_flight(self) -> None:
        work = snapshot()
        self.assertEqual(work.header80[0], 0)
        self.assertEqual(work.target32[0], 255)
        validate_nonce_range((1 << 32) - 1, 1)
        with self.assertRaises(ValueError):
            validate_nonce_range((1 << 32) - 1, 2)
        with self.assertRaises(ValueError):
            validate_nonce_range(0, 0)
        with self.assertRaises(ValueError):
            validate_nonce_range(True, 1)

        engine = PersistentMockEngine()
        process = engine._process
        try:
            ticket = engine.start_search(work, 10, 1, mock_duration_ms=150)
            with self.assertRaises(BackpressureError):
                engine.start_search(work, 11, 1)
            result = engine.wait_result(
                ticket, 2.0, current_connection_generation=1, current_job_generation=1
            )
            self.assertEqual(result["status"], "complete")
            self.assertEqual(result["candidates"][0]["nonce"], 10)
            second = engine.start_search(work, 11, 1, mock_duration_ms=10)
            second_result = engine.wait_result(
                second, 2.0, current_connection_generation=1, current_job_generation=1
            )
            self.assertEqual(second.engine_instance_id, ticket.engine_instance_id)
            self.assertEqual(second.request_id, ticket.request_id + 1)
            self.assertEqual(second_result["status"], "complete")
        finally:
            engine.close()
        self.assertIsNotNone(process.poll())

    def test_cancel_is_received_while_search_is_active(self) -> None:
        engine = PersistentMockEngine()
        try:
            ticket = engine.start_search(snapshot(), 20, 5, mock_duration_ms=3000)
            time.sleep(0.04)
            started = time.monotonic()
            engine.cancel(ticket)
            with self.assertRaisesRegex(EngineError, "already requested"):
                engine.cancel(ticket)
            result = engine.wait_result(
                ticket, 1.0, current_connection_generation=1, current_job_generation=1
            )
            elapsed = time.monotonic() - started
            self.assertEqual(result["status"], "cancelled")
            self.assertEqual(result["candidates"], [])
            self.assertLess(elapsed, 0.5)
        finally:
            engine.close()

    def test_late_response_after_cancellation_is_discarded_before_next_result(self) -> None:
        engine = PersistentMockEngine()
        try:
            work = snapshot()
            first = engine.start_search(work, 30, 1, mock_duration_ms=3000)
            engine.cancel(first)
            cancelled = engine.wait_result(
                first, 1.0, current_connection_generation=1, current_job_generation=1
            )
            self.assertEqual(cancelled["status"], "cancelled")
            self.assertEqual(cancelled["candidates"], [])

            late = self._response(
                first,
                candidates=[{"nonce": 30, "digest_hex": "11" * 32}],
            )
            engine._events.put(("frame", late))
            second = engine.start_search(work, 31, 1, mock_duration_ms=10)
            result = engine.wait_result(
                second, 2.0, current_connection_generation=1, current_job_generation=1
            )
            self.assertEqual(result["request_id"], second.request_id)
            self.assertEqual(result["candidates"][0]["nonce"], 31)
            self.assertEqual(engine.late_responses_discarded, 1)
        finally:
            engine.close()

    def test_close_cancels_and_reaps_active_child(self) -> None:
        engine = PersistentMockEngine()
        engine.start_search(snapshot(), 100, 10, mock_duration_ms=5000)
        process = engine._process
        engine.close()
        self.assertIsNotNone(process.poll())
        engine.close()

    def test_normal_shutdown_exits_cleanly_without_forced_termination(self) -> None:
        engine = PersistentMockEngine()
        process = engine._process
        started = time.monotonic()
        engine.close(timeout=1.0)
        elapsed = time.monotonic() - started
        self.assertEqual(process.returncode, 0)
        self.assertLess(elapsed, 0.75)

    def test_old_generation_result_is_discarded(self) -> None:
        engine = PersistentMockEngine()
        try:
            ticket = engine.start_search(snapshot(4, 9), 50, 1, mock_duration_ms=40)
            result = engine.wait_result(
                ticket, 2.0, current_connection_generation=4, current_job_generation=10
            )
            self.assertTrue(result["stale"])
            self.assertEqual(result["candidates"], [])
        finally:
            engine.close()

    def test_engine_instance_and_future_request_mismatches_fail_closed(self) -> None:
        for field, value in (
            ("engine_instance_id", "different-engine-instance"),
            ("request_id", 2),
        ):
            with self.subTest(field=field):
                engine = PersistentMockEngine()
                ticket = engine.start_search(snapshot(), 40, 1, mock_duration_ms=5000)
                forged = self._response(ticket, **{field: value})
                engine._events.put(("frame", forged))
                try:
                    with self.assertRaises(EngineError):
                        engine.wait_result(
                            ticket, 1.0, current_connection_generation=1, current_job_generation=1
                        )
                    with self.assertRaises(EngineError):
                        engine.start_search(snapshot(), 41, 1)
                finally:
                    engine.close()

    def test_child_crash_during_request_is_not_empty_success(self) -> None:
        engine = PersistentMockEngine()
        ticket = engine.start_search(snapshot(), 50, 1, mock_duration_ms=5000)
        engine.kill_for_test()
        try:
            with self.assertRaises(EngineError):
                engine.wait_result(
                    ticket, 2.0, current_connection_generation=1, current_job_generation=1
                )
            with self.assertRaises(EngineError):
                engine.start_search(snapshot(), 51, 1)
        finally:
            engine.close()

    def test_repeated_start_stop_reaps_each_child(self) -> None:
        instance_ids = set()
        for _ in range(4):
            engine = PersistentMockEngine()
            instance_ids.add(engine.engine_instance_id)
            process = engine._process
            engine.close()
            self.assertEqual(process.returncode, 0)
        self.assertEqual(len(instance_ids), 4)

    def test_stderr_history_and_lines_are_bounded(self) -> None:
        engine = PersistentMockEngine()
        try:
            engine._send({"type": "diagnostic_flood_test", "count": 40, "width": 3000})
            deadline = time.monotonic() + 2.0
            while (
                not any("flood 39" in line for line in engine.stderr_tail)
                and time.monotonic() < deadline
            ):
                time.sleep(0.01)
            tail = engine.stderr_tail
            self.assertEqual(len(tail), 32)
            self.assertLessEqual(max(map(len, tail)), 2048)
            self.assertTrue(any(line.endswith("...[truncated]") for line in tail))
        finally:
            engine.close()

    def test_stderr_is_not_protocol_stdout(self) -> None:
        engine = PersistentMockEngine()
        try:
            ticket = engine.start_search(snapshot(), 1, 1, mock_duration_ms=5)
            result = engine.wait_result(
                ticket, 2.0, current_connection_generation=1, current_job_generation=1
            )
            self.assertEqual(result["type"], "search_result")
            deadline = time.monotonic() + 0.5
            while not engine.stderr_tail and time.monotonic() < deadline:
                time.sleep(0.01)
            self.assertTrue(any("diagnostic channel" in line for line in engine.stderr_tail))
        finally:
            engine.close()

    def test_child_death_restart_budget_and_cleanup(self) -> None:
        supervisor = MockEngineSupervisor(max_restarts=1)
        engine = supervisor.start()
        first_engine_id = engine.engine_instance_id
        engine.kill_for_test()
        self.assertIsNotNone(engine._process.poll())
        replacement = supervisor.restart_after_exit()
        try:
            self.assertNotEqual(replacement.engine_instance_id, first_engine_id)
            replacement.kill_for_test()
            with self.assertRaisesRegex(EngineError, "restart limit"):
                supervisor.restart_after_exit()
        finally:
            supervisor.close()
        self.assertIsNotNone(replacement._process.poll())

    def test_full_cpu_digest_and_target_recheck_contract(self) -> None:
        work = snapshot()
        digest = bytes(range(32))
        checked = recheck_full_digest(
            work,
            123,
            120,
            10,
            digest,
            cpu_digest=lambda header, nonce: digest if len(header) == 80 and nonce == 123 else b"x" * 32,
            meets_target=lambda full_digest, target: len(full_digest) == 32 and target == b"\xff" * 32,
        )
        self.assertTrue(checked.digest_matches)
        self.assertTrue(checked.meets_target)
        self.assertTrue(checked.admitted)
        changed = bytearray(digest)
        changed[-1] ^= 1
        mismatch = recheck_full_digest(work, 123, 120, 10, bytes(changed), lambda _header, _nonce: digest,
                                       lambda _digest, _target: True)
        self.assertFalse(mismatch.digest_matches)
        with self.assertRaises(ValueError):
            recheck_full_digest(work, 123, 120, 10, digest[:4], lambda _header, _nonce: digest,
                                lambda _digest, _target: True)
        with self.assertRaises(ValueError):
            recheck_full_digest(work, 123, 200, 1, digest, lambda _header, _nonce: digest,
                                lambda _digest, _target: True)

    def test_cpu_recheck_callback_failure_propagates_without_admission(self) -> None:
        work = snapshot()
        digest = bytes(range(32))

        def failed_cpu_digest(_header: bytes, _nonce: int) -> bytes:
            raise RuntimeError("CPU oracle failed")

        def failed_target(_digest: bytes, _target: bytes) -> bool:
            raise RuntimeError("target comparison failed")

        with self.assertRaisesRegex(RuntimeError, "CPU oracle failed"):
            recheck_full_digest(work, 123, 120, 10, digest, failed_cpu_digest, lambda _d, _t: True)
        with self.assertRaisesRegex(RuntimeError, "target comparison failed"):
            recheck_full_digest(work, 123, 120, 10, digest, lambda _h, _n: digest, failed_target)
        with self.assertRaisesRegex(TypeError, "byte buffer"):
            recheck_full_digest(work, 123, 120, 10, digest, lambda _h, _n: 32, lambda _d, _t: True)
        with self.assertRaisesRegex(TypeError, "must return bool"):
            recheck_full_digest(work, 123, 120, 10, digest, lambda _h, _n: digest, lambda _d, _t: None)

    def test_child_rejects_invalid_search_without_empty_success(self) -> None:
        engine = PersistentMockEngine()
        try:
            engine._send({
                "type": "search",
                "engine_instance_id": engine.engine_instance_id,
                "request_id": 1,
                "connection_generation": 1,
                "job_generation": 1,
                "job_id": "job-alpha",
                "header80_hex": bytes(80).hex(),
                "target32_hex": bytes(32).hex(),
                "nonce_start": 0,
                "nonce_count": 0,
                "mock_duration_ms": 1,
            })
            response = engine._take_event(1.0)
            self.assertEqual(response["type"], "protocol_error")
            self.assertEqual(response["code"], "invalid_request")
        finally:
            engine.close()

    def test_protocol_error_is_not_reported_as_zero_candidate_success(self) -> None:
        engine = PersistentMockEngine()
        ticket = engine.start_search(snapshot(), 60, 1, mock_duration_ms=5000)
        engine._events.put(("frame", {
            "protocol_version": PROTOCOL_VERSION,
            "type": "protocol_error",
            "engine_instance_id": ticket.engine_instance_id,
            "request_id": ticket.request_id,
            "code": "invalid_request",
        }))
        try:
            with self.assertRaisesRegex(EngineError, "rejected the request"):
                engine.wait_result(
                    ticket, 1.0, current_connection_generation=1, current_job_generation=1
                )
        finally:
            engine.close()

    def test_child_rejects_malformed_frame_and_exits(self) -> None:
        child = ROOT / "tools" / "v014_mock_ipc" / "mock_child.py"
        for prefix in (
            (0).to_bytes(4, "big"),
            (MAX_FRAME_BYTES + 1).to_bytes(4, "big"),
        ):
            with self.subTest(prefix=prefix.hex()):
                process = subprocess.Popen(
                    [sys.executable, "-u", str(child)],
                    stdin=subprocess.PIPE,
                    stdout=subprocess.PIPE,
                    stderr=subprocess.PIPE,
                )
                assert process.stdin and process.stdout and process.stderr
                self.assertEqual(read_frame(process.stdout)["type"], "ready")
                process.stdin.write(prefix)
                process.stdin.flush()
                process.stdin.close()
                code = process.wait(timeout=2)
                stderr = process.stderr.read().decode("utf-8", errors="replace")
                process.stdout.close()
                process.stderr.close()
                self.assertEqual(code, 2)
                self.assertIn("protocol error", stderr)


if __name__ == "__main__":
    unittest.main()
