"""CPU-only checks for the Stage 9 schedule and complete digest validation."""

import hashlib
from collections import deque
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch
import subprocess

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/research'))
from gpu_stage9_acceptance import FOCUSED_PAIRS, FOCUSED_LIMIT, PAIRS, VARIANTS, schedule
from stage9_batch_parity import cases, check_result
from stage9_persistent_probe import check_exhausted
import stage9_persistent_probe as probe


class Stage9Contract(unittest.TestCase):
    def test_schedule_is_bounded_and_reversed(self):
        phases = list(schedule())
        self.assertEqual(phases[0][0], 'parity')
        self.assertEqual(sum(p[3] or 0 for p in phases), 240)
        self.assertEqual(len({p[1] for p in phases}), len(phases))
        for pair in PAIRS:
            self.assertTrue(all(v in VARIANTS for v in pair))
        for index in range(len(PAIRS)):
            names = [p[2] for p in phases if p[1].startswith(f'pair-{index}-')]
            self.assertEqual(names, [*PAIRS[index], *reversed(PAIRS[index])])

    def test_nonce_boundaries_and_templates(self):
        first, last = cases()
        self.assertNotEqual(first[0][:76], last[0][:76])
        self.assertEqual(first[1], 0)
        self.assertEqual(last[1] + last[2], 1 << 32)

    def test_focused_schedule_uses_matching_research_baseline(self):
        phases = list(schedule(True))
        self.assertEqual(phases[0][0], 'probe')
        self.assertLessEqual(sum(p[3] or 0 for p in phases) + 30, FOCUSED_LIMIT)
        self.assertFalse(any(p[2] in ('poll256', 'event256') for p in phases))
        for index, pair in enumerate(FOCUSED_PAIRS):
            names = [p[2] for p in phases if p[1].startswith(f'pair-{index}-')]
            self.assertEqual(names, [*pair, *reversed(pair)])
        self.assertEqual(VARIANTS['research256'][:2], VARIANTS['event512'][:2])
        self.assertEqual(VARIANTS['research256'][:2], VARIANTS['event1024'][:2])

    def test_persistent_exhaustion_is_bound_to_request(self):
        response = {'type': 'search_result', 'status': 'complete',
                    'engine_instance_id': 'pepepow-persistent-cuda-validation', 'request_id': 1,
                    'processed_nonce_count': 2048, 'candidates': []}
        check_exhausted(response, 1, 2048)
        for change in ({'request_id': 2}, {'processed_nonce_count': 1024}, {'candidates': [{}]},
                       {'status': 'error'}):
            with self.assertRaises(ValueError):
                check_exhausted({**response, **change}, 1, 2048)

    def test_persistent_probe_with_cpu_protocol_double(self):
        pending, batches = deque(), []

        def digest(nonce):
            return hashlib.sha256(nonce.to_bytes(4, 'little')).digest()

        class Process:
            stdin = stdout = None
            returncode = None

            def poll(self):
                return self.returncode

            def wait(self, timeout):
                self.returncode = 0
                return 0

            def kill(self):
                self.returncode = -1

        def launch(command, **kwargs):
            batches.append(int(command[3]))
            pending.append({'type': 'ready'})
            return Process()

        def send(_, request):
            kind, ident = request['type'], request.get('request_id')
            common = {'engine_instance_id': probe.ENGINE_ID, 'request_id': ident}
            if kind == 'search' and ident == 1:
                pending.append({**common, 'type': 'search_result', 'status': 'complete',
                                'processed_nonce_count': 2048, 'candidates': []})
            elif kind == 'search' and ident in (2, 3):
                nonce = request['nonce_start']
                timings = dict.fromkeys(('job_prepare_wall_us', 'matrix_prepare_cuda_event_us',
                    'gpu_kernel_cuda_event_us', 'host_to_device_wall_us', 'device_to_host_wall_us',
                    'helper_cpu_candidate_recheck_wall_us'), 0)
                timings.update(matrix_cache_hit=True, helper_verified_candidate_count=1)
                pending.append({**common, 'type': 'search_result', 'status': 'complete',
                    'processed_nonce_count': 1, 'candidates': [{'nonce': nonce, 'digest_hex': digest(nonce).hex()}],
                    'persistent_cuda_timings': timings})
            elif kind == 'cancel':
                pending.append({**common, 'type': 'cancel_ack'})
                pending.append({**common, 'type': 'search_result', 'status': 'cancelled',
                                'processed_nonce_count': 0, 'candidates': []})
            elif kind == 'shutdown':
                pending.append({'type': 'shutdown_ack'})

        with tempfile.TemporaryDirectory() as directory, \
                patch.object(probe.subprocess, 'Popen', side_effect=launch), \
                patch.object(probe, 'oracle_digests', side_effect=lambda _, h, s, n, p: [digest(s+i) for i in range(n)]), \
                patch.object(probe, 'output_reader', return_value=None), \
                patch.object(probe, 'receive', side_effect=lambda _: pending.popleft()), \
                patch.object(probe, 'write_frame', side_effect=send), \
                patch.object(probe.time, 'sleep'), patch.object(probe, 'sha256', return_value='test'):
            probe.run(Path('fake-engine'), Path('fake-oracle'), Path(directory) / 'probe')
        self.assertEqual(batches, [512, 1024])
        self.assertFalse(pending)

    def test_persistent_probe_over_real_cpu_process_pipes(self):
        fixture = Path(__file__).with_name('stage9_cpu_protocol_helper.py').resolve()
        popen = subprocess.Popen

        def launch(command, **kwargs):
            return popen([sys.executable, '-B', str(fixture), *command[1:]], **kwargs)

        def oracle(_, header, start, count, folder):
            return [hashlib.sha256(n.to_bytes(4, 'little')).digest() for n in range(start, start + count)]

        with tempfile.TemporaryDirectory() as directory, \
                patch.object(probe.subprocess, 'Popen', side_effect=launch), \
                patch.object(probe, 'oracle_digests', side_effect=oracle):
            output = Path(directory) / 'probe'
            probe.run(fixture, fixture, output)
            import json
            report = json.loads((output / 'summary.json').read_text(encoding='utf-8'))
            self.assertEqual([c['batch'] for c in report['cases']], [512, 1024])
            self.assertTrue(all(c['cancelled'] and c['shutdown'] for c in report['cases']))

    def test_last_digest_byte_and_missing_nonce_are_rejected(self):
        expected = [hashlib.sha256(bytes([i])).digest() for i in range(2)]
        payload = {'status': 'ok', 'search_status': 'found', 'nonce_start': 7,
                   'nonce_count': 2, 'processed_count': 2, 'batch_size': 512,
                   'candidates': [{'nonce': 7+i, 'digest_hex': d.hex()} for i, d in enumerate(expected)]}
        check_result(payload, 7, 2, 512, expected)
        payload['candidates'][1]['digest_hex'] = (expected[1][:-1] + bytes([expected[1][-1] ^ 1])).hex()
        with self.assertRaises(ValueError):
            check_result(payload, 7, 2, 512, expected)
        payload['candidates'].pop()
        with self.assertRaises(ValueError):
            check_result(payload, 7, 2, 512, expected)


if __name__ == '__main__':
    unittest.main()
