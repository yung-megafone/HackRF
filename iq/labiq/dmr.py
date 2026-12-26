"""DMR Tier II base-station idle signal (ETSI TS 102 361-1), from bits up.

Real bursts: BPTC(196,96) payload, Golay-protected slot type with the colour
code, BS data sync and a CACH. A decoder should lock and report idle on the
chosen colour code. No voice: that belongs in SABLE.
"""
import numpy as np

SYMBOL_RATE = 4800
BS_DATA_SYNC = 0xDFF57D75DF5D
IDLE_PAYLOAD = bytes.fromhex("FF83DF1732094ED1E7CD8A91")
DATA_TYPE_IDLE = 0b1001
OUTER_DEVIATION_HZ = 1944.0


def int_bits(value, width):
    return [(value >> (width - 1 - i)) & 1 for i in range(width)]


def golay_20_8(byte):
    """Systematic (20,8): shortened (23,12) Golay plus overall parity."""
    reg = byte << 11
    for i in range(18, 10, -1):
        if reg >> i & 1:
            reg ^= 0xC75 << (i - 11)
    word = byte << 11 | reg
    return word << 1 | bin(word).count("1") & 1


def _parity(d, *index):
    return sum(d[i] for i in index) & 1


def bptc_196_96(info):
    """96 information bits -> 196 interleaved bits."""
    grid = np.zeros((13, 15), dtype=int)
    grid[0, 3:11] = info[:8]
    grid[1:9, :11] = np.reshape(info[8:], (8, 11))
    for r in range(9):
        d = grid[r]
        d[11] = _parity(d, 0, 1, 2, 3, 5, 7, 8)
        d[12] = _parity(d, 1, 2, 3, 4, 6, 8, 9)
        d[13] = _parity(d, 2, 3, 4, 5, 7, 9, 10)
        d[14] = _parity(d, 0, 1, 2, 4, 6, 7, 10)
    for c in range(15):
        d = grid[:, c]
        d[9] = _parity(d, 0, 1, 3, 5, 6)
        d[10] = _parity(d, 0, 1, 2, 4, 6, 7)
        d[11] = _parity(d, 0, 1, 2, 3, 5, 7, 8)
        d[12] = _parity(d, 0, 2, 4, 5, 8)
    flat = np.concatenate(([0], grid.ravel()))
    out = np.zeros(196, dtype=int)
    out[(np.arange(196) * 181) % 196] = flat
    return out.tolist()


def cach(slot):
    """24-bit common announcement channel: slot number, no short LC content."""
    at, tc, lcss = 1, slot, (0, 0)
    d = [at, tc, *lcss]
    tact = d + [_parity(d, 0, 1, 2), _parity(d, 1, 2, 3), _parity(d, 0, 1, 3)]
    bits = [0] * 24
    for pos, bit in zip((0, 4, 8, 12, 14, 18, 22), tact):
        bits[pos] = bit
    return bits


def idle_burst(colour_code):
    if not 0 <= colour_code <= 15:
        raise ValueError("DMR colour code is 0-15")
    payload = bptc_196_96([b for byte in IDLE_PAYLOAD for b in int_bits(byte, 8)])
    slot_type = int_bits(golay_20_8(colour_code << 4 | DATA_TYPE_IDLE), 20)
    return payload[:98] + slot_type[:10] + int_bits(BS_DATA_SYNC, 48) + slot_type[10:] + payload[98:]


def idle_bits(colour_code, bursts):
    out = []
    for n in range(bursts):
        out += cach(n & 1) + idle_burst(colour_code)
    return out
