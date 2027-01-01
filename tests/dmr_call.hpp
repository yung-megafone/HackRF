/*
 * DMR transmissions as dibits, for the PC tests.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef DMR_CALL_H
#define DMR_CALL_H

#include <cstdint>
#include <cstdlib>
#include <vector>

#include "dmr_burst.hpp"

static std::vector<uint8_t> out;
static void put_bits(const uint8_t* b, int bits) {
    for (int i = 0; i < bits; i += 2) out.push_back(b[i >> 3] >> (6 - (i & 7)) & 3);
}
static void silence(int symbols) { out.insert(out.end(), symbols, 0xFF); }

/* One slot of a DMR call, burst by burst: header(s), superframes, terminator. */
struct DmrCall {
    uint8_t cc;
    uint32_t to, from;
    uint8_t flco, options;
    bool header, privacy;
    int superframes;
    uint64_t data_sync, voice_sync;
    const std::vector<uint8_t>* speech{nullptr};  // AMBE frames, otherwise noise
    bool privacy_bit{false};
    uint8_t algorithm{0x21}, key_id{5};
    uint32_t mi{0x01020304};
    uint8_t fid{0};
    bool late_entry{false};  // the sync also in the voice frames, algorithm and key in burst F
    bool names_key{true};

    static uint32_t next_mi(uint32_t v, bool rc4) {
        for (int i = 0; i < 32; i++) v = v << 1 | (rc4 ? v >> 31 ^ v >> 3 ^ v >> 1 : v >> 31 ^ v >> 21 ^ v >> 1 ^ v) % 2;
        return v;
    }
    // The last 4 bits of the 18 frames of a superframe, first bit in the high bit: ETSI's way to send the sync again.
    static void spread_mi(uint32_t mi, uint8_t nibble[18]) {
        uint32_t crc = 0;
        for (int i = 31; i >= 0; i--) crc = (crc << 1 & 15) ^ ((crc >> 3 ^ mi >> i) & 1 ? 3 : 0);
        const uint64_t all = uint64_t(mi) << 4 | (crc ^ 15);
        for (int k = 0; k < 3; k++) {
            const uint32_t data = all >> (24 - 12 * k) & 0xFFF;
            // Golay (23,12) by polynomial division, then the parity bit.
            uint32_t r = data << 11;
            for (int i = 22; i >= 11; i--)
                if (r >> i & 1) r ^= 0xC75u << (i - 11);
            uint32_t w = data << 11 | r;
            w = w << 1 | __builtin_parity(w);
            for (int b = 0; b < 6; b++) nibble[b * 3 + k] = w >> (20 - 4 * b) & 15;
        }
    }
    static void name_key(uint8_t algorithm, uint8_t id, uint8_t piece[4]) {
        const uint32_t data = id << 3 | (algorithm & 7);
        uint32_t row = 0;  // Hamming (16,11,4)
        const auto d = [&](int i) { return data >> (10 - i) & 1; };
        const uint32_t check[5] = {d(0) ^ d(1) ^ d(2) ^ d(3) ^ d(5) ^ d(7) ^ d(8), d(1) ^ d(2) ^ d(3) ^ d(4) ^ d(6) ^ d(8) ^ d(9),
                                   d(2) ^ d(3) ^ d(4) ^ d(5) ^ d(7) ^ d(9) ^ d(10), d(0) ^ d(1) ^ d(2) ^ d(4) ^ d(6) ^ d(7) ^ d(10),
                                   d(0) ^ d(2) ^ d(5) ^ d(6) ^ d(8) ^ d(9) ^ d(10)};
        row = data;
        for (int i = 0; i < 5; i++) row = row << 1 | check[i];
        uint32_t v = 0;
        for (int i = 0; i < 16; i++) {
            v |= (row >> (15 - i) & 1) << (31 - 2 * i);
            v |= (row >> (15 - i) & 1) << (31 - (2 * i + 17) % 32);
        }
        for (int i = 0; i < 4; i++) piece[i] = v >> (24 - 8 * i);
    }

    bool burst(int n, dmr::Burst& b) const {
        dmr::Lc lc = dmr::link_control(flco, options, to, from);
        lc[1] = fid;
        const int headers = (header ? 1 : 0) + (privacy ? 1 : 0);
        if (n < headers) {
            if (privacy && n == headers - 1) {
                const auto pi = dmr::with_crc({algorithm, 0x10, key_id, uint8_t(mi >> 24), uint8_t(mi >> 16), uint8_t(mi >> 8), uint8_t(mi), uint8_t(to >> 16), uint8_t(to >> 8), uint8_t(to)}, 0x6969);
                b = dmr::data_burst(pi, cc, 0, data_sync);
            } else {
                b = dmr::data_burst(dmr::with_parity(lc, 0x96), cc, 1, data_sync);
            }
            return true;
        }
        n -= headers;
        if (n < superframes * 6) {
            uint8_t ambe[3][9];
            for (int i = 0; i < 27; i++) ambe[i / 9][i % 9] = speech ? (*speech)[(n * 27 + i) % speech->size()] : uint8_t(rand());
            static const int fragment[6] = {0, 1, 3, 3, 2, 0};
            uint8_t named[4] = {};
            const int k = n % 6;
            if (late_entry) {
                uint32_t next = mi;
                for (int i = 0; i <= n / 6; i++) next = next_mi(next, (algorithm & 7) == 1);
                uint8_t nibble[18];
                spread_mi(next, nibble);
                for (int i = 0; i < 3; i++) {
                    const int v = nibble[k * 3 + i];
                    ambe[i][8] = (ambe[i][8] & 0xEE) | (v >> 3 & 1) | (v >> 2 & 1) << 4;
                    ambe[i][7] = (ambe[i][7] & 0xEE) | (v >> 1 & 1) | (v & 1) << 4;
                }
                if (names_key) name_key(algorithm, key_id, named);
            }
            const uint32_t piece = k == 5 ? named[0] << 24 | named[1] << 16 | named[2] << 8 | named[3] : k ? dmr::pieces(lc)[k - 1] : 0;
            b = dmr::voice_burst(ambe[0], k ? dmr::signalling(cc, privacy_bit, fragment[k], piece) : dmr::sync_bits(voice_sync));
            return true;
        }
        if (n > superframes * 6) return false;
        b = dmr::data_burst(dmr::with_parity(lc, 0x99), cc, 2, data_sync);
        return true;
    }
};

static void put_burst(const dmr::Burst& b) { put_bits(b.data(), 264); }
static void put_cach(const int slot) { put_bits(dmr::cach(slot).data(), 24); }
// What base stations send in a slot that nobody uses: ETSI TS 102 361-1, table D.2
static dmr::Burst idle_burst(const int cc) {
    return dmr::data_burst({0xFF, 0x83, 0xDF, 0x17, 0x32, 0x09, 0x4E, 0xD1, 0xE7, 0xCD, 0x8A, 0x91}, cc, 9, dmr::kBaseData);
}

#endif
