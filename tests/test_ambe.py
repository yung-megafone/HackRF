"""AMBE+2 (DMR, NXDN): the decoder, with frames from our own encoder.

Copyright (C) 2026 yung-megafone
SPDX-License-Identifier: GPL-2.0-or-later
"""
import numpy as np
import pytest

from signals import SPEECH, best_likeness, cli

VOICE = np.frombuffer(SPEECH, "<i2").astype(float)


def encode(x):
    data = np.clip(np.rint(x), -32768, 32767).astype("<i2").tobytes()
    return np.frombuffer(cli("ambe", "encode", data=data).stdout, np.uint8).reshape(-1, 9)


def decode(frames):
    done = cli("ambe", "decode", data=np.asarray(frames, np.uint8).tobytes())
    return np.frombuffer(done.stdout, "<i2").astype(float), np.array(done.stderr.split(), int)


def unpack(frames):
    return np.frombuffer(cli("ambe", "unpack", data=np.asarray(frames, np.uint8).tobytes()).stdout, np.uint8).reshape(-1, 49)


def pack(bits):
    return np.frombuffer(cli("ambe", "pack", data=np.asarray(bits, np.uint8).tobytes()).stdout, np.uint8).reshape(-1, 9)


def damage(frames, rate):
    bits = np.unpackbits(frames)
    return np.packbits(bits ^ (np.random.default_rng(1).random(len(bits)) < rate)).reshape(-1, 9)


@pytest.fixture(scope="module")
def frames():
    return encode(VOICE)


def test_frame_round_trip():
    bits = np.random.default_rng(1).integers(0, 2, (500, 49), np.uint8)
    assert (unpack(pack(bits)) == bits).all()


def test_frame_errors_are_corrected():
    """Any three wrong bits among the 47 that the two Golay codes protect."""
    bits = np.random.default_rng(2).integers(0, 2, (300, 49), np.uint8)
    sent = np.unpackbits(pack(bits), axis=1)
    rng = np.random.default_rng(3)
    # Which ones are protected shows in what one wrong bit does.
    flipped = np.packbits(sent[0] ^ np.eye(72, dtype=np.uint8), axis=1)
    outside = (unpack(flipped) != bits[0]).any(axis=1)
    assert outside.sum() == 25
    protected = np.flatnonzero(~outside)
    for i in range(len(sent)):
        sent[i, rng.choice(protected, 3, replace=False)] ^= 1
    assert (unpack(np.packbits(sent, axis=1)) == bits).all()


@pytest.mark.parametrize("rate, wanted", [(0, 0.90), (0.02, 0.88), (0.05, 0.85)])
def test_speech(frames, rate, wanted):
    sound, errors = decode(damage(frames, rate))
    assert best_likeness(sound, VOICE) > wanted
    assert (errors == 0).all() if rate == 0 else errors.mean() > 47 * rate * 0.7
    assert 0.6 < sound.std() / VOICE.std() < 1.5


@pytest.mark.parametrize("hz", [70, 100, 150, 220, 320, 390])
def test_pitch(hz):
    t = np.arange(16000) / 8000
    x = sum(np.cos(2 * np.pi * hz * k * t + k * k) / k for k in range(1, int(3600 / hz) + 1)) * 4000
    sound, _ = decode(encode(x))
    part = sound[4000:12000]
    spectrum = np.abs(np.fft.rfft(part * np.hanning(len(part)), 65536))
    at = np.arange(len(spectrum)) * 8000 / 65536
    found = []
    for k in range(1, 4):
        near = np.flatnonzero(abs(at - k * hz) < hz * 0.4)
        found.append(at[near[spectrum[near].argmax()]] / k)
    assert np.allclose(found, hz, rtol=0.02)


def test_noise_has_no_pitch():
    sound, _ = decode(encode(np.random.default_rng(1).normal(0, 3000, 24000)))
    part = sound[4000:20000]
    alike = [np.corrcoef(part[lag:], part[:-lag])[0, 1] for lag in range(20, 126)]
    assert max(alike) < 0.3
    assert 1500 < part.std() < 6000


def test_silence():
    sound, _ = decode(encode(np.zeros(8000)))
    assert np.abs(sound).max() < 50


def tone(number, level, count=25):
    i = [number >> (7 - k) & 1 for k in range(8)]
    a = [level >> (6 - k) & 1 for k in range(7)]
    return pack([[1] * 6 + a[:6] + i * 4 + [a[6]] + [0] * 4] * count)


# Two single tones, the DTMF digits 1 and D, a dial tone
@pytest.mark.parametrize("number, wanted", [(32, [1000]), (64, [2000]), (128 + 1, None), (160, [350, 440])])
def test_tones(number, wanted):
    sound, _ = decode(tone(number, 110))
    part = sound[800:]
    spectrum = np.abs(np.fft.rfft(part * np.hanning(len(part)), 65536))
    found, top = [], spectrum.max()
    while spectrum.max() > 0.3 * top:
        k = int(spectrum.argmax())
        found.append(k * 8000 / 65536)
        spectrum[max(0, k - 400):k + 400] = 0
    found.sort()
    if wanted:
        assert np.allclose(found, wanted, atol=3)
    else:
        rows, columns = [697, 770, 852, 941], [1209, 1336, 1477, 1633]
        assert len(found) == 2 and min(abs(found[0] - x) for x in rows) < 3 and min(abs(found[1] - x) for x in columns) < 3


def test_tone_level():
    low, high = (decode(tone(32, x))[0][800:].std() for x in (90, 100))
    assert np.log2(high / low) == pytest.approx(1.18, abs=0.05)


def test_lost_frames(frames):
    """Frames beyond repair repeat the last good one for a while, then there is silence, and speech after that."""
    at = 60
    lost = frames.copy()
    lost[at:at + 25] = np.random.default_rng(5).integers(0, 256, (25, 9))
    sound, _ = decode(lost)
    clean, _ = decode(frames)
    assert np.abs(sound).max() < 1.5 * np.abs(clean).max()
    assert best_likeness(sound[(at + 35) * 160:], clean[(at + 35) * 160:]) > 0.95
