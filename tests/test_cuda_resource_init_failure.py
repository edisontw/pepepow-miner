#!/usr/bin/env python3
"""Inject each persistent CUDA initialization failure and verify RAII cleanup."""

import argparse
import os
import subprocess
import sys
from pathlib import Path


def require(condition, message):
    if not condition:
        raise AssertionError(message)


def run_failure(engine, oracle, variable, index, expected_buffers, expected_events):
    environment = os.environ.copy()
    environment.pop("PEPEPOW_CUDA_TEST_FAIL_ALLOCATION_AT", None)
    environment.pop("PEPEPOW_CUDA_TEST_FAIL_EVENT_AT", None)
    environment[variable] = str(index)
    environment["PEPEPOW_CUDA_TEST_RESOURCE_CLEANUP_REPORT"] = "1"
    result = subprocess.run(
        [str(engine), "--persistent-stdio", "--batch-size", "128",
         "--cpu-oracle", str(oracle), "--timing-telemetry"],
        input=b"", capture_output=True, timeout=20, check=False,
        env=environment,
    )
    stderr = result.stderr.decode("utf-8", errors="replace")
    require(result.returncode != 0,
            f"injected {variable}={index} unexpectedly initialized successfully")
    require(result.stdout == b"",
            f"injected {variable}={index} published a ready frame before failing")
    require(f"cuda_test_fault {variable} index={index}" in stderr,
            f"injected {variable}={index} did not reach the requested allocation: {stderr}")
    cleanup = (f"cuda_test_resource_cleanup buffers_released={expected_buffers} "
               f"events_destroyed={expected_events}")
    require(cleanup in stderr,
            f"injected {variable}={index} cleanup mismatch; expected {cleanup}: {stderr}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--engine", required=True, type=Path)
    parser.add_argument("--oracle", required=True, type=Path)
    args = parser.parse_args()
    require(args.engine.is_file(), f"CUDA helper not found: {args.engine}")
    require(args.oracle.is_file(), f"pinned-Core digest oracle not found: {args.oracle}")

    allocation_count = 9
    for index in range(1, allocation_count + 1):
        run_failure(args.engine, args.oracle,
                    "PEPEPOW_CUDA_TEST_FAIL_ALLOCATION_AT", index,
                    index - 1, 0)
    for index in range(1, 3):
        run_failure(args.engine, args.oracle,
                    "PEPEPOW_CUDA_TEST_FAIL_EVENT_AT", index,
                    allocation_count, index - 1)
    print("persistent CUDA resource initialization fault injection: 11/11 PASS")


if __name__ == "__main__":
    try:
        main()
    except (AssertionError, OSError, subprocess.SubprocessError) as error:
        print(f"persistent CUDA resource initialization fault injection FAIL: {error}",
              file=sys.stderr)
        sys.exit(1)
