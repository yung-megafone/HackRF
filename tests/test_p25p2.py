"""A P25 Phase 2 (TDMA) base station as I/Q, through the receiver to sound, and a trunked system that has both phases.

Copyright (C) 2026 yung-megafone
SPDX-License-Identifier: GPL-2.0-or-later
"""
import functools
import os
import re
import shutil
import subprocess
import wave
from pathlib import Path

import numpy as np
import pytest
from scipy import signal

from signals import LAB, RATE, SPEECH, SYMBOL, best_likeness, channel_iq, cli, discriminate, levelled, modulate
from test_trunk import BASE, CONTROL, SITE, VOICE, call, control, follow, grant, on_air, panel_of, plan, state, tunes, wait

SCREEN = Path(os.environ.get("SCREEN_TRUNK2", LAB / "host-ui/build/p25_trunk2"))
WACN, SYSTEM, NAC = 0xBEE00, 0x3A2, 0x293
SEED = f"{WACN << 24 | SYSTEM << 12 | NAC:012x}"
NETWORK = bytes([0x3B, 0, 0]) + (WACN << 12 | SYSTEM).to_bytes(4, "big") + bytes([0x01, 0x07, 0x70])
FIRST = VOICE - 200 * 12500
TDMA = plan(iden=1, opcode=0x33, low=3, base=FIRST, spacing=12500)


@functools.cache
def station(kind, seed=SEED):
    return cli("p2", kind, seed, data=SPEECH).stdout


def linear(dibits, pulse="rc", roll=0.2):
    """Phase steps of 45 and 135 degrees, 6000 a second."""
    dibits, sps = np.frombuffer(dibits, np.uint8), RATE // 6000
    pulses = np.zeros(len(dibits) * sps, complex)
    pulses[::sps] = np.exp(1j * np.pi / 4 * np.cumsum(SYMBOL[dibits]))
    t = np.arange(-8 * sps, 8 * sps + 1) / sps + 1e-6
    if pulse == "rc":
        shape = np.sinc(t) * np.cos(np.pi * roll * t) / (1 - (2 * roll * t) ** 2)
    else:  # half of the filter in the transmitter; the receiver here has none for it
        shape = (np.sin(np.pi * t * (1 - roll)) + 4 * roll * t * np.cos(np.pi * t * (1 + roll))) / (np.pi * t * (1 - (4 * roll * t) ** 2))
    return signal.fftconvolve(pulses, shape, "same")


def received(iq, snr_db=25, start=0.0, off_hz=0):
    rng = np.random.default_rng(1)
    iq = iq * np.exp(2j * np.pi * off_hz * np.arange(len(iq)) / RATE)
    noise = np.sqrt(np.mean(np.abs(iq) ** 2) * 10 ** (-snr_db / 10) * RATE / 12500 / 2)
    x = channel_iq(iq + noise * (rng.standard_normal(len(iq)) + 1j * rng.standard_normal(len(iq))))
    x = np.concatenate([np.zeros(int(start * 48000), complex), x * 3000 / np.abs(x).max()])
    return np.stack([x.real, x.imag], 1).astype("<i2")


def save(tmp_path, samples):
    file = tmp_path / f"{len(list(tmp_path.iterdir()))}.iq"
    samples.tofile(file)
    return file


def listen(tmp_path, samples, slot=1, group=4660, network=NETWORK, seconds=12, mode="trunk2", options=(), **more):
    """Through the whole system: the grant, then what the channel has."""
    message = grant(BASE, group, 7654321)
    place = 1 << 12 | 200 * 2 + slot - 1  # two calls to a frequency
    message = message[:3] + place.to_bytes(2, "big") + message[5:]
    site = [(0, 0.2, TDMA)] + ([(0.2, 0.4, network)] if network else [])
    files = {f"_{CONTROL}": on_air(tmp_path, control(seconds, *site, (0.5, 0.6, message))), f"_{VOICE}": save(tmp_path, samples), **more}
    return follow(CONTROL, *options, mode=mode, **files)


