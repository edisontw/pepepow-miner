"""GPU-free contracts for the Stage 8 research tools."""

import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/research'))
import gpu_stage41_profile as profile
import gpu_stage8_compare as comparison
import gpu_stage8_static as static


class Stage8ResearchTests(unittest.TestCase):
    def test_client_classification(self):
        raw = ('4, [Insufficient Permissions]\n12, [Insufficient Permissions]\n'
               '13, [Insufficient Permissions]\n14, [Insufficient Permissions]\n'
               '15, [Insufficient Permissions]\n16, [Insufficient Permissions]')
        with patch.object(profile, 'nvidia_query', return_value=raw), patch.object(
                profile, 'process_names', return_value={4: 'system', 12: 'dwm.exe', 13: 'llama-server.exe',
                                                      15: 'nvidia-smi.exe', 16: 'ncu.exe'}):
            clients = profile.client_types()
        self.assertEqual([clients[n]['kind'] for n in (4, 12, 13, 14, 15, 16)],
                         ['desktop', 'desktop', 'compute_or_unknown', 'stale', 'monitor', 'compute_or_unknown'])

    def test_static_counts_include_only_selected_functions(self):
        text = '''Function : calculateDigests
 /*0000*/ LDL R1, [R2];
 /*0010*/ STL [R2], R1;
Function : unrelated
 /*0000*/ LDL R1, [R2];
Function : openlibmKernelRemPio2
 /*0000*/ BRA 0x10;
'''
        result = static.summarize(text)
        self.assertEqual(result['calculateDigests']['decoded_instructions'], 2)
        self.assertEqual(result['openlibmKernelRemPio2']['opcodes'], {'BRA': 1})

    def test_paired_comparison(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            rows = []
            for pair in range(2):
                for name, value in (('strict', 100), ('lut', 105), ('outline', 110)):
                    rows.append({'pair': pair, 'variant': name, 'digest_hps': value})
                    (output / f'miner-{pair}-{name}.json').write_text(json.dumps(
                        {'summary': {'whole_session_hashrate_hps': value}}), encoding='utf-8')
            (output / 'kernel-samples.json').write_text(json.dumps(rows), encoding='utf-8')
            result = comparison.compare(output)
            for metric in result['outline_vs_strict'].values():
                self.assertAlmostEqual(metric['median_percent'], 10)


if __name__ == '__main__':
    unittest.main()
