/*
 * The signal of a P25 Phase 2 base station as dibits, for the PC tests. Made apart from the receiver: with its own encoders, and
 * tables in the form they were published.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef P25P2_CALL_H
#define P25P2_CALL_H

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <vector>

#include "ambe_codec.hpp"

// Check symbols of Reed-Solomon (63,35) over GF(64), by long division: word is the data, 28 symbols are added to it.
static void add_checks(std::vector<uint8_t>& word) {
    const auto times = [](int a, int b) {
        int v = 0;
        for (; b; b >>= 1, a = a & 32 ? (a << 1 ^ 0x43) : a << 1)
            if (b & 1) v ^= a;
        return v;
    };
    std::vector<int> generator{1};
    for (int i = 0, root = 1; i < 28; i++) {
        root = times(root, 2);
        generator.push_back(0);
        for (size_t k = generator.size() - 1; k > 0; k--) generator[k] ^= times(generator[k - 1], root);
    }
    std::vector<uint8_t> rest = word;
    rest.resize(word.size() + 28);
    for (size_t i = 0; i < word.size(); i++) {
        const int first = rest[i];
        for (int k = 0; k <= 28; k++) rest[i + k] ^= times(generator[k], first);
    }
    word.insert(word.end(), rest.end() - 28, rest.end());
}

struct P25P2Call {
    int channel, first;  // the first of its slots, counted without those that never have voice
    uint16_t group;
    uint32_t source;
    bool encrypted;
    int late;            // voice slots between the last start message and the first voice
    const std::vector<uint8_t>* speech;  // AMBE frames
    bool ends{true};
    // For each superframe of 360 ms: its sync, 12 bytes, and the 126 of its key stream. Made elsewhere.
    const std::vector<uint8_t>* crypt{nullptr};

    int voice_start() const { return first + 2 + late; }
    int voice_end() const { return voice_start() + speech->size() / (18 * 9) * 5; }
    std::array<uint8_t, 12> sync(const int superframe) const {  // algorithm, key, message indicator
        if (!encrypted) return {0x80};
        std::array<uint8_t, 12> s{};
        if (crypt) {
            std::copy_n(&crypt->at(superframe * 138), 12, s.begin());
            return s;
        }
        return {0x84, 0x12, 0x34, 1, 2, 3, 4, 5, 6, 7, 8, 9};
    }
};

struct P25P2Slot {
    std::array<uint8_t, 180> d{};
    // Dibits from a place on, past the four that name the type of the slot.
    void put(int at, const std::vector<uint8_t>& dibits) {
        for (const uint8_t x : dibits) {
            while (at == 20 || at == 57 || at == 142 || at == 179) at++;
            d.at(at++) = x;
        }
    }
    static std::vector<uint8_t> dibits(const std::vector<uint8_t>& symbols) {
        std::vector<uint8_t> v;
        for (const uint8_t s : symbols) v.insert(v.end(), {uint8_t(s >> 4), uint8_t(s >> 2 & 3), uint8_t(s & 3)});
        return v;
    }
    void type(const int type) {
        static constexpr uint8_t rows[4] = {0b00010111, 0b00101110, 0b01001011, 0b10001101};
        int v = 0;
        for (int i = 0; i < 4; i++)
            if (type >> i & 1) v ^= rows[i];
        d[20] = v >> 6, d[57] = v >> 4 & 3, d[142] = v >> 2 & 3, d[179] = v & 3;
    }
    // A signalling message in 26 or 30 symbols with its checksum.
    void signal(const bool fast, std::vector<uint8_t> bytes) {
        bytes.resize(fast ? 18 : 21);
        std::vector<int> bits;
        for (const uint8_t b : bytes)
            for (int i = 7; i >= 0; i--) bits.push_back(b >> i & 1);
        const size_t length = bits.size();
        std::vector<int> rest = bits;
        rest.resize(length + 12);
        static constexpr int poly[13] = {1, 1, 0, 0, 0, 1, 0, 0, 1, 0, 1, 1, 1};
        for (size_t i = 0; i < length; i++)
            if (rest[i])
                for (int k = 0; k < 13; k++) rest[i + k] ^= poly[k];
        for (int i = 0; i < 12; i++) bits.push_back(!rest[length + i]);
        std::vector<uint8_t> word;
        for (size_t i = 0; i < bits.size(); i += 6) {
            int s = 0;
            for (int k = 0; k < 6; k++) s = s << 1 | bits[i + k];
            word.push_back(s);
        }
        add_checks(word);
        auto v = dibits(word);
        if (fast) {
            put(21, {v.begin(), v.begin() + 67});
            put(110, {v.begin() + 67, v.begin() + 135});
        } else {
            put(21, {v.begin(), v.begin() + 156});
        }
        type(fast ? 9 : 3);
    }
};

// 4320 bits by which a superframe is scrambled: TIA-102.BBAC figure 7.1.
static std::vector<uint8_t> p25p2_scrambler(uint64_t v) {
    std::vector<uint8_t> dibits;
    for (int i = 0; i < 4320; i++) {
        const int bit = v >> 43 & 1;
        if (i % 2) dibits.back() = dibits.back() << 1 | bit;
        else dibits.push_back(bit);
        v = (v << 1 | ((v >> 33 ^ v >> 19 ^ v >> 14 ^ v >> 8 ^ v >> 3 ^ v >> 43) & 1)) & 0xFFFFFFFFFFF;
    }
    return dibits;
}

static std::vector<uint8_t> p25p2_base(const std::vector<P25P2Call>& calls, const uint64_t seed) {
    int last = 0;
    for (const auto& c : calls) last = std::max(last, c.voice_end() + 4);
    const auto scrambler = p25p2_scrambler(seed);
    std::vector<uint8_t> out;
    for (int n = 0; n < (last + 4) / 5 * 12; n++) {
        const int slot = n % 12, channel = slot < 10 ? slot % 2 : 11 - slot;
        const int count = n / 12 * 5 + slot / 2;  // voice slots of this channel until now
        P25P2Slot s;
        const P25P2Call* call = nullptr;
        for (const auto& c : calls)
            if (c.channel == channel && count >= c.first && count < c.voice_end() + 2) call = &c;
        if (slot >= 10) {
            if (call && count >= call->voice_start() && count < call->voice_end())
                s.signal(false, {4 << 5, 0x01, uint8_t(call->encrypted ? 0x40 : 0), uint8_t(call->group >> 8), uint8_t(call->group),
                                 uint8_t(call->source >> 16), uint8_t(call->source >> 8), uint8_t(call->source)});
            else
                s.signal(false, {3 << 5});
        } else if (!call) {
            s.signal(true, {3 << 5});
        } else if (count < call->voice_start() || count >= call->voice_end()) {
            const bool start = count < call->voice_start();
            std::vector<uint8_t> m(18);
            m[0] = (start ? 1 : call->ends ? 2 : 3) << 5 | (start ? (call->voice_start() - count - 1) << 2 : 0);
            const auto sync = call->sync(0);
            if (start) {
                for (int i = 0; i < 9; i++) m[1 + i] = sync[3 + i];
                for (int i = 0; i < 3; i++) m[10 + i] = sync[i];
            }
            m[13] = call->source >> 16, m[14] = call->source >> 8, m[15] = call->source;
            m[16] = call->group >> 8, m[17] = call->group;
            if (start || call->ends) s.signal(true, m);
            else s.signal(true, {3 << 5});
        } else {
            const int at = count - call->voice_start(), part = at % 5, frames = part == 4 ? 2 : 4;
            static constexpr int place[4] = {21, 58, 106, 143};
            for (int f = 0; f < frames; f++) {
                std::array<uint8_t, 9> from;
                std::copy_n(&call->speech->at((at / 5 * 18 + part * 4 + f) * 9), 9, from.begin());
                if (call->encrypted && call->crypt) {
                    const uint8_t* const key = &call->crypt->at(at / 5 * 138 + 12 + (part * 4 + f) * 7);
                    uint8_t bits[49];
                    dv::AmbeFrame::unpack(from.data(), bits);
                    for (int i = 0; i < 49; i++) bits[i] ^= key[i / 8] >> (7 - i % 8) & 1;
                    dv::AmbeFrame::pack(bits, from.data());
                }
                std::vector<uint8_t> v;
                for (int i = 0; i < 36; i++) v.push_back((from[i / 4] >> (6 - 2 * (i % 4)) & 3) ^ (call->encrypted && !call->crypt ? (i * 7 + at) >> 2 & 3 : 0));
                s.put(place[f], v);
            }
            const auto sync = call->sync(at / 5 + 1);  // of the next one
            std::vector<uint8_t> word;
            for (int i = 0; i < 16; i++) {
                int v = 0;
                for (int k = 6 * i; k < 6 * i + 6; k++) v = v << 1 | (sync[k / 8] >> (7 - k % 8) & 1);
                word.push_back(v);
            }
            if (part < 4) {
                s.put(94, P25P2Slot::dibits({word.begin() + 4 * part, word.begin() + 4 * part + 4}));
            } else {
                add_checks(word);
                s.put(94, P25P2Slot::dibits({word.begin() + 16, word.end()}));
            }
            s.type(part == 4 ? 6 : 0);
        }
        for (int i = 21; i < 179; i++)
            if (i != 57 && i != 142) s.d[i] ^= scrambler[slot * 180 + i - 10];
        uint64_t head = 0x575D57F7FF;
        if (slot % 4 < 2) {
            static constexpr uint64_t rows[7] = {0x00343D8597, 0x0058CBAA4E, 0x009DA3A171, 0x09048D9B72, 0x020807F7FF, 0x0C00DED18E, 0x100F4B1758};
            head = 0x184229D461;
            const int value = (slot % 4) << 5 | (slot / 4) << 3 | (n / 12 % 4);
            for (int i = 0; i < 7; i++)
                if (value >> i & 1) head ^= rows[i];
        }
        for (int i = 0; i < 20; i++) s.d[i] = head >> (38 - 2 * i) & 3;
        out.insert(out.end(), s.d.begin(), s.d.end());
    }
    return out;
}

#endif
