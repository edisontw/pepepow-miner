from __future__ import annotations

from pathlib import Path
import struct
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
FAKE_CHILD = sys.argv[1]
sys.argv = [sys.argv[0]]
from tools.v014_mock_ipc.protocol import (  # noqa: E402
    MAX_FRAME_BYTES,
    encode_frame,
    read_frame,
    write_frame,
)


class FakePersistentChildTests(unittest.TestCase):
    def test_multiple_requests_and_cooperative_shutdown(self) -> None:
        child = subprocess.Popen(
            [FAKE_CHILD], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE
        )
        assert child.stdin is not None and child.stdout is not None and child.stderr is not None
        try:
            for request_id in (7, 8):
                request = {
                    "protocol_version": 1,
                    "type": "search",
                    "engine_instance_id": "fixture-engine-a",
                    "request_id": request_id,
                    "connection_generation": 3,
                    "job_generation": 11,
                }
                write_frame(child.stdin, request)
                self.assertEqual(read_frame(child.stdout), request)
            write_frame(child.stdin, {"protocol_version": 1, "type": "shutdown"})
            self.assertEqual(
                read_frame(child.stdout),
                {"protocol_version": 1, "type": "shutdown_ack"},
            )
            child.stdin.close()
            self.assertEqual(child.wait(timeout=3), 0)
            diagnostic = child.stderr.read(2048)
            self.assertLessEqual(len(diagnostic), 2048)
            self.assertIn(b"protocol channel ready", diagnostic)
        finally:
            if child.poll() is None:
                child.kill()
                child.wait(timeout=3)
            for stream in (child.stdin, child.stdout, child.stderr):
                if stream is not None and not stream.closed:
                    stream.close()

    def test_oversized_frame_fails_closed_with_nonzero_exit(self) -> None:
        child = subprocess.Popen(
            [FAKE_CHILD], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE
        )
        assert child.stdin is not None and child.stdout is not None and child.stderr is not None
        try:
            child.stdin.write(struct.pack(">I", MAX_FRAME_BYTES + 1))
            child.stdin.flush()
            child.stdin.close()
            self.assertEqual(child.wait(timeout=3), 2)
            self.assertEqual(child.stdout.read(), b"")
            self.assertIn(b"outside the permitted bound", child.stderr.read(2048))
        finally:
            if child.poll() is None:
                child.kill()
                child.wait(timeout=3)
            for stream in (child.stdin, child.stdout, child.stderr):
                if stream is not None and not stream.closed:
                    stream.close()


if __name__ == "__main__":
    unittest.main()
