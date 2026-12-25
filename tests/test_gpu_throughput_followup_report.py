import importlib.util
import json
from pathlib import Path
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location(
    'followup_report', ROOT / 'tools/gpu_throughput_followup_report.py')
report = importlib.util.module_from_spec(spec)
spec.loader.exec_module(report)


def write(path, value):
    path.write_text(json.dumps(value), encoding='utf-8')


class FollowupReportTests(unittest.TestCase):
    def test_gain_rejects_invalid_rates(self):
        self.assertAlmostEqual(report.gain(100, 105), 5)
        for value in (0, -1, float('nan'), float('inf')):
            with self.assertRaises(ValueError):
                report.gain(value, 1)

    def test_partial_profiles_and_identity_rejection(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            baseline = root / 'baseline.json'
            write(baseline, {'client_ids': [10, 11]})
            manifest = {
                'artifacts': {name: {'sha256': name} for name in
                              ('strict', 'candidate', 'miner', 'oracle')},
                'source': {'head': 'head', 'files_sha256': {
                    'tools/profile_loopback_mining.py': 'profiler',
                    'tests/vectors/stratum/pool-loopback.jsonl': 'fixture'}},
            }
            manifest['artifacts']['baseline'] = {'path': str(baseline)}
            write(root / 'supervision.json', {'status': 'stopped', 'reason': 'new client',
                  'baseline_client_ids': [10], 'baseline_client_count': 1,
                  'baseline_utilization': [0], 'elapsed_seconds': 10})
            for kind, rate, start in (('strict', 100, '01'), ('candidate', 105, '02')):
                row = {'cuda_engine_sha256': kind, 'miner_sha256': 'miner',
                       'cpu_oracle_sha256': 'oracle', 'profiler_sha256': 'profiler',
                       'fixture_sha256': 'fixture', 'source_head': 'head',
                       'cuda_engine_mode': 'one-shot', 'device': 'cuda', 'threads': 1,
                       'nonce_count_per_search': 512, 'cuda_batch_size': 128,
                       'requested_profile_seconds': 6, 'run_started_utc': start,
                       'summary': {'stop_reason': 'stop_file', 'average_active_search_rate_hps': rate,
                                   'whole_session_hashrate_hps': rate},
                       'process_tree_teardown_observation': {'cleanup_confirmed': True},
                       'event_counts': {}}
                write(root / f'pair-0-one-shot-{kind}.json', row)
            watchdog = {'authorized_seconds': 150, 'watchdog_timeout': False,
                        'elapsed_seconds': 12}
            result = report.analyze(root, manifest, watchdog)
            self.assertEqual(result['completed_profiles'], 2)
            self.assertAlmostEqual(result['complete_pairs'][0]['whole_gain_percent'], 5)
            path = root / 'pair-0-one-shot-candidate.json'
            changed = report.read(path)
            changed['cuda_engine_sha256'] = 'changed'
            write(path, changed)
            with self.assertRaisesRegex(ValueError, 'identity'):
                report.analyze(root, manifest, watchdog)


if __name__ == '__main__':
    unittest.main()
