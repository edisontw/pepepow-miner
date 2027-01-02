import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools" / "research"))
from stage10_timing_audit import audit_profile


def profile():
    return {
        "cuda_batch_size": 512, "nonce_count_per_search": 1024,
        "search_metrics_samples_observed": 2,
        "event_counts": {"search_metrics": 2, "nonce_batch_exhausted": 1},
        "summary": {"hashes": 1536, "elapsed_seconds": 2,
                    "active_search_timing_status": "measured",
                    "average_active_search_rate_hps": 768,
                    "whole_session_hashrate_hps": 768},
        "sampled_search_metrics": [
            {"active_search_us": t, "persistent_cuda_request": {
                "gpu_kernel_cuda_event_us": t, "matrix_cache_hit": hit}}
            for t, hit in ((600000, False), (1400000, True))],
    }


class TimingAuditTest(unittest.TestCase):
    def test_partial_final_request(self):
        result = audit_profile(profile(), 512)
        self.assertEqual(result["completed_physical_batches"], 3)
        self.assertEqual(result["matrix_cache_hits"], 1)
        self.assertEqual(result["event_us_per_nonce"], 2000000 / 1536)

    def test_reject_incomplete_samples_and_wrong_denominators(self):
        for field, value in (("search_metrics_samples_observed", 3),
                             ("cuda_batch_size", 1024)):
            data = profile()
            data[field] = value
            with self.assertRaises(ValueError):
                audit_profile(data, 512)
        data = profile()
        data["summary"]["average_active_search_rate_hps"] = 900
        with self.assertRaises(ValueError):
            audit_profile(data, 512)


if __name__ == "__main__":
    unittest.main()
