#!/usr/bin/env python3
"""Extract per-target CUDA compiler resource reports from a Ninja build log."""

import argparse
import hashlib
import json
from pathlib import Path
import re
import sys


def identity(path):
    data = path.read_bytes()
    return {'name': path.name, 'sha256': hashlib.sha256(data).hexdigest(), 'size_bytes': len(data)}


def parse(text):
    targets = {}
    target = None
    function = None
    for line in text.splitlines():
        if re.match(r'^\[\d+/\d+\] ', line):
            match = re.search(r'Building CUDA object .*?\\(pepepow-cuda-hoohash-search(?:-exact-lut)?)\.dir', line)
            target = match.group(1) if match else None
            function = None
            if target:
                if target in targets:
                    raise ValueError(f'Duplicate target {target}')
                targets[target] = {}
        if not target:
            continue
        match = re.search(r"Compiling entry function '([^']+)' for '([^']+)'", line)
        if match:
            symbol, arch = match.groups()
            if arch != 'sm_86':
                raise ValueError(f'Unexpected architecture {arch}')
            function = {'symbol': symbol, 'architecture': arch}
            targets[target][symbol] = function
            continue
        if function is None:
            continue
        match = re.search(r'(\d+) bytes stack frame, (\d+) bytes spill stores, (\d+) bytes spill loads', line)
        if match:
            function.update(zip(('stack_frame_bytes', 'spill_store_bytes', 'spill_load_bytes'), map(int, match.groups())))
        match = re.search(r'Used (\d+) registers, used (\d+) barriers', line)
        if match:
            function.update(zip(('registers_per_thread', 'barriers'), map(int, match.groups())))
            function = None
    required = {'pepepow-cuda-hoohash-search', 'pepepow-cuda-hoohash-search-exact-lut'}
    if set(targets) != required:
        raise ValueError('Missing strict or candidate CUDA target')
    for name, functions in targets.items():
        if not any('calculateDigests' in symbol for symbol in functions):
            raise ValueError(f'Missing digest kernel in {name}')
        if any('registers_per_thread' not in f or 'stack_frame_bytes' not in f for f in functions.values()):
            raise ValueError(f'Incomplete resource report for {name}')
    return targets


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('log', 'source', 'cache', 'strict', 'candidate', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    try:
        text = args.log.read_bytes().decode('utf-8', errors='replace')
        report = {'schema_version': 1, 'scope': 'offline sm_86 compiler resource report',
                  'identities': {key: identity(getattr(args, key)) for key in
                                 ('log', 'source', 'cache', 'strict', 'candidate')},
                  'targets': parse(text)}
        with args.output.open('x', encoding='utf-8', newline='\n') as stream:
            json.dump(report, stream, indent=2, sort_keys=True)
            stream.write('\n')
    except (OSError, ValueError) as error:
        print(f'Resource report failed: {error}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
