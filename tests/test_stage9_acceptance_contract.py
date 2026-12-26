"""CPU-only checks for the Stage 9 schedule and complete digest validation."""

import hashlib
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/research'))
from gpu_stage9_acceptance import PAIRS, VARIANTS, schedule
from stage9_batch_parity import cases, check_result


class Stage9Contract(unittest.TestCase):
    def test_schedule_is_bounded_and_reversed(self):
        phases = list(schedule())
        self.assertEqual(phases[0][0], 'parity')
        self.assertEqual(sum(p[3] or 0 for p in phases), 240)
        self.assertEqual(len({p[1] for p in phases}), len(phases))
        for pair in PAIRS:
            self.assertTrue(all(v in VARIANTS for v in pair))
        for index in range(len(PAIRS)):
            names = [p[2] for p in phases if p[1].startswith(f'pair-{index}-')]
            self.assertEqual(names, [*PAIRS[index], *reversed(PAIRS[index])])

    def test_nonce_boundaries_and_templates(self):
        first, last = cases()
        self.assertNotEqual(first[0][:76], last[0][:76])
        self.assertEqual(first[1], 0)
        self.assertEqual(last[1] + last[2], 1 << 32)

    def test_last_digest_byte_and_missing_nonce_are_rejected(self):
        expected = [hashlib.sha256(bytes([i])).digest() for i in range(2)]
        payload = {'status': 'ok', 'search_status': 'found', 'nonce_start': 7,
                   'nonce_count': 2, 'processed_count': 2, 'batch_size': 512,
                   'candidates': [{'nonce': 7+i, 'digest_hex': d.hex()} for i, d in enumerate(expected)]}
        check_result(payload, 7, 2, 512, expected)
        payload['candidates'][1]['digest_hex'] = (expected[1][:-1] + bytes([expected[1][-1] ^ 1])).hex()
        with self.assertRaises(ValueError):
            check_result(payload, 7, 2, 512, expected)
        payload['candidates'].pop()
        with self.assertRaises(ValueError):
            check_result(payload, 7, 2, 512, expected)


if __name__ == '__main__':
    unittest.main()
