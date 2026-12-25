#!/usr/bin/env python3
"""Compare embedded CUDA fatbins in two Windows search helpers without running them."""

import argparse
import hashlib
import json
from pathlib import Path
import struct
import sys


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def inspect(path):
    data = path.read_bytes()
    if len(data) < 64 or data[:2] != b'MZ':
        raise ValueError('Expected a PE executable')
    pe = struct.unpack_from('<I', data, 0x3c)[0]
    if pe + 24 > len(data) or data[pe:pe + 4] != b'PE\0\0':
        raise ValueError('Invalid PE header')
    machine, count = struct.unpack_from('<HH', data, pe + 4)
    optional = struct.unpack_from('<H', data, pe + 20)[0]
    table = pe + 24 + optional
    if (machine != 0x8664 or optional < 2 or table + count * 40 > len(data) or
            struct.unpack_from('<H', data, pe + 24)[0] != 0x20b):
        raise ValueError('Expected a complete x64 PE section table')
    matches = []
    for i in range(count):
        header = table + i * 40
        if data[header:header + 8].rstrip(b'\0') != b'.nv_fatb':
            continue
        virtual, _, raw, offset = struct.unpack_from('<IIII', data, header + 8)
        if not virtual or virtual > raw or offset < table + count * 40 or offset + raw > len(data):
            raise ValueError('Invalid CUDA fatbin section')
        matches.append(data[offset:offset + virtual])
    if len(matches) != 1:
        raise ValueError('Expected exactly one CUDA fatbin section')
    return {'name': path.name, 'file_sha256': sha256(data), 'file_size_bytes': len(data),
            'fatbin_sha256': sha256(matches[0]), 'fatbin_size_bytes': len(matches[0])}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('before', 'after', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    try:
        before, after = inspect(args.before), inspect(args.after)
        report = {'schema_version': 1, 'before': before, 'after': after,
                  'fatbins_equal': before['fatbin_sha256'] == after['fatbin_sha256'],
                  'scope': 'PE .nv_fatb section only; host code and session performance are outside this comparison'}
        with args.output.open('x', encoding='utf-8', newline='\n') as stream:
            json.dump(report, stream, indent=2, sort_keys=True)
            stream.write('\n')
        return 0 if report['fatbins_equal'] else 1
    except (OSError, ValueError, struct.error) as error:
        print(f'Binary comparison failed: {error}', file=sys.stderr)
        return 1


if __name__ == '__main__':
    sys.exit(main())
