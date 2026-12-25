#!/usr/bin/env python3
"""Map local memory instructions to source lines after checking SASS encodings."""

import argparse
from collections import Counter
import json
from pathlib import Path
import re

from gpu_throughput_manifest import sha256
from gpu_throughput_run import ROOT


BASE = ROOT / 'build/gpu-throughput-20261224'
SASS = ROOT / 'docs/VALIDATION_EVIDENCE/G4/gpu-throughput-stage4-sass-20261224.json'
ADDRESS = re.compile(r'/\*([0-9a-fA-F]+)\*/')
ENCODING = re.compile(r'/\*\s*(0x[0-9a-fA-F]+)\s*\*/')
SOURCE = re.compile(r'//## File "([^"]+)", line (\d+)')
LOCAL = re.compile(r'/\*[0-9a-fA-F]+\*/\s*(?:@!?[\w.]+\s+)?(LDL|STL)(?:\.|\s)')


def decode(path, annotated):
    active = False
    source = None
    instructions = []
    locations = Counter()
    for line in path.read_text(encoding='utf-8-sig').splitlines():
        if annotated and re.match(r'\s*\.section\s+', line):
            active = bool(re.search(r'\.section\s+\.text\..*calculateDigests', line))
            source = None
        if not annotated and 'Function :' in line:
            active = 'calculateDigests' in line
        if not active:
            continue
        match = SOURCE.search(line)
        if match:
            source = (re.split(r'[/\\]', match[1])[-1], int(match[2]))
        address, encoding = ADDRESS.search(line), ENCODING.search(line)
        if address and encoding:
            instructions.append([address[1].lower(), encoding[1].lower()])
            local = LOCAL.search(line)
            if annotated and local:
                if source is None:
                    raise ValueError('Local instruction has no source attribution')
                locations[(*source, local[1])] += 1
        elif encoding and instructions:
            instructions[-1].append(encoding[1].lower())
    if not instructions or any(len(item) != 3 for item in instructions):
        raise ValueError(f'Incomplete instruction encodings in {path}')
    return instructions, locations


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    original_report = json.loads(SASS.read_text(encoding='utf-8'))['variants']
    report = {'schema_version': 1, 'scope': 'static calculateDigests source attribution',
              'build_script_sha256': sha256(BASE / 'stage4-lineinfo/build-lineinfo.cmd'),
              'source_sha256': {name: sha256(ROOT / 'tools/gpu' / name) for name in
                                ('cuda_hoohash_digest_stage.cu',
                                 'cuda_hoohash_fp64_diagnostic.cuh',
                                 'cuda_openlibm_trig_diagnostic.cuh')},
              'variants': {}}
    for name in ('strict', 'candidate'):
        original = BASE / 'stage4-static' / (name + '.sass.txt')
        annotated = BASE / 'stage4-lineinfo' / (name + '.encoded.sass.txt')
        cubin = BASE / 'stage4-lineinfo' / (name + '.cubin')
        if sha256(original) != original_report[name]['disassembly_sha256']:
            raise ValueError(f'Original disassembly changed for {name}')
        first, _ = decode(original, False)
        second, locations = decode(annotated, True)
        if first != second:
            raise ValueError(f'Instruction encodings differ for {name}')
        report['variants'][name] = {
            'binary': original_report[name]['binary'], 'cubin_sha256': sha256(cubin),
            'annotated_disassembly_sha256': sha256(annotated),
            'matching_instruction_encodings': len(first),
            'local_instructions': [
                {'file': file, 'line': line, 'opcode': opcode, 'count': count}
                for (file, line, opcode), count in sorted(locations.items())]}
    with args.output.open('x', encoding='utf-8', newline='\n') as stream:
        json.dump(report, stream, indent=2, sort_keys=True)
        stream.write('\n')


if __name__ == '__main__':
    main()
