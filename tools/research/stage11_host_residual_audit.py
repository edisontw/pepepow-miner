"""Audit retained request timings without starting a miner or accessing CUDA."""

import argparse
import hashlib
import json
import math
from pathlib import Path
import statistics

from stage10_timing_audit import audit_profile


def distribution(values):
    if not values:
        return None
    ordered = sorted(values)
    return {'count': len(ordered), 'median_us': statistics.median(ordered),
            'p95_us': ordered[math.ceil(len(ordered) * .95) - 1], 'max_us': ordered[-1]}


def residuals(data, batch):
    """Compare nested durations per request, never sum overlapping timers."""
    audit_profile(data, batch)
    if data['threads'] != 1 or data['cuda_engine_mode'] != 'persistent':
        raise ValueError('Expected a single-worker persistent profile')
    groups = {'cold': [], 'warm': []}
    for sample in data['sampled_search_metrics']:
        request = sample['persistent_cuda_request']
        wait, event = sample['cuda_child_wait_us'], request['gpu_kernel_cuda_event_us']
        worker = sample['worker_execution_us']
        if any(type(value) is not int or value < 0 for value in (wait, event, worker)):
            raise ValueError('Invalid request timing')
        # Cross-clock subtraction is a descriptive residual, not device idle.
        # Keep negative values visible as timing inconsistencies.
        groups['warm' if request['matrix_cache_hit'] else 'cold'].append(
            (wait - event, worker - wait, wait < event or worker < wait))
    return {name: {'requests': len(rows), 'inconsistent': sum(r[2] for r in rows),
                   'wait_minus_event': distribution([r[0] for r in rows]),
                   'worker_minus_wait': distribution([r[1] for r in rows])}
            for name, rows in groups.items()}


def audit(raw_dir, evidence):
    results = {}
    for profile in evidence['profiles']:
        filename = profile['name'] + '.json'
        raw = (raw_dir / filename).read_bytes()
        digest = hashlib.sha256(raw).hexdigest()
        if digest != evidence['raw_sha256'][filename] or digest != profile['sha256']:
            raise ValueError(f'Profile identity mismatch: {filename}')
        data = json.loads(raw)
        if data['source_head'] != evidence['source_commit']:
            raise ValueError(f'Source identity mismatch: {filename}')
        results[profile['name']] = residuals(data, profile['batch'])
    return results


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('raw_dir', type=Path)
    parser.add_argument('evidence', type=Path)
    args = parser.parse_args()
    print(json.dumps(audit(args.raw_dir, json.loads(args.evidence.read_text(encoding='utf-8'))), indent=2))


if __name__ == '__main__':
    main()
