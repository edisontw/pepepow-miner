"""One separately approved Windows loopback comparison of the watcher variants."""

import argparse
import json
import math
import os
from pathlib import Path
import statistics
import subprocess
import sys
import time

import gpu_stage9_acceptance as supervision
from gpu_session_wait_long import distribution, positive
from gpu_throughput_manifest import sha256
from gpu_throughput_run import ROOT, StopRun


def schedule():
    yield "parity", "parity", None, None, None
    for batch in (256, 1024):
        for repeat in range(2):
            for variant in (("control", "candidate") if repeat == 0 else ("candidate", "control")):
                yield "profile", f"pair-{batch}-{repeat}-{variant}", batch, variant, 10
    for variant in ("control", "candidate"):
        yield "profile", f"stability-{variant}", 1024, variant, 60
    for batch in (256, 1024):
        for variant in ("control", "candidate"):
            yield "burst", f"burst-{batch}-{variant}", batch, variant, None


def command(kind, batch, variant, seconds, config, output):
    if kind == "parity":
        return [sys.executable, "-B", str(ROOT / "tools/research/stage10_persistent_parity.py"),
                "--engine", config["diagnostic"], "--oracle", config["oracle"],
                "--output", str(output / "parity"), "--owner-approved"]
    if kind == "profile":
        args = [sys.executable, "-B", str(ROOT / "tools/profile_loopback_mining.py"),
                "--miner", config[variant], "--device", "cuda", "--seconds", str(seconds),
                "--threads", "1", "--nonce-count", "1024", "--cuda-batch-size", str(batch),
                "--cuda-engine-mode", "persistent", "--cuda-engine", config["strict"],
                "--cpu-oracle", config["oracle"], "--socket-wait", "event", "--reject-submissions"]
    else:
        args = [sys.executable, "-B", str(ROOT / "tools/research/session_job_latency.py"),
                "--miner", config[variant], "--device", "cuda", "--batch", str(batch),
                "--updates", "30", "--burst-size", "3", "--interval-ms", "10",
                "--burst-gap-ms", "1", "--engine", config["strict"], "--oracle", config["oracle"],
                "--socket-wait", "event", "--owner-approved"]
    if batch > 256:
        args.append("--production-batch-optin")
    return args


def worker(output):
    signal = os.environ.get("PEPEPOW_STAGE9_STOP_SIGNAL")
    if (not signal or Path(signal).resolve() != (output / "safety-stop").resolve() or
            not (output / "config.json").is_file() or sys.stdin.readline().strip() != "GO"):
        return 1
    config = json.loads((output / "config.json").read_text(encoding="utf-8"))
    for kind, name, batch, variant, seconds in schedule():
        args = command(kind, batch, variant, seconds, config, output)
        if kind != "parity":
            args += ["--output", str(output / (name + ".json"))]
        with (output / (name + ".log")).open("x", encoding="utf-8") as log:
            subprocess.run(args, stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT,
                           check=True)
        time.sleep(2)
    return 0


