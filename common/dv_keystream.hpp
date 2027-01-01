/*
 * What the app gives its radio image to hear encrypted calls that the user has the key of.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __DV_KEYSTREAM_H__
#define __DV_KEYSTREAM_H__

#include <stdint.h>

namespace dv {

/* In the memory that both cores see. The radio image numbers the superframes (1 - 255, "serial") and sends the
 * encryption sync of the next one before that begins. The app answers with the bits to XOR with, then the number
 * as the tag. It has no key: no tag, no sound. */
struct KeyStream {
    static constexpr int kP25 = 252;  // bytes of a superframe: 18 x 11, and 2 unused ones after the 8th and 17th
    static constexpr int kDmr = 126;  // 18 x 7, of which 49 bits are used. P25 Phase 2 has as many, in the places of Phase 1
    static constexpr int kSeed = 498;  // where the trunking apps put the 6 bytes that Phase 2's scrambler starts from

    volatile uint8_t choice;  // the slot or channel width to hear
    volatile uint8_t tag[4];  // P25: by serial % 2; DMR: the same + 2 for slot 2
    uint8_t bytes[504];
};
static_assert(sizeof(KeyStream) <= 512);

static inline uint8_t next_serial(const uint8_t n) { return n == 255 ? 1 : n + 1; }

}  // namespace dv

#endif
