"""A simulated trunked system: control channel and calls as I/Q, through the receiver to the follower.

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

from signals import LAB, P25_SIGNALS, SPEECH, best_likeness, channel_iq, cli, discriminate, modulate

NAC = "293"
CONTROL, VOICE, OTHER = 851_112_500, 853_812_500, 855_237_500
BASE, SPACING = 851_006_250, 6250


def plan(iden=0, base=BASE, spacing=SPACING, opcode=0x3D, low=0):
    """Channel plan: where the channel numbers begin and how far apart they are."""
    return bytes([opcode, 0, iden << 4 | low, 0x32, 0x04 | spacing // 125 >> 8, spacing // 125 & 255]) + (base // 5).to_bytes(4, "big")


def number(hz, iden=0):
    return iden << 12 | (hz - BASE) // SPACING


def grant(hz, group, source=1234, service=0, iden=0, maker=0):
    return bytes([2 if maker else 0, maker, service]) + number(hz, iden).to_bytes(2, "big") + group.to_bytes(2, "big") + source.to_bytes(3, "big")


def update(hz, group):
    one = number(hz).to_bytes(2, "big") + group.to_bytes(2, "big")
    return bytes([2, 0]) + one + one


SITE = bytes([0x3A, 0, 0, 0x03, 0xA2, 1, 1]) + number(CONTROL).to_bytes(2, "big") + b"\x70"


def control(seconds, *timed):
    """The dibits of a control channel. timed: (from second, to second, message)"""
    lines, t = [], 0
    while t < seconds:
        now = [m for a, b, m in timed if a <= t < b]
        # Always three, which take 75 ms. Every other time the site's own come first.
        filler = [plan(), SITE, plan()]
        unit = (filler[:max(1, 3 - len(now))] + now if len(lines) % 2 else now + filler)[:3]
        lines.append(" ".join(m.hex() for m in unit))
        t += 360 / 4800
    return cli("tsdu", NAC, data="\n".join(lines).encode()).stdout


def on_air(tmp_path, dibits, start=0.0, snr_db=25, seconds=None):
    x = modulate(np.frombuffer(dibits, np.uint8), snr_db=snr_db)
    x = channel_iq(x)
    x = np.concatenate([np.zeros(int(start * 48000), complex), x * 3000 / np.abs(x).max()])
    file = tmp_path / f"{len(list(tmp_path.iterdir()))}.iq"
    np.stack([x.real, x.imag], 1).astype("<i2").tofile(file)
    return file


def follow(control_hz, *options, mode="trunk", **channels):
    done = cli(mode, str(control_hz), *options, *(f"{k[1:]}={v}" for k, v in channels.items()))
    events = [line.split() for line in done.stderr.decode().splitlines()]
    return np.frombuffer(done.stdout, "<i2"), [(int(e[0]), e[1], *map(int, e[2:])) for e in events if e[0] != "end"], events[-1]


def call(kind="clear", seconds=3):
    """The recorded call, but ended after this time: 180 ms to a voice unit."""
    dibits, start, unit, end = P25_SIGNALS[kind], 300 + 396, 864, 2400 + 72
    return np.r_[dibits[:start + round(seconds / 0.18) * unit], dibits[-end:]].tobytes()


def tunes(events):
    return [e[2:4] for e in events if e[1] == "tune"]


def test_call_is_followed_and_left(tmp_path):
    sound, events, end = follow(CONTROL, **{
        f"_{CONTROL}": on_air(tmp_path, control(9, (1, 1.2, grant(VOICE, 4660, 7654321)), (1.2, 4, update(VOICE, 4660)))),
        f"_{VOICE}": on_air(tmp_path, call(), start=1.2)})
    assert tunes(events) == [(CONTROL, 0), (VOICE, 4660), (CONTROL, 0)], events
    to_call, back = [e[0] for e in events if e[1] == "tune"][1:]
    assert 1000 < to_call < 1250  # from the grant, so the header is heard too
    playing = next(e for e in events if e[1] == "playing")
    assert playing[0] < 1700
    assert 4200 < back < 6500
    assert np.count_nonzero(sound) / 48000 > 2.4
    assert end[2:6] == [NAC, "system", "3a2", "control"] and end[6] == "1"


def test_call_going_on_is_joined(tmp_path):
    sound, events, _ = follow(CONTROL, **{
        f"_{CONTROL}": on_air(tmp_path, control(6, (1, 4, update(VOICE, 4660)))),
        f"_{VOICE}": on_air(tmp_path, call(seconds=4))})
    assert (VOICE, 4660) in tunes(events)
    assert np.count_nonzero(sound) / 48000 > 1.5


@pytest.mark.parametrize("message,why", [
    (grant(VOICE, 4660, service=0x40), 1),
    (grant(VOICE, 4660, iden=1), 2),   # a plan for TDMA
    (grant(VOICE, 4660, iden=5), 3),   # no such plan
])
def test_calls_that_cannot_be_heard_are_not_followed(tmp_path, message, why):
    tdma = plan(iden=1, opcode=0x33, low=3)
    _, events, _ = follow(CONTROL, **{f"_{CONTROL}": on_air(tmp_path, control(3, (0.5, 1, tdma), (1, 2, message)))})
    assert tunes(events) == [(CONTROL, 0)]
    assert [e[2:] for e in events if e[1] == "skipped"] == [(why, 4660)]


def test_encrypted_call_is_left_at_once_and_not_joined_again(tmp_path):
    """The grant does not say that it is encrypted."""
    sound, events, _ = follow(CONTROL, **{
        f"_{CONTROL}": on_air(tmp_path, control(6, (1, 5, update(VOICE, 4660)))),
        f"_{VOICE}": on_air(tmp_path, call("adp", 5))})
    assert tunes(events) == [(CONTROL, 0), (VOICE, 4660), (CONTROL, 0)], events
    assert not sound.any()


RC4, AES = "P25 RC4 123 0123456789", "P25 AES 123 00112233445566778899AABBCCDDEEFF0123456789ABCDEFFEDCBA9876543210"


def with_keys(tmp_path, *lines):
    file = tmp_path / "DVKEYS.TXT"
    file.write_text("\n".join(lines))
    return f"keys={file}"


def likeness(sound):
    return best_likeness(signal.resample_poly(sound.astype(float), 1, 6), np.frombuffer(SPEECH, "<i2").astype(float))


@pytest.mark.parametrize("kind", ["p25-rc4", "p25-aes"])
def test_encrypted_call_with_its_key_is_played(tmp_path, kind):
    """The grant says that it is encrypted, so without any keys it would not even be looked at."""
    dibits = P25_SIGNALS[kind].tobytes()
    message = grant(VOICE, 4660, 7654321, service=0x40)
    sound, events, _ = follow(CONTROL, with_keys(tmp_path, RC4, AES), **{
        f"_{CONTROL}": on_air(tmp_path, control(len(dibits) / 4800 + 4, (1, 1.2, message))),
        f"_{VOICE}": on_air(tmp_path, dibits, start=1.2)})
    assert tunes(events) == [(CONTROL, 0), (VOICE, 4660), (CONTROL, 0)], events
    assert not [e for e in events if e[1] == "skipped"]
    assert likeness(sound) > 0.85, likeness(sound)


def test_encrypted_call_with_another_key_is_left(tmp_path):
    message = grant(VOICE, 4660, 7654321, service=0x40)
    other = RC4.replace("123 ", "124 ")
    sound, events, _ = follow(CONTROL, with_keys(tmp_path, other), **{
        f"_{CONTROL}": on_air(tmp_path, control(6, (1, 5, message))),
        f"_{VOICE}": on_air(tmp_path, call("p25-rc4", 5))})
    assert tunes(events) == [(CONTROL, 0), (VOICE, 4660), (CONTROL, 0)], events
    assert [e[2:] for e in events if e[1] == "skipped"] == [(1, 4660)]
    assert not sound.any()


def test_one_encrypted_call_after_another(tmp_path):
    """Each with a key of its own, and a clear one in between."""
    first, second, third = (1, 1.2), (6, 6.2), (11, 11.2)
    channels = {f"_{CONTROL}": on_air(tmp_path, control(15, (*first, grant(VOICE, 100, service=0x40)), (*second, grant(OTHER, 200)),
                                                       (*third, grant(OTHER + 12500, 300, service=0x40)))),
                f"_{VOICE}": on_air(tmp_path, call("p25-rc4", 2.7), start=1.2), f"_{OTHER}": on_air(tmp_path, call("clear", 2.7), start=6.2),
                f"_{OTHER + 12500}": on_air(tmp_path, call("p25-aes", 2.7), start=11.2)}
    sound, events, _ = follow(CONTROL, with_keys(tmp_path, RC4, AES), **channels)
    assert [t for t in tunes(events) if t[1]] == [(VOICE, 100), (OTHER, 200), (OTHER + 12500, 300)], events
    a, b, c = (signal.resample_poly(sound[round(at * 48000):round((at + 3.4) * 48000)].astype(float), 1, 6) for at in (1.2, 6.2, 11.2))
    assert best_likeness(a, b) > 0.9 and best_likeness(c, b) > 0.9, (best_likeness(a, b), best_likeness(c, b))


def test_hold_and_skip(tmp_path):
    channels = {
        f"_{CONTROL}": on_air(tmp_path, control(7, (1, 6, update(VOICE, 100)), (1, 6, update(OTHER, 200)))),
        f"_{VOICE}": on_air(tmp_path, call(seconds=6)), f"_{OTHER}": on_air(tmp_path, call(seconds=6))}
    assert (OTHER, 200) not in tunes(follow(CONTROL, "hold=100", **channels)[1])
    assert (VOICE, 100) not in tunes(follow(CONTROL, "hold=200", **channels)[1])
    first = tunes(follow(CONTROL, **channels)[1])[1]
    after = tunes(follow(CONTROL, "skip=2500", **channels)[1])
    assert after[1] == first and after[2] == (CONTROL, 0) and after[3] != first and first not in after[2:]


def test_motorola_patch_grant(tmp_path):
    _, events, _ = follow(CONTROL, **{f"_{CONTROL}": on_air(tmp_path, control(3, (1, 1.5, grant(VOICE, 777, maker=0x90))))})
    assert (VOICE, 777) in tunes(events)


def test_search_finds_the_control_channel(tmp_path):
    """Past a voice channel, and at 14 dB."""
    start = CONTROL - 8 * 12500
    _, events, end = follow(start, "search", **{
        f"_{start + 3 * 12500}": on_air(tmp_path, call(seconds=5)),
        f"_{CONTROL}": on_air(tmp_path, control(5), snr_db=14)})
    assert [e[2] for e in events if e[1] == "found"] == [CONTROL]
    assert end[-1] == "1"


@pytest.mark.skipif(not shutil.which("dsd-fme"), reason="dsd-fme not installed")
def test_messages_against_dsd_fme(tmp_path):
    """An independent decoder reads the same frequencies out of the messages made here."""
    x = modulate(control(4, (1, 4, grant(VOICE, 4660, 7654321)), (1, 4, update(OTHER, 200))))
    with wave.open(str(tmp_path / "x.wav"), "wb") as w:
        w.setnchannels(1), w.setsampwidth(2), w.setframerate(48000)
        w.writeframes(discriminate(x).tobytes())
    log = subprocess.run(["dsd-fme", "-f1", "-i", "x.wav", "-o", "null", "-Z"], capture_output=True, timeout=60, cwd=tmp_path)
    text = re.sub(r"\x1b\[[0-9;]*m", "", (log.stdout + log.stderr).decode(errors="replace"))
    for wanted in (f"Frequency [{VOICE / 1e6:.6f}]", f"Frequency [{OTHER / 1e6:.6f}]", "Group [4660] Source [7654321]"):
        assert wanted in text, text[-3000:]


SCREEN = Path(os.environ.get("SCREEN_TRUNK", LAB / "host-ui/build/p25_trunk"))


def state(activity, to=0, source=0, playing=False, blocks=()):
    """dv::P25State as the message to the app."""
    b = struct.pack("<IIHHhBB6?BB", to, source, 0x293, 0, 0, activity, 0, bool(to), True, False, False, False, playing, 0, len(blocks))
    return "msg 113 " + (b + b"".join(blocks).ljust(30, b"\0")).ljust(68, b"\0").hex()


def panel_of(screen, folder, *commands):
    out = subprocess.run([screen, folder], input="\n".join([*commands, "shot -", ""]).encode(), capture_output=True, check=True).stdout
    return np.frombuffer(out[-240 * 320 * 3:], np.uint8).reshape(320, 240, 3).astype(int)[56:120]


def wait(ms):
    return ["msg 3 00"] * (ms * 60 // 1000)


@pytest.mark.skipif(not SCREEN.exists(), reason="screen not built: see README")
def test_screen(tmp_path):
    panel = functools.partial(panel_of, SCREEN, tmp_path)

    def green(p):
        return ((p[..., 1] > p[..., 0] + 60) & (p[..., 1] > p[..., 2] + 60)).any()

    to_call = [*wait(100), state(2, blocks=[plan(), SITE, grant(VOICE, 4660, 7654321)]), *wait(100)]
    playing = [*to_call, state(4, 4660, 7654321, True)]
    assert not panel(*wait(100), state(2, blocks=[plan(), SITE])).any()
    assert panel(*to_call).any() and not green(panel(*to_call))
    assert green(panel(*playing))
    assert not green(panel(*playing, *wait(1700)))
    many = [c for _ in range(25) for c in (*playing, *wait(1700))]
    assert not green(panel(*many))  # the list scrolls


@pytest.mark.skipif(not SCREEN.exists(), reason="screen not built: see README")
def test_screen_with_keys(tmp_path):
    """An encrypted call is followed if there are keys, and the key's type shown."""
    def encrypted(key_id):
        b = struct.pack("<IIHHhBB6?BB", 4660, 7654321, 0x293, key_id, 0, 4, 0xAA, True, True, False, True, True, True, 0, 0)
        return "msg 113 " + b.ljust(68, b"\0").hex()

    yellow = lambda p: ((p[16:32, :, 0] > 150) & (p[16:32, :, 1] > 150) & (p[16:32, :, 2] < 120)).any()
    to_call = [*wait(100), state(2, blocks=[plan(), SITE, grant(VOICE, 4660, 7654321, service=0x40)]), *wait(100)]
    panel = functools.partial(panel_of, SCREEN, tmp_path)
    assert not yellow(panel(*to_call, encrypted(0x123), *wait(100)))
    with_keys(tmp_path, RC4)
    assert yellow(panel(*to_call, encrypted(0x123), *wait(100)))
    assert not yellow(panel(*to_call, encrypted(0x124), *wait(100)))
