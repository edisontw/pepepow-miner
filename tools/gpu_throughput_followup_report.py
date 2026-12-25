#!/usr/bin/env python3
"""Summarize completed corrected-helper profiles, including interrupted runs."""

import argparse
import hashlib
import json
import math
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
ORDER = (
    (0, 'one-shot', 'strict'), (0, 'one-shot', 'candidate'),
    (0, 'persistent', 'candidate'), (0, 'persistent', 'strict'),
    (1, 'persistent', 'strict'), (1, 'persistent', 'candidate'),
    (1, 'one-shot', 'candidate'), (1, 'one-shot', 'strict'),
)


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def read(path):
    return json.loads(path.read_text(encoding='utf-8'))


def gain(reference, candidate):
    if not all(isinstance(n, (int, float)) and math.isfinite(n) and n > 0
               for n in (reference, candidate)):
        raise ValueError('Invalid rate')
    return 100 * (candidate / reference - 1)


def analyze(run, manifest, watchdog):
    artifacts = manifest['artifacts']
    source = manifest['source']
    supervision = read(run / 'supervision.json')
    proposed = read(Path(artifacts['baseline']['path']))
    if not set(supervision['baseline_client_ids']) <= set(proposed['client_ids']):
        raise ValueError('Runtime baseline exceeds the approved proposal')
    if watchdog['authorized_seconds'] != 150 or watchdog['watchdog_timeout']:
        raise ValueError('Unexpected watchdog result')
    profiles = {}
    hashes = {}
    expected_names = [f'pair-{i}-{mode}-{kind}.json' for i, mode, kind in ORDER]
    actual_names = {p.name for p in run.glob('pair-*.json')}
    if actual_names != set(expected_names[:len(actual_names)]):
        raise ValueError('Profiles are not a prefix of the planned order')
    previous_start = ''
    for key, name in zip(ORDER, expected_names):
        if name not in actual_names:
            break
        index, mode, kind = key
        path = run / name
        row = read(path)
        if (row['cuda_engine_sha256'] != artifacts[kind]['sha256'] or
                row['miner_sha256'] != artifacts['miner']['sha256'] or
                row['cpu_oracle_sha256'] != artifacts['oracle']['sha256'] or
                row['profiler_sha256'] != source['files_sha256']['tools/profile_loopback_mining.py'] or
                row['fixture_sha256'] != source['files_sha256']['tests/vectors/stratum/pool-loopback.jsonl'] or
                row['source_head'] != source['head'] or row['cuda_engine_mode'] != mode or
                row['device'] != 'cuda' or row['threads'] != 1 or
                row['nonce_count_per_search'] != 512 or row['cuda_batch_size'] != 128 or
                row['requested_profile_seconds'] != 6 or
                row['run_started_utc'] <= previous_start or
                row['summary']['stop_reason'] != 'stop_file' or
                not row['process_tree_teardown_observation']['cleanup_confirmed']):
            raise ValueError(f'Profile identity, schedule or cleanup mismatch: {name}')
        previous_start = row['run_started_utc']
        profiles[key] = row
        hashes[name] = sha(path)
    pairs, unmatched = [], []
    for index in (0, 1):
        for mode in ('one-shot', 'persistent'):
            strict = profiles.get((index, mode, 'strict'))
            candidate = profiles.get((index, mode, 'candidate'))
            if strict is None or candidate is None:
                for kind in ('strict', 'candidate'):
                    if (index, mode, kind) in profiles:
                        unmatched.append(f'pair-{index}-{mode}-{kind}')
                continue
            a, b = strict['summary'], candidate['summary']
            pairs.append({
                'pair': index, 'mode': mode,
                'strict_active_hps': a['average_active_search_rate_hps'],
                'candidate_active_hps': b['average_active_search_rate_hps'],
                'active_gain_percent': gain(a['average_active_search_rate_hps'],
                                            b['average_active_search_rate_hps']),
                'strict_whole_hps': a['whole_session_hashrate_hps'],
                'candidate_whole_hps': b['whole_session_hashrate_hps'],
                'whole_gain_percent': gain(a['whole_session_hashrate_hps'],
                                           b['whole_session_hashrate_hps']),
                'strict_candidates': strict['event_counts'].get('candidate', 0),
                'candidate_candidates': candidate['event_counts'].get('candidate', 0),
            })
    return {'schema_version': 1, 'status': supervision['status'],
            'stop_reason': supervision.get('reason'),
            'authorized_seconds': watchdog['authorized_seconds'],
            'watchdog_elapsed_seconds': watchdog['elapsed_seconds'],
            'supervisor_elapsed_seconds': supervision['elapsed_seconds'],
            'proposed_client_count': len(proposed['client_ids']),
            'runtime_baseline_client_count': supervision['baseline_client_count'],
            'runtime_baseline_utilization': supervision['baseline_utilization'],
            'completed_profiles': len(profiles), 'planned_profiles': len(ORDER),
            'complete_pairs': pairs, 'unmatched_profiles': unmatched,
            'profile_sha256_post_run': hashes,
            'warning': 'Incomplete short profiles cannot establish a repeatable session gain.'}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('manifest', 'run', 'watchdog', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    subprocess.run([sys.executable, '-B', str(ROOT / 'tools/research/gpu_throughput_manifest.py'),
                    'verify', '--repo', str(ROOT), '--manifest', str(args.manifest)], check=True)
    result = analyze(args.run, read(args.manifest), read(args.watchdog))
    result.update(manifest_sha256=sha(args.manifest), watchdog_sha256=sha(args.watchdog),
                  supervision_sha256=sha(args.run / 'supervision.json'),
                  report_source_sha256=sha(Path(__file__)))
    with args.output.open('x', encoding='utf-8', newline='\n') as stream:
        json.dump(result, stream, indent=2)
        stream.write('\n')
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    try:
        main()
    except (OSError, ValueError, KeyError, TypeError, subprocess.SubprocessError) as error:
        print(f'Report failed: {error}', file=sys.stderr)
        sys.exit(1)
