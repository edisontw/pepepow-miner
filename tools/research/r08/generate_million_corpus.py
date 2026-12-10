#!/usr/bin/env python3
"""Generate the frozen R08 one-million-nonce research corpus.

The binary schedule hash is SHA-256 over repeated records:
  uint32_le(template_id) || 80-byte nonce-zero header || uint32_le(nonce)
"""
from __future__ import annotations

import argparse
import csv
import hashlib
import json
import random
import struct
from collections import Counter
from pathlib import Path

KNOWN_Q22_HEADER = (
    "4bcb9014fc4f038804e4864646e0a5f3ade8c45a2d6d045c17f677b8bdeb7ec9"
    "c37a125dec1ff5b3aede636385249aa091515a878c680e453ecd2795bf3778df"
    "f45247fd2669a9c3caca638900000000"
)
UINT32_MAX = (1 << 32) - 1


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def normalize_header(value: str) -> bytes:
    raw = bytes.fromhex(value.strip())
    if len(raw) != 80:
        raise ValueError(f"header must be 80 bytes, got {len(raw)}")
    return raw[:76] + bytes(4)


def parse_nonce(value: str | None) -> int | None:
    if value is None or not value.strip():
        return None
    text = value.strip()
    try:
        number = int(text, 0)
    except ValueError:
        number = int(text, 10)
    if not 0 <= number <= UINT32_MAX:
        return None
    return number