def compare(output, artifacts, _focused=False):
    parity = json.loads((output / "parity/summary.json").read_text(encoding="utf-8"))
    if (parity["status"] != "pass" or parity["full_digests_per_batch"] != 10000 or
            parity["engine_sha256"] != artifacts["diagnostic"] or
            parity["oracle_sha256"] != artifacts["oracle"] or
            [(c["batch"], c["count"]) for c in parity["cases"]] !=
            [(512, 5000), (512, 5000), (1024, 5000), (1024, 5000)]):
        raise StopRun("Persistent parity identity or result mismatch")
    profiles, bursts = {}, {}
    fixture = source = None
    for kind, name, batch, variant, seconds in schedule():
        if kind == "parity":
            continue
        path = output / (name + ".json")
        data = json.loads(path.read_text(encoding="utf-8"))
        if kind == "profile":
            if (data["device"] != "cuda" or data["cuda_engine_mode"] != "persistent" or
                    data["miner_sha256"] != artifacts[variant] or
                    data["cuda_engine_sha256"] != artifacts["strict"] or
                    data["cpu_oracle_sha256"] != artifacts["oracle"] or
                    data["cuda_batch_size"] != batch or data["socket_wait"] != "event" or
                    data["nonce_count_per_search"] != 1024 or
                    data["requested_profile_seconds"] != seconds or data["process_exit_code"] != 130 or
                    data["summary"]["stop_reason"] != "stop_file"):
                raise StopRun(f"Profile identity or configuration mismatch: {name}")
            fixture = fixture or data["fixture_sha256"]
            source = source or data["source_head"]
            if fixture != data["fixture_sha256"] or source != data["source_head"]:
                raise StopRun("Profile source or fixture changed")
            summary = data["summary"]
            if any(summary[k] for k in ("stale_candidates", "invalid", "pool_errors", "rejected")):
                raise StopRun(f"Unsafe profile: {name}")
            active, whole = (positive(summary[k]) for k in
                             ("average_active_search_rate_hps", "whole_session_hashrate_hps"))
            if not active or not whole or not math.isclose(
                    whole, summary["hashes"] / summary["elapsed_seconds"], rel_tol=1e-6):
                raise StopRun("Invalid throughput denominator")
            profiles[name] = {"active_hps": active, "whole_hps": whole,
                              "worker_us": data["timing_distributions"].get("worker_execution_us"),
                              "sha256": sha256(path)}
        else:
            if (data["status"] != "pass" or data["device"] != "cuda" or
                    data["cuda_batch_size"] != batch or data["miner_sha256"] != artifacts[variant] or
                    data["engine_sha256"] != artifacts["strict"] or
                    data["oracle_sha256"] != artifacts["oracle"] or len(data["updates"]) != 30 or
                    data["notifications_sent"] != 91):
                raise StopRun(f"Burst identity or configuration mismatch: {name}")
            bursts[name] = {k: distribution([u[k] for u in data["updates"]]) for k in
                            ("cancel_observed_ms", "replacement_started_ms", "last_notify_to_restart_ms")}
            bursts[name]["stop_to_exit_ms"] = positive(data["stop_to_exit_ms"])
    gains = {}
    for batch in (256, 1024):
        gains[str(batch)] = {}
        for metric in ("active_hps", "whole_hps"):
            pairs = [100 * (profiles[f"pair-{batch}-{r}-candidate"][metric] /
                            profiles[f"pair-{batch}-{r}-control"][metric] - 1) for r in range(2)]
            gains[str(batch)][metric] = {"paired_percent": pairs, "median_percent": statistics.median(pairs),
                                         "stddev_percent": statistics.pstdev(pairs)}
    return {"parity": parity, "profiles": profiles, "bursts": bursts, "gains": gains,
            "fixture_sha256": fixture, "source_head": source}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--worker", type=Path, help=argparse.SUPPRESS)
    parser.add_argument("--output", type=Path)
    for key in ("control", "candidate", "strict", "diagnostic", "oracle"):
        parser.add_argument("--" + key, type=Path)
    parser.add_argument("--owner-approved", action="store_true")
    args = parser.parse_args()
    if args.worker:
        return worker(args.worker.resolve())
    keys = ("control", "candidate", "strict", "diagnostic", "oracle")
    if not args.owner_approved or not args.output or not all(getattr(args, k) for k in keys):
        parser.error("Explicit new Owner approval and all artifact paths are required")
    if sys.platform != "win32":
        parser.error("The production socket-event acceptance requires Windows")
    paths = {k: getattr(args, k).resolve() for k in keys}
    if not all(p.is_file() for p in paths.values()) or sha256(paths["control"]) == sha256(paths["candidate"]):
        parser.error("Distinct existing control and candidate artifacts are required")
    for key, marker in (("control", "sleep-control"), ("candidate", "stop-aware")):
        result = subprocess.run([str(paths[key]), "--mine", "--help"], capture_output=True,
                                text=True, timeout=5, check=True)
        if f"Watcher variant: {marker}" not in result.stdout:
            parser.error(f"Unexpected watcher variant: {key}")
    return supervision.run(args.output, paths, runner_script=Path(__file__).resolve(), compare_fn=compare)


if __name__ == "__main__":
    sys.exit(main())
