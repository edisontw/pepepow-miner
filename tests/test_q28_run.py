import hashlib
import importlib.util
from pathlib import Path
import struct
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools/research'))
spec = importlib.util.spec_from_file_location('q28_run', ROOT / 'tools/research/q28_run.py')
q28 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(q28)


class Q28RunnerTests(unittest.TestCase):
    def test_frozen_ranges(self):
        row = {'nonce_count': '2500', 'pinned_nonce': ''}
        self.assertEqual(q28.ranges_for(row), [(0, 2498), (q28.MAX_NONCE - 1, 2)])
        for nonce in (0, 2497, q28.MAX_NONCE - 1, q28.MAX_NONCE):
            self.assertEqual(q28.ranges_for({**row, 'pinned_nonce': str(nonce)}),
                             [(0, 2498), (q28.MAX_NONCE - 1, 2)])
        self.assertEqual(q28.ranges_for({**row, 'pinned_nonce': '2500'}),
                         [(0, 2497), (2500, 1), (q28.MAX_NONCE - 1, 2)])
        for bad in ('-1', str(q28.MAX_NONCE + 1)):
            with self.assertRaises(ValueError):
                q28.ranges_for({**row, 'pinned_nonce': bad})
        with self.assertRaises(ValueError):
            q28.ranges_for({**row, 'nonce_count': '2499'})

    def test_holdout_is_deterministic_and_separate(self):
        rows = []
        for i in range(400):
            header = hashlib.shake_256(b'fixture' + struct.pack('<I', i)).digest(76) + bytes(4)
            rows.append({'job': str(i), 'header_nonce_zero': header.hex(),
                         'nonce_count': '2500', 'pinned_nonce': str(i),
                         'category': 'known_q22_failure' if i < 5 else 'other'})
        first = list(q28.cases('holdout', rows))
        self.assertEqual(first, list(q28.cases('holdout', rows)))
        self.assertEqual(sum(case[5] for case in first), 37)
        self.assertEqual(sum(case[4] for case in first), 32 * 68 + 5 * 3)
        self.assertEqual(len({case[2] for case in first}), 37)
        frozen = {q28.header_bytes(r['header_nonce_zero']) for r in rows}
        self.assertTrue(all(case[2] not in frozen for case in first
                            if case[1] == 'generated_holdout'))

    def test_report_and_header_validation(self):
        valid = {'count': 8, 'certified': 6, 'branch_fallback': 1, 'row_fallback': 1,
                 'range_fallback': 0, 'mismatches': 0, 'target_positives': [3, 1, 0]}
        q28.validate_report(valid, 8)
        for changed in ({'certified': 7}, {'mismatches': 1}, {'target_positives': [1, 2, 0]},
                        {'range_fallback': -1}, {'count': True}):
            with self.assertRaises(ValueError):
                q28.validate_report({**valid, **changed}, 8)
        with self.assertRaises(ValueError):
            q28.header_bytes('00' * 79 + '01')


if __name__ == '__main__':
    unittest.main()
