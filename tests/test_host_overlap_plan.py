"""Deterministic CPU-only checks for the host overlap planning model."""

from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/research'))
from host_overlap_plan import plan


class OverlapTests(unittest.TestCase):
    def test_overlap_hides_only_preparation(self):
        serial = plan(4, 3000, 500, 26000, 1)
        overlap = plan(4, 3000, 500, 26000, 2)
        self.assertEqual(serial['inter_batch_idle_us'], 10500)
        self.assertEqual(overlap['inter_batch_idle_us'], 1500)
        self.assertEqual(serial['drained_us'] - overlap['drained_us'], 9000)

    def test_slow_preparation_and_zero_cost(self):
        self.assertEqual(plan(3, 40000, 500, 26000, 2)['inter_batch_idle_us'], 29000)
        self.assertEqual(plan(3, 0, 0, 26000, 1)['drained_us'],
                         plan(3, 0, 0, 26000, 2)['drained_us'])

    def test_invalidation_during_preparation_dispatch_and_device(self):
        for cutoff in (0, 1000, 3200, 4000, 10000, 30000, 31000):
            for slots in (1, 2):
                result = plan(4, 3000, 500, 26000, slots, cutoff)
                launched = [b for b in result['trace'] if b.device_start is not None]
                self.assertTrue(all(b.device_start < cutoff for b in launched))
                self.assertTrue(all(not b.result_eligible for b in launched if b.device_end >= cutoff))
                self.assertTrue(all(a.device_end <= b.device_start for a, b in zip(launched, launched[1:])))
                self.assertGreaterEqual(result['cancel_drain_us'], 0)
        result = plan(4, 3000, 500, 26000, 2, 10000)
        self.assertEqual(result['cancel_drain_us'], 19500)
        self.assertFalse(result['trace'][0].result_eligible)

    def test_bounds(self):
        for args in ((0, 0, 0, 1), (10001, 0, 0, 1), (1, -1, 0, 1),
                     (1, 0, 0, 0), (1, 0, 0, 1, 3), (1, 0, 0, 1, 2, -1)):
            with self.assertRaises(ValueError):
                plan(*args)


if __name__ == '__main__':
    unittest.main()
