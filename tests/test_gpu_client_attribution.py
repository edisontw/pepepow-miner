"""CPU-only tests for GPU attribution and the supervised acceptance stop path."""

import contextlib
import io
import json
from pathlib import Path
import subprocess
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/research'))
import gpu_client_attribution as attribution
import gpu_stage9_acceptance as supervisor


def query(text='', code=0, error=None):
    return {'command': ['nvidia-smi'], 'exit_code': code, 'stdout': text,
            'stderr': 'query error' if code else '', 'error': error}


def identity(_pid):
    return {'path': None, 'created_utc': '2026-12-26T00:00:00+00:00', 'errors': ['path denied']}


def observation(raw, names):
    return attribution.observe(lambda: query(raw), lambda: names, identity)


class AttributionTests(unittest.TestCase):
    def test_appearance_disappearance_and_pid_reuse(self):
        history = attribution.ClientHistory()
        first = observation('42, [Insufficient Permissions]', {42: 'chrome.exe'})
        history.record(first)
        history.record(first)
        history.record(observation('', {}))
        second = observation('42, worker.exe', {42: 'worker.exe'})
        history.record(second)
        reused = observation('42, chrome.exe', {42: 'chrome.exe'})
        history.record(reused)
        self.assertEqual([e['event'] for e in history.events],
                         ['appeared', 'disappeared', 'appeared', 'identity_changed'])
        self.assertEqual(second['clients'][42]['kind'], 'compute_or_unknown')
        self.assertEqual(first['clients'][42]['identity_status'], 'present')
        self.assertIn('path denied', first['clients'][42]['errors'])

    def test_creation_time_change_detects_same_name_pid_reuse(self):
        history = attribution.ClientHistory()
        first = observation('42, chrome.exe', {42: 'chrome.exe'})
        history.record(first)
        second = observation('42, chrome.exe', {42: 'chrome.exe'})
        second['clients'][42]['created_utc'] = 'later'
        history.record(second)
        self.assertEqual(history.events[-1]['event'], 'identity_changed')

    def test_unknown_conflict_and_absent_are_distinct(self):
        for raw, names, kind, status in (
            ('42, mystery.exe', {42: 'mystery.exe'}, 'compute_or_unknown', 'present'),
            ('42, chrome.exe', {42: 'worker.exe'}, 'compute_or_unknown', 'identity_conflict'),
            ('42, [Insufficient Permissions]', {}, 'stale', 'absent'),
            ('42, [Unknown Error]', {42: 'chrome.exe'}, 'compute_or_unknown', 'unrecognized_nvidia_identity'),
            ('42, chrome.exe', {}, 'compute_or_unknown', 'absent'),
        ):
            client = observation(raw, names)['clients'][42]
            self.assertEqual((client['kind'], client['identity_status']), (kind, status))

    def test_query_and_parse_errors_preserve_raw_evidence(self):
        for q in (query('partial output', 1), {**query(), 'stderr': 'driver error'},
                  query('42, bad, extra'), query('42, a\n42, a')):
            with self.assertRaises(attribution.ObservationError) as caught:
                attribution.observe(lambda: q, lambda: {42: 'a'}, identity)
            self.assertEqual(caught.exception.evidence['query'], q)
        with patch.object(attribution.subprocess, 'run', side_effect=subprocess.TimeoutExpired('nvidia-smi', 5)):
            with self.assertRaises(attribution.ObservationError) as caught:
                attribution.observe()
        self.assertIn('timed out', caught.exception.evidence['query']['error'])

    def test_transient_and_sustained_utilization(self):
        high = attribution.sustained_high(None, 80, 0)
        self.assertFalse(attribution.high_too_long(high, 4.9))
        self.assertTrue(attribution.high_too_long(high, 5))
        self.assertIsNone(attribution.sustained_high(high, 35, 5))
        self.assertEqual(attribution.sustained_high(None, 36, 6), 6)

    def run_supervisor(self, observations, expected_reason, expect_job):
        class Clock:
            value = 0

            def monotonic(self):
                return self.value

            def sleep(self, seconds):
                self.value += seconds

        clock = Clock()
        job = Mock()
        job.contains.return_value = False
        process = Mock()
        process.stdin = io.StringIO()
        process.poll.return_value = None
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory).resolve()
            build = root / 'build'
            build.mkdir()
            binary = build / 'binary'
            binary.touch()
            output = build / 'run'
            with patch.object(supervisor, 'ROOT', root), \
                 patch.object(supervisor, 'time', clock), \
                 patch.object(supervisor, 'sha256', return_value='fixed'), \
                 patch.object(supervisor, 'telemetry', return_value={
                     'uuid': 'test', 'utilization': 10, 'temperature_c': 30}), \
                 patch.object(supervisor, 'observe', side_effect=observations), \
                 patch.object(supervisor, 'OwnedJob', return_value=job) as make_job, \
                 patch.object(supervisor.subprocess, 'Popen', return_value=process), \
                 contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(supervisor.run(output, {'production': binary}), 1)
            report = json.loads((output / 'summary.json').read_text(encoding='utf-8'))
        self.assertIn(expected_reason, report['reason'])
        self.assertEqual(make_job.called, expect_job)
        self.assertEqual(job.close.called, expect_job)
        self.assertEqual(process.kill.called, expect_job)
        return report

    def test_unknown_stops_before_worker_and_retains_raw(self):
        unknown = observation('42, mystery.exe', {42: 'mystery.exe'})
        report = self.run_supervisor(lambda: unknown, 'unidentified', False)
        self.assertEqual(report['stop_observation']['query']['stdout'], '42, mystery.exe')
        self.assertEqual(report['client_history'][0]['event'], 'appeared')

    def test_query_failure_stops_and_preserves_evidence(self):
        evidence = {'observed_utc': 'now', 'query': query('partial', 1), 'clients': {}}
        report = self.run_supervisor(attribution.ObservationError('NVIDIA client query failed', evidence),
                                     'query failed', False)
        self.assertEqual(report['stop_observation'], evidence)

    def test_deadline_closes_only_owned_job(self):
        self.run_supervisor(lambda: observation('', {}), 'time budget', True)


if __name__ == '__main__':
    unittest.main()
