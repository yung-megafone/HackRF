/*
 * Golay code of the voice frames and of P25's headers.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __GOLAY_H__
#define __GOLAY_H__

#include <stdint.h>

namespace dv {

inline uint32_t golay23_remainder(uint32_t x) {
    for (int i = 22; i >= 11; i--)
        if (x >> i & 1) x ^= 0xC75u << (i - 11);
    return x;
}
inline uint32_t golay23_encode(const uint32_t data) { return data << 11 | golay23_remainder(data << 11); }

/* Golay(23,12), generator x^11 + x^10 + x^6 + x^5 + x^4 + x^2 + 1. Every word is within 3 bits of exactly one
 * codeword; `wrong` is how many. Returns the codeword. */
inline uint32_t golay23(const uint32_t word, int& wrong) {
    /* The code is cyclic: turned the right way, 3 errors or fewer are all in the 11 check bits, or all but one are,
     * with that one at either of two places in the middle. */
    static constexpr uint32_t kTry[3] = {0, 1u << 16, 1u << 17};
    const auto turn = [](const uint32_t x, const int by) { return (x << by | x >> (23 - by)) & 0x7FFFFF; };
    for (int by = 0; by < 23; by++) {
        const uint32_t turned = turn(word, by);
        for (const uint32_t flip : kTry) {
            const uint32_t check = golay23_remainder(turned ^ flip);
            const int count = __builtin_popcount(check) + (flip != 0);
            if (count > 3) continue;
            wrong = count;
            return turn(turned ^ flip ^ check, (23 - by) % 23);
        }
    }
    wrong = 4;  // cannot happen
    return word;
}

}  // namespace dv

#endif
