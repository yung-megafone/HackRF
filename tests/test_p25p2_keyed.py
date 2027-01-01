"""Encrypted calls of P25 Phase 2 with the user's own keys, as P25 P2 Keyed follows them. The transmitter's key streams are made here,
apart from the app: RC4 by hand, AES by openssl.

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

from signals import LAB, RATE, SPEECH, best_likeness, cli, discriminate, modulate
from test_p25p2 import NETWORK, SEED, TDMA, likeness, linear, listen, received, save
from test_trunk import BASE, CONTROL, OTHER, SITE, VOICE, call, control, follow, grant, on_air, panel_of, state, tunes, wait, with_keys

SCREEN = Path(os.environ.get("SCREEN_P2_KEYED", LAB / "host-ui/build/p25_p2_keyed"))
KEYS = {  # algorithm, key ID, key
    "rc4": (0xAA, 0x123, "0123456789"),
    "aes": (0x84, 0x124, "00112233445566778899AABBCCDDEEFF0123456789ABCDEFFEDCBA9876543210"),
    "aes128": (0x89, 0x125, "00112233445566778899AABBCCDDEEFF")}
LINES = [f"P25 {'RC4' if k == 'rc4' else 'AES'} {number:X} {key}" for k, (_, number, key) in KEYS.items()]


def following(indicator):
    """64 steps of the register x^64 + x^62 + x^46 + x^38 + x^27 + x^15 + 1."""
    v = int.from_bytes(indicator, "big")
    for _ in range(64):
        bit = (v >> 63 ^ v >> 61 ^ v >> 45 ^ v >> 37 ^ v >> 26 ^ v >> 14) & 1
        v = (v << 1 | bit) & (1 << 64) - 1
    return v.to_bytes(8, "big")


def rc4(key, skip, count):
    s, j = list(range(256)), 0
    for i in range(256):
        j = (j + s[i] + key[i % len(key)]) & 255
        s[i], s[j] = s[j], s[i]
    out, i, j = [], 0, 0
    for _ in range(skip + count):
        i = (i + 1) & 255
        j = (j + s[i]) & 255
        s[i], s[j] = s[j], s[i]
        out.append(s[(s[i] + s[j]) & 255])
    return bytes(out[skip:])


def aes(key, iv, skip, count):
    return subprocess.run(["openssl", "enc", f"-aes-{len(key) * 8}-ofb", "-K", key.hex(), "-iv", iv.hex()],
                          input=bytes(skip + count), capture_output=True, check=True).stdout[skip:]


@functools.cache
def encryption(kind, first="1122334455667788", superframes=60):
    """For voice_cli p2: the sync and key stream of each superframe."""
    algorithm, number, key = KEYS[kind]
    key, indicator, out = bytes.fromhex(key), bytes.fromhex(first), b""
    for _ in range(superframes):
        after = following(indicator)
        stream = rc4(key + indicator, 256, 126) if kind == "rc4" else aes(key, indicator + after, 16, 126)
        out += bytes([algorithm]) + number.to_bytes(2, "big") + indicator + b"\0" + stream
        indicator = after
    return out


@functools.cache
def sent(how, kind, first="1122334455667788", seconds=None):
    file = Path(os.environ.get("TMPDIR", "/tmp")) / f"p2-{os.getpid()}-{how}-{kind}-{first}"
    file.write_bytes(encryption(kind, first))
    try:
        speech = SPEECH if seconds is None else SPEECH[:seconds * 16000]
        return cli("p2", how, SEED, str(file), data=speech).stdout
    finally:
        file.unlink()


def clear(how="clear", seconds=None):
    return cli("p2", how, SEED, data=SPEECH if seconds is None else SPEECH[:seconds * 16000]).stdout


def hear(tmp_path, samples, *lines, **more):
    return listen(tmp_path, samples, mode="p2keyed", options=[with_keys(tmp_path, *(lines or LINES))], **more)


def slot_of(superframe, part):
    """The place of a voice slot of the call, in slots of 30 ms from the start of the signal."""
    count = 4 + 5 * superframe + part
    return count // 5 * 12 + count % 5 * 2


@pytest.mark.parametrize("kind", KEYS)
def test_call_with_its_key_is_played_from_the_start(tmp_path, kind):
    sound, events, _ = hear(tmp_path, received(linear(sent("clear", kind)), start=0.7), seconds=13)
    assert tunes(events)[:3] == [(CONTROL, 0), (VOICE, 4660), (CONTROL, 0)], events
    assert next(e for e in events if e[1] == "playing")[2:] == (4660, 7654321)
    assert likeness(sound) > 0.95, likeness(sound)
    same, _, _ = hear(tmp_path, received(linear(clear()), start=0.7), seconds=13)
    assert likeness(same) > 0.95
    assert abs(np.count_nonzero(sound) - np.count_nonzero(same)) < 480  # not a frame is missing


@pytest.mark.parametrize("kind", ["rc4", "aes"])
def test_call_going_on_is_joined(tmp_path, kind):
    sound, events, _ = hear(tmp_path, received(linear(sent("late", kind))))
    assert next(e for e in events if e[1] == "playing")[0] < 1400, events
    assert likeness(sound) > 0.8, likeness(sound)


@pytest.mark.parametrize("lost", [
    [(5, 4)],  # the slot that completes the next sync
    [(5, 1)],  # one with a quarter of it
    [(5, 4), (6, 0)],
    [(5, 2), (5, 3), (5, 4), (6, 4), (7, 4)],  # three syncs in a row
], ids=str)
@pytest.mark.parametrize("kind", ["rc4", "aes"])
def test_lost_slots(tmp_path, kind, lost):
    """The key stream keeps its place, and goes on without the syncs: it sounds as a clear call with the same losses."""
    sounds = []
    for dibits in (clear(), sent("clear", kind)):
        dibits = np.frombuffer(dibits, np.uint8).copy()
        for place in lost:
            at = slot_of(*place) * 180
            dibits[at + 20:at + 180] = np.random.default_rng(3).integers(0, 4, 160)
        sounds.append(hear(tmp_path, received(linear(dibits.tobytes()), start=0.7))[0])
    assert likeness(sounds[0]) > 0.8
    assert likeness(sounds[1]) > likeness(sounds[0]) - 0.005, [likeness(x) for x in sounds]


@pytest.mark.parametrize("gap", [0.1, 0.5, 1.0], ids=str)
def test_signal_that_goes_away_and_comes_back(tmp_path, gap):
    """As with a clear call, which too is silent until the next sync."""
    sounds = []
    for dibits in (clear(), sent("clear", "aes")):
        x = received(linear(dibits), start=0.7)
        x[3 * 48000:round((3 + gap) * 48000)] = 0
        sounds.append(hear(tmp_path, x)[0])
    # Clear: from the burst with the sync on. Encrypted: from the one after it.
    lengths = [np.count_nonzero(x) / 48000 for x in sounds]
    assert lengths[0] - 0.1 < lengths[1] <= lengths[0] + 0.01, lengths
    assert likeness(sounds[0]) > 0.75
    assert likeness(sounds[1]) > likeness(sounds[0]) - 0.02, [likeness(x) for x in sounds]


def test_another_key_is_silent_and_left(tmp_path):
    """The right number with the wrong key is not noticed by any receiver; a number that the file lacks is."""
    sound, events, _ = hear(tmp_path, received(linear(sent("clear", "rc4")), start=0.7), "P25 RC4 999 0123456789", seconds=5)
    assert not sound.any()
    assert tunes(events)[2] == (CONTROL, 0)
    assert 1 in [e[2] for e in events if e[1] == "skipped"]


def test_encrypted_call_after_a_clear_one(tmp_path):
    """On the same channel, and the end of the first was not received."""
    sound, _, _ = hear(tmp_path, received(linear(sent("next", "aes", seconds=3)), start=0.7), seconds=9)
    one, _, _ = hear(tmp_path, received(linear(clear(seconds=3)), start=0.7), seconds=9)
    lengths = [np.count_nonzero(x) / 48000 for x in (sound, one)]
    assert abs(lengths[0] - 2 * lengths[1]) < 0.1, lengths


def test_one_call_after_another(tmp_path):
    """Each on its own channel and with a key of its own. What was worked out for one must not be used for the next."""
    def go(at, group, place, service=0x40):
        message = grant(BASE, group, 7654321, service=service)
        return at, at + 0.15, message[:3] + (1 << 12 | place * 2).to_bytes(2, "big") + message[5:]

    calls = [("rc4", "1122334455667788"), ("aes", "8877665544332211"), ("rc4", "0102030405060708")]
    place = lambda n: VOICE + n * 12500
    files = {f"_{place(n)}": save(tmp_path, received(linear(sent("clear", kind, first, seconds=2)), start=0.7 + 5 * n))
             for n, (kind, first) in enumerate(calls)}
    files[f"_{CONTROL}"] = on_air(tmp_path, control(15, (0, 0.2, TDMA), (0.2, 0.4, NETWORK), *(go(0.5 + 5 * n, 100 + n, 200 + n) for n in range(3))))
    sound, events, _ = follow(CONTROL, with_keys(tmp_path, *LINES), mode="p2keyed", **files)
    assert [t for t in tunes(events) if t[1]] == [(place(n), 100 + n) for n in range(3)], events
    parts = [signal.resample_poly(sound[round((0.7 + 5 * n) * 48000):round((4 + 5 * n) * 48000)].astype(float), 1, 6) for n in range(3)]
    speech = cli("ambe", "decode", data=cli("ambe", "encode", data=SPEECH[:2 * 16000]).stdout).stdout
    for p in parts:
        assert best_likeness(p, np.frombuffer(speech, "<i2").astype(float)) > 0.85, [np.count_nonzero(p) for p in parts]


def test_slot_2(tmp_path):
    """Its superframe of the encryption begins elsewhere."""
    for slot, source in ((1, 7654321), (2, 2)):
        sound, events, _ = hear(tmp_path, received(linear(sent("two", "aes")), start=0.7), slot=slot)
        assert next(e for e in events if e[1] == "playing")[3] == source
        assert likeness(sound) > 0.95, slot


def test_reception(tmp_path):
    sound, _, _ = hear(tmp_path, received(linear(sent("clear", "aes")), start=0.7, snr_db=14))
    assert likeness(sound) > 0.9, likeness(sound)


def test_phase_1_call_is_left_out(tmp_path):
    _, events, _ = follow(CONTROL, mode="p2keyed", **{
        f"_{CONTROL}": on_air(tmp_path, control(3, (0, 0.3, NETWORK), (1, 1.2, grant(VOICE, 4660, 7654321)))),
        f"_{VOICE}": on_air(tmp_path, call(), start=1.2)})
    assert tunes(events) == [(CONTROL, 0)], events
    assert [e[2:] for e in events if e[1] == "skipped"] == [(4, 4660)]


@pytest.mark.skipif(not shutil.which("dsd-fme"), reason="dsd-fme not installed")
@pytest.mark.parametrize("kind", ["rc4", "aes"])
def test_dsd_fme_decrypts_the_same_signal(tmp_path, kind):
    """An independent receiver with the same key understands the signal made here."""
    sps = RATE // 6000
    k = np.arange(-4 * sps, 4 * sps + 1) / sps + 1e-6
    x = modulate(sent("clear", kind), symbol_rate=6000, pulse=(np.sinc(k) * np.cos(np.pi * 0.3 * k) / (1 - (0.6 * k) ** 2), 2250))
    with wave.open(str(tmp_path / "x.wav"), "wb") as w:
        w.setnchannels(1), w.setsampwidth(2), w.setframerate(48000)
        w.writeframes(discriminate(x).tobytes())
    key = KEYS[kind][2]
    option = ["-1", key] if kind == "rc4" else ["-H", " ".join(key[i:i + 16] for i in range(0, 64, 16))]
    log = subprocess.run(["dsd-fme", "-f2", "-X", SEED[1:], *option, "-i", "x.wav", "-o", "null", "-P", "-7", "calls"],
                         capture_output=True, timeout=60, cwd=tmp_path)
    text = re.sub(r"\x1b\[[0-9;]*m", "", (log.stdout + log.stderr).decode(errors="replace"))
    (tmp_path / "log").write_text(text)
    matches = []
    for f in (tmp_path / "calls").rglob("*.wav"):
        with wave.open(str(f)) as w:
            x = np.frombuffer(w.readframes(w.getnframes()), "<i2").reshape(-1, w.getnchannels()).astype(float)
            for c in x.T:
                if len(c) > w.getframerate() and c.any():
                    matches.append(best_likeness(signal.resample_poly(c, 8000, w.getframerate()), np.frombuffer(SPEECH, "<i2").astype(float)))
    assert matches and max(matches) > 0.78, (matches, text[-3000:])


@pytest.mark.skipif(not SCREEN.exists(), reason="screen not built: see README")
def test_screen(tmp_path):
    """The key's type is shown, and a call of Phase 1 left out."""
    def encrypted(key_id):
        b = struct.pack("<IIHHhBB6?BB", 4660, 7654321, 0x293, key_id, 0, 4, 0xAA, True, True, False, True, True, True, 0, 0)
        return "msg 113 " + b.ljust(68, b"\0").hex()

    message = grant(BASE, 4660, 7654321, service=0x40)
    to_phase_2 = message[:3] + (1 << 12 | 200 * 2 + 1).to_bytes(2, "big") + message[5:]
    waiting = [*wait(100), state(2, blocks=[TDMA, SITE, NETWORK])]
    to_call = [*waiting, state(2, blocks=[to_phase_2]), *wait(100)]
    yellow = lambda p: ((p[16:32, :, 0] > 150) & (p[16:32, :, 1] > 150) & (p[16:32, :, 2] < 120)).any()
    green = lambda p: ((p[..., 1] > p[..., 0] + 60) & (p[..., 1] > p[..., 2] + 60)).any()
    panel = functools.partial(panel_of, SCREEN, tmp_path)
    assert not panel(*waiting).any()
    assert not yellow(panel(*to_call, encrypted(0x123), *wait(100)))
    with_keys(tmp_path, *LINES)
    shown = panel(*to_call, encrypted(0x123), *wait(100))
    assert yellow(shown) and green(shown)
    assert not yellow(panel(*to_call, encrypted(0x999), *wait(100)))
    phase_1 = panel(*waiting, state(2, blocks=[grant(BASE, 4660, 7654321)]), *wait(100))
    assert not phase_1[:48].any() or not green(phase_1)
    assert phase_1[48:].any()  # says why
