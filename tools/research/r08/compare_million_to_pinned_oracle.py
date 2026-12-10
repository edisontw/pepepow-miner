#!/usr/bin/env python3
"""Compare the million-nonce strict probe transcript directly to pinned Core/OpenLibm."""
import argparse
import csv
import hashlib
import json
import pathlib
import struct
import subprocess
import tempfile
import time

CORE_SHA = "bc08108ceccd957c79040dc7fedc1d56d8d47f97"
OPENLIBM_SHA = "9fbeafcd4f1b6ef6aa3946c1c8faead50f38a94d"
MAGIC = b"PPWDIG1\0"
UINT32_MAX = (1 << 32) - 1


def sha256(path):
    h = hashlib.sha256()
    with pathlib.Path(path).open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            h.update(block)
    return h.hexdigest()


def run(*args):
    return subprocess.run([str(x) for x in args], check=True, capture_output=True,
                          text=True, timeout=300).stdout.strip()


def verify_pin(path, expected):
    if run("git", "-C", path, "rev-parse", "HEAD") != expected:
        raise RuntimeError(f"wrong pinned checkout: {path}")
    if run("git", "-C", path, "status", "--porcelain", "--untracked-files=all"):
        raise RuntimeError(f"dirty pinned checkout: {path}")


def oracle_digests(exe, header, start, count, output):
    summary = run(exe, "--header-hex", header, "--nonce-start", start,
                  "--nonce-count", count, "--output", output)
    if summary != f"PINNED CORE digest oracle: {count} complete 32-byte digests":
        raise RuntimeError(f"unexpected oracle summary: {summary}")
    raw = pathlib.Path(output).read_bytes()
    if len(raw) != 12 + 32 * count:
        raise RuntimeError("oracle transcript length contract failed")
    magic, actual_count = struct.unpack("<8sI", raw[:12])
    if magic != MAGIC or actual_count != count:
        raise RuntimeError("oracle transcript header contract failed")
    return raw[12:]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--oracle", required=True, type=pathlib.Path)
    parser.add_argument("--core", required=True, type=pathlib.Path)
    parser.add_argument("--openlibm", required=True, type=pathlib.Path)
    parser.add_argument("--corpus", required=True, type=pathlib.Path)
    parser.add_argument("--manifest", required=True, type=pathlib.Path)
    parser.add_argument("--strict-reference", required=True, type=pathlib.Path)
    parser.add_argument("--report", required=True, type=pathlib.Path)
    args = parser.parse_args()

    verify_pin(args.core, CORE_SHA)
    verify_pin(args.openlibm, OPENLIBM_SHA)
    started = time.monotonic()
    oracle_hash = hashlib.sha256()
    strict_hash = hashlib.sha256()
    mismatches = []
    nonce_total = 0
    segments = []

    with args.strict_reference.open(newline="") as reference:
        reader = csv.DictReader(reference)
        if reader.fieldnames != ["job", "nonce", "digest"]:
            raise RuntimeError(f"unexpected strict transcript columns: {reader.fieldnames}")
        row = next(reader, None)
        with tempfile.TemporaryDirectory() as temp_dir:
            binary = pathlib.Path(temp_dir) / "oracle.bin"
            with args.corpus.open(newline="") as corpus:
                templates = csv.DictReader(corpus)
                required = {"job", "header_nonce_zero", "nonce_count"}
                if not required.issubset(templates.fieldnames or []):
                    raise RuntimeError("corpus is missing required columns")
                for template in templates:
                    job = int(template["job"])
                    header = template["header_nonce_zero"].lower()
                    count = int(template["nonce_count"])
                    if count != 2500:
                        raise RuntimeError(f"unexpected nonce count for job {job}: {count}")
                    ranges = [(0, count - 2), (UINT32_MAX - 1, 2)]
                    for start, size in ranges:
                        actual = oracle_digests(args.oracle, header, start, size, binary)
                        oracle_hash.update(actual)
                        segment_hash = hashlib.sha256(actual).hexdigest()
                        for index in range(size):
                            nonce = start + index
                            if row is None:
                                raise RuntimeError("strict transcript ended early")
                            observed_job = int(row["job"])
                            observed_nonce = int(row["nonce"])
                            try:
                                observed = bytes.fromhex(row["digest"])
                            except ValueError as error:
                                raise RuntimeError(f"invalid strict digest at job {job}, nonce {nonce}") from error
                            expected = actual[index * 32:(index + 1) * 32]
                            strict_hash.update(observed)
                            if (observed_job != job or observed_nonce != nonce or
                                    len(observed) != 32 or observed != expected):
                                mismatches.append({
                                    "job": job, "nonce": nonce,
                                    "oracle": expected.hex(),
                                    "strict_reference": observed.hex(),
                                })
                                raise RuntimeError(
                                    "strict reference mismatch "
                                    f"job={job} nonce={nonce} "
                                    f"oracle={expected.hex()} strict={observed.hex()}"
                                )
                            row = next(reader, None)
                            nonce_total += 1
                        segments.append({"job": job, "start": start, "count": size,
                                         "oracle_sha256": segment_hash})
        if row is not None:
            raise RuntimeError(f"strict transcript has extra row: {row}")

    result = {
        "status": "match",
        "scope": "all strict-reference digests compared byte-for-byte to independently executed pinned Core/OpenLibm oracle",
        "core_sha": CORE_SHA,
        "openlibm_sha": OPENLIBM_SHA,
        "oracle_executable_sha256": sha256(args.oracle),
        "strict_reference_csv_sha256": sha256(args.strict_reference),
        "corpus_csv_sha256": sha256(args.corpus),
        "corpus_manifest_sha256": sha256(args.manifest),
        "comparison_nonce_count": nonce_total,
        "mismatch_count": len(mismatches),
        "oracle_digest_stream_sha256": oracle_hash.hexdigest(),
        "strict_digest_stream_sha256": strict_hash.hexdigest(),
        "segments": segments,
        "wall_seconds": round(time.monotonic() - started, 6),
    }
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(json.dumps(result, indent=2) + "\n")
    print(f"{nonce_total} strict-reference digests matched pinned Core/OpenLibm; "
          f"mismatches={len(mismatches)} wall_seconds={result['wall_seconds']:.3f}")


if __name__ == "__main__":
    main()
