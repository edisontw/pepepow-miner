#!/usr/bin/env python3
"""Compare every frozen million-corpus GPU digest to pinned Core and strict CSV."""
import argparse
import contextlib
import csv
import datetime
import hashlib
import importlib.util
import json
import pathlib
import subprocess
import struct
import sys

UINT32_MAX = (1 << 32) - 1
CORE_SHA = "bc08108ceccd957c79040dc7fedc1d56d8d47f97"
OPENLIBM_SHA = "9fbeafcd4f1b6ef6aa3946c1c8faead50f38a94d"


def sha(path):
    h = hashlib.sha256()
    with pathlib.Path(path).open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            h.update(block)
    return h.hexdigest()


def meets_target(digest, bits):
    return all(
        (digest[31 - bit // 8] & (1 << (7 - bit % 8))) == 0
        for bit in range(bits)
    )


def load_test_module(path):
    sys.path.insert(0, str(path.resolve().parent))
    spec = importlib.util.spec_from_file_location("cuda_digest_test", path)
    if spec is None or spec.loader is None:
        raise RuntimeError("cannot load the pinned-CUDA digest test module")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def ranges_for(row):
    count = int(row["nonce_count"])
    nonces = list(range(count - 2)) + [UINT32_MAX - 1, UINT32_MAX]
    pinned_text = row.get("pinned_nonce", "").strip()
    if pinned_text:
        pinned = int(pinned_text)
        if not 0 <= pinned <= UINT32_MAX:
            raise RuntimeError(f"invalid pinned nonce in job {row['job']}")
        if pinned not in nonces:
            nonces[count - 3] = pinned
    if len(nonces) != count or len(set(nonces)) != count:
        raise RuntimeError(f"invalid nonce schedule in job {row['job']}")
    ordinary = nonces[:count - 2]
    if ordinary == list(range(count - 2)):
        ranges = [(0, count - 2)]
    else:
        if ordinary[:-1] != list(range(count - 3)):
            raise RuntimeError(f"unsupported pinned nonce placement in job {row['job']}")
        ranges = [(0, count - 3), (ordinary[-1], 1)]
    ranges.append((UINT32_MAX - 1, 2))
    return ranges


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--test-script", required=True, type=pathlib.Path)
    parser.add_argument("--oracle", required=True, type=pathlib.Path)
    parser.add_argument("--device-stage", required=True, type=pathlib.Path)
    parser.add_argument("--corpus", required=True, type=pathlib.Path)
    parser.add_argument("--manifest", required=True, type=pathlib.Path)
    parser.add_argument("--strict-reference", required=True, type=pathlib.Path)
    parser.add_argument("--out-dir", required=True, type=pathlib.Path)
    args = parser.parse_args()

    args.out_dir.mkdir(parents=True, exist_ok=True)
    test = load_test_module(args.test_script)
    manifest = json.loads(args.manifest.read_text(encoding="utf-8"))
    schedule_hash = hashlib.sha256()
    oracle_stream_hash = hashlib.sha256()
    gpu_stream_hash = hashlib.sha256()
    strict_stream_hash = hashlib.sha256()
    total = 0
    mismatch_count = 0
    target_bits = (4, 8, 12)
    target_counts = {
        bits: {"core_positive": 0, "true_positive": 0, "false_negative": 0,
               "false_positive": 0}
        for bits in target_bits
    }
    mismatch_path = args.out_dir / "cuda-mismatches.csv"
    mismatch_file = mismatch_path.open("w", newline="", encoding="utf-8")
    mismatch_writer = csv.writer(mismatch_file)
    mismatch_writer.writerow(["job", "nonce", "header_hex", "core_digest", "gpu_digest"])
    pipeline_ms = 0.0
    digest_kernel_ms = 0.0
    segments = []
    resource_snapshot = None
    device_snapshot = None
    failure = None

    with args.strict_reference.open(newline="", encoding="utf-8") as strict_file:
        strict_rows = csv.DictReader(strict_file)
        if strict_rows.fieldnames != ["job", "nonce", "digest"]:
            raise RuntimeError("unexpected strict-reference CSV schema")
        strict_row = next(strict_rows, None)
        with args.corpus.open(newline="", encoding="utf-8") as corpus_file:
            templates = csv.DictReader(corpus_file)
            required = {"job", "header_nonce_zero", "nonce_count", "pinned_nonce"}
            if not required.issubset(templates.fieldnames or []):
                raise RuntimeError("corpus template CSV is missing required fields")
            with contextlib.redirect_stdout(open(args.out_dir / "test-helper.log", "w", encoding="utf-8")):
                for template in templates:
                    job = int(template["job"])
                    header = bytes.fromhex(template["header_nonce_zero"])
                    if len(header) != 80:
                        raise RuntimeError(f"invalid header size for job {job}")
                    ranges = ranges_for(template)
                    nonce_count = int(template["nonce_count"])
                    if nonce_count != 2500:
                        raise RuntimeError(f"unexpected nonce count for job {job}")
                    for index, (start, count) in enumerate(ranges):
                        case = f"job-{job:04d}-segment-{index:02d}"
                        cpu_path = args.out_dir / f"cpu-{case}.bin"
                        try:
                            cpu = test.oracle_digests(
                                str(args.oracle), header, start, count, cpu_path
                            )
                            for offset, oracle_digest in enumerate(cpu):
                                nonce = start + offset
                                if strict_row is None:
                                    raise RuntimeError("strict-reference CSV ended early")
                                strict_digest = bytes.fromhex(strict_row["digest"])
                                if (int(strict_row["job"]) != job or
                                        int(strict_row["nonce"]) != nonce or
                                        strict_digest != oracle_digest):
                                    raise RuntimeError(
                                        "oracle/strict CSV mismatch "
                                        f"job={job} nonce={nonce} "
                                        f"oracle={oracle_digest.hex()} "
                                        f"strict={strict_digest.hex()}"
                                    )
                                schedule_hash.update(struct.pack("<I", job))
                                schedule_hash.update(header)
                                schedule_hash.update(struct.pack("<I", nonce))
                                strict_stream_hash.update(strict_digest)
                                strict_row = next(strict_rows, None)
                            oracle_bytes = b"".join(cpu)
                            oracle_stream_hash.update(oracle_bytes)
                            gpu_path = args.out_dir / f"gpu-{case}-{start}-{count}.bin"
                            completed = subprocess.run(
                                [
                                    str(args.device_stage), "--header-hex", header.hex(),
                                    "--nonce-start", str(start), "--nonce-count", str(count),
                                    "--output", str(gpu_path),
                                ],
                                capture_output=True, text=True, timeout=240, check=False,
                            )
                            device = test.validate_success(completed, start, count)
                            gpu = test.read_transcript(gpu_path, count)
                            gpu_bytes = b"".join(gpu)
                            gpu_stream_hash.update(gpu_bytes)
                            segment_mismatches = 0
                            for offset, (oracle_digest, gpu_digest) in enumerate(zip(cpu, gpu)):
                                if oracle_digest != gpu_digest:
                                    mismatch_writer.writerow([
                                        job, start + offset, header.hex(),
                                        oracle_digest.hex(), gpu_digest.hex(),
                                    ])
                                    segment_mismatches += 1
                                for bits in target_bits:
                                    core_match = meets_target(oracle_digest, bits)
                                    gpu_match = meets_target(gpu_digest, bits)
                                    counts = target_counts[bits]
                                    counts["core_positive"] += int(core_match)
                                    counts["true_positive"] += int(core_match and gpu_match)
                                    counts["false_negative"] += int(core_match and not gpu_match)
                                    counts["false_positive"] += int(not core_match and gpu_match)
                            mismatch_count += segment_mismatches
                            if resource_snapshot is None:
                                resource_snapshot = device["kernel_resources"]
                                device_snapshot = {
                                    "device": device["device"],
                                    "cuda_versions": device["cuda_versions"],
                                    "warp_size": device["warp_size"],
                                    "kernel_resource_model": device["kernel_resource_model"],
                                }
                            pipeline_ms += device["gpu_pipeline_ms"]
                            digest_kernel_ms += device["kernel_event_intervals_ms"][
                                "digest_calculation"
                            ]
                            total += count
                            segments.append({
                                "job": job, "start": start, "count": count,
                                "mismatch_count": segment_mismatches,
                                "oracle_sha256": hashlib.sha256(oracle_bytes).hexdigest(),
                                "gpu_sha256": hashlib.sha256(gpu_bytes).hexdigest(),
                                "gpu_pipeline_ms": device["gpu_pipeline_ms"],
                                "digest_calculation_ms":
                                    device["kernel_event_intervals_ms"]["digest_calculation"],
                            })
                        except Exception as error:
                            failure = {
                                "job": job, "header_hex": header.hex(),
                                "start": start, "count": count,
                                "oracle_transcript_path": str(cpu_path),
                                "error": str(error),
                            }
                            raise
                    if (job + 1) % 25 == 0:
                        print(f"templates={job + 1} digests={total}", flush=True)

        if strict_row is not None:
            raise RuntimeError(f"strict-reference has extra row at job {strict_row['job']}")

    if total != 1_000_000:
        raise RuntimeError(f"expected 1,000,000 compared nonces, got {total}")
    if schedule_hash.hexdigest() != manifest["expanded_schedule_sha256"]:
        raise RuntimeError("expanded nonce schedule hash differs from manifest")
    if oracle_stream_hash.hexdigest() != strict_stream_hash.hexdigest():
        raise RuntimeError("pinned Core and strict transcript stream hashes differ")
    mismatch_file.close()
    if mismatch_count == 0 and gpu_stream_hash.hexdigest() != oracle_stream_hash.hexdigest():
        raise RuntimeError("GPU stream hash differs despite zero reported digest mismatches")
    for bits, counts in target_counts.items():
        positive = counts["core_positive"]
        counts["candidate_recall"] = (
            counts["true_positive"] / positive if positive else None
        )

    report = {
        "status": "match" if mismatch_count == 0 else "mismatch",
        "scope": "one million full 32-byte GPU digests compared to pinned Core/OpenLibm and strict transcript",
        "created_utc": datetime.datetime.now(datetime.timezone.utc).isoformat(),
        "core_sha": CORE_SHA,
        "openlibm_sha": OPENLIBM_SHA,
        "oracle_executable_sha256": sha(args.oracle),
        "device_executable_sha256": sha(args.device_stage),
        "test_script_sha256": sha(args.test_script),
        "corpus_csv_sha256": sha(args.corpus),
        "corpus_manifest_sha256": sha(args.manifest),
        "strict_reference_csv_sha256": sha(args.strict_reference),
        "expanded_schedule_sha256": schedule_hash.hexdigest(),
        "nonce_count": total,
        "segments": len(segments),
        "mismatch_count": mismatch_count,
        "mismatch_csv_sha256": sha(mismatch_path),
        "target_candidate_recall": target_counts,
        "oracle_digest_stream_sha256": oracle_stream_hash.hexdigest(),
        "strict_digest_stream_sha256": strict_stream_hash.hexdigest(),
        "gpu_digest_stream_sha256": gpu_stream_hash.hexdigest(),
        "gpu_event_pipeline_ms_sum": pipeline_ms,
        "gpu_event_pipeline_digests_per_second": total * 1000.0 / pipeline_ms,
        "digest_kernel_ms_sum": digest_kernel_ms,
        "digest_kernel_digests_per_second": total * 1000.0 / digest_kernel_ms,
        "timing_scope": "sum of per-segment CUDA event pipeline intervals; excludes process setup and CPU oracle",
        "device_snapshot": device_snapshot,
        "kernel_resources": resource_snapshot,
        "segment_reports": segments,
    }
    report_path = args.out_dir / "cuda-million-parity-report.json"
    report_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(f"{total} GPU digests compared; mismatch_count={mismatch_count}")
    for bits, counts in target_counts.items():
        print(f"target_bits={bits} core_candidates={counts['core_positive']} "
              f"true_positive={counts['true_positive']} "
              f"false_negative={counts['false_negative']} "
              f"false_positive={counts['false_positive']}")
    print(f"pipeline_hps={report['gpu_event_pipeline_digests_per_second']:.2f}")
    print(f"report={report_path}")


if __name__ == "__main__":
    try:
        main()
    except Exception as exc:
        print(f"CUDA million-corpus comparison failed: {exc}", file=sys.stderr)
        raise SystemExit(1)
