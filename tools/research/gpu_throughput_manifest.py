#!/usr/bin/env python3
"""Capture and verify the inputs to an offline GPU throughput comparison."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys


SOURCE_PATHS = (
    'CMakeLists.txt', 'tools/gpu', 'tools/research', 'include/pepepow',
    'tests/test_cuda_hoohash_digest.py', 'tests/test_cuda_blake3_stage.py',
    'tests/cuda_device_policy.py',
    'tests/test_cuda_bounded_search.py', 'tests/test_cuda_persistent_search.py',
    'tests/test_gpu_throughput_supervision.py', 'tests/test_gpu_throughput_analysis.py',
    'tests/test_q28_interval.py', 'tests/test_q28_run.py',
    'tests/cuda_slow_oracle_proxy.cpp', 'tools/offline_stratum_miner.cpp',
    'tools/cpu_benchmark.cpp', 'tools/cpu_benchmark_accounting.hpp',
    'tools/profile_loopback_mining.py', 'tests/vectors/stratum',
    'src/cuda_engine_ipc_process.cpp', 'src/cuda_engine_ipc_session.cpp',
)
PINS = {
    'core': 'bc08108ceccd957c79040dc7fedc1d56d8d47f97',
    'openlibm': '9fbeafcd4f1b6ef6aa3946c1c8faead50f38a94d',
}


def git(root, *args):
    return subprocess.check_output(['git', '-C', str(root), *args])


def sha256(path):
    digest = hashlib.sha256()
    with Path(path).open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            digest.update(block)
    return digest.hexdigest()


def file_identity(path):
    path = Path(path).resolve(strict=True)
    if not path.is_file():
        raise ValueError(f'Not a file: {path}')
    return {'path': str(path), 'size_bytes': path.stat().st_size,
            'sha256': sha256(path)}


def source_identity(root):
    root = Path(root).resolve(strict=True)
    top = Path(os.fsdecode(git(root, 'rev-parse', '--show-toplevel')).strip())
    if top.resolve() != root:
        raise ValueError('Repository path must be the Git root')
    names = git(root, 'ls-files', '-z', '--cached', '--others',
                '--exclude-standard', '--', *SOURCE_PATHS).split(b'\0')
    files = {}
    for raw in sorted(set(names) - {b''}):
        name = os.fsdecode(raw)
        path = root / name
        files[name] = sha256(path) if path.is_file() else None
    diffs = {}
    for label, options in [('index', ['--cached']), ('worktree', [])]:
        diff = git(root, 'diff', *options, '--binary', '--no-ext-diff',
                   '--no-textconv', '--', *SOURCE_PATHS)
        diffs[label + '_diff_sha256'] = hashlib.sha256(diff).hexdigest()
    return {
        'head': os.fsdecode(git(root, 'rev-parse', 'HEAD')).strip(),
        'tree': os.fsdecode(git(root, 'rev-parse', 'HEAD^{tree}')).strip(),
        'files_sha256': files,
        'status_in_scope': os.fsdecode(git(
            root, 'status', '--porcelain=v1', '--untracked-files=all',
            '--', *SOURCE_PATHS)).splitlines(),
        **diffs,
    }


def dependency_identity(name, path):
    path = Path(path).resolve(strict=True)
    if name not in PINS:
        raise ValueError(f'Unknown dependency: {name}')
    head = os.fsdecode(git(path, 'rev-parse', 'HEAD')).strip()
    status = os.fsdecode(git(path, 'status', '--porcelain=v1',
                             '--untracked-files=all')).splitlines()
    if head != PINS[name] or status:
        raise ValueError(f'{name} must be clean at {PINS[name]}, got {head}, {status}')
    return {'path': str(path), 'head': head, 'clean': True}


def pairs(values):
    result = {}
    for value in values:
        key, separator, item = value.partition('=')
        if not separator or not key or not item or key in result:
            raise ValueError(f'Expected unique NAME=VALUE, got {value!r}')
        result[key] = item
    return result


def capture(args):
    dependencies = pairs(args.dependency)
    if set(dependencies) != set(PINS):
        raise ValueError('Both core and openlibm dependencies are required')
    manifest = {
        'schema_version': 1,
        'source': source_identity(args.repo),
        'dependencies': {k: dependency_identity(k, v)
                         for k, v in dependencies.items()},
        'artifacts': {k: file_identity(v) for k, v in pairs(args.artifact).items()},
        'context': pairs(args.context),
    }
    output = Path(args.output)
    with output.open('x', encoding='utf-8', newline='\n') as stream:
        json.dump(manifest, stream, indent=2, sort_keys=True)
        stream.write('\n')
    print(f'Captured {output}')


def verify(args):
    manifest = json.loads(Path(args.manifest).read_text(encoding='utf-8'))
    if manifest.get('schema_version') != 1:
        raise ValueError('Unsupported manifest schema')
    if source_identity(args.repo) != manifest['source']:
        raise ValueError('Source identity changed')
    if set(manifest['dependencies']) != set(PINS):
        raise ValueError('Dependency entries changed')
    for name, entry in manifest['dependencies'].items():
        if dependency_identity(name, entry['path']) != entry:
            raise ValueError(f'Dependency identity changed: {name}')
    for name, entry in manifest['artifacts'].items():
        if file_identity(entry['path']) != entry:
            raise ValueError(f'Artifact identity changed: {name}')
    print('Verified source, pinned dependencies and all recorded artifacts')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest='command', required=True)
    create = sub.add_parser('capture')
    create.add_argument('--repo', default='.')
    create.add_argument('--output', required=True)
    create.add_argument('--dependency', action='append', default=[], metavar='NAME=PATH')
    create.add_argument('--artifact', action='append', default=[], metavar='NAME=PATH')
    create.add_argument('--context', action='append', default=[], metavar='NAME=VALUE')
    check = sub.add_parser('verify')
    check.add_argument('--repo', default='.')
    check.add_argument('--manifest', required=True)
    args = parser.parse_args()
    try:
        (capture if args.command == 'capture' else verify)(args)
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as error:
        print(f'Manifest error: {error}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
