/*
 * What the AMBE+2 3600x2450 decoder and encoder share: the frame of 72 bits, and the quantizer. This is the codec of
 * DMR, NXDN at half rate and P25 Phase 2.
 * No Mayhem headers, so the PC tests run exactly this code.
 *
 * The quantizer and the order of the bits are as in mbelib (ISC licence: see ambe_tables.inc).
 *
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __AMBE_CODEC_H__
#define __AMBE_CODEC_H__

#include <stdint.h>

#include "golay.hpp"

namespace dv {

/* 49 bits become 72: Golay(24,12) for the first 12, Golay(23,12) under a mask made from those for the next 12, the other
 * 25 as they are. Sent in turns from four rows of 18. */
struct AmbeFrame {
    static constexpr int kBytes = 9, kBits = 49;

    struct Errors {
        uint8_t first{0};  // corrected in the first word; 4: more than it can correct
        uint8_t total{0};
    };

    static int place(const int i) { return (i >> 2) + 36 * (i >> 1 & 1) + 18 * (i & 1); }

    static uint32_t mask(const uint32_t first) {
        uint32_t x = first << 4, v = 0;
        for (int i = 0; i < 23; i++) {
            x = (173 * x + 13849) & 0xFFFF;
            v = v << 1 | x >> 15;
        }
        return v;
    }

    // One bit a byte.
    static Errors unpack(const uint8_t* in, uint8_t* bits) {
        uint32_t word[4]{};  // 18 bits each
        for (int i = 0; i < 72; i++) {
            const int at = place(i);
            word[at / 18] |= (in[i >> 3] >> (7 - (i & 7)) & 1u) << (17 - at % 18);
        }
        const uint32_t a = word[0] << 6 | word[1] >> 12;                      // 24
        const uint32_t b = (word[1] & 0xFFF) << 11 | word[2] >> 7;            // 23
        const uint32_t c = (word[2] & 0x7F) << 18 | word[3];                  // 25
        Errors errors;
        int wrong;
        const uint32_t first = golay23(a >> 1, wrong);
        // The 24th bit makes the number of ones even.
        errors.first = wrong + ((__builtin_popcount(first) + a) & 1);
        const uint32_t second = golay23(b ^ mask(first >> 11), wrong);
        errors.total = errors.first + wrong;
        const auto put = [&](const uint32_t v, const int count) {
            for (int i = count - 1; i >= 0; i--) *bits++ = v >> i & 1;
        };
        put(first >> 11, 12);
        put(second >> 11, 12);
        put(c, 25);
        return errors;
    }

    static void pack(const uint8_t* bits, uint8_t* out) {
        const auto take = [&](const int count) {
            uint32_t v = 0;
            for (int i = 0; i < count; i++) v = v << 1 | *bits++;
            return v;
        };
        const uint32_t first = take(12), a = golay23_encode(first);
        const uint32_t b = golay23_encode(take(12)) ^ mask(first), c = take(25);
        const uint32_t a24 = a << 1 | (__builtin_popcount(a) & 1);
        const uint32_t word[4] = {a24 >> 6, (a24 & 0x3F) << 12 | b >> 11, (b & 0x7FF) << 7 | c >> 18, c & 0x3FFFF};
        for (int i = 0; i < kBytes; i++) out[i] = 0;
        for (int i = 0; i < 72; i++) {
            const int at = place(i);
            out[i >> 3] |= (word[at / 18] >> (17 - at % 18) & 1) << (7 - (i & 7));
        }
    }
};

struct AmbeTables {
#include "ambe_tables.inc"

    static constexpr int kIndices = 9;
    // Bits of b0 ... b8 that come in a row, and where: first all the upper ones, then from bit 35 on the rest.
    static constexpr uint8_t kUpper[kIndices] = {4, 4, 4, 8, 4, 4, 3, 3, 1};
    static constexpr uint8_t kLower[kIndices] = {3, 1, 1, 1, 3, 1, 1, 1, 2};

    // Calls f(index, bit's place) for every bit, each index from its highest bit on.
    template <typename F>
    static void each_bit(F f) {
        int at = 0;
        for (int b = 0; b < kIndices; b++)
            for (int i = 0; i < kUpper[b]; i++) f(b, at++);
        constexpr uint8_t order[kIndices] = {1, 2, 0, 3, 4, 5, 6, 7, 8};
        for (const int b : order)
            for (int i = 0; i < kLower[b]; i++) f(b, at++);
    }

    static int count_of(const int b0) { return 462700 / kPitch[b0]; }

    // How many harmonics each of the 4 blocks has.
    static void blocks(const int count, int* length) {
        for (int i = 0; i < 4; i++) length[i] = i == 3 ? 3 : 2;
        for (int i = 0; i < count - 9; i++) length[kLonger[i >> 4] >> (2 * (i & 15)) & 3]++;
    }

    static const int16_t* hoc(const int block, const int index) {
        switch (block) {
            case 0: return kHoc5[index];
            case 1: return kHoc6[index];
            case 2: return kHoc7[index];
            default: return kHoc8[index];
        }
    }

    // Unvoiced harmonics are sent as if this much louder.
    static float unvoiced(const float turns) { return 0.2046f / __builtin_sqrtf(6.2831853f * turns); }
};

/* The two big tables for the decoder, in as many bits as their numbers need: the radio images have little room.
 * 3 numbers of 14, 13 and 13 bits, or 4 of 12. */
struct AmbePacked {
    uint8_t prba24[512][5], prba58[128][6];

    constexpr AmbePacked()
        : prba24{}, prba58{} {
        for (int i = 0; i < 512; i++) {
            const int16_t* v = AmbeTables::kPrba24[i];
            const uint64_t all = static_cast<uint64_t>(v[0] + 8192) << 26 | static_cast<uint64_t>(v[1] + 4096) << 13 | (v[2] + 4096);
            for (int k = 0; k < 5; k++) prba24[i][k] = all >> (8 * k);
        }
        for (int i = 0; i < 128; i++)
            for (int k = 0; k < 2; k++) {
                const uint32_t pair = (AmbeTables::kPrba58[i][2 * k] + 2048) | (AmbeTables::kPrba58[i][2 * k + 1] + 2048) << 12;
                for (int n = 0; n < 3; n++) prba58[i][3 * k + n] = pair >> (8 * n);
            }
    }
    void read24(const int index, int* v) const {
        const uint8_t* p = prba24[index];
        v[0] = (p[3] >> 2 | p[4] << 6) - 8192;
        v[1] = (p[1] >> 5 | p[2] << 3 | (p[3] & 3) << 11) - 4096;
        v[2] = (p[0] | (p[1] & 31) << 8) - 4096;
    }
    void read58(const int index, int* v) const {
        const uint8_t* p = prba58[index];
        for (int k = 0; k < 2; k++, p += 3) {
            *v++ = (p[0] | (p[1] & 15) << 8) - 2048;
            *v++ = (p[1] >> 4 | p[2] << 4) - 2048;
        }
    }
};
inline constexpr AmbePacked kAmbePacked{};

}  // namespace dv

#endif
