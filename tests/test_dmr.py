"""DMR's framing and error correction, with bursts made from the standard's tables.

Copyright (C) 2026 yung-megafone
SPDX-License-Identifier: GPL-2.0-or-later
"""
import pytest

from signals import cli


def fields(percent):
    """By field, how many in 1000 were read right, and wrong."""
    return {name: (float(right), float(wrong)) for name, right, wrong in
            (line.split() for line in cli("dmr", str(percent)).stdout.decode().splitlines())}


def test_bursts_as_sent():
    assert len(fields(0)) == 8 and set(fields(0).values()) == {(1000, 0)}


@pytest.mark.parametrize("percent,least", [
    (1, {"sync": 999, "type": 999, "header": 995, "end": 995, "block": 995, "signalling": 999, "link": 975}),
    (5, {"sync": 850, "type": 980, "header": 770, "end": 770, "block": 770, "signalling": 945, "link": 320}),
])
def test_bit_errors(percent, least):
    got = fields(percent)
    assert all(got[name][0] > x for name, x in least.items()), got
    assert all(got[name][1] < 1 for name in ("sync", "header", "end", "block")) and got["link"][1] < 4, got


def test_noise():
    """Half of the bits wrong. The short codes take some random words for good ones, which is why nothing relies on one alone."""
    got = fields(50)
    assert all(sum(got[name]) < 1 for name in ("sync", "header", "end", "block", "link")), got
