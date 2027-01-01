"""Speech as a P25 call, through the firmware's filters and the receiver of P25 Voice, to sound.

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

from signals import LAB, P25_SIGNALS, RATE, SPEECH, SYMBOL, align, best_likeness, channel_iq, cli, discriminate, error_db, levelled, modulate


def received(iq):
    """What the receiver gets."""
    x = channel_iq(iq)
    x = x * 3000 / np.abs(x).max()
    return np.stack([x.real, x.imag], 1).astype("<i2").tobytes()


@functools.cache
def samples(how, **condition):
    return received(modulate(P25_SIGNALS[how], **condition))


@functools.cache
def direct():
    """What the same decoder makes of the frames without a radio in between."""
    return np.frombuffer(cli("imbe", data=P25_SIGNALS["frames"].tobytes()).stdout, "<i2").astype(float)


def listen(data, *keys):
    done = cli("play", "p25", *keys, data=data)
    return np.frombuffer(done.stdout, "<i2").astype(float), done.stderr.decode().splitlines()


def play(how, **condition):
    return listen(samples(how, **condition))


def likeness(sound):
    return best_likeness(signal.resample_poly(sound, 1, 6), np.frombuffer(SPEECH, "<i2").astype(float))


@pytest.mark.parametrize("wrong_bits,wanted", [(0, 0.92), (0.03, 0.91), (0.06, 0.87)])
def test_imbe_decoder(wrong_bits, wanted):
    frames = np.unpackbits(P25_SIGNALS["frames"])
    damaged = np.packbits(frames ^ (np.random.default_rng(1).random(len(frames)) < wrong_bits)).tobytes()
    sound = np.frombuffer(cli("imbe", data=damaged).stdout, "<i2").astype(float)
    assert best_likeness(sound, np.frombuffer(SPEECH, "<i2").astype(float)) > wanted


# A lost unit of the 54 costs about -17 dB. At 12 dB SNR, bit errors that remain in some frames dominate.
@pytest.mark.parametrize("condition,limit_db", [({}, -20), ({"snr_db": 20, "tune_error_hz": 1000}, -20), ({"snr_db": 12}, -8)],
                         ids=["clean", "+1000Hz", "12dB"])
def test_every_frame_is_heard_once_and_without_gaps(condition, limit_db):
    sound, _ = play("clear", **condition)
    reference = signal.resample_poly(levelled(direct()), 6, 1)
    # One constant delay fits the whole call: nothing was dropped, repeated or cut.
    got, _ = align(sound, reference)
    # The resampler rounds off the top of the band, which the reference does not have.
    b = signal.firwin(401, 2500, fs=48000)
    got, reference = (signal.fftconvolve(x, b, "same") for x in (got, reference))
    error = error_db(got, reference)
    assert error < limit_db, error


def test_sounds_like_the_speech_sent():
    speech = np.frombuffer(SPEECH, "<i2").astype(float)
    sound = signal.resample_poly(play("clear")[0], 1, 6)
    match = best_likeness(sound, speech)
    assert match > 0.9, match
    assert best_likeness(sound, speech[::-1]) < 0.6  # the measure can tell


def linear(dibits):
    """P25's other modulation, which most simulcast sites use: the same phase steps, without FM's constant envelope."""
    on, sps = dibits != 0xFF, RATE // 4800
    pulses = np.zeros(len(dibits) * sps, complex)
    pulses[::sps] = np.where(on, np.exp(1j * np.pi / 4 * np.cumsum(np.where(on, SYMBOL[dibits & 3], 0))), 0)
    t = np.arange(-8 * sps, 8 * sps + 1) / sps + 1e-6
    return signal.fftconvolve(pulses, np.sinc(t) * np.cos(np.pi * 0.2 * t) / (1 - (0.4 * t) ** 2), "same")


# Further towers: delay in us, strength, phase. The FM detector used before fails with all but the first.
@pytest.mark.parametrize("towers", [[], [(20, 0.8, 2.5)], [(40, 0.8, 2.5)], [(40, 0.9, 3.1)], [(60, 0.8, 2.5)], [(80, 0.8, 2.8)],
                                    [(30, 0.7, 2), (65, 0.5, 4)]], ids=str)
@pytest.mark.parametrize("modulation", ["C4FM", "linear"])
def test_p25_simulcast(modulation, towers):
    dibits = P25_SIGNALS["clear"]
    one = linear(dibits) if modulation == "linear" else modulate(dibits)
    iq = one.astype(complex)
    for delay, strength, phase in towers:
        n = round(delay * 1e-6 * RATE)
        iq[n:] += strength * np.exp(1j * phase) * one[:-n]
    rng = np.random.default_rng(1)
    noise = np.sqrt(np.mean(np.abs(iq) ** 2) * 10 ** -2.2 * RATE / 12500 / 2)
    iq = iq + noise * (rng.standard_normal(len(iq)) + 1j * rng.standard_normal(len(iq)))
    sound, _ = listen(received(iq))
    match = best_likeness(signal.resample_poly(sound, 1, 6), levelled(direct()))
    assert match > 0.93, match


@pytest.mark.parametrize("deviation", [0.9, 1.1])
def test_p25_transmitter_out_of_tune(deviation):
    sound, _ = play("clear", snr_db=20, deviation=deviation, tune_error_hz=700)
    assert best_likeness(signal.resample_poly(sound, 1, 6), levelled(direct())) > 0.95


def test_error_rate_shown():
    errors = lambda **c: [bytes.fromhex(m.split()[2])[22] for m in play("clear", **c)[1]]
    assert max(errors()) == 0
    assert 1 <= max(errors(snr_db=6)) <= 20


def test_encrypted_call_is_silent():
    sound, messages = play("adp")
    assert messages and not sound.any()


def test_late_entry_waits_for_proof_that_it_is_clear():
    """Without the header the first voice unit stays silent; from the second on it plays."""
    sound, _ = play("late")
    # 62.5 ms before the call, two units of 180 ms, the player's 40 ms
    assert np.flatnonzero(sound)[0] / 48000 == pytest.approx(0.0625 + 0.360 + 0.040, abs=0.015)


def test_noise_is_silent():
    noise = np.random.default_rng(5).standard_normal((60 * RATE, 2), np.float32).view(np.complex64)[:, 0]
    sound, messages = listen(received(noise))
    assert not sound.any() and not messages


@pytest.mark.skipif(not shutil.which("dsd-fme"), reason="dsd-fme not installed")
def test_same_words_as_dsd_fme(tmp_path):
    """An independent receiver and voice decoder hears the same in the same signal."""
    with wave.open(str(tmp_path / "in.wav"), "wb") as w:
        w.setnchannels(1), w.setsampwidth(2), w.setframerate(48000)
        w.writeframes(discriminate(modulate(P25_SIGNALS["clear"])).tobytes())
    subprocess.run(["dsd-fme", "-f1", "-i", "in.wav", "-o", "null", "-P", "-7", "calls"], capture_output=True, timeout=60, cwd=tmp_path)
    found = list((tmp_path / "calls").glob("*.wav"))  # its -w file is not true to time
    assert found, list(tmp_path.rglob("*"))
    with wave.open(str(found[0])) as w:
        theirs = np.frombuffer(w.readframes(w.getnframes()), "<i2").reshape(-1, w.getnchannels())[:, 0].astype(float)
        theirs = signal.resample_poly(theirs, 8000, w.getframerate())
    ours = signal.resample_poly(play("clear")[0], 1, 6)
    match = best_likeness(ours, theirs)
    assert match > 0.9, match


AES = "00112233445566778899AABBCCDDEEFF0123456789ABCDEFFEDCBA9876543210"
KEYS = f"""# keys of these tests
P25 RC4 0x123 01 23 45 67 89
P25 AES 123 {AES}
DMR RC4 5 A1B2C3D4E5
DMR BP 87"""
ENCRYPTED = ["p25-rc4", "p25-aes"]


def key_file(folder, text=KEYS):
    (folder / "DVKEYS.TXT").write_text(text)
    return str(folder / "DVKEYS.TXT")


def play_encrypted(call, folder, keys=KEYS, **condition):
    return listen(samples(call, **condition), key_file(folder, keys))


@pytest.mark.parametrize("call", ENCRYPTED)
def test_own_key_decrypts(call, tmp_path):
    sound, _ = play_encrypted(call, tmp_path, snr_db=20)
    match = likeness(sound)
    assert match > 0.9, match


@pytest.mark.parametrize("call", ENCRYPTED)
def test_wrong_key_and_no_key(call, tmp_path):
    wrong = KEYS.replace("89\n", "88\n").replace("3210", "3211")
    assert likeness(play_encrypted(call, tmp_path, wrong)[0]) < 0.6
    for keys in ("", KEYS.replace("123 ", "124 ")):  # none, or others
        assert not play_encrypted(call, tmp_path, keys)[0].any()


@pytest.mark.parametrize("call", ["p25-rc4-late", "p25-aes-late"])
def test_encrypted_late_entry(call, tmp_path):
    sound, _ = play_encrypted(call, tmp_path)
    assert np.flatnonzero(sound)[0] / 48000 < 0.7
    match = likeness(sound)
    assert match > 0.85, match


def test_decryption_recovers_from_a_gap(tmp_path):
    """The syncs in the gap are lost; the next one sets it right."""
    iq = modulate(P25_SIGNALS["p25-aes"])
    a, b = int(3.0 * RATE), int(4.1 * RATE)
    iq[a:b] = np.random.default_rng(3).standard_normal(b - a) * 0.01
    sound, _ = listen(received(iq), key_file(tmp_path))
    clear = signal.resample_poly(levelled(direct()), 6, 1)
    at = align(sound, clear)[1]
    late = slice(int(5.5 * 48000), int(9 * 48000))
    match = best_likeness(signal.resample_poly(sound[at:][late], 1, 6), signal.resample_poly(clear[late], 1, 6))
    assert match > 0.9, match


def test_key_file(tmp_path):
    def read(text):
        return tuple(map(int, cli("keys", key_file(tmp_path, text)).stdout.split()))
    assert read(KEYS) == (2, 0)
    assert read(KEYS.replace("\n", "\r\n").lower() + "\n\n") == (2, 0)
    assert read("P25 ADP 91a 0011223344  # mine") == (1, 0)
    assert read("P25 AES 1 00112233445566778899AABBCCDDEEFF") == (1, 0)
    for wrong in ("P25 RC4 123 00112233", "P25 RC4 12345 0011223344", "P25 AES 1 " + AES + "0", "P25 BP 5", "P25 RC4", "hello", "P25 RC4 1 00112233GG",
                  "DMR RC4 0 0011223344", "DMR RC4 256 0011223344", "DMR BP 300", "DMR BP", "DMR AES 1f " + AES, "P25 AES 1 " + " " * 90 + AES):
        assert read("\n" + wrong + "\nP25 RC4 1 0011223344") == (1, 2), wrong
    assert read("\n".join(f"P25 RC4 {i} 0011223344" for i in range(1, 18))) == (16, 17)


@pytest.mark.skipif(not shutil.which("dsd-fme"), reason="dsd-fme not installed")
@pytest.mark.parametrize("call", ENCRYPTED)
def test_dsd_fme_decrypts_the_same_signal(call, tmp_path):
    option = ["-H", " ".join(AES[i:i + 16] for i in range(0, 64, 16))] if "aes" in call else ["-1", "0123456789"]
    with wave.open(str(tmp_path / "in.wav"), "wb") as w:
        w.setnchannels(1), w.setsampwidth(2), w.setframerate(48000)
        w.writeframes(discriminate(modulate(P25_SIGNALS[call])).tobytes())
    subprocess.run(["dsd-fme", "-f1", *option, "-i", "in.wav", "-o", "null", "-P", "-7", "calls"],
                   capture_output=True, timeout=60, cwd=tmp_path)
    matches = []
    for f in (tmp_path / "calls").glob("*.wav"):
        with wave.open(str(f)) as w:
            x = np.frombuffer(w.readframes(w.getnframes()), "<i2").reshape(-1, w.getnchannels())[:, 0].astype(float)
            if len(x) > w.getframerate() and x.any():
                matches.append(best_likeness(signal.resample_poly(x, 8000, w.getframerate()), np.frombuffer(SPEECH, "<i2").astype(float)))
    assert matches and max(matches) > 0.78, matches


SCREEN = Path(os.environ.get("SCREEN_P25", LAB / "host-ui/build/p25_voice"))


@pytest.mark.skipif(not SCREEN.exists(), reason="screen not built: see README")
def test_screen(tmp_path):
    def panel(*commands):
        out = subprocess.run([SCREEN, tmp_path], input="\n".join([*commands, "shot -", ""]).encode(),
                             capture_output=True, check=True).stdout
        return np.frombuffer(out[-240 * 320 * 3:], np.uint8).reshape(320, 240, 3).astype(int)[56:120]

    def green(p):
        return ((p[..., 1] > p[..., 0] + 60) & (p[..., 1] > p[..., 2] + 60)).any()

    def yellow(p):
        return ((p[..., 0] > p[..., 2] + 60) & (p[..., 1] > p[..., 2] + 60)).any()

    clear, adp = play("clear")[1], play("adp")[1]
    assert not panel().any()
    assert green(panel(*clear[:5])) and not yellow(panel(*clear[:5]))
    assert not green(panel(*clear)) and panel(*clear).any()  # ended
    assert not green(panel(*clear[:5], "tick", "tick", "tick"))  # signal gone
    assert yellow(panel(*adp[:5])) and not green(panel(*adp[:5]))
