"""P25 Phase 1 terminator data units (TIA-102.BAAA), from bits up.

A TDU is the smallest complete P25 frame: frame sync plus a BCH-protected NID
carrying the NAC. A decoder should lock and report the NAC. No voice: that
belongs in SABLE.
"""
from .dmr import int_bits

SYMBOL_RATE = 4800
FRAME_SYNC = 0x5575F5FF77FF
DUID_TDU = 0x3
BCH_GENERATOR = 0o6331141367235453
OUTER_DEVIATION_HZ = 1800.0


def bch_63_16(info):
    reg = info << 47
    for i in range(62, 46, -1):
        if reg >> i & 1:
            reg ^= BCH_GENERATOR << (i - 47)
    return info << 47 | reg


def tdu_bits(nac, frames):
    if not 0 <= nac <= 0xFFF:
        raise ValueError("P25 NAC is 0x000-0xFFF")
    nid = bch_63_16(nac << 4 | DUID_TDU) << 1  # the 64th (parity) bit is 0 for a TDU
    body = int_bits(FRAME_SYNC, 48) + int_bits(nid, 64) + [0] * 28
    frame = []
    for i in range(0, 140, 70):  # a 2-bit status symbol follows every 70 bits
        frame += body[i:i + 70] + [1, 0]
    return frame * frames
