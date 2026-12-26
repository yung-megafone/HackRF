"""Reference signals. Known-good input for testing the converter and receivers."""
import numpy as np

from . import dmr, dsp, p25

# dibit -> symbol, the same mapping for DMR and P25
_SYMBOL = {(0, 1): 3, (0, 0): 1, (1, 0): -1, (1, 1): -3}


def bits_to_symbols(bits):
    return np.array([_SYMBOL[pair] for pair in zip(bits[::2], bits[1::2])], dtype=float)


def _tone(seconds, rate, hz):
    return np.sin(2 * np.pi * hz * np.arange(int(seconds * rate)) / rate)


def am(seconds, rate, tone_hz=1000, depth=0.8):
    envelope = 1 + depth * _tone(seconds, rate, tone_hz)
    return (envelope / (1 + depth)).astype(np.complex64)


def fm(seconds, rate, tone_hz=1000, deviation_hz=2500):
    return dsp.fm_modulate(deviation_hz * _tone(seconds, rate, tone_hz), rate)


def _four_level(bits, rate, symbol_rate, taps, outer_hz):
    if rate % symbol_rate:
        raise ValueError(f"rate must be a multiple of {symbol_rate}")
    freq = dsp.shape(bits_to_symbols(bits), rate // symbol_rate, taps) * outer_hz / 3
    return dsp.fm_modulate(freq, rate)


def dmr_idle(seconds, rate, colour_code=1):
    # RRC here and RRC in the receiver together have unit gain at the symbol.
    sps = rate // dmr.SYMBOL_RATE
    taps = dsp.root_raised_cosine(rate, dmr.SYMBOL_RATE, 0.2) * np.sqrt(sps)
    bits = dmr.idle_bits(colour_code, max(1, round(seconds / 0.030)))
    return _four_level(bits, rate, dmr.SYMBOL_RATE, taps, dmr.OUTER_DEVIATION_HZ)


def p25_tdu(seconds, rate, nac=0x293):
    taps = dsp.c4fm_tx_taps(rate)
    bits = p25.tdu_bits(nac, max(1, round(seconds / 0.015)))
    return _four_level(bits, rate, p25.SYMBOL_RATE, taps, p25.OUTER_DEVIATION_HZ)
