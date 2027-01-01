"""Speech as an NXDN call, through the firmware's filters and the NXDN Voice receiver, to sound.

Copyright (C) 2026 yung-megafone
SPDX-License-Identifier: GPL-2.0-or-later
"""
import functools
import os
import re
import shutil
import struct
import subprocess
import wave
from pathlib import Path

import numpy as np
import pytest
from scipy import signal

from signals import LAB, RATE, SPEECH, align, best_likeness, cli, discriminate, error_db, levelled, modulate

VOICE, ENDED = 4, 5


def pulse(symbol_rate, shape="standard"):
    """Root raised cosine, times sin(x) / x as in MMDVM's transmitter, or as other radios might have it."""
    sps = RATE // symbol_rate
    f = np.fft.rfftfreq(256 * sps, 1 / RATE) / symbol_rate
    h = np.sqrt(0.5 + 0.5 * np.cos(np.pi * (np.clip(f, 0.4, 0.6) - 0.4) / 0.2))
    h = h * np.sinc(np.minimum(f, 0.6)) ** {"standard": 1, "plain": 0, "inverse": -1}[shape]
    h = np.fft.fftshift(np.fft.irfft(h))
    return h[124 * sps:132 * sps + 1] * sps


@functools.cache
def samples(how, shape="standard", **condition):
    wide = "wide" in how
    rate, outer, channel = (4800, 2400, 12500) if wide else (2400, 1050, 6250)
    iq = modulate(cli("nxdn", how.removeprefix("nxdn").removeprefix("-"), data=SPEECH).stdout, symbol_rate=rate, pulse=(pulse(rate, shape), outer),
                  channel_hz=channel, **condition)
    return discriminate(iq, "taps_12k5_channel" if wide else "taps_nxdn_6k25_channel").tobytes()


@functools.cache
def play(how, **condition):
    done = cli("play", "nxdn", "1" if "wide" in how else "0", data=samples(how, **condition))
    return np.frombuffer(done.stdout, "<i2").astype(float), done.stderr.decode().splitlines()


def states(messages):
    """dv::NxdnState as dicts, without repetitions; the signal levels left out."""
    names = "to from_ offset outer ran activity cipher key ids group emergency full_rate playing".split()
    out = []
    for m in messages:
        s = dict(zip(names, struct.unpack("<HHhhBBBB5?", bytes.fromhex(m.split()[2])[:17])))
        del s["offset"], s["outer"]
        if s not in out:
            out.append(s)
    return out


CONDITIONS = {
    "clean": {},
    "16dB": {"snr_db": 16},
    "+500Hz": {"snr_db": 20, "tune_error_hz": 500},
    "-500Hz": {"snr_db": 20, "tune_error_hz": -500},
    "narrow": {"snr_db": 20, "deviation": 0.75},
    "loud": {"snr_db": 20, "deviation": 1.15},
    "plain pulse": {"snr_db": 20, "shape": "plain"},
    "P25 pulse": {"snr_db": 20, "shape": "inverse"},
}


@pytest.mark.parametrize("condition", CONDITIONS)
@pytest.mark.parametrize("call", ["nxdn", "nxdn-wide"])
def test_every_frame_is_heard_once_and_without_gaps(call, condition):
    sound, messages = play(call, **CONDITIONS[condition])
    seen = states(messages)
    assert seen[-1]["activity"] == ENDED and any(s["playing"] for s in seen)
    assert all((s["from_"], s["to"], s["ran"]) == (1234, 56789, 9) for s in seen if s["ids"]), seen
    assert len(messages) == len(play(call)[1])
    reference = np.frombuffer(cli("ambe", "decode", data=cli("ambe", "encode", data=SPEECH).stdout).stdout, "<i2").astype(float)
    if condition == "clean":
        whole = signal.resample_poly(levelled(reference), 6, 1)
        got, _ = align(sound, whole)
        b = signal.firwin(401, 2500, fs=48000)
        error = error_db(*(signal.fftconvolve(x, b, "same") for x in (got, whole)))
        assert error < -20, error
    # A wrong bit now and then shifts the phases that the codec makes up, but not what is heard and when.
    sound = signal.resample_poly(sound, 1, 6)
    match = best_likeness(sound, reference)
    assert match > 0.96, match
    middle = len(sound) // 2
    assert best_likeness(np.r_[sound[:middle], sound[middle + 640:]], reference) < 0.9  # it would tell a lost frame


@pytest.mark.parametrize("call,snr_db", [("nxdn", None), ("nxdn-wide", None), ("nxdn-steal", None), ("nxdn", 10), ("nxdn-wide", 10)])
def test_sounds_like_the_speech_sent(call, snr_db):
    match = best_likeness(signal.resample_poly(play(call, snr_db=snr_db)[0], 1, 6), np.frombuffer(SPEECH, "<i2").astype(float))
    assert match > 0.9, match


@pytest.mark.parametrize("call,why", [("nxdn-des", {"cipher": 2, "key": 17}), ("nxdn-wide-efr", {"full_rate": True})])
def test_silent(call, why):
    sound, messages = play(call)
    assert not sound.any()
    assert any(s["activity"] == VOICE and why.items() <= s.items() for s in states(messages))


def test_individual_and_emergency_call():
    seen = [s for s in states(play("nxdn-unit")[1]) if s["ids"]]
    assert seen and all(s["emergency"] and not s["group"] for s in seen)


