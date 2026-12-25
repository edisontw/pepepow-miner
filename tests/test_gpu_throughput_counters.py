import json
from pathlib import Path
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools/research'))
import gpu_throughput_counters as counters


class CounterContractTests(unittest.TestCase):
    def test_search_arguments(self):
        binary = counters.BINARIES['strict']
        command = counters.profile_command(binary, 'strict', Path('output'))
        args = command[command.index(str(binary)) + 1:]
        self.assertEqual(args[::2], [
            '--header-hex', '--nonce-start', '--nonce-count', '--target-hex',
            '--batch-size', '--timeout-ms', '--cpu-oracle', '--cancel-file',
        ])
        self.assertEqual(args[3], '0')
        self.assertEqual(args[5], str(counters.NONCES))
        self.assertEqual(args[7], '00' * 32)
        self.assertEqual(args[9], '256')
        self.assertEqual(args[13], str(counters.ORACLE))

    def test_search_response(self):
        result = {
            'schema_version': 1, 'engine': 'cuda_hoohash_v110_bounded_search',
            'status': 'ok', 'search_status': 'exhausted', 'error': None,
            'nonce_start': 0, 'nonce_count': counters.NONCES,
            'processed_count': counters.NONCES, 'next_nonce': counters.NONCES,
            'target_encoding': 'little_endian_uint256',
            'cpu_recheck': 'pinned_core_full_digest_and_target', 'candidates': [],
        }
        output = '==PROF== message\n' + json.dumps(result) + '\n'
        self.assertEqual(counters.profile_result(output)['processed_count'], counters.NONCES)
        for changed in ({'status': 'error'}, {'processed_count': 0},
                        {'candidates': [{'nonce': 0}]}):
            with self.assertRaises(counters.StopRun):
                counters.profile_result(json.dumps({**result, **changed}))
        with self.assertRaises(counters.StopRun):
            counters.profile_result(output + output)


if __name__ == '__main__':
    unittest.main()
