import io
import json
from pathlib import Path
import sys
import unittest
from unittest.mock import mock_open, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools' / 'research'))
import gpu_session_wait_compare as wait


class WaitCompareTests(unittest.TestCase):
    def test_worker_maps_notification_to_candidate(self):
        config = json.dumps({'baseline': 'baseline.exe', 'candidate': 'candidate.exe',
                             'engine': 'strict.exe', 'oracle': 'oracle.exe'})
        with patch.object(sys, 'stdin', io.StringIO('GO\n')), \
             patch.object(Path, 'read_text', return_value=config), \
             patch.object(Path, 'open', mock_open()), patch.object(wait.subprocess, 'run') as run:
            self.assertEqual(wait.worker(Path('output')), 0)
        miners = []
        for call in run.call_args_list:
            command = call.args[0]
            miners.append(command[command.index('--miner') + 1])
        self.assertEqual(miners, ['baseline.exe', 'candidate.exe', 'candidate.exe', 'baseline.exe'])

    def test_comparison_checks_candidate_identity(self):
        artifacts = {'baseline': 'base', 'candidate': 'new', 'engine': 'strict',
                     'oracle': 'oracle', 'profiler': 'profiler'}

        def read(path, **kwargs):
            baseline = 'baseline' in path.name
            return json.dumps({'device': 'cuda', 'cuda_engine_mode': 'persistent',
                'cuda_engine_sha256': 'strict', 'cpu_oracle_sha256': 'oracle',
                'miner_sha256': 'base' if baseline else 'new', 'profiler_sha256': 'profiler',
                'nonce_count_per_search': 512, 'cuda_batch_size': 128, 'threads': 1,
                'requested_profile_seconds': 2, 'fixture_sha256': 'fixture', 'source_head': 'head',
                'process_exit_code': 130, 'summary': {'stop_reason': 'stop_file', 'hashes': 100,
                'elapsed_seconds': 2, 'average_active_search_rate_hps': 100,
                'whole_session_hashrate_hps': 50 if baseline else 55}})

        with patch.object(Path, 'read_text', read), patch.object(wait, 'sha256', return_value='hash'):
            result = wait.compare(Path('output'), artifacts)
            self.assertAlmostEqual(result['notification_vs_baseline']['whole_hps']['median_percent'], 10)
            with self.assertRaises(wait.StopRun):
                wait.compare(Path('output'), dict(artifacts, candidate='wrong'))


if __name__ == '__main__':
    unittest.main()
