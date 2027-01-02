import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools' / 'research'))
from gpu_stage10_acceptance import schedule
from stage10_persistent_parity import ENGINE_ID, check_batch


class Stage10Contract(unittest.TestCase):
    def test_schedule_uses_production_pairs_and_bounded_stability(self):
        steps = list(schedule())
        self.assertEqual(steps[0][0], 'parity')
        self.assertEqual([s[2] for s in steps if s[0] == 'profile' and s[3] == 60], [256, 512, 1024])
        self.assertEqual([s[2] for s in steps if s[0] == 'burst'], [256, 512, 1024])
        for candidate in (512, 1024):
            pair = [s[2] for s in steps if s[1].startswith(f'pair-{candidate}-')]
            self.assertEqual(pair, [256, candidate, candidate, 256])

    def test_full_digest_and_nonce_are_checked(self):
        digest = bytes(range(32))
        response = {'type': 'search_result', 'status': 'complete', 'engine_instance_id': ENGINE_ID,
                    'request_id': 1, 'job_generation': 2, 'connection_generation': 1,
                    'processed_nonce_count': 1,
                    'candidates': [{'nonce': 0xffffffff, 'digest_hex': digest.hex()}]}
        check_batch(response, 1, 2, 0xffffffff, [digest])
        response['candidates'][0]['digest_hex'] = (digest[:-1] + b'\xff').hex()
        with self.assertRaises(ValueError):
            check_batch(response, 1, 2, 0xffffffff, [digest])


if __name__ == '__main__':
    unittest.main()
