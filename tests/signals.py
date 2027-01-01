"""What the tests share: signals as I/Q through the firmware's filters, and comparing speech.

Copyright (C) 2026 yung-megafone
SPDX-License-Identifier: GPL-2.0-or-later
"""
import re
import subprocess
import sys
import wave
from pathlib import Path

import numpy as np
from scipy import signal

HERE = Path(__file__).resolve().parent
LAB = HERE.parent
sys.path.insert(0, str(LAB / "iq"))
from labiq import dsp  # noqa: E402

CLI = HERE / "build/voice_cli"
TAPS = (LAB / "mayhem-firmware/firmware/common/dsp_fir_taps.hpp").read_text()
RATE = 384000  # after the firmware's first decimator
SYMBOL = np.array([1.0, 3.0, -1.0, -3.0])  # by dibit
with wave.open(str(HERE / "speech.wav")) as w:  # made with espeak-ng
    SPEECH = w.readframes(w.getnframes())
# speech.wav as P25 transmissions in dibits, 0xFF for no signal, and as voice frames of 18 bytes. Recorded, as there is no encoder
# here. The encrypted ones are for the keys in test_p25_voice.py.
P25_SIGNALS = np.load(HERE / "p25_signals.npz")


def cli(*args, data=b""):
    return subprocess.run([CLI, *args], input=data, capture_output=True, check=True)


def firmware_taps(name):
    if name == "taps_nxdn_6k25_channel":
        body = re.search(r"\{\{(.*?)\}\}", (LAB / "common/nxdn_channel_taps.hpp").read_text(), re.S).group(1)
        return np.array([int(x) for x in body.split(",")]) / 65536
    body = re.search(name + r"\{.*?\.taps = \{\{(.*?)\}\}", TAPS, re.S).group(1)
    return np.array([int(x) for x in re.findall(r"-?\d+", body)]) / 65536


def modulate(dibits, noise_seed=1, snr_db=None, tune_error_hz=0, deviation=1.0, symbol_rate=4800, pulse=None, channel_hz=12500):
    """I/Q at RATE. The SNR is measured in the channel. `pulse` for others than P25: taps and outer deviation."""
    dibits = np.frombuffer(dibits, np.uint8)
    on = dibits != 0xFF
    levels = np.where(on, SYMBOL[dibits & 3], 0) / 3
    sps = RATE // symbol_rate
    if pulse:
        taps, outer = pulse
    else:
        taps, outer = dsp.c4fm_tx_taps(RATE), 1800
    freq = dsp.shape(levels, sps, taps) * outer * deviation
    iq = dsp.fm_modulate(freq + tune_error_hz, RATE)
    delay = len(taps) // 2
    keyed = np.repeat(np.convolve(on, [1, 1, 1], "same") > 0, sps).astype(float)
    envelope = np.zeros(len(iq))
    envelope[delay - sps // 2:][:len(keyed)] = keyed
    iq = iq * envelope
    if snr_db is not None:
        rng = np.random.default_rng(noise_seed)
        power = 10 ** (-snr_db / 10) * RATE / channel_hz
        iq = iq + np.sqrt(power / 2) * (rng.standard_normal(len(iq)) + 1j * rng.standard_normal(len(iq)))
    return iq


def channel_iq(iq, channel="taps_12k5_channel"):
    x = signal.lfilter(firmware_taps("taps_12k5_decim_1"), 1, iq)[::8]
    return signal.lfilter(firmware_taps(channel), 1, x)


def discriminate(iq, channel="taps_12k5_channel"):
    x = channel_iq(iq, channel)
    hz = np.angle(x[1:] * np.conj(x[:-1])) * 48000 / (2 * np.pi)
    return np.clip(hz * 4, -32768, 32767).astype("<i2")


def levelled(x):
    """The decoder's 20 ms blocks with the gain that dv::SpeechOut should give them."""
    level, gain, out = 5000.0, 4.0, []
    for block in x.reshape(-1, 160):
        before, peak = gain, np.abs(block).max()
        if peak > 100:
            level = max(peak, level * 0.98)
            gain = min(20000 / level, 16)
        ramp = 160 if gain > before else 16
        out.append(block * (before + (gain - before) * np.minimum(np.arange(160) / ramp, 1)))
    return np.concatenate(out)


def align(sound, reference):
    """Cut `sound` to where `reference` fits best."""
    c = signal.correlate(sound, reference, mode="full", method="fft")
    at = int(np.argmax(np.abs(c))) - len(reference) + 1
    assert at >= 0
    return sound[at:at + len(reference)], at


def error_db(sound, reference):
    n = min(len(sound), len(reference))
    a, b = sound[:n], reference[:n]
    return 10 * np.log10(np.sum((a - b) ** 2) / np.sum(b ** 2))


def spectrum(x):
    """Speech as levels of 20 ms by 250 Hz, down to 40 dB under its peak."""
    _, _, s = signal.stft(x, 8000, nperseg=320, noverlap=160)
    power = np.abs(s[:160].reshape(16, 10, -1)[1:14]) ** 2
    level = 10 * np.log10(power.sum(axis=1) + 1e-9)
    return np.maximum(level, level.max() - 40)


def best_likeness(a, b):
    """Correlation of the two spectra, 1 = the same, at the delay where they fit best. A vocoder does
    not keep the waveform, so that cannot be compared."""
    a, b = spectrum(a), spectrum(b)
    best = -1
    for d in range(-100, 101):  # of 20 ms
        p, q = (a[:, d:], b) if d >= 0 else (a, b[:, -d:])
        n = min(p.shape[1], q.shape[1])
        best = max(best, np.corrcoef(p[:, :n].ravel(), q[:, :n].ravel())[0, 1])
    return best
