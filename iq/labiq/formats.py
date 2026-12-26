"""Sample files. Everything in memory is complex64 with full scale = 1.0.

  cf32  complex float32            GNU Radio, SoapySDR
  c16   interleaved int16 LE       Mayhem .C16
  c8    interleaved int8           Mayhem .C8, hackrf_transfer
"""
from pathlib import Path

import numpy as np

_INT = {"c16": (np.dtype("<i2"), 32767.0), "c8": (np.dtype("i1"), 127.0)}
ALIASES = {"cs16": "c16", "cs8": "c8", "cfile": "cf32", "fc32": "cf32", "iq": "cf32"}


def format_of(path, override=None):
    name = (override or Path(path).suffix.lstrip(".")).lower()
    name = ALIASES.get(name, name)
    if name != "cf32" and name not in _INT:
        raise ValueError(f"unknown sample format {name!r}: use cf32, c16 or c8")
    return name


def read_iq(path, fmt=None):
    fmt = format_of(path, fmt)
    if fmt == "cf32":
        return np.fromfile(path, dtype="<c8")
    dtype, scale = _INT[fmt]
    raw = np.fromfile(path, dtype=dtype).astype(np.float32) / scale
    if raw.size % 2:
        raise ValueError(f"{path}: odd number of values, not interleaved I/Q")
    return raw.view(np.complex64)


def write_iq(path, iq, fmt=None):
    fmt = format_of(path, fmt)
    iq = np.asarray(iq, dtype=np.complex64)
    if fmt == "cf32":
        iq.astype("<c8").tofile(path)
        return
    dtype, scale = _INT[fmt]
    flat = iq.view(np.float32)
    if flat.size and np.max(np.abs(flat)) > 1.0:
        raise ValueError("samples exceed full scale; reduce the level first")
    np.round(flat * scale).astype(dtype).tofile(path)


def write_mayhem_metadata(capture_path, center_hz, sample_rate):
    """Write the .TXT that Replay reads. Without it Replay falls back to the
    last TX frequency and 500 kS/s, so it is never optional here."""
    path = Path(capture_path).with_suffix(".TXT")
    path.write_text(f"center_frequency={int(center_hz)}\nsample_rate={int(sample_rate)}\n")
    return path


def read_mayhem_metadata(capture_path):
    path = Path(capture_path).with_suffix(".TXT")
    pairs = (line.split("=", 1) for line in path.read_text().splitlines() if "=" in line)
    meta = {k.strip(): v.strip() for k, v in pairs}
    return int(meta["center_frequency"]), int(meta["sample_rate"])
