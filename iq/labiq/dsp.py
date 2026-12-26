"""Small DSP helpers shared by the generators, converter and tests."""
from math import gcd

import numpy as np
from scipy import signal


def resample(x, rate_in, rate_out):
    rate_in, rate_out = int(rate_in), int(rate_out)
    if rate_in == rate_out:
        return x
    g = gcd(rate_in, rate_out)
    return signal.resample_poly(x, rate_out // g, rate_in // g).astype(x.dtype)


def fm_modulate(freq_hz, rate):
    """Instantaneous frequency in Hz -> constant-envelope complex baseband."""
    phase = 2 * np.pi * np.cumsum(np.asarray(freq_hz, dtype=np.float64)) / rate
    return np.exp(1j * phase).astype(np.complex64)


def fm_demodulate(iq, rate):
    """Complex baseband -> instantaneous frequency in Hz."""
    return np.angle(iq[1:] * np.conj(iq[:-1])) * rate / (2 * np.pi)


def occupied_bandwidth(iq, rate, fraction=0.99):
    n = min(4096, len(iq))
    f, p = signal.welch(iq, rate, nperseg=n, return_onesided=False)
    order = np.argsort(f)
    f, c = f[order], np.cumsum(p[order])
    c /= c[-1]
    lo = f[np.searchsorted(c, (1 - fraction) / 2)]
    hi = f[np.searchsorted(c, (1 + fraction) / 2)]
    return float(hi - lo)


def root_raised_cosine(rate, symbol_rate, alpha, span=16):
    """RRC taps scaled so RRC * RRC has unit gain at the symbol instant."""
    sps = rate / symbol_rate
    t = np.arange(-int(span * sps / 2), int(span * sps / 2) + 1) / sps
    h = np.empty_like(t)
    for i, x in enumerate(t):
        if abs(x) < 1e-9:
            h[i] = 1 - alpha + 4 * alpha / np.pi
        elif abs(abs(4 * alpha * x) - 1) < 1e-9:
            h[i] = alpha / np.sqrt(2) * ((1 + 2 / np.pi) * np.sin(np.pi / (4 * alpha))
                                         + (1 - 2 / np.pi) * np.cos(np.pi / (4 * alpha)))
        else:
            h[i] = (np.sin(np.pi * x * (1 - alpha)) + 4 * alpha * x * np.cos(np.pi * x * (1 + alpha))) \
                / (np.pi * x * (1 - (4 * alpha * x) ** 2))
    return h / np.sqrt(np.sum(h ** 2))


def c4fm_tx_taps(rate, symbol_rate=4800, alpha=0.2, span=16):
    """P25 C4FM shaping: raised cosine times inverse sinc, by frequency sampling."""
    sps = rate / symbol_rate
    n = int(span * sps) | 1
    f = np.fft.rfftfreq(8 * n, 1 / rate)
    lo, hi = symbol_rate * (1 - alpha) / 2, symbol_rate * (1 + alpha) / 2
    rc = np.where(f <= lo, 1.0, np.where(f >= hi, 0.0, 0.5 + 0.5 * np.cos(np.pi * (f - lo) / (hi - lo))))
    h = np.fft.fftshift(np.fft.irfft(rc / np.sinc(f / symbol_rate)))
    mid = len(h) // 2
    return h[mid - n // 2: mid + n // 2 + 1] * sps * np.hamming(n)


def shape(symbols, sps, taps):
    up = np.zeros(len(symbols) * sps)
    up[::sps] = symbols
    return signal.fftconvolve(up, taps, mode="full")
