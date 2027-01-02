import sys
from pathlib import Path
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools" / "research"))
from host_batch_plan import Generation, MAX_NONCES, eligible, plan_window


class HostBatchPlanTest(unittest.TestCase):
    def test_partition_and_boundary(self):
        generation = Generation(2, 3)
        for size in (256, 512, 1024):
            parts = plan_window(MAX_NONCES - size, size, size, generation)
            self.assertEqual(sum(part.count for part in parts), size)
            self.assertTrue(all(part.count == 256 for part in parts))
            self.assertEqual(parts[-1].start + parts[-1].count, MAX_NONCES)
            self.assertTrue(all(a.start + a.count == b.start for a, b in zip(parts, parts[1:])))
        self.assertEqual([part.count for part in plan_window(0, 257, 512, generation)], [256, 1])

    def test_invalid_ranges(self):
        for start, count, size in ((MAX_NONCES - 1, 2, 256), (-1, 1, 256), (0, 0, 256), (0, 513, 512), (0, 1, 128)):
            with self.assertRaises(ValueError):
                plan_window(start, count, size, Generation(1, 1))

    def test_generation_and_cancel_gate(self):
        generation = Generation(7, 9)
        parts = plan_window(10, 1024, 1024, generation)
        self.assertTrue(all(eligible(part, generation, False) for part in parts))
        for current, cancelled in ((Generation(8, 9), False), (Generation(7, 10), False), (generation, True)):
            self.assertFalse(any(eligible(part, current, cancelled) for part in parts))


if __name__ == "__main__":
    unittest.main()
