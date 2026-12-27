"""CPU-only tests for GPU attribution and the supervised acceptance stop path."""

import contextlib
import io
import json
import os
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
    return {'path': r'C:\Windows\chrome.exe', 'created_utc': '2026-12-26T00:00:00+00:00',
            'creation_ticks': 123, 'errors': []}


def observation(raw, names):
    def named_identity(pid):
        return {**identity(pid), 'path': 'C:\\Windows\\' + names[pid]}
    return attribution.observe(lambda: query(raw), lambda: names, named_identity)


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
        self.assertEqual(first['clients'][42]['kind'], 'compute_or_unknown')
        self.assertNotEqual(first['clients'][42]['identity_status'], 'present')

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
            ('42, [Insufficient Permissions]', {}, 'compute_or_unknown', 'absent'),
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

    def test_incomplete_and_conflicting_desktop_identity_fails_closed(self):
        for changes in ({'path': None}, {'creation_ticks': None}, {'created_utc': None},
                        {'errors': ['access denied']}, {'path': r'C:\Other\chrome.exe'}):
            raw = r'42, C:\Windows\chrome.exe'
            result = attribution.observe(lambda: query(raw), lambda: {42: 'chrome.exe'},
                                         lambda pid: {**identity(pid), **changes})
            self.assertEqual(result['clients'][42]['kind'], 'compute_or_unknown')

    def test_same_identity_uses_exact_creation_ticks(self):
        first = identity(42)
        self.assertTrue(attribution.same_identity(first, dict(first)))
        self.assertFalse(attribution.same_identity(first, {**first, 'creation_ticks': 124}))

    def test_transient_and_sustained_utilization(self):
        high = attribution.sustained_high(None, 80, 0)
        self.assertFalse(attribution.high_too_long(high, 4.9))
        self.assertTrue(attribution.high_too_long(high, 5))
        self.assertIsNone(attribution.sustained_high(high, 35, 5))
        self.assertEqual(attribution.sustained_high(None, 36, 6), 6)

    def run_supervisor(self, observations, expected_reason, expect_job, membership=None, active_utilization=10):
        class Clock:
            value = 0

            def monotonic(self):
                return self.value

            def sleep(self, seconds):
                self.value += seconds

        clock = Clock()
        job = Mock()
        job.contains_identity.side_effect = membership or (lambda pid, client: False)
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
                 patch.object(supervisor, 'telemetry', side_effect=lambda: {
                     'uuid': 'test', 'utilization': active_utilization if clock.value >= 30 else 10,
                     'temperature_c': 30}), \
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

    def test_desktop_compute_client_stops_even_with_complete_identity(self):
        self.run_supervisor(lambda: observation('42, chrome.exe', {42: 'chrome.exe'}),
                            'unidentified', False)

    def test_competing_client_stops_during_owned_work_and_preserves_global(self):
        calls = 0

        def observations():
            nonlocal calls
            calls += 1
            if calls <= 60:
                return observation('', {})
            return observation('42, worker.exe\n43, chrome.exe', {42: 'worker.exe', 43: 'chrome.exe'})

        report = self.run_supervisor(observations, 'unidentified', True,
                                     lambda pid, client: pid == 42, 80)
        self.assertEqual(report['samples'][-1]['utilization'], 80)
        self.assertIn('43', report['stop_clients'])

    def test_owned_global_is_not_reported_as_unowned(self):
        calls = 0

        def observations():
            nonlocal calls
            calls += 1
            return observation('', {}) if calls <= 60 else observation('42, worker.exe', {42: 'worker.exe'})

        report = self.run_supervisor(observations, 'time budget', True, lambda pid, client: pid == 42, 80)
        self.assertTrue(report['samples'][-1]['owned_gpu'])
        self.assertEqual(report['samples'][-1]['utilization'], 80)
        self.assertIsNone(report['samples'][-1]['unowned_utilization'])

    def test_high_global_without_verified_owned_client_stops(self):
        self.run_supervisor(lambda: observation('', {}), 'without a verified owned client', True,
                            active_utilization=80)

    def test_safety_signal_cleans_up_owned_job(self):
        calls = 0

        def observations():
            nonlocal calls
            calls += 1
            if calls == 61:
                (supervisor.ROOT / 'build/run/safety-stop').write_text('cancel requested', encoding='utf-8')
            return observation('', {})

        self.run_supervisor(observations, 'cancel requested', True)

    def test_membership_query_failure_stops_and_retains_evidence(self):
        calls = 0

        def observations():
            nonlocal calls
            calls += 1
            return observation('', {}) if calls <= 60 else observation('42, worker.exe', {42: 'worker.exe'})

        def denied(pid, client):
            raise OSError('membership denied')

        report = self.run_supervisor(observations, 'membership denied', True, denied)
        self.assertEqual(report['stop_observation']['clients']['42']['name'], 'worker.exe')

    def test_pid_reuse_after_disappearance_stops_owned_work(self):
        calls = 0

        def observations():
            nonlocal calls
            calls += 1
            if calls <= 60 or calls == 62:
                return observation('', {})
            result = observation('42, worker.exe', {42: 'worker.exe'})
            if calls > 62:
                result['clients'][42]['creation_ticks'] += 1
            return result

        self.run_supervisor(observations, 'reused', True, lambda pid, client: True)

    @unittest.skipUnless(sys.platform == 'win32', 'Windows process handles and jobs required')
    def test_native_job_membership_uses_process_identity(self):
        from gpu_throughput_loopback import OwnedJob

        job = OwnedJob()
        child = None
        try:
            child = subprocess.Popen([sys.executable, '-B', '-c', 'import sys; sys.stdin.readline()'],
                                     stdin=subprocess.PIPE)
            job.assign(child)
            identity = attribution.windows_identity(child.pid)
            self.assertTrue(job.contains_identity(child.pid, identity))
            self.assertFalse(job.contains_identity(os.getpid(), attribution.windows_identity(os.getpid())))
            with self.assertRaises(OSError):
                job.contains_identity(child.pid, {**identity, 'creation_ticks': identity['creation_ticks'] + 1})
        finally:
            job.close()
            if child is not None:
                if child.poll() is None:
                    child.kill()
                child.wait(timeout=5)
                child.stdin.close()


if __name__ == '__main__':
    unittest.main()
