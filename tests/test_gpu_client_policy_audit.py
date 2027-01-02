"""Adversarial CPU-only cases for the non-authorizing GPU policy proposal."""

import copy
from pathlib import Path
import subprocess
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/research'))
import gpu_client_audit as capture
from gpu_client_policy_audit import evaluate, expected_publisher
from gpu_dxgi_adapters import luid_text, target_luid

ROOTS = {'windows': r'C:\Windows', 'common_files': r'C:\Program Files\Common Files',
         'local_app_data': r'C:\Users\Test\AppData\Local'}


def client(name='lockapp.exe', nvidia_type='G'):
    paths = {
        'lockapp.exe': r'C:\Windows\SystemApps\Microsoft.LockApp_cw5n1h2txyewy\LockApp.exe',
        'tabtip.exe': r'C:\Program Files\Common Files\microsoft shared\ink\TabTip.exe',
        'linecall.exe': r'C:\Users\Test\AppData\Local\LINE\Data\plugin\LineCall\1.2.3.4\LineCall.exe',
    }
    path = paths[name]
    publisher = 'LY Corporation' if name == 'linecall.exe' else 'Microsoft Corporation'
    return {'name': name, 'nvidia_name': name, 'path': path, 'resolved_path': path, 'created_utc': '2026-01-01T00:00:00Z',
            'identity_errors': [], 'nvidia_type': nvidia_type, 'legacy_kind': 'compute_or_unknown',
            'signature': {'path': path, 'status': 'Valid', 'subject': 'CN=Publisher, O=' + publisher,
                          'thumbprint': 'b' * 40, 'sha256': 'a' * 64},
            'engines': [{'instance': 'pid_42_luid_x_engtype_3D', 'adapter_luid': 'target',
                         'utilization': 0}]}


def window(c=None):
    c = c or client()
    return [{'at': i, 'ok': True, 'gpu_uuid': 'gpu', 'target_luid': 'target', 'utilization': 10,
             'clients': {42: copy.deepcopy(c)}, 'unmatched_engines': []} for i in range(0, 31, 2)]


def result(samples):
    return evaluate(samples, ROOTS)