@functools.cache
def direct():
    """What the decoder makes of the frames without a radio in between."""
    frames = cli("ambe", "encode", data=SPEECH).stdout
    return levelled(np.frombuffer(cli("ambe", "decode", data=frames).stdout, "<i2").astype(float))


def likeness(sound):
    return best_likeness(signal.resample_poly(sound.astype(float), 1, 6), direct())


def test_call_of_phase_2_is_followed(tmp_path):
    sound, events, _ = listen(tmp_path, received(linear(station("clear")), start=0.7), seconds=13)
    assert tunes(events)[:2] == [(CONTROL, 0), (VOICE, 4660)], events
    assert [e[2] for e in events if e[1] == "slot"] == [1]
    assert next(e for e in events if e[1] == "playing")[2:] == (4660, 7654321)
    assert likeness(sound) > 0.95, likeness(sound)
    # Without a gap: every second of it is equally late.
    x, late = signal.resample_poly(sound.astype(float), 1, 6), []
    for at in range(0, len(direct()) - 8000, 8000):
        late.append(int(np.argmax(signal.correlate(x, direct()[at:at + 8000], "valid"))) - at)
    assert max(late) - min(late) <= 1, late
    assert tunes(events)[2] == (CONTROL, 0)


@pytest.mark.parametrize("condition,wanted", [
    (dict(pulse="rrc", roll=0.2), 0.93), (dict(pulse="rrc", roll=1.0), 0.93), (dict(roll=1.0), 0.93)], ids=str)
def test_other_pulse_shapes(tmp_path, condition, wanted):
    """What the standard asks for was not at hand, so the receiver must not depend on it."""
    sound, _, _ = listen(tmp_path, received(linear(station("clear"), **condition), start=0.7))
    assert likeness(sound) > wanted, likeness(sound)


@pytest.mark.parametrize("condition,wanted", [(dict(snr_db=14), 0.93), (dict(off_hz=700), 0.95), (dict(off_hz=-700), 0.95)], ids=str)
def test_reception(tmp_path, condition, wanted):
    sound, _, _ = listen(tmp_path, received(linear(station("clear")), start=0.7, **condition))
    assert likeness(sound) > wanted, likeness(sound)


@pytest.mark.parametrize("towers", [[(20, 0.8, 2.5)], [(40, 0.8, 2.5)], [(60, 0.7, 2.5)]], ids=str)
def test_simulcast(tmp_path, towers):
    one = linear(station("clear"))
    iq = one.copy()
    for delay, strength, phase in towers:
        n = round(delay * 1e-6 * RATE)
        iq[n:] += strength * np.exp(1j * phase) * one[:-n]
    sound, _, _ = listen(tmp_path, received(iq, snr_db=22, start=0.7))
    assert likeness(sound) > 0.93, likeness(sound)


def test_call_going_on_is_joined(tmp_path):
    sound, events, _ = listen(tmp_path, received(linear(station("late"))))
    playing = next(e for e in events if e[1] == "playing")
    assert playing[0] < 1400, events
    assert likeness(sound) > 0.8


def test_each_slot_is_heard_alone(tmp_path):
    samples = received(linear(station("two")), start=0.7)
    for slot, source in ((1, 7654321), (2, 2)):
        sound, events, _ = listen(tmp_path, samples, slot=slot)
        assert next(e for e in events if e[1] == "playing")[3] == source
        assert likeness(sound) > 0.95, slot


def test_idle_slot_is_left(tmp_path):
    sound, events, _ = listen(tmp_path, received(linear(station("clear")), start=0.7), slot=2, seconds=5)
    assert tunes(events)[2] == (CONTROL, 0)
    assert not sound.any()


@pytest.mark.parametrize("kind", ["encrypted", "next"])
def test_encrypted_call_is_silent_and_left(tmp_path, kind):
    """next: it follows a clear one, whose end was not received."""
    sound, events, _ = listen(tmp_path, received(linear(station(kind)), start=0.7), seconds=14)
    if kind == "encrypted":
        assert not sound.any()
    else:
        # Not one frame more than the clear call: its length, and the filters' ringing.
        assert np.count_nonzero(sound) / 48000 <= len(SPEECH) / 16000 + 0.4
    assert 1 in [e[2] for e in events if e[1] == "skipped"] or tunes(events)[2] == (CONTROL, 0)


