/*
 * NXDN transmissions as dibits, for the PC tests. Shares nothing with the receiver.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef NXDN_CALL_H
#define NXDN_CALL_H

#include <algorithm>
#include <cstdint>
#include <vector>

namespace nxdn {

using Bits = std::vector<uint8_t>;  // one bit each

inline void append(Bits& to, const uint32_t value, const int bits) {
    for (int i = bits - 1; i >= 0; i--) to.push_back(value >> i & 1);
}

// Data, check value and tail through the convolutional code; puncture; interleave.
inline Bits channel_code(Bits data, const int crc_bits, const uint32_t poly, const int period, const int gap, const int columns) {
    uint32_t crc = (1u << crc_bits) - 1;
    for (const int b : data) {
        const bool feedback = (crc >> (crc_bits - 1) & 1) != uint32_t(b);
        crc = crc << 1 & ((1u << crc_bits) - 1);
        if (feedback) crc ^= poly;
    }
    append(data, crc, crc_bits);
    append(data, 0, 4);
    Bits sent;
    int d[5] = {}, n = 0;
    for (const int b : data) {
        std::copy_backward(d, d + 4, d + 5);
        d[0] = b;
        for (const int code : {d[0] ^ d[3] ^ d[4], d[0] ^ d[1] ^ d[2] ^ d[4]})
            if (n++ % period != gap) sent.push_back(code);
    }
    Bits out(sent.size());
    const int rows = int(sent.size()) / columns;
    for (size_t i = 0; i < sent.size(); i++) out[i % columns * rows + i / columns] = sent[i];
    return out;
}

inline Bits message(const int type, const int cc, const int call, const int from, const int to, const int cipher, const int key) {
    Bits m;
    append(m, type, 8), append(m, cc, 8), append(m, call, 8), append(m, from, 16), append(m, to, 16);
    append(m, cipher, 2), append(m, key, 6);
    return m;  // 64 bits
}
inline Bits sized(Bits m, const size_t n) {
    m.resize(n);
    return m;
}

struct Transmitter {
    std::vector<uint8_t>& out;  // dibits
    int ran;

    void frame(const int lich, const int structure, const Bits& sacch18, const Bits& first, const Bits& second) {
        static const uint8_t word[10] = {3, 0, 3, 1, 3, 3, 1, 1, 2, 1};
        out.insert(out.end(), word, word + 10);
        Bits b;
        const int parity = (lich >> 6 ^ lich >> 5 ^ lich >> 4 ^ lich >> 3) & 1;
        for (int i = 7; i >= 0; i--) b.push_back((lich << 1 | parity) >> i & 1), b.push_back(1);
        Bits s;
        append(s, structure, 2), append(s, ran, 6);
        s.insert(s.end(), sacch18.begin(), sacch18.end());
        s = channel_code(s, 6, 0x27, 6, 5, 12);
        for (const Bits* x : {static_cast<const Bits*>(&s), &first, &second}) b.insert(b.end(), x->begin(), x->end());
        unsigned pn = 0xE4;
        for (int i = 0; i < 182; i++) {
            out.push_back((b[2 * i] << 1 | b[2 * i + 1]) ^ ((pn & 1) << 1));
            pn = pn >> 1 | ((pn ^ pn >> 4) & 1) << 8;
        }
    }
    static Bits facch(const Bits& m) { return channel_code(sized(m, 80), 12, 0x80F, 4, 1, 16); }
    static Bits quarter(const Bits& m, const int part) {
        const Bits all = sized(m, 72);
        return Bits(all.begin() + part * 18, all.begin() + part * 18 + 18);
    }
};

struct Call {
    int from, to;
    int call_type;  // 1 group, 4 individual
    int cc;         // 0x80 emergency
    int cipher, key;
    bool wide;      // 12.5 kHz: every other frame is voice
    bool header, release;
    int steal;      // this voice frame gives its first half to a message, -1 for none
    int full_rate;

    void send(Transmitter tx, const std::vector<uint8_t>& ambe) const {
        const int option = call_type << 5 | (wide ? full_rate ? 3 : 2 : 0);
        const Bits call = message(0x01, cc, option, from, to, cipher, key), idle = message(0x10, 0, 0, 0, 0, 0, 0);
        const Bits stop = message(0x08, cc, option, from, to, 0, 0);
        if (header) tx.frame(0x41, 0, Transmitter::quarter(idle, 0), tx.facch(call), tx.facch(call));
        int part = 0, voices = 0;
        const auto next = [&](const int lich, const Bits& a, const Bits& b) {
            tx.frame(lich, 3 - part, Transmitter::quarter(call, part), a, b);
            part = (part + 1) % 4;
        };
        for (size_t at = 0; at + 36 <= ambe.size(); at += 36) {
            Bits v;
            for (int i = 0; i < 36; i++) append(v, ambe[at + i], 8);
            const Bits a(v.begin(), v.begin() + 144), b(v.begin() + 144, v.end());
            if (voices++ == steal)
                next(0x53, tx.facch(idle), b);
            else
                next(0x57, a, b);
            if (wide) next(0x51, tx.facch(idle), tx.facch(idle));
        }
        tx.ran = 0;  // as real radios do
        if (release) tx.frame(0x41, 0, Transmitter::quarter(idle, 0), tx.facch(stop), tx.facch(stop));
    }
};

}  // namespace nxdn

#endif