def collect_q22_failures(root: Path) -> list[tuple[bytes, int, str]]:
    locations = [
        root / "round2" / f"shard{i}" / "mismatches.csv" for i in range(4)
    ]
    locations.append(
        root / "round1" / "r08_cpu_research" / "lut_followup" / "mismatches.csv"
    )
    found: dict[bytes, tuple[int, str]] = {}
    for path in locations:
        if not path.is_file():
            continue
        with path.open(newline="", encoding="utf-8-sig") as handle:
            for row in csv.DictReader(handle):
                header_text = (
                    row.get("header")
                    or row.get("header_masked")
                    or row.get("header_nonce_zero")
                )
                if not header_text:
                    continue
                try:
                    header = normalize_header(header_text)
                except (ValueError, TypeError):
                    continue
                nonce = parse_nonce(row.get("nonce"))
                found.setdefault(header, (nonce if nonce is not None else 367, path.name))
    fixture = normalize_header(KNOWN_Q22_HEADER)
    found.setdefault(fixture, (367, "round2/fixture.txt"))
    return [(header, nonce, source) for header, (nonce, source) in sorted(found.items())]


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--repo-root", type=Path, default=Path(__file__).resolve().parents[3])
    parser.add_argument("--output-dir", type=Path, default=Path("."))
    parser.add_argument("--template-count", type=int, default=400)
    parser.add_argument("--nonces-per-template", type=int, default=2500)
    parser.add_argument("--seed", type=int, default=20261211)
    args = parser.parse_args()

    root = args.repo_root.resolve()
    output_dir = args.output_dir.resolve()
    output_dir.mkdir(parents=True, exist_ok=True)
    vector_path = root / "tests" / "vectors" / "candidates" / "explorer-chain-4371217-4371226.jsonl"
    evidence_root = root / "docs" / "research" / "evidence" / "r08" / "original-packages"
    if args.template_count < 12 or args.nonces_per_template < 258:
        raise SystemExit("template count must be >=12 and nonce count must be >=258")

    records: list[dict[str, object]] = []
    seen: set[bytes] = set()
    with vector_path.open(encoding="utf-8") as handle:
        for line in handle:
            observation = json.loads(line)
            header = normalize_header(observation["header_hex"])
            if header in seen:
                continue
            seen.add(header)
            records.append({
                "category": "historical_explorer",
                "source": f"explorer-block-{observation['height']}",
                "seed": 0,
                "header": header,
                "pinned_nonce": None,
            })
    historical_count = len(records)
    if historical_count < 10:
        raise SystemExit(f"expected ten historical templates, got {historical_count}")

    q22_failures = collect_q22_failures(evidence_root)
    q22_seen = 0
    for header, nonce, source in q22_failures:
        if header in seen or len(records) >= args.template_count:
            continue
        seen.add(header)
        records.append({
            "category": "known_q22_failure",
            "source": source,
            "seed": 0,
            "header": header,
            "pinned_nonce": nonce,
        })
        q22_seen += 1

    rng = random.Random(args.seed)
    random_count = 0
    while len(records) < args.template_count:
        header = rng.randbytes(76) + bytes(4)
        if header in seen:
            continue
        seen.add(header)
        records.append({
            "category": "deterministic_random",
            "source": f"split-seed-{args.seed}",
            "seed": args.seed + random_count,
            "header": header,
            "pinned_nonce": None,
        })
        random_count += 1

    schedule_hash = hashlib.sha256()
    low_bytes: set[int] = set()
    boundaries: set[int] = set()
    for template_id, record in enumerate(records):
        count = args.nonces_per_template
        nonces = list(range(count - 2)) + [UINT32_MAX - 1, UINT32_MAX]
        pinned = record["pinned_nonce"]
        if pinned is not None and pinned not in nonces:
            nonces[count - 3] = int(pinned)
        if len(nonces) != count or len(set(nonces)) != count:
            raise SystemExit(f"invalid nonce schedule at template {template_id}")
        for nonce in nonces:
            schedule_hash.update(struct.pack("<I", template_id))
            schedule_hash.update(record["header"])
            schedule_hash.update(struct.pack("<I", nonce))
            low_bytes.add(nonce & 0xff)
            if nonce >= UINT32_MAX - 1:
                boundaries.add(nonce)

    corpus_path = output_dir / "r08-million-templates.csv"
    with corpus_path.open("w", newline="", encoding="utf-8") as handle:
        writer = csv.writer(handle, lineterminator="\n")
        writer.writerow([
            "job", "seed", "header_nonce_zero", "nonce_count",
            "category", "source", "pinned_nonce",
        ])
        for template_id, record in enumerate(records):
            writer.writerow([
                template_id,
                record["seed"],
                record["header"].hex(),
                args.nonces_per_template,
                record["category"],
                record["source"],
                "" if record["pinned_nonce"] is None else record["pinned_nonce"],
            ])

    categories = Counter(str(row["category"]) for row in records)
    manifest = {
        "schema_version": 1,
        "created_utc_date": "2026-12-11",
        "schedule_encoding": (
            "Repeated uint32_le(template_id) || 80-byte nonce-zero header || "
            "uint32_le(nonce); schedule SHA-256 is streamed without storing "
            "the expanded million-row input."
        ),
        "template_count": len(records),
        "nonces_per_template": args.nonces_per_template,
        "total_nonce_count": len(records) * args.nonces_per_template,
        "seed": args.seed,
        "categories": dict(sorted(categories.items())),
        "historical_vector_file": str(vector_path.relative_to(root)),
        "historical_vector_sha256": sha256_file(vector_path),
        "original_evidence_root": str(evidence_root.relative_to(root)),
        "q22_failure_templates_available": len(q22_failures),
        "q22_failure_templates_included": q22_seen,
        "nonce_low_byte_coverage": sorted(low_bytes),
        "nonce_boundary_values_included": sorted(boundaries),
        "expanded_schedule_sha256": schedule_hash.hexdigest(),
        "template_csv_sha256": sha256_file(corpus_path),
    }
    manifest_path = output_dir / "r08-million-manifest.json"
    manifest_path.write_text(json.dumps(manifest, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    if len(low_bytes) != 256 or len(boundaries) != 2:
        raise SystemExit("nonce low-byte or uint32 boundary coverage incomplete")
    print(json.dumps(manifest, indent=2, sort_keys=True))
    print(f"manifest_sha256={sha256_file(manifest_path)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
