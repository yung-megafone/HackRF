"""Codec 2 speech as an M17 transmission, through the firmware's filters and the M17 Voice receiver, to sound.

Copyright (C) 2026 yung-megafone
SPDX-License-Identifier: GPL-2.0-or-later
"""
import functools
import os
import re
import shutil
import struct
import subprocess
import sys
import wave
from pathlib import Path

import numpy as np
import pytest
from scipy import signal

from signals import HERE, LAB, RATE, SPEECH, best_likeness, cli, discriminate, dsp, error_db, modulate

NONE, VOICE, DATA, PACKET, TEST, ENDED = range(6)
PULSE = dsp.root_raised_cosine(RATE, 4800, 0.5) * np.sqrt(RATE // 4800), 2400
# speech.wav by codec2 1.2.0's encoder
BITS = {rate: (HERE / f"speech_{rate}.c2").read_bytes() for rate in ("3200", "1600")}


def rate(how):
    return "1600" if "1600" in how else "3200"


@functools.cache
def samples(how, **condition):
    return discriminate(modulate(cli("m17", how.removeprefix("m17-"), data=BITS[rate(how)]).stdout, pulse=PULSE, **condition)).tobytes()


def listen(data):
    done = cli("play", "m17", data=data)
    return np.frombuffer(done.stdout, "<i2").astype(float), done.stderr.decode().splitlines()


@functools.cache
def play(how, **condition):
    return listen(samples(how, **condition))


@functools.cache
def direct(which):
    return np.frombuffer(cli("codec2", which, data=BITS[which]).stdout, "<i2").astype(float)


def callsign(address):
    v = int.from_bytes(address, "big")
    if v == 2 ** 48 - 1:
        return "@ALL"
    out = ""
    if v >= 40 ** 9:
        v, out = v - 40 ** 9, "#"
    while v:
        v, c = divmod(v, 40)
        out += " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-/."[c]
    return out


def states(messages):
    """dv::M17State as dicts, without repetitions; the signal levels left out."""
    out = []
    for m in messages:
        _, _, activity, playing, to, from_, kind, meta = struct.unpack("<hhB?6s6sH14s", bytes.fromhex(m.split()[2]))
        s = dict(activity=activity, playing=playing, to=callsign(to), from_=callsign(from_), type=kind >> 8 | (kind & 255) << 8, meta=meta)
        if not out or s != out[-1]:
            out.append(s)
    return out


LIBRARY = """
import ctypes, sys
try:
    codec2 = ctypes.CDLL(sys.argv[1])
except OSError:
    sys.exit(3)
codec2.codec2_create.restype = ctypes.c_void_p
state = ctypes.c_void_p(codec2.codec2_create({"3200": 0, "1600": 2}[sys.argv[2]]))
out = ctypes.create_string_buffer(2 * codec2.codec2_samples_per_frame(state))
while frame := sys.stdin.buffer.read(8):
    codec2.codec2_decode(state, out, frame)
    sys.stdout.buffer.write(out.raw)
"""


@pytest.mark.parametrize("which", BITS)
@pytest.mark.parametrize("library", ["libcodec2.so.1.2", os.environ.get("CODEC2", "libcodec2.so")])
def test_decoder_against_codec2(which, library):
    """Sample for sample, until some rounding makes a harmonic more or less get a random phase."""
    # A process for each: the library's random numbers go on from one decoder to the next.
    done = subprocess.run([sys.executable, "-c", LIBRARY, library, which], input=BITS[which], capture_output=True)
    if done.returncode == 3:
        pytest.skip("not installed")
    theirs, ours = np.frombuffer(done.stdout, "<i2").astype(float), direct(which)
    assert len(theirs) == len(ours)
    assert error_db(ours[:8000], theirs[:8000]) < -30
    assert error_db(ours, theirs) < -20


CONDITIONS = {
    "clean": {},
    "8dB": {"snr_db": 8},
    "+1000Hz": {"snr_db": 20, "tune_error_hz": 1000},
    "-1500Hz": {"snr_db": 20, "tune_error_hz": -1500},
    "narrow": {"snr_db": 20, "deviation": 0.75},
    "loud": {"snr_db": 20, "deviation": 1.2},
}


@pytest.mark.parametrize("condition", CONDITIONS)
@pytest.mark.parametrize("call", ["m17-3200", "m17-1600"])
def test_every_frame_is_heard_once_and_without_gaps(call, condition):
    sound, messages = play(call, **CONDITIONS[condition])
    seen = states(messages)
    assert [(s["activity"], s["playing"]) for s in seen] == [(VOICE, True), (ENDED, False)]
    assert {(s["to"], s["from_"], s["type"] >> 7) for s in seen} == {("@ALL", "AB1CDE/P", 5)}
    sound, reference = signal.resample_poly(sound, 1, 6), direct(rate(call))
    match = best_likeness(sound, reference)
    assert match > 0.96, match
    middle = len(sound) // 2
    assert best_likeness(np.r_[sound[:middle], sound[middle + 640:]], reference) < 0.9  # it would tell a lost frame


@pytest.mark.parametrize("call", ["m17-3200", "m17-1600"])
def test_sounds_like_the_speech_sent(call):
    match = best_likeness(signal.resample_poly(play(call)[0], 1, 6), np.frombuffer(SPEECH, "<i2").astype(float))
    assert match > 0.9, match


@pytest.mark.parametrize("call", ["m17-late", "m17-late1600"])
@pytest.mark.parametrize("snr_db", [None, 8])
def test_late_entry(call, snr_db):
    """Any six frames, 0.24 s, say who it is."""
    sound, messages = play(call, snr_db=snr_db)
    start = 300 / 4800 + 0.24
    assert start < np.flatnonzero(sound)[0] / 48000 < start + 0.1
    assert states(messages)[0]["from_"] == "AB1CDE/P"


def test_text_comes_in_parts():
    metas = [s["meta"] for s in states(play("m17-text")[1])]
    assert metas[:4] == [b"\x71Hello from th", b"\x72e test bench,", b"\x74 over.       ", b"\x71Hello from th"]


def test_relayed_call():
    first = states(play("m17-relay")[1])[0]
    assert first["type"] >> 5 & 3 == 2
    assert (callsign(first["meta"][:6]), callsign(first["meta"][6:12])) == ("W2XYZ", "M17-M17 C")


@pytest.mark.parametrize("call,activity", [("m17-aes", VOICE), ("m17-data", DATA), ("m17-packet", PACKET), ("m17-test", TEST)])
def test_silent(call, activity):
    sound, messages = play(call)
    seen = states(messages)
    assert not sound.any()
    assert seen[0]["activity"] == activity and not any(s["playing"] for s in seen)


def test_next_call_is_heard_though_the_end_was_lost():
    seen = [(s["from_"], s["to"]) for s in states(play("m17-next")[1]) if s["playing"]]
    assert seen == [("AB1CDE/P", "@ALL"), ("K9ZZ", "#TESTNET")]


def test_a_lost_stretch_is_bridged():
    """Two frames drowned in noise: the speech after them comes at the right time."""
    x = np.frombuffer(samples("m17-3200"), "<i2").copy()
    at, n = 48000 * 3, int(48000 * 0.08)
    x[at:at + n] = np.random.default_rng(3).normal(0, 6000, n)
    sound, whole = listen(x.tobytes())[0], play("m17-3200")[0]
    a, b = sound[48000 * 5:], whole[48000 * 5:]
    shift = int(np.argmax(signal.correlate(a, b, method="fft"))) - len(b) + 1
    assert abs(shift) < 480
    assert best_likeness(signal.resample_poly(a, 1, 6), signal.resample_poly(b, 1, 6)) > 0.9


@pytest.mark.parametrize("seed", [5, 6])
def test_noise_is_silent(seed):
    noise = np.random.default_rng(seed).standard_normal((60 * RATE, 2), np.float32).view(np.complex64)[:, 0]
    sound, messages = listen(discriminate(noise).tobytes())
    assert not sound.any() and not messages


@pytest.mark.skipif(not shutil.which("dsd-fme"), reason="dsd-fme not installed")
@pytest.mark.parametrize("call,wanted", [
    ("m17-3200", ["DST: BROADCAST", "SRC: AB1CDE/P", "CAN: 5", "3200"]),
    ("m17-1600", ["SRC: AB1CDE/P", "1600"]),
    ("m17-aes", ["AES"]),
])
def test_signals_against_dsd_fme(call, wanted, tmp_path):
    """An independent receiver agrees that the generated signals say what we think."""
    with wave.open(str(tmp_path / "in.wav"), "wb") as w:
        w.setnchannels(1), w.setsampwidth(2), w.setframerate(48000)
        w.writeframes(samples(call))
    log = subprocess.run(["dsd-fme", "-fz", "-i", "in.wav", "-o", "null"], capture_output=True, timeout=60, cwd=tmp_path)
    text = re.sub(r"\x1b\[[0-9;]*m", "", (log.stdout + log.stderr).decode(errors="replace"))
    for w in wanted:
        assert w in text, text[-3000:]


SCREEN = Path(os.environ.get("SCREEN_M17", LAB / "host-ui/build/m17_voice"))


@pytest.mark.skipif(not SCREEN.exists(), reason="screen not built: see README")
def test_screen(tmp_path):
    def panel(*commands):
        """Is anything there, green, yellow."""
        out = subprocess.run([SCREEN, tmp_path], input="\n".join([*commands, "shot -", ""]).encode(),
                             capture_output=True, check=True).stdout
        p = np.frombuffer(out[-240 * 320 * 3:], np.uint8).reshape(320, 240, 3).astype(int)[56:152]
        r, g, b = p[..., 0], p[..., 1], p[..., 2]
        return p.any(), ((g > r + 60) & (g > b + 60)).any(), ((r > b + 60) & (g > b + 60)).any()

    clear, aes = play("m17-3200")[1], play("m17-aes")[1]
    assert panel() == (0, 0, 0)
    assert panel(*clear[:5]) == (1, 1, 0)
    assert panel(*clear) == (1, 0, 0)  # ended
    assert panel(*clear[:5], "tick", "tick", "tick") == (1, 0, 0)  # signal gone
    assert panel(*aes[:5]) == (1, 0, 1)
