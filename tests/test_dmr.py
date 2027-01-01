"""DMR: framing and error correction with bursts made from the standard's tables, and speech as calls through the firmware's filters
and the receiver of DMR Voice, to sound.

Copyright (C) 2026 yung-megafone
SPDX-License-Identifier: GPL-2.0-or-later
"""
import functools
import os
import shutil
import subprocess
import wave
from pathlib import Path

import numpy as np
import pytest
from scipy import signal

from signals import LAB, RATE, SPEECH, align, best_likeness, cli, discriminate, dsp, error_db, levelled, modulate

PULSE = dsp.root_raised_cosine(RATE, 4800, 0.2) * np.sqrt(RATE // 4800), 1944
ORIGINAL = np.frombuffer(SPEECH, "<i2").astype(float)
VOICE, ENDED = 4, 5


def fields(percent):
    """By field, how many in 1000 were read right, and wrong."""
    return {name: (float(right), float(wrong)) for name, right, wrong in
            (line.split() for line in cli("bursts", str(percent)).stdout.decode().splitlines())}


def test_bursts_as_sent():
    assert len(fields(0)) == 8 and set(fields(0).values()) == {(1000, 0)}


@pytest.mark.parametrize("percent,least", [
    (1, {"sync": 999, "type": 999, "header": 995, "end": 995, "block": 995, "signalling": 999, "link": 975}),
    (5, {"sync": 850, "type": 980, "header": 770, "end": 770, "block": 770, "signalling": 945, "link": 320}),
])
def test_bit_errors(percent, least):
    got = fields(percent)
    assert all(got[name][0] > x for name, x in least.items()), got
    assert all(got[name][1] < 1 for name in ("sync", "header", "end", "block")) and got["link"][1] < 4, got


def test_noise():
    """Half of the bits wrong. The short codes take some random words for good ones, which is why nothing relies on one alone."""
    got = fields(50)
    assert all(sum(got[name]) < 1 for name in ("sync", "header", "end", "block", "link")), got


def transmit(how, *keys, speech=SPEECH, **condition):
    return modulate(cli("dmr", how, *keys, data=speech).stdout, pulse=PULSE, **condition)


@functools.cache
def samples(how, **condition):
    return discriminate(transmit(how, **condition)).tobytes()


@functools.cache
def direct():
    """What the same decoder makes of the frames without a radio in between."""
    return np.frombuffer(cli("ambe", "decode", data=cli("ambe", "encode", data=SPEECH).stdout).stdout, "<i2").astype(float)


def listen(data, slot=0, *keys):
    done = cli("play", "dmr", str(slot), *keys, data=data)
    return np.frombuffer(done.stdout, "<i2").astype(float), done.stderr.decode().splitlines()


def play(how, slot=0, **condition):
    return listen(samples(how, **condition), slot)


def likeness(sound):
    return best_likeness(signal.resample_poly(sound, 1, 6), ORIGINAL)


# A lost burst costs far more than -20 dB. At 12 dB SNR, bit errors that remain in some frames dominate.
@pytest.mark.parametrize("condition,limit_db", [({}, -20), ({"snr_db": 20, "tune_error_hz": 1000}, -20), ({"snr_db": 12}, -8)],
                         ids=["clean", "+1000Hz", "12dB"])
def test_every_frame_is_heard_once_and_without_gaps(condition, limit_db):
    sound, _ = play("clear", **condition)
    reference = signal.resample_poly(levelled(direct()), 6, 1)
    # One constant delay fits the whole call: nothing was dropped, repeated or cut.
    got, _ = align(sound, reference)
    # The resampler rounds off the top of the band, which the reference does not have.
    b = signal.firwin(401, 2500, fs=48000)
    error = error_db(*(signal.fftconvolve(x, b, "same") for x in (got, reference)))
    assert error < limit_db, error


def test_sounds_like_the_speech_sent():
    match = likeness(play("clear")[0])
    assert match > 0.9, match


@pytest.mark.parametrize("loudness", [0.1, 0.3, 1])
def test_quiet_callers_are_as_loud_as_others(loudness):
    speech = (ORIGINAL * loudness).astype("<i2").tobytes()
    sound = np.abs(listen(discriminate(transmit("clear", speech=speech)).tobytes())[0])
    seconds = sound[:len(sound) // 48000 * 48000].reshape(-1, 48000).max(axis=1)
    assert 14000 < np.median(seconds[seconds > 500]) < 24000, seconds
    assert (sound >= 32767).mean() < 1e-4  # not distorted


@pytest.mark.parametrize("call", ["private", "emb"])
def test_encrypted_call_is_silent(call):
    """Also without a header and with addresses that wrongly say clear: the bursts' privacy bit has to be enough."""
    sound, messages = play(call)
    assert messages and not sound.any()


def states(messages):
    """dv::DmrState as (index, activity, playing, to, from), without repetitions."""
    out = []
    for m in messages:
        b = bytes.fromhex(m.split()[2])
        s = b[12], b[15], b[23], int.from_bytes(b[0:4], "little"), int.from_bytes(b[4:8], "little")
        if s not in out:
            out.append(s)
    return out


def test_slots():
    """Auto stays with the slot that talked first until its call ends, then takes the other."""
    messages = states(play("two")[1])
    one, two = (3100, 3151234), (2001, 1002)
    assert (0, VOICE, 1, *one) in messages and (0, ENDED, 0, *one) in messages
    waiting, playing = messages.index((1, VOICE, 0, *two)), messages.index((1, VOICE, 1, *two))
    assert waiting < messages.index((0, ENDED, 0, *one)) < playing
    for slot, call in ((1, one), (2, two)):
        sound, messages = play("two", slot=slot)
        playing = [m for m in states(messages) if m[2]]
        assert playing == [(slot - 1, VOICE, 1, *call)]
    # slot 2 carries the whole recording
    assert likeness(sound) > 0.9


def test_next_call_is_heard_though_the_end_was_lost():
    sound, messages = play("next")
    heard = [m[4] for m in states(messages) if m[2]]
    assert heard == [1234567, 7654321]
    seconds = np.abs(sound[:len(sound) // 48000 * 48000]).reshape(-1, 48000).max(axis=1)
    assert (seconds > 1000).sum() > 1.7 * len(SPEECH) / 16000


def test_late_entry():
    """The addresses come within the first superframe; its last burst or the next is the first heard."""
    sound, _ = play("late")
    # 62.5 ms before the call, bursts of 60 ms, the player's 40 ms
    assert 0.0625 + 4 * 0.060 < np.flatnonzero(sound)[0] / 48000 < 0.0625 + 6 * 0.060 + 0.080


def test_noise_is_silent():
    noise = np.random.default_rng(5).standard_normal((60 * RATE, 2), np.float32).view(np.complex64)[:, 0]
    sound, messages = listen(discriminate(noise).tobytes())
    assert not sound.any() and not messages


def dsd(iq, folder, *options):
    """The calls that DSD-FME hears in it, as speech at 8 kHz."""
    with wave.open(str(folder / "in.wav"), "wb") as w:
        w.setnchannels(1), w.setsampwidth(2), w.setframerate(48000)
        w.writeframes(discriminate(iq).tobytes())
    subprocess.run(["dsd-fme", "-fs", *options, "-i", "in.wav", "-o", "null", "-P", "-7", "calls"], capture_output=True, timeout=60, cwd=folder)
    calls = []
    for f in (folder / "calls").glob("*.wav"):  # its -w file is not true to time
        with wave.open(str(f)) as w:
            x = np.frombuffer(w.readframes(w.getnframes()), "<i2").reshape(-1, w.getnchannels())[:, 0].astype(float)
            if len(x) > w.getframerate() and x.any():
                calls.append(signal.resample_poly(x, 8000, w.getframerate()))
    return calls


@pytest.mark.skipif(not shutil.which("dsd-fme"), reason="dsd-fme not installed")
def test_same_words_as_dsd_fme(tmp_path):
    """An independent receiver and voice decoder hears the same in the same signal."""
    ours = signal.resample_poly(play("clear")[0], 1, 6)
    matches = [best_likeness(ours, x) for x in dsd(transmit("clear"), tmp_path)]
    assert matches and max(matches) > 0.9, matches


AES = "00112233445566778899AABBCCDDEEFF0123456789ABCDEFFEDCBA9876543210"
KEYS = f"""# keys of these tests
P25 RC4 0x123 01 23 45 67 89
DMR RC4 5 A1B2C3D4E5
DMR AES 5 {AES}
DMR BP 87"""


def key_file(folder, text=KEYS):
    (folder / "DVKEYS.TXT").write_text(text)
    return str(folder / "DVKEYS.TXT")


def encrypted_iq(call, folder, **condition):
    """Made by the code under test: what makes it right is that DSD-FME understands it, see below."""
    return transmit(call, key_file(folder), **condition)


def play_encrypted(call, folder, keys=KEYS, **condition):
    data = discriminate(encrypted_iq(call, folder, **condition)).tobytes()
    return listen(data, 0, key_file(folder, keys))[0]


@pytest.mark.parametrize("call", ["rc4", "aes", "bp"])
def test_own_key_decrypts(call, tmp_path):
    match = likeness(play_encrypted(call, tmp_path, snr_db=20))
    assert match > 0.9, match


@pytest.mark.parametrize("call", ["rc4", "aes", "bp"])
def test_wrong_key_and_no_key(call, tmp_path):
    wrong = KEYS.replace("3210", "3211").replace("D4E5", "D4E4").replace("BP 87", "BP 120")
    assert likeness(play_encrypted(call, tmp_path, wrong)) < 0.6
    for keys in ("", KEYS.replace(" 5 ", " 6 ").replace("DMR BP", "#")):  # none, or others
        assert not play_encrypted(call, tmp_path, keys).any()


@pytest.mark.parametrize("call,seconds", [("rc4-late", 0.6), ("aes-late", 0.6), ("bp-late", 0.6), ("rc4-late-nokey", 1), ("aes-late-nokey", 1)])
def test_encrypted_late_entry(call, seconds, tmp_path):
    sound = play_encrypted(call, tmp_path)
    assert np.flatnonzero(sound)[0] / 48000 < seconds
    match = likeness(sound)
    assert match > 0.85, match


@pytest.mark.parametrize("call", ["aes", "rc4"])
def test_decryption_recovers_from_a_gap(call, tmp_path):
    """The syncs in the gap are lost; the next one sets it right."""
    iq = encrypted_iq(call, tmp_path)
    a, b = int(3.0 * RATE), int(4.1 * RATE)
    iq[a:b] = np.random.default_rng(3).standard_normal(b - a) * 0.01
    sound, _ = listen(discriminate(iq).tobytes(), 0, key_file(tmp_path))
    clear = signal.resample_poly(levelled(direct()), 6, 1)
    at = align(sound, clear)[1]
    late = slice(int(5.5 * 48000), int(9 * 48000))
    match = best_likeness(signal.resample_poly(sound[at:][late], 1, 6), signal.resample_poly(clear[late], 1, 6))
    assert match > 0.9, match


def test_key_file(tmp_path):
    def read(text):
        return tuple(map(int, cli("keys", key_file(tmp_path, text), "dmr").stdout.split()))
    assert read(KEYS) == (3, 0)
    assert read(KEYS.replace("\n", "\r\n").lower() + "\n\n") == (3, 0)
    assert read("DMR AES 1 00112233445566778899AABBCCDDEEFF") == (1, 0)
    for wrong in ("DMR RC4 0 0011223344", "DMR RC4 256 0011223344", "DMR RC4 1 00112233", "DMR BP 300", "DMR BP", "DMR AES 1f " + AES, "hello"):
        assert read("\n" + wrong + "\nDMR RC4 1 0011223344") == (1, 2), wrong


@pytest.mark.skipif(not shutil.which("dsd-fme"), reason="dsd-fme not installed")
@pytest.mark.parametrize("call", ["rc4", "aes", "bp", "rc4-late", "aes-late"])
def test_dsd_fme_decrypts_the_same_signal(call, tmp_path):
    option = ["-b", "87"] if "bp" in call else ["-1", "A1B2C3D4E5"] if "rc4" in call else \
        ["-H", " ".join(AES[i:i + 16] for i in range(0, 64, 16))]
    matches = [best_likeness(x, ORIGINAL) for x in dsd(encrypted_iq(call, tmp_path), tmp_path, *option)]
    assert matches and max(matches) > 0.78, matches


SCREEN = Path(os.environ.get("SCREEN_DMR", LAB / "host-ui/build/dmr_voice"))


@pytest.mark.skipif(not SCREEN.exists(), reason="screen not built: see README")
def test_screen(tmp_path):
    def panels(*commands):
        """Colours in the panels of both slots: is anything there, green, yellow."""
        out = subprocess.run([SCREEN, tmp_path], input="\n".join([*commands, "shot -", ""]).encode(),
                             capture_output=True, check=True).stdout
        screen = np.frombuffer(out[-240 * 320 * 3:], np.uint8).reshape(320, 240, 3).astype(int)
        for p in (screen[56:104], screen[112:160]):
            r, g, b = p[..., 0], p[..., 1], p[..., 2]
            yield p.any(), ((g > r + 60) & (g > b + 60)).any(), ((r > b + 60) & (g > b + 60)).any()

    two, private = play("two")[1], play("private")[1]
    half = two[:len(two) // 3]
    empty, playing, waiting, encrypted = (0, 0, 0), (1, 1, 0), (1, 0, 0), (1, 0, 1)
    assert list(panels()) == [empty, empty]
    assert list(panels(*half)) == [playing, waiting]
    assert list(panels(*half, "tick", "tick", "tick")) == [waiting, waiting]  # signal gone
    assert list(panels(*two)) == [waiting, waiting]  # both ended
    assert list(panels(*private[:len(private) // 2])) == [encrypted, empty]
