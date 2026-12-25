import copy
import json
from pathlib import Path
import sys
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools' / 'research'))
import gpu_session_timing_analyze as timing


def profile():
    return {
        'device': 'cuda', 'cuda_engine_mode': 'persistent', 'process_exit_code': 130,
        'summary': {'stop_reason': 'stop_file', 'active_search_timing_status': 'measured',
                    'elapsed_seconds': 2, 'hashes': 100, 'average_active_search_rate_hps': 100,
                    'whole_session_hashrate_hps': 50},
        'sampled_search_metrics': [{'active_search_us': 1_000_000, 'backend_wall_us': 1_500_000,
                                    'job_prepare_us': 100_000, 'worker_execution_us': 1_200_000}],
        'search_metrics_samples_observed': 1, 'source_head': 'head', 'fixture_sha256': 'fixture',
        'miner_sha256': 'miner', 'cuda_engine_sha256': 'engine', 'session_setup_timing': {},
        'requested_profile_seconds': 2,
    }


def analyze(data):
    path = Mock(name='profile_path')
    path.name = 'profile.json'
    path.read_bytes.return_value = json.dumps(data).encode()
    return timing.analyze_profile(path)


class SessionTimingTests(unittest.TestCase):
    def test_accounting(self):
        row = analyze(profile())
        self.assertEqual(row['gpu_event_s'], 1)
        self.assertEqual(row['backend_minus_gpu_event_s'], 0.5)
        self.assertAlmostEqual(row['backend_minus_worker_s'], 0.3)
        self.assertAlmostEqual(row['worker_minus_gpu_event_s'], 0.2)
        self.assertEqual(row['job_prepare_s'], 0.1)
        self.assertAlmostEqual(row['outside_backend_and_prepare_s'], 0.4)

    def test_incomplete_or_inconsistent_data_rejected(self):
        cases = []
        data = profile()
        data['search_metrics_samples_observed'] = 2
        cases.append(data)
        data = profile()
        data['summary']['average_active_search_rate_hps'] = 200
        cases.append(data)
        data = profile()
        data['summary']['whole_session_hashrate_hps'] = float('nan')
        cases.append(data)
        data = profile()
        data['sampled_search_metrics'][0]['backend_wall_us'] = 3_000_000
        cases.append(data)
        data = profile()
        data['summary']['stop_reason'] = 'transport'
        cases.append(data)
        for data in cases:
            with self.subTest(data=data), self.assertRaises(ValueError):
                analyze(data)

    def test_paired_identity_and_rates(self):
        base = analyze(profile())

        def fake(path):
            row = copy.deepcopy(base)
            if 'outline' in path.name:
                row['whole_hps'] = 55
            return row

        with patch.object(timing, 'analyze_profile', side_effect=fake):
            result = timing.analyze(Path('profiles'))
        self.assertAlmostEqual(result['comparisons']['outline']['whole_hps']['median_percent'], 10)

        def changed(path):
            row = fake(path)
            if path.name == 'miner-1-outline.json':
                row['fixture_sha256'] = 'different'
            return row

        with patch.object(timing, 'analyze_profile', side_effect=changed), self.assertRaises(ValueError):
            timing.analyze(Path('profiles'))


if __name__ == '__main__':
    unittest.main()
