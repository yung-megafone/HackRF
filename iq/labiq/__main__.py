"""Command line: python -m labiq {gen,prep,info} ..."""
import argparse
import sys
from pathlib import Path

import numpy as np
from scipy.io import wavfile

from . import dsp, formats, gen, txguard

HOST_RATE = 2_000_000  # the lowest rate HackRF officially supports over USB
PEAK = 0.7             # headroom for the interpolation filters


def load(args):
    """Return (iq, rate) for any input SABLE is likely to produce."""
    if args.input.suffix.lower() == ".wav":
        rate, data = wavfile.read(args.input)
        if data.dtype.kind == "i":
            data = data / float(np.iinfo(data.dtype).max)
        elif data.dtype.kind != "f":
            sys.exit("WAV must be 16/32-bit signed or float")
        if data.ndim == 2 and data.shape[1] == 2:
            return (data[:, 0] + 1j * data[:, 1]).astype(np.complex64), rate
        if not args.fm_deviation:
            sys.exit("mono WAV is audio or discriminator output: give --fm-deviation, "
                     "the deviation in Hz that full scale stands for")
        return dsp.fm_modulate(data * args.fm_deviation, rate), rate
    if not args.rate:
        sys.exit("--rate is required for raw I/Q")
    return formats.read_iq(args.input, args.format), args.rate


def write_tx(iq, rate, args):
    if not len(iq) or not np.max(np.abs(iq)):
        sys.exit("input is empty or silent")
    if args.tx_rate < rate:
        width = dsp.occupied_bandwidth(iq, rate, 0.999)
        if width > 0.8 * args.tx_rate:
            sys.exit(f"signal is {width / 1e3:.0f} kHz wide, too wide for --tx-rate {args.tx_rate}")
    iq = dsp.resample(iq, rate, args.tx_rate)
    iq = iq * (PEAK / np.max(np.abs(iq)))
    width = dsp.occupied_bandwidth(iq, args.tx_rate)
    try:
        band = txguard.band_for(args.freq, width)
    except ValueError as e:
        sys.exit(str(e))

    args.out.parent.mkdir(parents=True, exist_ok=True)
    mayhem = args.out.with_suffix(".C16")
    formats.write_iq(mayhem, iq)
    formats.write_mayhem_metadata(mayhem, args.freq, args.tx_rate)
    print(f"{mayhem}  {len(iq) / args.tx_rate:.2f} s  {args.tx_rate} S/s  "
          f"{width / 1e3:.1f} kHz occupied  {args.freq / 1e6:.4f} MHz ({band})")
    if args.host:
        host = args.out.with_suffix(".c8")
        formats.write_iq(host, dsp.resample(iq, args.tx_rate, HOST_RATE))
        print(f"{host}  for hackrf_transfer -s {HOST_RATE} -b 1750000")


def cmd_gen(args):
    rate = args.tx_rate if args.tx_rate % 4800 == 0 else 96_000
    make = {
        "am": lambda: gen.am(args.seconds, rate),
        "fm": lambda: gen.fm(args.seconds, rate),
        "dmr": lambda: gen.dmr_idle(args.seconds, rate, args.colour_code),
        "p25": lambda: gen.p25_tdu(args.seconds, rate, args.nac),
    }
    write_tx(make[args.mode](), rate, args)


def cmd_prep(args):
    write_tx(*load(args), args)


def cmd_info(args):
    if args.rate:
        iq, rate, center = formats.read_iq(args.input, args.format), args.rate, None
    else:
        center, rate = formats.read_mayhem_metadata(args.input)
        iq = formats.read_iq(args.input, args.format)
    level = 20 * np.log10(np.sqrt(np.mean(np.abs(iq) ** 2)) + 1e-12)
    print(f"samples    {len(iq)} ({len(iq) / rate:.2f} s at {rate} S/s)")
    if center:
        print(f"center     {center / 1e6:.6f} MHz")
    print(f"peak       {np.max(np.abs(iq)):.3f} of full scale")
    print(f"rms        {level:.1f} dBFS")
    print(f"occupied   {dsp.occupied_bandwidth(iq, rate) / 1e3:.1f} kHz (99%)")


def tx_options(p):
    p.add_argument("--freq", type=float, required=True, help="center frequency in Hz")
    p.add_argument("--out", type=Path, required=True, help="output path without extension")
    p.add_argument("--tx-rate", type=int, default=96_000, help="Mayhem file rate (default 96000)")
    p.add_argument("--host", action="store_true", help="also write 2 MS/s .c8 for hackrf_transfer")


def main():
    ap = argparse.ArgumentParser(prog="labiq", description=__doc__)
    sub = ap.add_subparsers(required=True)

    p = sub.add_parser("gen", help="write a built-in reference signal")
    p.add_argument("mode", choices=("am", "fm", "dmr", "p25"))
    p.add_argument("--seconds", type=float, default=3)
    p.add_argument("--colour-code", type=int, default=1)
    p.add_argument("--nac", type=lambda s: int(s, 0), default=0x293)
    tx_options(p)
    p.set_defaults(run=cmd_gen)

    p = sub.add_parser("prep", help="convert SABLE output (raw I/Q or WAV) for HackRF")
    p.add_argument("input", type=Path)
    p.add_argument("--rate", type=int, help="input rate, for raw I/Q")
    p.add_argument("--format", help="cf32, c16 or c8 (default: from the extension)")
    p.add_argument("--fm-deviation", type=float, help="mono WAV: Hz of deviation at full scale")
    tx_options(p)
    p.set_defaults(run=cmd_prep)

    p = sub.add_parser("info", help="describe a sample file")
    p.add_argument("input", type=Path)
    p.add_argument("--rate", type=int)
    p.add_argument("--format")
    p.set_defaults(run=cmd_info)

    args = ap.parse_args()
    args.run(args)


if __name__ == "__main__":
    main()
