#!/usr/bin/env python3
"""Summarize verified stage 3 profiles without starting GPU work."""

import argparse
import hashlib
import json
from pathlib import Path
import statistics
import sys


TIMINGS = (
    'gpu_kernel_us', 'backend_wall_us', 'cuda_child_startup_us',
    'cuda_child_wait_us', 'cuda_process_wall_us', 'host_to_device_us',
    'device_to_host_us', 'job_prepare_us',
    'persistent_cuda_startup.context_init_wall_us',
    'persistent_cuda_startup.device_discovery_wall_us',
    'persistent_cuda_request.matrix_prepare_cuda_event_us',
)


def read_json(path):
    return json.loads(path.read_text(encoding='utf-8'))


def analyze(profiles, summary, manifest):
    artifacts = manifest['artifacts']
    groups = {}
    seen = set()
    fixture = None
    for pair in summary['profiles']:
        mode, index = pair['mode'], pair['pair']
        if mode not in ('one-shot', 'persistent') or index not in (0, 1):
            raise ValueError('Unexpected profile pair')
        for kind in ('strict', 'candidate'):
            key = (mode, index, kind)
            if key in seen:
                raise ValueError(f'Duplicate profile {key}')
            seen.add(key)
            path = profiles / f'pair-{index}-{mode}-{kind}.json'
            raw = path.read_bytes()
            if hashlib.sha256(raw).hexdigest() != pair[kind]['profile_sha256']:
                raise ValueError(f'Profile hash changed: {path}')
            row = json.loads(raw)
            if (row['cuda_engine_sha256'] != artifacts[kind]['sha256'] or
                    row['miner_sha256'] != artifacts['miner']['sha256'] or
                    row['cpu_oracle_sha256'] != artifacts['oracle']['sha256'] or
                    row['profiler_sha256'] != manifest['source']['files_sha256']['tools/profile_loopback_mining.py'] or
                    row['source_head'] != manifest['source']['head'] or
                    row['cuda_engine_mode'] != mode or row['device'] != 'cuda' or
                    row['nonce_count_per_search'] != 512 or row['cuda_batch_size'] != 128 or
                    row['threads'] != 1 or row['requested_profile_seconds'] != 6):
                raise ValueError(f'Profile identity or schedule changed: {path}')
            if fixture is None:
                fixture = row['fixture_sha256']
            if row['fixture_sha256'] != fixture:
                raise ValueError('Fixture identity changed')
            groups.setdefault(f'{mode}/{kind}', []).append(row)
    if len(seen) != 8:
        raise ValueError('Expected two complete reversed pairs for each mode')
    result = {}
    for name, rows in sorted(groups.items()):
        timings = {}
        for field in TIMINGS:
            values = [r['timing_distributions'][field]['median'] for r in rows
                      if field in r['timing_distributions']]
            if values:
                timings[field] = statistics.median(values)
        result[name] = {
            'run_count': len(rows), 'median_of_run_medians_us': timings,
            'active_hps': statistics.median(r['summary']['average_active_search_rate_hps'] for r in rows),
            'whole_session_hps': statistics.median(r['summary']['whole_session_hashrate_hps'] for r in rows),
            'stop_to_exit_us': statistics.median(r['session_setup_timing']['stop_file_to_process_exit_us'] for r in rows),
            'returned_candidates': sum(r['event_counts'].get('candidate', 0) for r in rows),
        }
    return {'schema_version': 1, 'scope': 'original stage 3 binaries, two pairs per mode',
            'fixture_sha256': fixture, 'groups': result,
            'warning': 'Intervals overlap. Medians are not exclusive costs and cannot be added.'}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('profiles', 'summary', 'manifest', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    try:
        result = analyze(args.profiles, read_json(args.summary), read_json(args.manifest))
        with args.output.open('x', encoding='utf-8', newline='\n') as stream:
            json.dump(result, stream, indent=2, sort_keys=True)
            stream.write('\n')
    except (OSError, ValueError, KeyError, TypeError) as error:
        print(f'Analysis failed: {error}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
