#!/usr/bin/env python3
"""Repeat exact full-digest CUDA measurements and aggregate CUDA-event rates."""
import argparse
import datetime
import hashlib
import json
import os
import pathlib
import statistics
import subprocess
import sys
import time


def sha(path):
    digest = hashlib.sha256()
    with pathlib.Path(path).open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--test-script", required=True, type=pathlib.Path)
    p.add_argument("--oracle", required=True, type=pathlib.Path)
    p.add_argument("--reference-stage", required=True, type=pathlib.Path)
    p.add_argument("--reference-name", default="strict",
                   help="label for the reference engine in reports")
    p.add_argument("--experimental-stage", required=True, type=pathlib.Path)
    p.add_argument("--experimental-name", default="zero_vector_skip",
                   help="label for the experimental engine in reports")
    p.add_argument("--out-dir", required=True, type=pathlib.Path)
    p.add_argument("--repeats", type=int, default=8)
    p.add_argument("--batch-count", type=int, default=10000)
    p.add_argument("--cuda-bin", type=pathlib.Path)
    p.add_argument("--transform-bin", type=pathlib.Path)
    a = p.parse_args()
    if a.repeats < 3 or not 1 <= a.batch_count <= 10000:
        p.error("repeats must be >=3 and batch-count must be in 1..10000")

    a.out_dir.mkdir(parents=True, exist_ok=True)
    env = os.environ.copy()
    paths = [str(x) for x in (a.cuda_bin, a.transform_bin) if x]
    if paths:
        env["PATH"] = os.pathsep.join(paths + [env.get("PATH", "")])
    for label in (a.reference_name, a.experimental_name):
        if not label or any(c not in "abcdefghijklmnopqrstuvwxyz0123456789_-" for c in label):
            p.error("engine names must contain lowercase letters, digits, '_' or '-'")
    reference = a.reference_name
    experimental = a.experimental_name
    engines = {reference: a.reference_stage,
               experimental: a.experimental_stage}
    runs = []
    paired = {}
    for rep in range(1, a.repeats + 1):
        order = [reference, experimental]
        if rep % 2 == 0:
            order.reverse()
        paired[rep] = {}
        for engine in order:
            out = a.out_dir / f"rep-{rep:02d}-{engine}"
            out.mkdir(parents=True, exist_ok=True)
            command = [
                sys.executable, str(a.test_script),
                "--oracle", str(a.oracle), "--device-stage", str(engines[engine]),
                "--batch-start", "0", "--batch-count", str(a.batch_count),
                "--batch-template-count", "4", "--evidence-dir", str(out),
            ]
            started = time.monotonic()
            result = subprocess.run(command, cwd=a.out_dir, env=env,
                                    text=True, capture_output=True, check=False)
            wall = time.monotonic() - started
            (out.with_suffix(".stdout.txt")).write_text(
                f"$ {' '.join(command)}\nexit_code={result.returncode}\n"
                f"wall_seconds={wall:.6f}\n\n{result.stdout}\n{result.stderr}",
                encoding="utf-8",
            )
            if result.returncode:
                raise RuntimeError(f"{engine} rep {rep} failed: {result.stderr[-1200:]}")
            report_path = out / "full-digest-report.json"
            report = json.loads(report_path.read_text(encoding="utf-8"))
            if report.get("gpu_status") != "live" or not report.get("full_digest_parity_passed"):
                raise RuntimeError(f"{engine} rep {rep} did not pass live full-digest parity")
            cases = [c for c in report["cases"] if c["case_id"].startswith("batch-template-")]
            for case in report["cases"]:
                if case["gpu_transcript_sha256"] != case["cpu_transcript_sha256"]:
                    raise RuntimeError(f"{engine} rep {rep} mismatch in {case['case_id']}")
            count = sum(c["complete_digests_compared"] for c in cases)
            pipeline_ms = sum(c["gpu_pipeline_ms"] for c in cases)
            digest_ms = sum(c["kernel_event_intervals_ms"]["digest_calculation"] for c in cases)
            item = {
                "rep": rep, "engine": engine, "order": order,
                "wall_seconds_including_oracle_and_host_overhead": round(wall, 6),
                "pipeline_ms": pipeline_ms, "digest_kernel_ms": digest_ms,
                "pipeline_digests_per_second": count * 1000 / pipeline_ms,
                "digest_kernel_digests_per_second": count * 1000 / digest_ms,
                "case_pipeline_ms": {c["case_id"]: c["gpu_pipeline_ms"] for c in cases},
                "case_digest_kernel_ms": {
                    c["case_id"]: c["kernel_event_intervals_ms"]["digest_calculation"]
                    for c in cases},
                "case_transcript_sha256": {
                    c["case_id"]: c["gpu_transcript_sha256"] for c in cases},
                "report_sha256": sha(report_path), "evidence_dir": str(out),
            }
            paired[rep][engine] = item
            runs.append(item)
            print(f"rep={rep} engine={engine} pipeline_hps={item['pipeline_digests_per_second']:.2f} "
                  f"digest_hps={item['digest_kernel_digests_per_second']:.2f} wall_s={wall:.2f}",
                  flush=True)
        if paired[rep][reference]["case_transcript_sha256"] != paired[rep][experimental]["case_transcript_sha256"]:
            raise RuntimeError(f"cross-engine transcript mismatch in rep {rep}")

    reference_rates = [paired[n][reference]["pipeline_digests_per_second"] for n in paired]
    optimized = [paired[n][experimental]["pipeline_digests_per_second"] for n in paired]
    speedup = [paired[n][experimental]["pipeline_digests_per_second"] /
               paired[n][reference]["pipeline_digests_per_second"] for n in paired]
    reference_digest = [paired[n][reference]["digest_kernel_digests_per_second"] for n in paired]
    optimized_digest = [paired[n][experimental]["digest_kernel_digests_per_second"] for n in paired]
    result = {
        "schema_version": 1,
        "created_utc": datetime.datetime.now(datetime.timezone.utc).isoformat(),
        "device": "NVIDIA RTX 3060 sm_86",
        "measurement_scope": (
            "CUDA-event pipeline rate across four 2,500-nonce templates; sums prepare, "
            "matrix, and digest kernel intervals. Excludes CPU oracle, host setup, "
            "allocations, transfers, and output; not miner accepted hashrate."
        ),
        "repeats": a.repeats, "batch_count": a.batch_count,
        "reference_name": reference,
        "experimental_name": experimental,
        "order_policy": "alternating engine order by repetition",
        "oracle_sha256": sha(a.oracle), "test_script_sha256": sha(a.test_script),
        "engine_sha256": {name: sha(path) for name, path in engines.items()},
        f"{reference}_pipeline_median_digests_per_second": statistics.median(reference_rates),
        f"{experimental}_pipeline_median_digests_per_second": statistics.median(optimized),
        "paired_pipeline_speedup_median_percent": (statistics.median(speedup) - 1) * 100,
        f"{reference}_digest_kernel_median_digests_per_second": statistics.median(reference_digest),
        f"{experimental}_digest_kernel_median_digests_per_second": statistics.median(optimized_digest),
        "paired_speedup_percent_by_repetition": {
            str(n): (speedup[n - 1] - 1) * 100 for n in paired},
        "runs": runs,
    }
    report = a.out_dir / "paired-benchmark-summary.json"
    report.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(f"summary={report}")
    print(f"{reference}_pipeline_median_hps={result[f'{reference}_pipeline_median_digests_per_second']:.2f}")
    print(f"{experimental}_pipeline_median_hps={result[f'{experimental}_pipeline_median_digests_per_second']:.2f}")
    print(f"paired_pipeline_speedup_median_percent={result['paired_pipeline_speedup_median_percent']:.3f}")


if __name__ == "__main__":
    main()
