#!/usr/bin/env python3
"""Narrowband FM receiver: I/Q in, 48 kHz WAV out.

The source is the only thing that changes between now and hardware day:

  rx_nfm.py --file capture.C16 --out audio.wav            rate from capture.TXT
  rx_nfm.py --file capture.cf32 --rate 96000 --out audio.wav
  rx_nfm.py --sdr --freq 146.52e6 --seconds 10 --out audio.wav   (HackRF, untested)

--discriminator writes flat, unfiltered audio, which is what DSD-FME expects.
Needs GNU Radio 3.10 (apt install gnuradio python3-soapysdr soapysdr-module-hackrf).
"""
import argparse
import sys
from math import gcd, pi
from pathlib import Path

from gnuradio import analog, blocks, filter as gr_filter, gr
from gnuradio.fft import window

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from labiq import formats  # noqa: E402

AUDIO_RATE = 48_000
SDR_RATE = 2_000_000


class NfmReceiver(gr.top_block):
    def __init__(self, args):
        super().__init__("rx_nfm")
        chain = self.sdr(args) if args.sdr else self.file(args)
        rate = SDR_RATE if args.sdr else args.rate

        if rate != AUDIO_RATE:
            g = gcd(rate, AUDIO_RATE)
            chain.append(gr_filter.rational_resampler_ccf(
                interpolation=AUDIO_RATE // g, decimation=rate // g))
        channel = gr_filter.firdes.low_pass(1, AUDIO_RATE, args.bandwidth / 2, 1500, window.WIN_HAMMING)
        chain.append(gr_filter.fir_filter_ccf(1, channel))
        # Full scale in the WAV is 5 kHz of deviation.
        chain.append(analog.quadrature_demod_cf(AUDIO_RATE / (2 * pi * 5000)))
        if not args.discriminator:
            voice = gr_filter.firdes.band_pass(1, AUDIO_RATE, 300, 3400, 200, window.WIN_HAMMING)
            chain.append(gr_filter.fir_filter_fff(1, voice))
        chain.append(blocks.wavfile_sink(
            str(args.out), 1, AUDIO_RATE, blocks.FORMAT_WAV, blocks.FORMAT_PCM_16))
        self.connect(*chain)

    @staticmethod
    def file(args):
        fmt = formats.format_of(args.file)
        if fmt == "cf32":
            return [blocks.file_source(gr.sizeof_gr_complex, str(args.file))]
        if fmt == "c16":
            return [blocks.file_source(gr.sizeof_short, str(args.file)),
                    blocks.interleaved_short_to_complex(False, False, 32767.0)]
        return [blocks.file_source(gr.sizeof_char, str(args.file)),
                blocks.interleaved_char_to_complex(False, 127.0)]

    @staticmethod
    def sdr(args):
        from gnuradio import soapy
        offset = 250_000  # tune beside the channel to keep it off the DC spike
        source = soapy.source("driver=hackrf", "fc32", 1, "", "", [""], [""])
        source.set_sample_rate(0, SDR_RATE)
        source.set_bandwidth(0, 1_750_000)
        source.set_frequency(0, args.freq - offset)
        source.set_gain(0, "AMP", 0)
        source.set_gain(0, "LNA", args.lna)
        source.set_gain(0, "VGA", args.vga)
        return [source,
                blocks.head(gr.sizeof_gr_complex, int(args.seconds * SDR_RATE)),
                blocks.rotator_cc(-2 * pi * offset / SDR_RATE)]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    src = ap.add_mutually_exclusive_group(required=True)
    src.add_argument("--file", type=Path)
    src.add_argument("--sdr", action="store_true")
    ap.add_argument("--rate", type=int, help="file sample rate (default: from the .TXT)")
    ap.add_argument("--freq", type=float, help="receive frequency in Hz, with --sdr")
    ap.add_argument("--seconds", type=float, default=10, help="with --sdr")
    ap.add_argument("--lna", type=int, default=16)
    ap.add_argument("--vga", type=int, default=20)
    ap.add_argument("--bandwidth", type=float, default=12_500)
    ap.add_argument("--discriminator", action="store_true")
    ap.add_argument("--out", type=Path, required=True)
    args = ap.parse_args()
    if args.sdr and not args.freq:
        ap.error("--sdr needs --freq")
    if args.file and not args.rate:
        _, args.rate = formats.read_mayhem_metadata(args.file)
    NfmReceiver(args).run()


if __name__ == "__main__":
    main()
