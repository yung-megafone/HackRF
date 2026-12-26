import subprocess
import sys
from pathlib import Path

import numpy as np
import pytest
from scipy.io import wavfile

from labiq import dmr, dsp, formats, gen, p25, txguard

IQ_DIR = Path(__file__).resolve().parent.parent
RATE = 96_000


def cli(*args):
    return subprocess.run([sys.executable, "-m", "labiq", *map(str, args)],
                          cwd=IQ_DIR, capture_output=True, text=True)


def slice_bits(iq, rate, outer_hz, taps=None):
    """Independent-ish receiver: discriminate, filter, find timing, slice."""
    freq = dsp.fm_demodulate(iq, rate)
    if taps is not None:
        freq = np.convolve(freq, taps, "same")
    sps = rate // 4800
    levels = np.array([-3, -1, 1, 3]) * outer_hz / 3
    best = None
    for phase in range(sps):
        s = freq[phase::sps][20:-20]
        nearest = levels[np.argmin(np.abs(s[:, None] - levels), axis=1)]
        err = np.sqrt(np.mean((s - nearest) ** 2)) / (outer_hz / 3)
        if best is None or err < best[0]:
            best = err, nearest
    err, nearest = best
    dibits = {3: "01", 1: "00", -1: "10", -3: "11"}
    return err, "".join(dibits[round(v / outer_hz * 3)] for v in nearest)


def bits(value, width):
    return format(value, f"0{width}b")


@pytest.mark.parametrize("fmt,tolerance", [("cf32", 0), ("c16", 1 / 32767), ("c8", 1 / 127)])
def test_format_round_trip(tmp_path, fmt, tolerance):
    iq = gen.fm(0.1, RATE) * 0.7
    formats.write_iq(tmp_path / f"x.{fmt}", iq)
    back = formats.read_iq(tmp_path / f"x.{fmt}")
    assert len(back) == len(iq) and np.max(np.abs(back - iq)) <= tolerance


def test_c16_byte_layout(tmp_path):
    formats.write_iq(tmp_path / "x.C16", [1 - 1j, 0.5j])
    assert (tmp_path / "x.C16").read_bytes() == bytes.fromhex("ff7f 0180 0000 0040")


def test_clipping_is_an_error_not_a_wrap(tmp_path):
    with pytest.raises(ValueError):
        formats.write_iq(tmp_path / "x.c8", [1.2 + 0j])


def test_dmr_symbols_sync_and_width():
    iq = gen.dmr_idle(1, RATE, colour_code=7)
    rrc = dsp.root_raised_cosine(RATE, 4800, 0.2)
    err, got = slice_bits(iq, RATE, dmr.OUTER_DEVIATION_HZ, rrc / np.sqrt(RATE // 4800))
    assert err < 0.1
    assert "".join(map(str, dmr.idle_burst(7))) in got
    assert got.count(bits(dmr.BS_DATA_SYNC, 48)) >= 30
    assert dsp.occupied_bandwidth(iq, RATE) < 12_500


def test_p25_sync_nac_and_width():
    iq = gen.p25_tdu(1, RATE, nac=0x293)
    # The P25 receive filter is an integrate-and-dump over one symbol.
    sps = RATE // 4800
    err, got = slice_bits(iq, RATE, p25.OUTER_DEVIATION_HZ, np.ones(sps) / sps)
    assert err < 0.15
    assert got.count(bits(p25.FRAME_SYNC, 48) + bits(0x293, 12)) >= 50
    assert dsp.occupied_bandwidth(iq, RATE) < 12_500


def test_am_depth():
    envelope = np.abs(gen.am(1, RATE, depth=0.8))
    assert (envelope.max() - envelope.min()) / (envelope.max() + envelope.min()) == pytest.approx(0.8, abs=1e-3)


@pytest.mark.parametrize("hz,ok", [(146.52e6, True), (440.5e6, True), (147.999e6, False),
                                   (27.185e6, False), (155e6, False), (462.5625e6, False), (851e6, False)])
def test_band_guard(hz, ok):
    if ok:
        txguard.band_for(hz, 12_500)
    else:
        with pytest.raises(ValueError):
            txguard.band_for(hz, 12_500)


def test_prep_from_raw_iq(tmp_path):
    formats.write_iq(tmp_path / "in.cf32", gen.dmr_idle(1, 48_000) * 0.1)
    r = cli("prep", tmp_path / "in.cf32", "--rate", 48_000, "--freq", 440.5e6, "--out", tmp_path / "out", "--host")
    assert r.returncode == 0, r.stderr
    assert formats.read_mayhem_metadata(tmp_path / "out.C16") == (440_500_000, 96_000)
    iq = formats.read_iq(tmp_path / "out.C16")
    assert np.max(np.abs(iq)) == pytest.approx(0.7, abs=1e-3)
    host = formats.read_iq(tmp_path / "out.c8")
    assert len(host) / 2_000_000 == pytest.approx(len(iq) / 96_000, abs=1e-3)


def test_prep_from_discriminator_wav(tmp_path):
    tone = 0.5 * np.sin(2 * np.pi * 1000 * np.arange(48_000) / 48_000)
    wavfile.write(tmp_path / "in.wav", 48_000, (tone * 32767).astype("<i2"))
    r = cli("prep", tmp_path / "in.wav", "--fm-deviation", 5000, "--freq", 146.52e6, "--out", tmp_path / "out")
    assert r.returncode == 0, r.stderr
    freq = dsp.fm_demodulate(formats.read_iq(tmp_path / "out.C16"), 96_000)[2000:-2000]
    assert np.max(freq) == pytest.approx(2500, rel=0.03)


def test_prep_refuses_out_of_band_and_too_wide(tmp_path):
    formats.write_iq(tmp_path / "in.cf32", gen.fm(0.5, 480_000, deviation_hz=75_000))
    base = ("prep", tmp_path / "in.cf32", "--rate", 480_000, "--out", tmp_path / "out")
    assert "too wide" in cli(*base, "--freq", 440.5e6).stderr
    assert "refusing" in cli(*base, "--freq", 99.5e6, "--tx-rate", 480_000).stderr
    assert not (tmp_path / "out.C16").exists()


def test_gnuradio_receiver_recovers_the_tone(tmp_path):
    pytest.importorskip("gnuradio")
    assert cli("gen", "fm", "--freq", 146.52e6, "--out", tmp_path / "t").returncode == 0
    subprocess.run([sys.executable, IQ_DIR / "flowgraphs/rx_nfm.py", "--file", tmp_path / "t.C16",
                    "--out", tmp_path / "t.wav"], check=True)
    rate, audio = wavfile.read(tmp_path / "t.wav")
    spectrum = np.abs(np.fft.rfft(audio[4800:4800 + rate] * np.hanning(rate)))
    assert np.argmax(spectrum) == 1000
    skirt = np.r_[spectrum[:990], spectrum[1010:]]
    assert 20 * np.log10(spectrum.max() / skirt.max()) > 40
    # 2.5 kHz of deviation is half scale
    assert np.max(np.abs(audio[4800:-4800])) == pytest.approx(16384, rel=0.05)