def test_wrong_network_gives_no_sound(tmp_path):
    sound, _, _ = listen(tmp_path, received(linear(station("clear", "0" + SEED[1:5] + "1" + SEED[6:])), start=0.7))
    assert not sound.any()


def test_network_must_be_known(tmp_path):
    _, events, _ = listen(tmp_path, received(linear(station("clear")), start=0.7), network=None, seconds=3)
    assert tunes(events) == [(CONTROL, 0)]
    assert [e[2:] for e in events if e[1] == "skipped"] == [(3, 4660)]


def test_phase_1_call_of_the_same_system(tmp_path):
    sound, events, _ = follow(CONTROL, mode="trunk2", **{
        f"_{CONTROL}": on_air(tmp_path, control(9, (0, 0.3, NETWORK), (1, 1.2, grant(VOICE, 4660, 7654321)))),
        f"_{VOICE}": on_air(tmp_path, call(), start=1.2)})
    assert tunes(events) == [(CONTROL, 0), (VOICE, 4660), (CONTROL, 0)], events
    assert np.count_nonzero(sound) / 48000 > 2.4


@pytest.mark.skipif(not shutil.which("dsd-fme"), reason="dsd-fme not installed")
def test_signal_against_dsd_fme(tmp_path):
    """An independent receiver understands the signal made here."""
    # It has an FM detector, so the same phase steps as frequencies.
    sps = RATE // 6000
    k = np.arange(-4 * sps, 4 * sps + 1) / sps + 1e-6
    x = modulate(station("clear"), symbol_rate=6000, pulse=(np.sinc(k) * np.cos(np.pi * 0.3 * k) / (1 - (0.6 * k) ** 2), 2250))
    with wave.open(str(tmp_path / "x.wav"), "wb") as w:
        w.setnchannels(1), w.setsampwidth(2), w.setframerate(48000)
        w.writeframes(discriminate(x).tobytes())
    log = subprocess.run(["dsd-fme", "-f2", "-X", SEED[1:], "-i", "x.wav", "-o", "null", "-Z"], capture_output=True, timeout=60, cwd=tmp_path)
    text = re.sub(r"\x1b\[[0-9;]*m", "", (log.stdout + log.stderr).decode(errors="replace"))
    (tmp_path / "log").write_text(text)
    for wanted in ("MAC_PTT", "MAC_END", "TG: 4660; SRC: 7654321"):
        assert wanted in text, text[-3000:]


@pytest.mark.skipif(not SCREEN.exists(), reason="screen not built: see README")
def test_screen(tmp_path):
    place = (1 << 12 | 200 * 2 + 1).to_bytes(2, "big")
    message = grant(BASE, 4660, 7654321)
    waiting = [*wait(100), state(2, blocks=[TDMA, SITE, NETWORK])]
    to_call = [*waiting, state(2, blocks=[message[:3] + place + message[5:]]), *wait(100)]
    playing = [*to_call, state(4, 4660, 7654321, True)]
    panel = functools.partial(panel_of, SCREEN, tmp_path)
    assert not panel(*waiting).any()
    assert panel(*to_call).any()
    green = lambda p: ((p[..., 1] > p[..., 0] + 60) & (p[..., 1] > p[..., 2] + 60)).any()
    assert green(panel(*playing)) and not green(panel(*to_call))
    # The line with the frequency is longer by the slot than that of a call of Phase 1.
    phase1 = [*waiting, state(2, blocks=[plan()]), state(2, blocks=[message[:3] + (449).to_bytes(2, "big") + message[5:]]), *wait(100)]
    width = lambda p: np.nonzero(p[32:48].any(axis=(0, 2)))[0].max()
    assert width(panel(*playing)) > width(panel(*phase1, state(4, 4660, 7654321, True))) + 40
