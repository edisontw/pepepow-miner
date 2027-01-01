"""CPU-only checks for request timing residual accounting."""

from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/research'))
import stage11_host_residual_audit as audit


def profile():
    return {'threads': 1, 'cuda_engine_mode': 'persistent', 'sampled_search_metrics': [
        {'cuda_child_wait_us': 100, 'worker_execution_us': 130,
         'persistent_cuda_request': {'gpu_kernel_cuda_event_us': 80, 'matrix_cache_hit': False}},
        {'cuda_child_wait_us': 90, 'worker_execution_us': 110,
         'persistent_cuda_request': {'gpu_kernel_cuda_event_us': 85, 'matrix_cache_hit': True}}]}


class ResidualTests(unittest.TestCase):
    @patch.object(audit, 'audit_profile')
    def test_per_request_subtraction_and_cache_groups(self, _validate):
        result = audit.residuals(profile(), 512)
        self.assertEqual(result['cold']['wait_minus_event']['median_us'], 20)
        self.assertEqual(result['warm']['worker_minus_wait']['median_us'], 20)

    @patch.object(audit, 'audit_profile')
    def test_negative_residual_is_flagged_not_clamped(self, _validate):
        data = profile()
        data['sampled_search_metrics'][1]['persistent_cuda_request']['gpu_kernel_cuda_event_us'] = 95
        result = audit.residuals(data, 512)['warm']
        self.assertEqual(result['inconsistent'], 1)
        self.assertEqual(result['wait_minus_event']['median_us'], -5)

    @patch.object(audit, 'audit_profile')
    def test_rejects_multiworker_and_invalid_timing(self, _validate):
        data = profile()
        data['threads'] = 2
        with self.assertRaises(ValueError):
            audit.residuals(data, 512)
        data['threads'] = 1
        data['sampled_search_metrics'][0]['cuda_child_wait_us'] = -1
        with self.assertRaises(ValueError):
            audit.residuals(data, 512)


if __name__ == '__main__':
    unittest.main()