class PolicyTests(unittest.TestCase):
    def test_verified_graphics_is_only_a_review_candidate(self):
        for name in ('lockapp.exe', 'tabtip.exe'):
            r = result(window(client(name)))
            self.assertEqual(r['action'], 'owner_review_only')
            self.assertEqual(r['clients'][42]['category'], 'known_idle_graphics')
            self.assertEqual(r['clients'][42]['action'], 'candidate_for_owner_review')
        line = result(window(client('linecall.exe')))
        self.assertEqual(line['clients'][42]['action'], 'hold_line_call_state_unverified')

    def test_compute_graphics_context_is_never_cleared_by_idle_counters(self):
        r = result(window(client('linecall.exe', 'C+G')))
        self.assertEqual(r['action'], 'hold')
        self.assertEqual(r['clients'][42]['action'], 'hold_unresolved_compute_context')

    def test_line_activity_rechecks_the_entire_window(self):
        samples = window(client('linecall.exe'))
        samples[8]['clients'][42]['engines'][0]['utilization'] = 1
        r = result(samples)
        self.assertEqual(r['clients'][42]['category'], 'known_active_graphics_compute')
        self.assertEqual(r['action'], 'hold')
        self.assertTrue(any(e.get('active') for e in r['events']))

    def test_new_cuda_and_unmatched_activity_stop(self):
        samples = window()
        other = client()
        other.update(name='cuda-worker.exe', path=r'D:\work\cuda-worker.exe', nvidia_type='C')
        samples[4]['clients'][99] = other
        samples[5]['unmatched_engines'] = [{'utilization': 2}]
        r = result(samples)
        self.assertEqual(r['action'], 'hold')
        self.assertIn('unmatched_active_engine', r['reasons'])
        self.assertTrue(any(e['event'] == 'disappeared' and e['pid'] == 99 for e in r['events']))

    def test_pid_reuse_and_identity_conflicts(self):
        for change in ({'created_utc': 'later'}, {'identity_errors': ['PID changed']},
                       {'path': r'D:\fake\LockApp.exe'}, {'resolved_path': r'D:\redirect\LockApp.exe'}):
            samples = window()
            samples[7]['clients'][42].update(change)
            self.assertEqual(result(samples)['action'], 'hold')
        spoof = client('linecall.exe')
        spoof['signature']['subject'] = 'CN=Fake, O=Other Corporation'
        self.assertEqual(result(window(spoof))['action'], 'hold')
        spoof = client('linecall.exe')
        spoof['signature']['status'] = 'NotSigned'
        self.assertEqual(result(window(spoof))['action'], 'hold')
        spoof = client('linecall.exe')
        spoof['signature']['subject'] = r'CN=Fake\, O=LY Corporation, O=Other'
        self.assertEqual(result(window(spoof))['action'], 'hold')
        spoof = client('linecall.exe')
        spoof['nvidia_name'] = 'different.exe'
        self.assertEqual(result(window(spoof))['action'], 'hold')
        self.assertIsNone(expected_publisher('linecall.exe',
            r'C:\Users\Test\AppData\Local\LINE\Data\plugin\LineCall\..\LineCall.exe', ROOTS))

    def test_query_failure_missing_engine_and_unknown_compute(self):
        samples = window()
        samples[3]['ok'] = False
        self.assertIn('query_failure', result(samples)['reasons'])
        samples = window()
        samples[3]['clients'][42]['engines'] = []
        self.assertEqual(result(samples)['clients'][42]['category'], 'ambiguous')
        samples = window()
        samples[3]['clients'][42]['engines'][0]['adapter_luid'] = 'other'
        self.assertEqual(result(samples)['clients'][42]['category'], 'ambiguous')
        samples = window(client('lockapp.exe', 'C'))
        self.assertEqual(result(samples)['clients'][42]['category'], 'unknown_compute')
        samples = window()
        for sample in samples:
            sample['clients'][42]['signature'] = None
        self.assertEqual(result(samples)['action'], 'hold')

    def test_utilization_and_coverage_gates(self):
        samples = window()
        samples[2]['utilization'] = 80
        self.assertEqual(result(samples)['action'], 'owner_review_only')
        for sample in samples:
            sample['utilization'] = 21
        self.assertIn('idle_average_above_20', result(samples)['reasons'])
        samples = window()
        for sample in samples[2:6]:
            sample['utilization'] = 36
        self.assertIn('utilization_above_35_sustained', result(samples)['reasons'])
        self.assertIn('incomplete_sampling_coverage', result(window()[:-1])['reasons'])
        samples = window()
        samples[3]['gpu_uuid'] = 'other'
        self.assertIn('gpu_identity_changed_or_missing', result(samples)['reasons'])

    def test_deadline_and_query_cleanup(self):
        class Clock:
            now = 0
            def clock(self):
                return self.now
            def sleep(self, seconds):
                self.now += seconds
        clock = Clock()
        def slow_sample():
            clock.now += 40
            return {'ok': False}
        samples = capture.collect_window(slow_sample, clock.clock, clock.sleep)
        self.assertLessEqual(len(samples), 2)
        with patch.object(capture.subprocess, 'run', side_effect=subprocess.TimeoutExpired('powershell', 12)):
            self.assertIsNotNone(capture.run_readonly(['powershell'])['error'])

    def test_nvidia_lists_must_agree(self):
        def response(s):
            return {'stdout': s, 'stderr': '', 'error': None, 'exit_code': 0}
        self.assertEqual(capture.parse_clients(response('42, app.exe'),
                         response('Process ID : 42\nType : C+G')), {42: ('app.exe', 'C+G')})
        with self.assertRaises(ValueError):
            capture.parse_clients(response('42, app.exe'), response('Process ID : 43\nType : C'))
        with self.assertRaises(ValueError):
            capture.parse_clients(response('42, app.exe'),
                                  response('Process ID : 42\nType : G\nName : other.exe'))

    def test_dxgi_mapping_requires_one_matching_hardware_adapter(self):
        self.assertEqual(luid_text(-1, 4), '0xFFFFFFFF_0x00000004')
        adapter = {'name': 'GPU', 'vendor': 0x10de, 'flags': 0, 'luid': '0x00000000_0x00000004'}
        self.assertEqual(target_luid('gpu', [adapter]), adapter['luid'])
        for found in ([], [adapter, adapter], [{**adapter, 'flags': 2}], [{**adapter, 'vendor': 1}]):
            with self.assertRaises(ValueError):
                target_luid('GPU', found)


if __name__ == '__main__':
    unittest.main()
