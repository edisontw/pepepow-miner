import io
import json
from pathlib import Path
import sys
import unittest
from unittest.mock import mock_open, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools' / 'research'))
import gpu_session_wait_long as long


def records():
    rows = {}
    for kind, batch, pair, variant in long.schedule():
        name = long.stem(kind, batch, pair, variant) + '.json'
        if kind == 'profile':
            rows[name] = {'device': 'cuda', 'cuda_engine_mode': 'persistent', 'miner_sha256': variant,
                'cuda_engine_sha256': 'engine', 'cpu_oracle_sha256': 'oracle', 'profiler_sha256': 'profiler',
                'cuda_batch_size': batch, 'nonce_count_per_search': 512, 'threads': 1,
                'requested_profile_seconds': 10, 'process_exit_code': 130, 'fixture_sha256': 'fixture',
                'source_head': 'head', 'summary': {'stop_reason': 'stop_file', 'hashes': 100,
                'elapsed_seconds': 2, 'average_active_search_rate_hps': 100,
                'whole_session_hashrate_hps': 50 if variant == 'baseline' else 55}}
        else:
            rows[name] = {'status': 'pass', 'device': 'cuda', 'cuda_batch_size': batch,
                'miner_sha256': variant, 'engine_sha256': 'engine', 'oracle_sha256': 'oracle',
                'stop_to_exit_ms': 20, 'updates': [{'cancel_observed_ms': 1, 'stale_observed_ms': 2,
                    'replacement_started_ms': 3} for _ in range(long.UPDATES)]}
    return rows


class LongComparisonTests(unittest.TestCase):
    def test_schedule_and_worker(self):
        plan = list(long.schedule())
        self.assertEqual(len(plan), 18)
        self.assertEqual([p[3] for p in plan[:4]], ['baseline', 'candidate', 'candidate', 'baseline'])
        config = json.dumps({k: k for k in ('baseline', 'candidate', 'engine', 'oracle')})
        with patch.object(sys, 'stdin', io.StringIO('GO\n')), patch.object(Path, 'read_text', return_value=config), \
             patch.object(Path, 'open', mock_open()), patch.object(long.subprocess, 'run') as run:
            self.assertEqual(long.worker(Path('output')), 0)
        self.assertEqual(run.call_count, 18)
        for call, (kind, batch, _, variant) in zip(run.call_args_list, plan):
            cmd = call.args[0]
            self.assertEqual(cmd[cmd.index('--miner') + 1], variant)
            self.assertEqual(cmd[cmd.index('--cuda-batch-size' if kind == 'profile' else '--batch') + 1], str(batch))

    def test_comparison_and_invalid_latency(self):
        rows = records()
        artifacts = {k: k for k in ('baseline', 'candidate', 'engine', 'oracle', 'profiler')}
        def read(path, **kwargs):
            return json.dumps(rows[path.name])
        with patch.object(Path, 'read_text', read), patch.object(long, 'sha256', return_value='hash'):
            result = long.compare(Path('output'), artifacts)
            self.assertEqual(len(result['batches']), 3)
            self.assertAlmostEqual(result['batches'][0]['gains']['whole_hps']['median_percent'], 10)
            rows['latency-64-0-candidate.json']['updates'][0]['cancel_observed_ms'] = 9
            with self.assertRaises(long.StopRun):
                long.compare(Path('output'), artifacts)

    def test_reject_nonfinite_measurements(self):
        for value in (float('nan'), float('inf'), -1, True):
            with self.subTest(value=value), self.assertRaises(long.StopRun):
                long.positive(value)


if __name__ == '__main__':
    unittest.main()
