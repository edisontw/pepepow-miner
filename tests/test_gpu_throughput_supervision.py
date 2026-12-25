#!/usr/bin/env python3
"""Exercise GPU preflight rejection without starting CUDA work."""

import json
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/research'))
import gpu_throughput_loopback as loopback


class PreflightTests(unittest.TestCase):
    def check_rejection(self, clients, sample, reason):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            manifest = root / 'manifest.json'
            manifest.write_text(json.dumps({'artifacts': {}}), encoding='utf-8')
            baseline = root / 'baseline.json'
            baseline.write_text(json.dumps({'client_ids': [10], 'gpu_uuid': 'gpu-a',
                                            'utilization_percent': 8}), encoding='utf-8')
            args = SimpleNamespace(manifest=manifest, output=root / 'out',
                                   baseline_clients=baseline, contracts_only=False,
                                   profiles_only=True, profile_seconds=2, budget_seconds=60)
            with patch.object(loopback.subprocess, 'run'), \
                 patch.object(loopback, 'clients', return_value=clients), \
                 patch.object(loopback, 'gpu_sample', return_value=sample), \
                 patch.object(loopback, 'OwnedJob') as job:
                with self.assertRaisesRegex(loopback.StopRun, reason):
                    loopback.supervise(args)
                job.assert_not_called()

    def test_new_client(self):
        self.check_rejection({10, 11}, ('gpu-a', 'RTX 3060', 8), 'clients changed')

    def test_device_change(self):
        self.check_rejection({10}, ('gpu-b', 'RTX 3060', 8), 'identity or idle')

    def test_idle_utilization_increase(self):
        self.check_rejection({10}, ('gpu-a', 'RTX 3060', 19), 'identity or idle')


if __name__ == '__main__':
    unittest.main()
