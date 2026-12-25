#!/usr/bin/env python3
"""Test the offline profile analyzer with synthetic receipts."""

import hashlib
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/research'))
from gpu_throughput_analyze import analyze
from gpu_throughput_resources import parse
from gpu_throughput_binary_identity import inspect


class AnalysisTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.manifest = {
            'source': {'head': 'head', 'files_sha256': {'tools/profile_loopback_mining.py': 'profiler'}},
            'artifacts': {k: {'sha256': k} for k in ('strict', 'candidate', 'miner', 'oracle')},
        }
        self.summary = {'profiles': []}
        for mode in ('one-shot', 'persistent'):
            for index in range(2):
                pair = {'mode': mode, 'pair': index}
                for kind in ('strict', 'candidate'):
                    row = {
                        'cuda_engine_sha256': kind, 'miner_sha256': 'miner', 'cpu_oracle_sha256': 'oracle',
                        'profiler_sha256': 'profiler', 'source_head': 'head', 'cuda_engine_mode': mode,
                        'device': 'cuda', 'nonce_count_per_search': 512, 'cuda_batch_size': 128,
                        'threads': 1, 'requested_profile_seconds': 6, 'fixture_sha256': 'fixture',
                        'timing_distributions': {'gpu_kernel_us': {'median': 100}},
                        'summary': {'average_active_search_rate_hps': 10, 'whole_session_hashrate_hps': 8},
                        'session_setup_timing': {'stop_file_to_process_exit_us': 5}, 'event_counts': {},
                    }
                    raw = json.dumps(row).encode('utf-8')
                    (self.root / f'pair-{index}-{mode}-{kind}.json').write_bytes(raw)
                    pair[kind] = {'profile_sha256': hashlib.sha256(raw).hexdigest()}
                self.summary['profiles'].append(pair)

    def test_complete_pairs(self):
        result = analyze(self.root, self.summary, self.manifest)
        self.assertEqual(len(result['groups']), 4)
        self.assertEqual(result['groups']['persistent/candidate']['run_count'], 2)

    def test_tampered_profile(self):
        (self.root / 'pair-0-one-shot-strict.json').write_text('{}', encoding='utf-8')
        with self.assertRaisesRegex(ValueError, 'hash changed'):
            analyze(self.root, self.summary, self.manifest)

    def test_mismatched_binary(self):
        self.manifest['artifacts']['candidate']['sha256'] = 'changed'
        with self.assertRaisesRegex(ValueError, 'identity or schedule'):
            analyze(self.root, self.summary, self.manifest)

    def test_missing_pair(self):
        self.summary['profiles'].pop()
        with self.assertRaisesRegex(ValueError, 'complete reversed pairs'):
            analyze(self.root, self.summary, self.manifest)

    def test_resource_report(self):
        def section(index, name):
            return (f'[{index}/2] Building CUDA object CMakeFiles\\{name}.dir\\kernel.obj\n'
                    "ptxas info : Compiling entry function 'calculateDigests' for 'sm_86'\n"
                    '    688 bytes stack frame, 0 bytes spill stores, 0 bytes spill loads\n'
                    'ptxas info : Used 80 registers, used 0 barriers\n')
        log = section(1, 'pepepow-cuda-hoohash-search') + section(2, 'pepepow-cuda-hoohash-search-exact-lut')
        targets = parse(log)
        self.assertEqual(targets['pepepow-cuda-hoohash-search']['calculateDigests']['registers_per_thread'], 80)
        with self.assertRaisesRegex(ValueError, 'Unexpected architecture'):
            parse(log.replace('sm_86', 'sm_75'))
        with self.assertRaisesRegex(ValueError, 'Missing strict or candidate'):
            parse(section(1, 'pepepow-cuda-hoohash-search'))

    def test_embedded_fatbin_identity(self):
        def executable(payload, host):
            data = bytearray(160 + len(payload))
            data[:2] = b'MZ'
            struct.pack_into('<I', data, 0x3c, 64)
            data[64:68] = b'PE\0\0'
            struct.pack_into('<HH', data, 68, 0x8664, 1)
            struct.pack_into('<H', data, 84, 2)
            struct.pack_into('<H', data, 88, 0x20b)
            data[90:98] = b'.nv_fatb'
            struct.pack_into('<IIII', data, 98, len(payload), 0, len(payload), 160)
            data[120] = host
            data[160:] = payload
            return data
        a, b = self.root / 'a.exe', self.root / 'b.exe'
        a.write_bytes(executable(b'cuda', 1))
        b.write_bytes(executable(b'cuda', 2))
        self.assertEqual(inspect(a)['fatbin_sha256'], inspect(b)['fatbin_sha256'])
        self.assertNotEqual(inspect(a)['file_sha256'], inspect(b)['file_sha256'])
        b.write_bytes(executable(b'other', 2))
        self.assertNotEqual(inspect(a)['fatbin_sha256'], inspect(b)['fatbin_sha256'])
        b.write_bytes(b'invalid')
        with self.assertRaisesRegex(ValueError, 'PE executable'):
            inspect(b)


if __name__ == '__main__':
    unittest.main()
