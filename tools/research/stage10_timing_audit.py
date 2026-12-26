"""Audit retained Stage 9 profiles without executing any miner or CUDA code."""

import argparse
import hashlib
import json
import math
import statistics
from pathlib import Path


def audit_profile(data, batch):
    summary = data["summary"]
    samples = data["sampled_search_metrics"]
    observed = data["search_metrics_samples_observed"]
    logical = data["nonce_count_per_search"]
    hashes = summary["hashes"]
    if (data["cuda_batch_size"] != batch or logical != 1024 or
            batch not in (256, 512, 1024) or len(samples) != observed or
            observed != data["event_counts"]["search_metrics"] or
            hashes <= 0 or hashes % batch or
            summary["active_search_timing_status"] != "measured"):
        raise ValueError("incomplete or incompatible profile")
    exhausted = data["event_counts"]["nonce_batch_exhausted"]
    # The final request may be cancelled after its last completed CUDA batch.
    if not exhausted * logical <= hashes <= (exhausted + 1) * logical:
        raise ValueError("nonce accounting does not match completed requests")
    active_us = sum(s["active_search_us"] for s in samples)
    event_us = sum(s["persistent_cuda_request"]["gpu_kernel_cuda_event_us"] for s in samples)
    if not active_us or active_us != event_us:
        raise ValueError("active denominator differs from CUDA event totals")
    if not math.isclose(hashes * 1e6 / active_us,
                        summary["average_active_search_rate_hps"], rel_tol=1e-6):
        raise ValueError("active rate does not match recorded denominator")
    whole = hashes / summary["elapsed_seconds"]
    if not math.isclose(whole, summary["whole_session_hashrate_hps"], rel_tol=1e-6):
        raise ValueError("session rate does not match recorded denominator")
    events = [s["persistent_cuda_request"]["gpu_kernel_cuda_event_us"] for s in samples]
    return {
        "batch": batch, "hashes": hashes, "completed_physical_batches": hashes // batch,
        "logical_requests_observed": observed, "exhausted_requests": exhausted,
        "active_us": active_us, "session_seconds": summary["elapsed_seconds"],
        "active_hps": hashes * 1e6 / active_us, "whole_hps": whole,
        "event_us_per_nonce": event_us / hashes,
        "median_event_us_per_logical_request": statistics.median(events),
        "matrix_cache_hits": sum(bool(s["persistent_cuda_request"]["matrix_cache_hit"]) for s in samples),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("raw_dir", type=Path)
    parser.add_argument("evidence", type=Path)
    args = parser.parse_args()
    evidence = json.loads(args.evidence.read_text(encoding="utf-8"))
    result = {}
    for profile in evidence["profiles"]:
        name = profile["name"]
        filename = name + ".json"
        raw = (args.raw_dir / filename).read_bytes()
        digest = hashlib.sha256(raw).hexdigest()
        if digest != evidence["raw_sha256"][filename] or digest != profile["sha256"]:
            raise ValueError(f"profile identity mismatch: {filename}")
        data = json.loads(raw)
        if data["source_head"] != evidence["source_commit"]:
            raise ValueError(f"source revision mismatch: {filename}")
        result[name] = audit_profile(data, profile["batch"])
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
