import importlib.util
import hashlib
import json
from pathlib import Path
import sys
import tempfile
import unittest
from types import SimpleNamespace
from unittest import mock


SCRIPT = (Path(__file__).resolve().parents[1] / "tools" / "research" / "r08" /
          "benchmark_cuda_exact_variant.py")
SPEC = importlib.util.spec_from_file_location("benchmark_cuda_exact_variant", SCRIPT)
BENCHMARK = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(BENCHMARK)


class ArtifactIdentityTests(unittest.TestCase):
    def test_identity_records_resolved_path_and_sha256(self):
        with tempfile.TemporaryDirectory() as tmp:
            artifact = Path(tmp) / "stage.exe"
            artifact.write_bytes(b"exact stage bytes")

            identity = BENCHMARK.artifact_identity(artifact)

            self.assertEqual(identity["path"], str(artifact.resolve()))
            self.assertEqual(
                identity["sha256"],
                hashlib.sha256(b"exact stage bytes").hexdigest(),
            )

    def test_same_identity_is_accepted(self):
        identity = {"path": "stage.exe", "sha256": "abc"}
        BENCHMARK.require_same_identity("stage", identity, identity.copy())

    def test_replaced_artifact_is_rejected(self):
        with tempfile.TemporaryDirectory() as tmp:
            artifact = Path(tmp) / "stage.exe"
            artifact.write_bytes(b"first build")
            before = BENCHMARK.artifact_identity(artifact)
            artifact.write_bytes(b"replacement build")
            after = BENCHMARK.artifact_identity(artifact)

            with self.assertRaisesRegex(RuntimeError, "identity changed"):
                BENCHMARK.require_same_identity("stage", before, after)

    def test_path_alias_is_not_treated_as_same_identity(self):
        before = {"path": "build-a/stage.exe", "sha256": "same-bytes"}
        after = {"path": "build-b/stage.exe", "sha256": "same-bytes"}

        with self.assertRaisesRegex(RuntimeError, "identity changed"):
            BENCHMARK.require_same_identity("stage", before, after)


class RunnerArtifactManifestTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        root = Path(self.tmp.name)
        self.oracle = root / "oracle.exe"
        self.test_script = root / "test_harness.py"
        self.reference = root / "strict.exe"
        self.experimental = root / "optimized.exe"
        for path, content in (
            (self.oracle, b"oracle"),
            (self.test_script, b"test harness"),
            (self.reference, b"strict stage"),
            (self.experimental, b"optimized stage"),
        ):
            path.write_bytes(content)
        self.out_dir = root / "run"
        self.argv = [
            str(SCRIPT), "--test-script", str(self.test_script),
            "--oracle", str(self.oracle),
            "--reference-stage", str(self.reference), "--reference-name", "strict",
            "--experimental-stage", str(self.experimental),
            "--experimental-name", "optimized", "--out-dir", str(self.out_dir),
            "--repeats", "3", "--batch-count", "1",
        ]

    @staticmethod
    def fake_child(command, **_kwargs):
        evidence_dir = Path(command[command.index("--evidence-dir") + 1])
        report = {
            "gpu_status": "live",
            "full_digest_parity_passed": True,
            "cases": [{
                "case_id": "batch-template-0",
                "complete_digests_compared": 1,
                "gpu_pipeline_ms": 1.0,
                "kernel_event_intervals_ms": {"digest_calculation": 1.0},
                "gpu_transcript_sha256": "same-transcript",
                "cpu_transcript_sha256": "same-transcript",
            }],
        }
        (evidence_dir / "full-digest-report.json").write_text(
            json.dumps(report), encoding="utf-8")
        return SimpleNamespace(returncode=0, stdout="", stderr="")

    def run_runner(self, child):
        with mock.patch.object(sys, "argv", self.argv), \
                mock.patch.object(BENCHMARK.subprocess, "run", side_effect=child):
            BENCHMARK.main()

    def test_summary_and_run_manifest_capture_per_run_identities(self):
        self.run_runner(self.fake_child)

        manifest = json.loads((self.out_dir / "run-manifest.json").read_text(encoding="utf-8"))
        summary = json.loads(
            (self.out_dir / "paired-benchmark-summary.json").read_text(encoding="utf-8"))
        self.assertEqual(manifest["status"], "complete")
        self.assertEqual(summary["runner_sha256"], BENCHMARK.sha(SCRIPT))
        self.assertEqual(summary["oracle_sha256"], BENCHMARK.sha(self.oracle))
        self.assertEqual(summary["engine_sha256"]["strict"], BENCHMARK.sha(self.reference))
        self.assertEqual(summary["engine_sha256"]["optimized"], BENCHMARK.sha(self.experimental))
        self.assertEqual(len(summary["runs"]), 6)
        self.assertTrue(all("artifact_identity" in run for run in summary["runs"]))

    def test_replacement_during_run_aborts_without_summary(self):
        def replace_engine(command, **kwargs):
            result = self.fake_child(command, **kwargs)
            stage = Path(command[command.index("--device-stage") + 1])
            stage.write_bytes(b"replacement stage")
            return result

        with self.assertRaisesRegex(RuntimeError, "identity changed"):
            self.run_runner(replace_engine)
        self.assertFalse((self.out_dir / "paired-benchmark-summary.json").exists())

    def test_nonempty_output_directory_is_rejected(self):
        self.out_dir.mkdir()
        (self.out_dir / "previous-run.txt").write_text("preserve", encoding="utf-8")

        with self.assertRaises(SystemExit):
            self.run_runner(self.fake_child)

        self.assertTrue((self.out_dir / "previous-run.txt").exists())


if __name__ == "__main__":
    unittest.main()
