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
)


def snapshot(connection_generation: int = 1, job_generation: int = 1) -> WorkSnapshot:
    mutable_header = bytearray(80)
    mutable_target = bytearray(b"\xff" * 32)
    work = WorkSnapshot("job-alpha", connection_generation, job_generation, mutable_header, mutable_target)
    mutable_header[0] = 255
    mutable_target[0] = 0
    return work


class FrameTests(unittest.TestCase):
    def test_round_trip_and_duplicate_json_key_rejected(self) -> None:
        message = {"protocol_version": PROTOCOL_VERSION, "type": "ping", "text": "λ"}
        self.assertEqual(read_frame(BytesIO(encode_frame(message))), message)
        body = b'{"protocol_version":1,"type":"one","type":"two"}'
        raw = len(body).to_bytes(4, "big") + body
        with self.assertRaises(ProtocolError):
            read_frame(BytesIO(raw))

    def test_truncated_oversized_and_unsupported_frames_rejected(self) -> None:
        with self.assertRaises(ProtocolError):
            read_frame(BytesIO(b"\x00\x00"))
        with self.assertRaises(ProtocolError):
            read_frame(BytesIO((MAX_FRAME_BYTES + 1).to_bytes(4, "big")))
        with self.assertRaises(ProtocolError):
            read_frame(BytesIO(b"\x00\x00\x00\x01{"))
        with self.assertRaises(ProtocolError):
            encode_frame({"protocol_version": 99, "type": "ping"})


class ContractTests(unittest.TestCase):
    def test_immutable_snapshot_nonce_bounds_and_one_in_flight(self) -> None:
        work = snapshot()
        self.assertEqual(work.header80[0], 0)
        self.assertEqual(work.target32[0], 255)
        validate_nonce_range((1 << 32) - 1, 1)
        with self.assertRaises(ValueError):
            validate_nonce_range((1 << 32) - 1, 2)
        with self.assertRaises(ValueError):
            validate_nonce_range(0, 0)

        engine = PersistentMockEngine()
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
        self.assertIsNotNone(engine.child_pid)

    def test_cancel_is_received_while_search_is_active(self) -> None:
        engine = PersistentMockEngine()
        try:
            ticket = engine.start_search(snapshot(), 20, 5, mock_duration_ms=3000)
            time.sleep(0.04)
            started = time.monotonic()
            engine.cancel(ticket)
            result = engine.wait_result(
                ticket, 1.0, current_connection_generation=1, current_job_generation=1
            )
            elapsed = time.monotonic() - started
            self.assertEqual(result["status"], "cancelled")
            self.assertLess(elapsed, 0.5)
        finally:
            engine.close()

    def test_close_cancels_and_reaps_active_child(self) -> None:
        engine = PersistentMockEngine()
        engine.start_search(snapshot(), 100, 10, mock_duration_ms=5000)
        process = engine._process
        engine.close()
        self.assertIsNotNone(process.poll())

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
        first_pid = engine.child_pid
        engine.kill_for_test()
        self.assertIsNotNone(engine._process.poll())
        replacement = supervisor.restart_after_exit()
        try:
            self.assertNotEqual(replacement.child_pid, first_pid)
            replacement.kill_for_test()
            with self.assertRaises(EngineError):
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

    def test_child_rejects_malformed_frame_and_exits(self) -> None:
        child = ROOT / "tools" / "v014_mock_ipc" / "mock_child.py"
        process = subprocess.Popen(
            [sys.executable, "-u", str(child)],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        assert process.stdin and process.stdout and process.stderr
        # Consume the framed ready message first, then send an oversized length.
        from tools.v014_mock_ipc.protocol import read_frame

        self.assertEqual(read_frame(process.stdout)["type"], "ready")
        process.stdin.write((MAX_FRAME_BYTES + 1).to_bytes(4, "big"))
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
