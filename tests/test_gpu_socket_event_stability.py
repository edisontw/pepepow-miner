import io
import json
from pathlib import Path
import sys
import unittest
from unittest.mock import mock_open, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/research'))
import gpu_socket_event_stability as stability


def records():
    rows = {}
    for kind, pair, variant in stability.schedule():
        name = f'{kind}-{pair}-{variant}.json'
        if kind == 'profile':
            rows[name] = {'device': 'cuda', 'cuda_engine_mode': 'persistent', 'miner_sha256': variant,
                'cuda_engine_sha256': 'engine', 'cpu_oracle_sha256': 'oracle', 'profiler_sha256': 'profiler',
                'cuda_batch_size': 256, 'nonce_count_per_search': 512, 'threads': 1,
                'requested_profile_seconds': 60, 'process_exit_code': 130, 'fixture_sha256': 'fixture',
                'source_head': 'head', 'summary': {'stop_reason': 'stop_file', 'hashes': 110 if variant == 'candidate' else 100,
                'elapsed_seconds': 10, 'average_active_search_rate_hps': 10,
                'whole_session_hashrate_hps': 11 if variant == 'candidate' else 10}}
        else:
            rows[name] = {'status': 'pass', 'device': 'cuda', 'cuda_batch_size': 256,
                'miner_sha256': variant, 'engine_sha256': 'engine', 'oracle_sha256': 'oracle',
                'burst_size': 3, 'interval_ms': 10, 'burst_gap_ms': 1, 'notifications_sent': 301,
                'stop_to_exit_ms': 20, 'updates': [{'cancel_observed_ms': 1, 'stale_observed_ms': 2,
                    'replacement_started_ms': 3, 'last_notify_to_restart_ms': 1} for _ in range(stability.ROUNDS)]}
    return rows


class StabilityTests(unittest.TestCase):
    def test_schedule_and_worker_commands(self):
        plan = list(stability.schedule())
        self.assertEqual(len(plan), 6)
        self.assertEqual([p[2] for p in plan[:4]], ['baseline', 'candidate', 'candidate', 'baseline'])
        config = json.dumps({k: k for k in ('baseline', 'candidate', 'engine', 'oracle')})
        with patch.object(sys, 'stdin', io.StringIO('GO\n')), patch.object(Path, 'read_text', return_value=config), \
             patch.object(Path, 'open', mock_open()), patch.object(stability.subprocess, 'run') as run:
            self.assertEqual(stability.worker(Path('output')), 0)
        self.assertEqual(run.call_count, 6)
        for call, (kind, _, variant) in zip(run.call_args_list, plan):
            cmd = call.args[0]
            self.assertEqual(cmd[cmd.index('--miner') + 1], variant)
            if kind == 'profile':
                self.assertEqual(cmd[cmd.index('--seconds') + 1], '60')
                self.assertEqual(cmd[cmd.index('--cuda-batch-size') + 1], '256')
            else:
                self.assertEqual(cmd[cmd.index('--burst-size') + 1], '3')
                self.assertEqual(cmd[cmd.index('--updates') + 1], '100')

    def test_comparison_and_rejection(self):
        rows = records()
        artifacts = {k: k for k in ('baseline', 'candidate', 'engine', 'oracle', 'profiler')}
        def read(path, **kwargs):
            return json.dumps(rows[path.name])
        with patch.object(Path, 'read_text', read), patch.object(stability, 'sha256', return_value='hash'):
            result = stability.compare(Path('output'), artifacts)
            self.assertAlmostEqual(result['gains']['whole_hps']['median_percent'], 10)
            self.assertEqual(result['bursts']['candidate']['latency']['cancel_observed_ms']['count'], 100)
            rows['burst-0-candidate.json']['updates'][0]['cancel_observed_ms'] = 4
            with self.assertRaises(stability.StopRun):
                stability.compare(Path('output'), artifacts)

    def test_incomplete_burst_rejected(self):
        rows = records()
        rows['burst-0-candidate.json']['notifications_sent'] = 300
        artifacts = {k: k for k in ('baseline', 'candidate', 'engine', 'oracle', 'profiler')}
        with patch.object(Path, 'read_text', lambda path, **kw: json.dumps(rows[path.name])), \
             patch.object(stability, 'sha256', return_value='hash'), self.assertRaises(stability.StopRun):
            stability.compare(Path('output'), artifacts)


if __name__ == '__main__':
    unittest.main()
