/*
 * What the P25 and DMR symbol receivers give their decoders.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __DV_PROTOCOL_H__
#define __DV_PROTOCOL_H__

#include <cstdint>

namespace dv {

enum Kind : uint8_t {
    DMR_BURST = 0,  // 144 dibits: the 12 before the burst (the CACH, from a base station), then the burst's 132
    P25_DIBITS = 1, // the next `count` dibits of a P25 stream
    P25_START = 2,  // the same, but the first after a gap: forget any frame in progress
};

struct Frame {
    uint8_t kind;
    uint8_t track;     // DMR: which of two interleaved burst trains
    uint8_t burst;     // DMR: 0 has a sync, 1 - 5 are the voice bursts B - F after it
    uint8_t quality;   // how well the sync matched, percent
    int16_t offset_hz; // carrier offset seen by the discriminator
    int16_t outer_hz;  // deviation of the outer symbols
    uint8_t count;     // dibits in data
    uint8_t data[36];  // first dibit in the high bits of the first byte
};

}  // namespace dv

#endif
