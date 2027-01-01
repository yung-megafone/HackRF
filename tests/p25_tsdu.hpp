/*
 * A P25 control channel's data unit, for the tests.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __P25_TSDU_H__
#define __P25_TSDU_H__

#include <array>
#include <cstdint>
#include <vector>

using Tsbk = std::array<uint8_t, 10>;

// BCH(63,16): the 16 bits, then the remainder by the generator polynomial of TIA-102.BAAA.
static uint64_t bch63(const uint16_t data) {
    constexpr uint64_t generator = 06331141367235453;  // x^47 + ...
    const uint64_t word = static_cast<uint64_t>(data) << 47;
    uint64_t rest = word;
    for (int i = 62; i >= 47; i--)
        if (rest >> i & 1) rest ^= generator << (i - 47);
    return word | rest;
}

// As dibits, three messages at most.
static std::vector<uint8_t> tsdu(const uint16_t nac, const std::vector<Tsbk>& messages) {
    std::vector<uint8_t> d;
    const auto put = [&](const uint64_t v, const int dibits) {
        for (int i = dibits - 1; i >= 0; i--) d.push_back(v >> (2 * i) & 3);
    };
    put(0x5575F5FF77FF, 24);  // sync
    put(bch63(nac << 4 | 7) << 1, 32);
    for (size_t n = 0; n < messages.size(); n++) {
        uint8_t b[12];
        for (int i = 0; i < 10; i++) b[i] = messages[n][i];
        if (n + 1 == messages.size()) b[0] |= 0x80;
        uint16_t crc = 0;
        for (int i = 0; i < 80; i++) {
            const int bit = (b[i / 8] >> (7 - i % 8) & 1) ^ crc >> 15;
            crc = crc << 1 ^ (bit ? 0x1021 : 0);
        }
        crc ^= 0xFFFF;
        b[10] = crc >> 8, b[11] = crc;
        // Rate 1/2 trellis, TIA-102.BAAA: constellation point by state and input, and its two dibits.
        static const uint8_t points[4][4] = {{0, 15, 12, 3}, {4, 11, 8, 7}, {13, 2, 1, 14}, {9, 6, 5, 10}};
        static const uint8_t pairs[16] = {2, 10, 7, 15, 14, 6, 11, 3, 13, 5, 8, 0, 1, 9, 4, 12};
        uint8_t coded[98];
        for (int i = 0, state = 0; i < 49; i++) {
            const int in = i < 48 ? b[i / 4] >> (6 - 2 * (i % 4)) & 3 : 0;
            const uint8_t pair = pairs[points[state][in]];
            coded[2 * i] = pair >> 2, coded[2 * i + 1] = pair & 3;
            state = in;
        }
        for (int row = 0; row < 4; row++)
            for (int i = 2 * row; i < 98; i += 8) d.push_back(coded[i]), d.push_back(coded[i + 1]);
    }
    std::vector<uint8_t> out;
    for (const uint8_t x : d) {
        if (out.size() % 36 == 35) out.push_back(2);
        out.push_back(x);
    }
    while (out.size() % 36) out.push_back(out.size() % 36 == 35 ? 2 : 0);
    return out;
}

#endif
