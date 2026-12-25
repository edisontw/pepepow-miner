#!/usr/bin/env python3
"""Conditional Q28 interval model for research. This does not compute HooHash."""

import math

SCALE = 1 << 28
MODULUS = 1024 * SCALE
_threshold_numerator, _threshold_denominator = (0.02).as_integer_ratio()
THRESHOLD_TICKS = _threshold_numerator * MODULUS // _threshold_denominator
TERM_LIMIT = 80000
ROW_WIDTH = 64
ROW_COUNT = 64


class Uncertain(ValueError):
    """The caller must abandon this nonce and use the exact reference."""


def quantize(term):
    """Round a nonnegative binary64 term to Q28 using ties to even."""
    if not isinstance(term, float) or not math.isfinite(term) or not 0 <= term < TERM_LIMIT:
        raise Uncertain('term outside the certified range')
    if math.copysign(1.0, term) < 0:
        raise Uncertain('negative zero is outside the certified range')
    numerator, denominator = term.as_integer_ratio()
    ticks, remainder = divmod(numerator * SCALE, denominator)
    if 2 * remainder > denominator or (2 * remainder == denominator and ticks & 1):
        ticks += 1
    return ticks


def classify(ticks, radius):
    """Return True for the complex branch, False for the simple branch."""
    if not 0 <= ticks < MODULUS or radius < 0 or radius > ticks or ticks + radius >= MODULUS:
        raise Uncertain('selector interval crosses the modulo boundary')
    if ticks + radius <= THRESHOLD_TICKS:
        return True
    if ticks - radius > THRESHOLD_TICKS:
        return False
    raise Uncertain('selector interval crosses the branch threshold')


def row_byte(ticks, radius):
    """Return the low eight bits of the row integer when its floor is known."""
    if not 0 <= ticks < MODULUS or radius < 0:
        raise Uncertain('invalid row interval')
    fraction = ticks % SCALE
    if radius > fraction or fraction + radius >= SCALE:
        raise Uncertain('row interval crosses an integer boundary')
    return (ticks // SCALE) & 255


class Certificate:
    """Track row sums and the selector carried between rows.

    The callback must return the identical binary64 term as the strict path for
    the supplied branch. Any Uncertain result requires a whole-nonce fallback.
    """

    def __init__(self):
        self.selector_ticks = 0
        self.selector_radius = 0
        self.row_ticks = 0
        self.row_radius = 0
        self.column = 0
        self.rows = 0

    def append(self, nibble, term_for_branch):
        if (self.rows >= ROW_COUNT or self.column >= ROW_WIDTH or
                type(nibble) is not int or not 0 <= nibble <= 15):
            raise Uncertain('invalid row or nibble')
        complex_branch = classify(self.selector_ticks, self.selector_radius)
        term = term_for_branch(complex_branch)
        increment = quantize(term)
        if nibble == 0 and term != 0.0:
            raise Uncertain('zero nibble contributed a nonzero term')
        self.row_ticks = (self.row_ticks + increment) % MODULUS
        self.row_radius += int(nibble != 0)
        self.selector_ticks = self.row_ticks
        self.selector_radius = self.row_radius
        self.column += 1
        return complex_branch

    def finish_row(self):
        if self.column != ROW_WIDTH:
            raise Uncertain('incomplete row')
        value = row_byte(self.row_ticks, self.row_radius)
        self.row_ticks = 0
        self.row_radius = 0
        self.column = 0
        self.rows += 1
        return value
