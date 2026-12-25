#!/usr/bin/env python3
"""Conditional arithmetic tests for the research-only Q28 interval model."""

from fractions import Fraction
import math
from pathlib import Path
import random
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/research'))
from q28_interval import (Certificate, MODULUS, SCALE, TERM_LIMIT, THRESHOLD_TICKS,
                          Uncertain, classify, quantize, row_byte)


class IntervalTests(unittest.TestCase):
    def test_round_to_nearest_even(self):
        self.assertEqual(quantize(0.5 / SCALE), 0)
        self.assertEqual(quantize(1.5 / SCALE), 2)
        self.assertEqual(quantize(2.5 / SCALE), 2)
        self.assertEqual(quantize(3.5 / SCALE), 4)
        for value in (-0.0, -1.0, math.inf, math.nan, float(TERM_LIMIT)):
            with self.subTest(value=value), self.assertRaises(Uncertain):
                quantize(value)

    def test_selector_boundaries(self):
        self.assertTrue(classify(THRESHOLD_TICKS, 0))
        self.assertFalse(classify(THRESHOLD_TICKS + 1, 0))
        for ticks, radius in ((THRESHOLD_TICKS, 1), (0, 1), (MODULUS - 1, 1)):
            with self.subTest(ticks=ticks), self.assertRaises(Uncertain):
                classify(ticks, radius)

    def test_row_boundaries(self):
        self.assertEqual(row_byte(SCALE, 0), 1)
        self.assertEqual(row_byte(256 * SCALE + 5, 5), 0)
        for ticks, radius in ((SCALE - 1, 1), (SCALE, 1), (MODULUS - 1, 1)):
            with self.subTest(ticks=ticks), self.assertRaises(Uncertain):
                row_byte(ticks, radius)

    def test_invalid_inputs_and_zero(self):
        c = Certificate()
        with self.assertRaises(Uncertain):
            c.append(0, lambda branch: 1e-30)
        with self.assertRaises(Uncertain):
            c.append(1.5, lambda branch: 0.0)
        with self.assertRaises(Uncertain):
            c.finish_row()
        for _ in range(64):
            self.assertTrue(c.append(0, lambda branch: 0.0))
        self.assertEqual(c.finish_row(), 0)
        self.assertTrue(c.append(0, lambda branch: 0.0))

    def test_differential_binary64_rows(self):
        completed = 0
        for seed in range(12):
            rng = random.Random(seed)
            cert = Certificate()
            selector = 0.0
            try:
                for _ in range(64):
                    product = 0.0
                    for _ in range(64):
                        nibble = rng.randrange(16)
                        complex_term = rng.random() * 79000 if nibble else 0.0
                        simple_term = rng.random() * 1500 if nibble else 0.0
                        expected_branch = selector <= 0.02
                        branch = cert.append(nibble, lambda c: complex_term if c else simple_term)
                        self.assertEqual(branch, expected_branch)
                        product += complex_term if expected_branch else simple_term
                        selector = product / 1024 - math.floor(product / 1024)
                        exact_ticks = (Fraction.from_float(product) * SCALE) % MODULUS
                        delta = (exact_ticks - cert.selector_ticks) % MODULUS
                        self.assertLessEqual(min(delta, MODULUS - delta), cert.selector_radius)
                    self.assertEqual(cert.finish_row(), int(product) & 255)
                completed += 1
            except Uncertain:
                pass
        self.assertGreaterEqual(completed, 8)


if __name__ == '__main__':
    unittest.main()
