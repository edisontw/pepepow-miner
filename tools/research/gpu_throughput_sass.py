#!/usr/bin/env python3
"""Summarize static sm_86 instructions from the two search helpers."""

import argparse
from collections import Counter
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess


KERNELS = ('calculateDigests', 'prepareHashInputs', 'generateMatrix',
           'generateSimpleLookup', 'collectTargetCandidates')
INSTRUCTION = re.compile(
    r'^\s*/\*([0-9a-fA-F]+)\*/\s*(?:@!?[\w.]+\s+)?'
    r'([A-Z][A-Z0-9_.]*)\b(.*?);')


def identity(path):
    digest = hashlib.sha256()
    with path.open('rb') as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b''):
            digest.update(chunk)
    return {'name': path.name, 'size_bytes': path.stat().st_size,
            'sha256': digest.hexdigest()}


def summarize(text):
    architectures = set(re.findall(r'^arch = (\w+)', text, re.MULTILINE))
    if architectures != {'sm_86'}:
        raise ValueError(f'Expected only sm_86, found {sorted(architectures)}')
    kernels = {}
    current = None
    for line in text.splitlines():
        if 'Function :' in line:
            symbol = line.split('Function :', 1)[1].strip()
            name = next((name for name in KERNELS if name in symbol), None)
            if name in kernels:
                raise ValueError(f'Duplicate kernel: {name}')
            current = None
            if name:
                current = {'symbol': symbol, 'opcodes': Counter(),
                           'backward_branch_targets': 0}
                kernels[name] = current
            continue
        match = INSTRUCTION.match(line) if current is not None else None
        if not match:
            continue
        address, instruction, operands = match.groups()
        opcode = instruction.split('.')[0]
        current['opcodes'][opcode] += 1
        target = re.search(r'\b0x([0-9a-fA-F]+)\b', operands)
        if opcode == 'BRA' and target and int(target[1], 16) < int(address, 16):
            current['backward_branch_targets'] += 1
    if not {'calculateDigests', 'prepareHashInputs', 'generateMatrix',
            'collectTargetCandidates'} <= kernels.keys():
        raise ValueError('Required kernels missing from disassembly')
    for kernel in kernels.values():
        counts = kernel['opcodes']
        kernel['decoded_instructions'] = sum(counts.values())
        kernel['opcodes'] = dict(sorted(counts.items()))
    return kernels


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('strict', 'candidate', 'cuobjdump', 'nvdisasm', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    env = os.environ.copy()
    env['PATH'] = str(args.nvdisasm.resolve().parent) + os.pathsep + env.get('PATH', '')
    report = {'schema_version': 1, 'scope': 'static decoded instructions, sm_86',
              'tools': {'cuobjdump': identity(args.cuobjdump),
                        'nvdisasm': identity(args.nvdisasm)}, 'variants': {}}
    for name, binary in (('strict', args.strict), ('candidate', args.candidate)):
        result = subprocess.run([str(args.cuobjdump.resolve()), '--dump-sass',
                                 str(binary.resolve())], env=env, capture_output=True,
                                check=True)
        report['variants'][name] = {
            'binary': identity(binary),
            'disassembly_sha256': hashlib.sha256(result.stdout).hexdigest(),
            'kernels': summarize(result.stdout.decode('utf-8'))}
    with args.output.open('x', encoding='utf-8', newline='\n') as stream:
        json.dump(report, stream, indent=2, sort_keys=True)
        stream.write('\n')


if __name__ == '__main__':
    main()
