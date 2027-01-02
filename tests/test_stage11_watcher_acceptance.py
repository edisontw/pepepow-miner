"""Synthetic contract tests for the watcher acceptance plan. No GPU is queried."""

import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools/research"))
import gpu_stage11_watcher_acceptance as plan


class WatcherPlanTests(unittest.TestCase):
    def test_worker_requires_supervisor_signal(self):
        with patch.dict(os.environ, {}, clear=True):
            self.assertEqual(plan.worker(Path("unused")), 1)

    def test_pairs_and_commands(self):
        entries = list(plan.schedule())
        self.assertEqual(len({e[1] for e in entries}), len(entries))
        config = {k: k for k in ("control", "candidate", "strict", "diagnostic", "oracle")}
        for batch in (256, 1024):
            pairs = [e[3] for e in entries if e[0] == "profile" and e[2] == batch and e[1].startswith("pair-")]
            self.assertEqual(pairs, ["control", "candidate", "candidate", "control"])
        for kind, _, batch, variant, seconds in entries:
            args = plan.command(kind, batch, variant, seconds, config, Path("output"))
            if kind == "parity":
                self.assertIn("--owner-approved", args)
                continue
            self.assertEqual(args[args.index("--miner") + 1], variant)
            self.assertEqual("--production-batch-optin" in args, batch > 256)
            self.assertEqual(args[args.index("--socket-wait") + 1], "event")
            self.assertIn("persistent" if kind == "profile" else "--owner-approved", args)

    def test_compare_checks_identity_and_denominator(self):
        artifacts = {k: k for k in ("control", "candidate", "strict", "diagnostic", "oracle")}
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "parity").mkdir()
            (root / "parity/summary.json").write_text(json.dumps({
                "status": "pass", "full_digests_per_batch": 10000,
                "engine_sha256": "diagnostic", "oracle_sha256": "oracle",
                "cases": [{"batch": b, "count": 5000} for b in (512, 512, 1024, 1024)]
            }), encoding="utf-8")
            for kind, name, batch, variant, seconds in plan.schedule():
                if kind == "parity":
                    continue
                if kind == "profile":
                    rate = 110 if variant == "candidate" else 100
                    data = {"device": "cuda", "cuda_engine_mode": "persistent",
                            "miner_sha256": variant, "cuda_engine_sha256": "strict",
                            "cpu_oracle_sha256": "oracle", "cuda_batch_size": batch,
                            "socket_wait": "event", "nonce_count_per_search": 1024,
                            "requested_profile_seconds": seconds, "process_exit_code": 130,
                            "fixture_sha256": "fixture", "source_head": "source",
                            "summary": {"stop_reason": "stop_file", "stale_candidates": 0,
                                        "invalid": 0, "pool_errors": 0, "rejected": 0,
                                        "average_active_search_rate_hps": rate,
                                        "whole_session_hashrate_hps": rate,
                                        "hashes": rate * 10, "elapsed_seconds": 10},
                            "timing_distributions": {}}
                else:
                    data = {"status": "pass", "device": "cuda", "cuda_batch_size": batch,
                            "miner_sha256": variant, "engine_sha256": "strict", "oracle_sha256": "oracle",
                            "updates": [{k: 1 for k in ("cancel_observed_ms", "replacement_started_ms",
                                                       "last_notify_to_restart_ms")} for _ in range(30)],
                            "notifications_sent": 91, "stop_to_exit_ms": 2}
                (root / (name + ".json")).write_text(json.dumps(data), encoding="utf-8")
            result = plan.compare(root, artifacts)
            self.assertAlmostEqual(result["gains"]["1024"]["whole_hps"]["median_percent"], 10)
            path = root / "pair-256-0-control.json"
            data = json.loads(path.read_text(encoding="utf-8"))
            data["miner_sha256"] = "candidate"
            path.write_text(json.dumps(data), encoding="utf-8")
            with self.assertRaises(plan.StopRun):
                plan.compare(root, artifacts)
            data["miner_sha256"] = "control"
            data["summary"]["elapsed_seconds"] = 20
            path.write_text(json.dumps(data), encoding="utf-8")
            with self.assertRaises(plan.StopRun):
                plan.compare(root, artifacts)


if __name__ == "__main__":
    unittest.main()