@pytest.mark.parametrize("call,superframe", [("nxdn-late", 0.32), ("nxdn-wide-late", 0.16)])
def test_late_entry(call, superframe):
    """Without the header, the call's details take one superframe."""
    sound, _ = play(call)
    start = 312 / (4800 if "wide" in call else 2400)
    assert start + superframe < np.flatnonzero(sound)[0] / 48000 < start + superframe + 0.15


def test_next_call_is_heard_though_the_end_was_lost():
    seen = [s["from_"] for s in states(play("nxdn-next")[1]) if s["playing"]]
    assert seen == [1234, 4321]


def test_a_lost_stretch_is_bridged():
    """Two syncs drowned in noise: the speech after them comes at the right time."""
    x = np.frombuffer(samples("nxdn"), "<i2").copy()
    at, n = 48000 * 3, int(48000 * 0.08 * 2)
    x[at:at + n] = np.random.default_rng(3).normal(0, 6000, n)
    sound = np.frombuffer(cli("play", "nxdn", "0", data=x.tobytes()).stdout, "<i2").astype(float)
    whole = play("nxdn")[0]
    a, b = sound[48000 * 5:], whole[48000 * 5:]
    shift = int(np.argmax(signal.correlate(a, b, method="fft"))) - len(b) + 1
    assert abs(shift) < 480
    assert best_likeness(signal.resample_poly(a, 1, 6), signal.resample_poly(b, 1, 6)) > 0.9


@pytest.mark.parametrize("wide", [False, True])
def test_noise_is_silent(wide):
    noise = np.random.default_rng(5).standard_normal((60 * RATE, 2), np.float32).view(np.complex64)[:, 0]
    x = discriminate(noise, "taps_12k5_channel" if wide else "taps_nxdn_6k25_channel")
    done = cli("play", "nxdn", str(int(wide)), data=x.tobytes())
    assert not np.frombuffer(done.stdout, "<i2").any() and not done.stderr


def dsd(call, folder, *options):
    with wave.open(str(folder / "in.wav"), "wb") as w:
        w.setnchannels(1), w.setsampwidth(2), w.setframerate(48000)
        w.writeframes(samples(call))
    log = subprocess.run(["dsd-fme", "-fn" if "wide" in call else "-fi", "-i", "in.wav", "-o", "null", *options],
                         capture_output=True, timeout=60, cwd=folder)
    return re.sub(r"\x1b\[[0-9;]*m", "", (log.stdout + log.stderr).decode(errors="replace"))


@pytest.mark.skipif(not shutil.which("dsd-fme"), reason="dsd-fme not installed")
@pytest.mark.parametrize("call,wanted", [
    ("nxdn", ["Group", "1234", "56789", "RAN 09"]),
    ("nxdn-wide", ["Group", "1234", "56789", "RAN 09"]),
    ("nxdn-des", ["DES", "17"]),
    ("nxdn-unit", ["Private", "Emergency"]),
])
def test_signals_against_dsd_fme(call, wanted, tmp_path):
    """An independent receiver agrees that the generated signals say what we think, down to the voice bits."""
    text = dsd(call, tmp_path, "-Z")
    for w in wanted:
        assert w in text, text[-3000:]


@pytest.mark.skipif(not shutil.which("dsd-fme"), reason="dsd-fme not installed")
@pytest.mark.parametrize("call", ["nxdn", "nxdn-wide"])
def test_same_words_as_dsd_fme(call, tmp_path):
    dsd(call, tmp_path, "-P", "-7", "calls")
    found = sorted((tmp_path / "calls").glob("*.wav"), key=lambda f: f.stat().st_size)
    assert found
    with wave.open(str(found[-1])) as w:
        theirs = np.frombuffer(w.readframes(w.getnframes()), "<i2").reshape(-1, w.getnchannels())[:, 0].astype(float)
        theirs = signal.resample_poly(theirs, 8000, w.getframerate())
    match = best_likeness(signal.resample_poly(play(call)[0], 1, 6), theirs)
    assert match > 0.9, match


SCREEN = Path(os.environ.get("SCREEN_NXDN", LAB / "host-ui/build/nxdn_voice"))


@pytest.mark.skipif(not SCREEN.exists(), reason="screen not built: see README")
def test_screen(tmp_path):
    def panel(*commands):
        """Is anything there, green, yellow."""
        out = subprocess.run([SCREEN, tmp_path], input="\n".join([*commands, "shot -", ""]).encode(),
                             capture_output=True, check=True).stdout
        p = np.frombuffer(out[-240 * 320 * 3:], np.uint8).reshape(320, 240, 3).astype(int)[56:120]
        r, g, b = p[..., 0], p[..., 1], p[..., 2]
        return p.any(), ((g > r + 60) & (g > b + 60)).any(), ((r > b + 60) & (g > b + 60)).any()

    clear, des = play("nxdn")[1], play("nxdn-des")[1]
    assert panel() == (0, 0, 0)
    assert panel(*clear[:5]) == (1, 1, 0)
    assert panel(*clear) == (1, 0, 0)  # ended
    assert panel(*clear[:5], "tick", "tick", "tick") == (1, 0, 0)  # signal gone
    assert panel(*des[:5]) == (1, 0, 1)
