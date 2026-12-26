"""Transmit rules applied when a TX file is written.

US amateur allocations (47 CFR 97.301, Technician and up, above 28 MHz). This is
a guard against typos, not legal advice: sub-band, mode, power, station
identification and band-plan rules still apply, and amateur transmissions may
not be encrypted. FRS, GMRS, CB, public safety, business and broadcast channels
need certified equipment or their own licence, so they are not listed.
"""
AMATEUR_BANDS = (
    ("10 m", 28_000_000, 29_700_000),
    ("6 m", 50_000_000, 54_000_000),
    ("2 m", 144_000_000, 148_000_000),
    ("1.25 m", 222_000_000, 225_000_000),
    ("70 cm", 420_000_000, 450_000_000),
    ("33 cm", 902_000_000, 928_000_000),
    ("23 cm", 1_240_000_000, 1_300_000_000),
)


def band_for(center_hz, occupied_hz):
    """Name of the band holding the whole signal, or raise ValueError."""
    lo, hi = center_hz - occupied_hz / 2, center_hz + occupied_hz / 2
    for name, start, stop in AMATEUR_BANDS:
        if start <= lo and hi <= stop:
            return name
    raise ValueError(
        f"{center_hz / 1e6:.4f} MHz ({occupied_hz / 1e3:.1f} kHz wide) is not inside a listed "
        "amateur band; refusing to write a TX file")
