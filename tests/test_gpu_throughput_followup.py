import importlib.util
from pathlib import Path
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('followup', ROOT / 'tools/gpu_throughput_followup.py')
followup = importlib.util.module_from_spec(spec)
spec.loader.exec_module(followup)


class FollowupTests(unittest.TestCase):
    def test_fixed_idle_ceiling_and_identity(self):
        baseline = {'gpu_uuid': 'gpu-a', 'utilization_percent': 10}
        for sample in (('gpu-a', 'RTX 3060', 10), ('gpu-a', 'RTX 3060', 20)):
            self.assertEqual(followup.bounded_sample(lambda: sample, baseline)(), sample)
        for sample in (('gpu-a', 'RTX 3060', 21), ('gpu-b', 'RTX 3060', 0)):
            with self.assertRaises(ValueError):
                followup.bounded_sample(lambda: sample, baseline)()

    def test_deadline_stops_only_owned_child(self):
        with tempfile.TemporaryFile() as log:
            code, timed_out = followup.run_with_deadline([sys.executable, '-c', 'pass'], log, 5)
            self.assertEqual(code, 0)
            self.assertFalse(timed_out)
            code, timed_out = followup.run_with_deadline(
                [sys.executable, '-c', 'import time; time.sleep(30)'], log, 0.2)
            self.assertTrue(timed_out)
            self.assertNotEqual(code, 0)

    def test_command_is_profiles_only(self):
        command = followup.supervisor_command(Path('manifest'), Path('output'))
        self.assertIn('--profiles-only', command)
        self.assertEqual(command[command.index('--profile-seconds') + 1], '6')
        self.assertEqual(command[command.index('--budget-seconds') + 1], '110')
        self.assertNotIn('--contracts-only', command)


if __name__ == '__main__':
    unittest.main()
