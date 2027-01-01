/*
 * M17 transmissions as dibits, for the PC tests. Shares nothing with the receiver.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef M17_CALL_H
#define M17_CALL_H

#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace m17 {

using Bits = std::vector<uint8_t>;  // one bit each
using Bytes = std::vector<uint8_t>;

inline void append(Bits& to, const uint32_t value, const int bits) {
    for (int i = bits - 1; i >= 0; i--) to.push_back(value >> i & 1);
}
inline Bits unpack(const Bytes& bytes) {
    Bits b;
    for (const uint8_t x : bytes) append(b, x, 8);
    return b;
}

// Address of a callsign: base 40, the first character counting least
inline Bytes address(const std::string& call) {
    static const std::string alphabet = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-/.";
    uint64_t v = 0;
    if (call == "@ALL") {
        v = 0xFFFFFFFFFFFF;
    } else {
        const bool hash = call[0] == '#';
        for (size_t i = call.size(); i-- > size_t(hash);) v = v * 40 + alphabet.find(call[i]);
        if (hash) v += 262144000000000;  // 40^9
    }
    Bytes out;
    for (int i = 40; i >= 0; i -= 8) out.push_back(v >> i);
    return out;
}

inline Bits convolve(Bits data, const std::string& pattern) {
    append(data, 0, 4);
    Bits out;
    int d[5] = {};
    size_t n = 0;
    for (const int b : data) {
        for (int i = 4; i > 0; i--) d[i] = d[i - 1];
        d[0] = b;
        for (const int code : {d[0] ^ d[3] ^ d[4], d[0] ^ d[1] ^ d[2] ^ d[4]})
            if (pattern[n++ % pattern.size()] == '1') out.push_back(code);
    }
    return out;
}

inline Bits golay(const uint32_t data) {
    uint32_t r = data << 11;  // cyclic (23, 12) code, generator x^11 + x^10 + x^6 + x^5 + x^4 + x^2 + 1
    for (int i = 22; i >= 11; i--)
        if (r >> i & 1) r ^= 0xC75 << (i - 11);
    const uint32_t word = data << 11 | r;
    Bits out;
    append(out, word, 23);
    append(out, __builtin_parity(word), 1);
    return out;
}

struct Transmitter {
    Bytes& out;  // dibits

    void word(const uint16_t sync) {
        for (int i = 14; i >= 0; i -= 2) out.push_back(sync >> i & 3);
    }
    void frame(const uint16_t sync, const Bits& coded) {
        static const uint8_t random[46] = {
            0xD6, 0xB5, 0xE2, 0x30, 0x82, 0xFF, 0x84, 0x62, 0xBA, 0x4E, 0x96, 0x90, 0xD8, 0x98, 0xDD, 0x5D,
            0x0C, 0xC8, 0x52, 0x43, 0x91, 0x1D, 0xF8, 0x6E, 0x68, 0x2F, 0x35, 0xDA, 0x14, 0xEA, 0xCD, 0x76,
            0x19, 0x8D, 0xD5, 0x80, 0xD1, 0x33, 0x87, 0x13, 0x57, 0x18, 0x2D, 0x29, 0x78, 0xC3};
        Bits sent(368);
        for (int i = 0; i < 368; i++) sent[(45 * i + 92 * i * i) % 368] = coded.at(i);
        for (int i = 0; i < 368; i++) sent[i] ^= random[i / 8] >> (7 - i % 8) & 1;
        word(sync);
        for (int i = 0; i < 368; i += 2) out.push_back(sent[i] << 1 | sent[i + 1]);
    }
};

struct Call {
    std::string to, from;
    int type;
    std::vector<Bytes> meta;  // 14 bytes each, sent in turn
    bool header{true}, end{true};
    int first{0};             // the frame that the transmission is joined at

    Bytes setup(const size_t round) const {
        Bytes b = address(to);
        for (const uint8_t x : address(from)) b.push_back(x);
        b.push_back(type >> 8), b.push_back(type);
        Bytes m = meta.empty() ? Bytes() : meta[round % meta.size()];
        m.resize(14);
        b.insert(b.end(), m.begin(), m.end());
        uint32_t crc = 0xFFFF;
        for (const int bit : unpack(b)) {
            const bool feedback = (crc >> 15 & 1) != uint32_t(bit);
            crc = crc << 1 & 0xFFFF;
            if (feedback) crc ^= 0x5935;
        }
        b.push_back(crc >> 8), b.push_back(crc);
        return b;
    }
    void preamble(Transmitter tx) const {
        for (int i = 0; i < 96; i++) tx.out.push_back(1), tx.out.push_back(3);
    }
    void link_setup(Transmitter tx) const {
        std::string p1 = "1";
        for (int i = 0; i < 15; i++) p1 += "1011";
        tx.frame(0x55F7, convolve(unpack(setup(0)), p1));
    }
    // 16 bytes a frame
    void stream(Transmitter tx, const Bytes& payload) const {
        if (header) preamble(tx), link_setup(tx);
        const int frames = payload.size() / 16;
        for (int n = first; n < frames; n++) {
            const Bytes s = setup(n / 6);
            Bytes chunk(s.begin() + n % 6 * 5, s.begin() + n % 6 * 5 + 5);
            chunk.push_back(n % 6 << 5);
            Bits coded, data;
            const Bits lich = unpack(chunk);
            for (int i = 0; i < 4; i++) {
                uint32_t v = 0;
                for (int k = 0; k < 12; k++) v = v << 1 | lich[12 * i + k];
                const Bits g = golay(v);
                coded.insert(coded.end(), g.begin(), g.end());
            }
            append(data, n | (n == frames - 1 && end ? 0x8000 : 0), 16);
            for (int i = 0; i < 16; i++) append(data, payload[16 * n + i], 8);
            const Bits c = convolve(data, "111111111110");
            coded.insert(coded.end(), c.begin(), c.end());
            tx.frame(0xFF5D, coded);
        }
        if (end)
            for (int i = 0; i < 24; i++) tx.word(0x555D);
    }
    void packet(Transmitter tx, const Bytes& text) const {
        preamble(tx), link_setup(tx);
        for (int n = 0; n * 25 < int(text.size()); n++) {
            Bytes b(text.begin() + n * 25, text.begin() + std::min<size_t>(text.size(), n * 25 + 25));
            b.resize(25);
            Bits data = unpack(b);
            append(data, n, 6);
            tx.frame(0x75FF, convolve(data, "11111110"));
        }
        for (int i = 0; i < 24; i++) tx.word(0x555D);
    }
};

}  // namespace m17

#endif
