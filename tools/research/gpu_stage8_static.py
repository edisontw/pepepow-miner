#!/usr/bin/env python3
"""Compare static digest and outlined reduction instructions without GPU execution."""

import argparse
from collections import Counter
import hashlib
import json
import os
from pathlib import Path
import subprocess

from gpu_throughput_sass import INSTRUCTION, identity


def summarize(text):
    functions = {}
    current = None
    for line in text.splitlines():
        if 'Function :' in line:
            symbol = line.split('Function :', 1)[1].strip()
            kind = next((name for name in ('calculateDigests', 'openlibmKernelRemPio2')
                         if name in symbol), None)
            current = Counter() if kind else None
            if kind:
                if kind in functions:
                    raise ValueError(f'Duplicate {kind}')
                functions[kind] = {'symbol': symbol, 'opcodes': current}
        match = INSTRUCTION.match(line) if current is not None else None
        if match:
            current[match[2].split('.')[0]] += 1
    if 'calculateDigests' not in functions:
        raise ValueError('Digest kernel missing')
    for function in functions.values():
        function['decoded_instructions'] = sum(function['opcodes'].values())
        function['opcodes'] = dict(sorted(function['opcodes'].items()))
    return functions


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('strict', 'candidate', 'cuobjdump', 'nvdisasm', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    env = os.environ.copy()
    env['PATH'] = str(args.nvdisasm.resolve().parent) + os.pathsep + env.get('PATH', '')
    report = {'scope': 'static sm_86 instruction counts; not dynamic traffic', 'variants': {}}
    for name in ('strict', 'candidate'):
        binary = getattr(args, name)
        result = subprocess.run([str(args.cuobjdump.resolve()), '--dump-sass', str(binary.resolve())],
                                env=env, capture_output=True, check=True)
        text = result.stdout.decode('utf-8')
        if 'arch = sm_86' not in text:
            raise ValueError('Expected sm_86 binary')
        report['variants'][name] = {'binary': identity(binary),
            'disassembly_sha256': hashlib.sha256(result.stdout).hexdigest(),
            'functions': summarize(text)}
    report['tools'] = {'cuobjdump': identity(args.cuobjdump), 'nvdisasm': identity(args.nvdisasm)}
    with args.output.open('x', encoding='utf-8') as stream:
        json.dump(report, stream, indent=2, sort_keys=True)
        stream.write('\n')


if __name__ == '__main__':
    main()
