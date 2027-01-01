#!/usr/bin/env python3
"""Writes the receive filters.

common/dv_rrc_taps.inc            DMR and NXDN: root raised cosine, alpha 0.2, 10 samples a symbol
common/m17_rrc_taps.inc           M17: the same with alpha 0.5
common/nxdn_channel_taps.hpp      the 6.25 kHz channel at 48 kHz
"""
import sys
from pathlib import Path

import numpy as np
from scipy import signal

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "iq"))
from labiq import dsp  # noqa: E402


if __name__ == "__main__":
    for name, alpha in (("dv", 0.2), ("m17", 0.5)):
        taps = dsp.root_raised_cosine(48_000, 4800, alpha, span=8) / np.sqrt(10)
        half = np.round(taps[len(taps) // 2:] * 2 ** 14).astype(int)
        assert len(half) == 41 and np.sum(np.abs(taps)) * 2 ** 14 * 32768 < 2 ** 31
        lines = [", ".join(map(str, half[i:i + 12])) for i in range(0, 41, 12)]
        (HERE.parent / f"common/{name}_rrc_taps.inc").write_text(",\n".join(lines) + "\n")

    taps = signal.firwin(64, 3200, fs=48_000, window=("kaiser", 4.5))
    taps = np.round(taps / taps.sum() * 65536).astype(int)
    lines = [", ".join(map(str, taps[i:i + 12])) for i in range(0, 64, 12)]
    (HERE.parent / "common/nxdn_channel_taps.hpp").write_text(
        "/* Low-pass for a 6.25 kHz channel at 48 kHz, 1.16 fixed point: made by tests/make_taps.py */\n"
        "#ifndef __NXDN_CHANNEL_TAPS_H__\n#define __NXDN_CHANNEL_TAPS_H__\n\n#include <array>\n#include <cstdint>\n\n"
        "constexpr std::array<int16_t, 64> taps_nxdn_6k25_channel{{\n    " + ",\n    ".join(lines) + "}};\n\n#endif\n")
