#!/usr/bin/env python3
"""Tests bounded event and timing collection for the loopback profiler."""

from __future__ import annotations

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

from profile_loopback_mining import BoundedProfileCollector  # noqa: E402


def main() -> int:
    def collect() -> BoundedProfileCollector:
        collector = BoundedProfileCollector(metric_capacity=7, event_type_capacity=4, seed=19)
        collector.record({"event": "run_started", "process_startup_us": 11})
        collector.record({"event": "connected", "connection_setup_us": 13})
        collector.record({"event": "search_started"})
        for index in range(1000):
            collector.record({"event": "search_metrics", "active_search_us": index,
                              "backend_wall_us": index + 1})
        collector.record({"event": "summary", "accepted": 0, "stop_reason": "stop_file"})
        for index in range(200):
            collector.record({"event": f"unexpected_{index}"})
        return collector

    first = collect()
    second = collect()
    for index in range(200):
        first.record_stderr(f"stderr-{index}\n")
    assert first.search_started.is_set()
    assert first.process_startup_us == 11
    assert first.connection_setup_us == 13
    assert first.summary == {"event": "summary", "accepted": 0, "stop_reason": "stop_file"}
    assert first.metric_samples_seen == 1000
    assert first.last_metrics["active_search_us"] == 999
    assert len(first.metric_samples) == 7
    assert first.metric_samples == second.metric_samples
    assert all(0 <= item["active_search_us"] < 1000 for item in first.metric_samples)
    assert len(first.event_counts) == 5
    assert first.event_counts["other"] == 201
    assert sum(first.event_counts.values()) == 1204
    assert first.stderr_line_count == 200
    assert len(first.stderr_tail) == 100
    assert first.stderr_tail[0] == "stderr-100"
    assert first.stderr_tail[-1] == "stderr-199"
    long_stderr = BoundedProfileCollector()
    long_stderr.record_stderr("x" * 5000)
    assert len(long_stderr.stderr_tail) == 1
    assert len(long_stderr.stderr_tail[0]) < 4200
    assert "truncated from 5000 chars" in long_stderr.stderr_tail[0]
    print("PASS bounded deterministic loopback profile collector")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
