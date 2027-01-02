#!/usr/bin/env python3
"""Analyze complete localhost CUDA profile samples without starting GPU work."""

import argparse
import hashlib
import json
import math
from pathlib import Path
import statistics
import sys


def finite_number(value, name):
    if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value) or value < 0:
        raise ValueError(f'Invalid {name}')
    return value


def analyze_profile(path):
    raw = path.read_bytes()
    data = json.loads(raw)
    if (data['device'] != 'cuda' or data['cuda_engine_mode'] != 'persistent' or
            data['process_exit_code'] not in (0, 130) or data['summary']['stop_reason'] != 'stop_file'):
        raise ValueError('Expected a cooperatively stopped persistent CUDA profile')
    samples = data['sampled_search_metrics']
    if not samples or len(samples) != data['search_metrics_samples_observed']:
        raise ValueError('Complete search metrics are required for session totals')
    summary = data['summary']
    if summary['active_search_timing_status'] != 'measured':
        raise ValueError('GPU timing is unavailable')
    elapsed = finite_number(summary['elapsed_seconds'], 'elapsed_seconds')
    hashes = finite_number(summary['hashes'], 'hashes')
    active_rate = finite_number(summary['average_active_search_rate_hps'], 'active rate')
    whole_rate = finite_number(summary['whole_session_hashrate_hps'], 'whole rate')
    if not elapsed or not hashes or not active_rate:
        raise ValueError('Empty profile')
    if not math.isclose(whole_rate, hashes / elapsed, rel_tol=1e-6):
        raise ValueError('Inconsistent whole-session rate')

    fields = ('active_search_us', 'backend_wall_us', 'job_prepare_us', 'worker_execution_us')
    totals = {field: sum(finite_number(row[field], field) for row in samples) / 1e6 for field in fields}
    kernel, backend, prepare, worker = (totals[field] for field in fields)
    if not kernel or not math.isclose(active_rate, hashes / kernel, rel_tol=1e-5):
        raise ValueError('Search samples disagree with the session active rate')
    # CUDA event time and host wall time use different clocks. These are
    # accounting differences, and do not identify the cause of any delay.
    gap = backend - kernel
    remainder = elapsed - backend - prepare
    if gap < -1e-4 or remainder < -1e-4 or backend - worker < -1e-4 or worker - kernel < -1e-4:
        raise ValueError('Incompatible timing boundaries')
    gaps = [(row['backend_wall_us'] - row['active_search_us']) / 1000 for row in samples]
    ordered = sorted(gaps)
    return {
        'profile': path.name, 'sha256': hashlib.sha256(raw).hexdigest(),
        'source_head': data['source_head'], 'fixture_sha256': data['fixture_sha256'],
        'miner_sha256': data['miner_sha256'], 'engine_sha256': data['cuda_engine_sha256'],
        'searches': len(samples), 'hashes': hashes, 'elapsed_s': elapsed,
        'active_hps': active_rate, 'whole_hps': whole_rate,
        'gpu_event_s': kernel, 'backend_minus_gpu_event_s': gap,
        'worker_execution_s': worker, 'backend_minus_worker_s': backend - worker,
        'worker_minus_gpu_event_s': worker - kernel,
        'job_prepare_s': prepare, 'outside_backend_and_prepare_s': remainder,
        'backend_minus_gpu_event_ms_median': statistics.median(gaps),
        'backend_minus_gpu_event_ms_p95': ordered[math.ceil(0.95 * len(ordered)) - 1],
        'stop_file_to_exit_us': data['session_setup_timing'].get('stop_file_to_process_exit_us'),
        'requested_profile_seconds': data['requested_profile_seconds'],
    }


def analyze(directory):
    rows = {}
    for pair in range(2):
        for variant in ('strict', 'lut', 'outline'):
            path = directory / f'miner-{pair}-{variant}.json'
            rows[(pair, variant)] = analyze_profile(path)
    for field in ('source_head', 'fixture_sha256', 'miner_sha256', 'requested_profile_seconds'):
        if len({row[field] for row in rows.values()}) != 1:
            raise ValueError(f'Profiles have different {field}')
    for variant in ('strict', 'lut', 'outline'):
        if rows[(0, variant)]['engine_sha256'] != rows[(1, variant)]['engine_sha256']:
            raise ValueError(f'Engine identity changed for {variant}')
    comparisons = {}
    for variant in ('lut', 'outline'):
        comparisons[variant] = {}
        for metric in ('active_hps', 'whole_hps'):
            values = [100 * (rows[(pair, variant)][metric] / rows[(pair, 'strict')][metric] - 1)
                      for pair in range(2)]
            comparisons[variant][metric] = {'paired_percent': values, 'median_percent': statistics.median(values)}
    return {'schema_version': 1, 'scope': 'two reversed localhost profile pairs',
            'timing_note': 'GPU events and host wall use different clocks. Differences are approximate accounting, not causal attribution. '
                           'Stop-to-exit is an external interval and must not be added to the session components.',
            'profiles': [dict(pair=pair, variant=variant, **row) for (pair, variant), row in rows.items()],
            'comparisons': comparisons}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profiles', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    try:
        report = analyze(args.profiles)
        with args.output.open('x', encoding='utf-8', newline='\n') as stream:
            json.dump(report, stream, indent=2, sort_keys=True, allow_nan=False)
            stream.write('\n')
    except (OSError, ValueError, KeyError, TypeError) as error:
        print(f'Analysis failed: {error}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
