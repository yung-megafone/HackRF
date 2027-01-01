/*
 * DMR bursts to send, for the PC tests. Shares nothing with the receiver, common/dmr_air.hpp: where that divides by polynomials,
 * this has the generator matrices printed in ETSI TS 102 361-1, Annex B, and the bit positions of its figures.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef DMR_BURST_H
#define DMR_BURST_H

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace dmr {

using Bits = std::vector<uint8_t>;  // one bit each
using Burst = std::array<uint8_t, 33>;

inline void append(Bits& to, const uint64_t value, const int bits) {
    for (int i = bits - 1; i >= 0; i--) to.push_back(value >> i & 1);
}
inline Bits of_bytes(const uint8_t* b, const int count) {
    Bits out;
    for (int i = 0; i < count; i++) append(out, b[i], 8);
    return out;
}

// The parity part of each matrix, a string for each information bit.
using Matrix = std::vector<std::string>;
inline const Matrix kGolay20 = {"001111011010", "110110011001", "011011001101", "001101100111",  // B.11
                                "110111000110", "101010010111", "100100111110", "100011101011"};
inline const Matrix kResidue16 = {"001001111", "100011110", "110110111", "111100010", "111001001", "011100101", "001110011"};  // B.12
inline const Matrix kHamming13 = {"1111", "1110", "0111", "1010", "0101", "1011", "1100", "0110", "0011"};                   // B.14
inline const Matrix kHamming15 = {"1001", "1101", "1111", "1110", "0111", "1010", "0101", "1011", "1100", "0110", "0011"};   // B.15
inline const Matrix kHamming16 = {"10011", "11010", "11111", "11100", "01110", "10101",                                       // B.16
                                  "01011", "10110", "11001", "01101", "00111"};
inline const Matrix kHamming7 = {"101", "111", "110", "011"};  // B.17
inline const uint8_t kReedSolomon[9][3] = {{0x1C, 0xBC, 0xFD}, {0x89, 0x31, 0x08}, {0xAD, 0x41, 0x36}, {0x7D, 0x71, 0x16},  // B.18
                                           {0xF3, 0xA6, 0x3A}, {0x08, 0x83, 0x7B}, {0x3F, 0x6F, 0x02}, {0x6C, 0x0D, 0xA7}, {0x0E, 0x38, 0x40}};

inline Bits coded(const Bits& data, const Matrix& matrix) {
    Bits out = data;
    for (size_t k = 0; k < matrix[0].size(); k++) {
        int sum = 0;
        for (size_t i = 0; i < data.size(); i++) sum ^= data[i] & (matrix[i][k] - '0');
        out.push_back(sum);
    }
    return out;
}

inline const uint64_t kBaseVoice = 0x755FD7DF75F7, kBaseData = 0xDFF57D75DF5D, kMobileVoice = 0x7F7D5DD57DFD, kMobileData = 0xD5D7F77FD757,
                      kSlot1Voice = 0x5D577F7757FF, kSlot1Data = 0xF7FDD5DDFD55, kSlot2Voice = 0x7DFFD5F55D5F, kSlot2Data = 0xD7557F5FF7F5;

inline const int kGroup = 0, kUnit = 3;  // opcodes of 102 361-2
using Lc = std::array<uint8_t, 9>;
using Info = std::array<uint8_t, 12>;

inline Lc link_control(const int opcode, const int options, const uint32_t to, const uint32_t from) {
    return {uint8_t(opcode), 0, uint8_t(options), uint8_t(to >> 16), uint8_t(to >> 8), uint8_t(to), uint8_t(from >> 16), uint8_t(from >> 8), uint8_t(from)};
}

inline uint8_t multiply(int a, int b) {  // GF(256)
    int v = 0;
    for (; b; b >>= 1, a = a << 1 ^ (a & 0x80 ? 0x11D : 0))
        if (b & 1) v ^= a;
    return v;
}
inline Info with_parity(const Lc& lc, const int mask) {
    Info out{};
    for (int i = 0; i < 9; i++) {
        out[i] = lc[i];
        for (int k = 0; k < 3; k++) out[9 + k] ^= multiply(lc[i], kReedSolomon[i][k]);
    }
    for (int k = 0; k < 3; k++) out[9 + k] ^= mask;
    return out;
}
inline Info with_crc(const std::array<uint8_t, 10>& data, const int mask) {
    uint32_t v = 0;
    Info out{};
    for (int i = 0; i < 12; i++) {  // data times x^16, a byte at a time
        if (i < 10) out[i] = data[i];
        v = v << 8 | (i < 10 ? data[i] : 0);
        for (int k = 23; k >= 16; k--)
            if (v >> k & 1) v ^= 0x11021u << (k - 16);
    }
    v = v ^ 0xFFFF ^ mask;
    out[10] = v >> 8, out[11] = v;
    return out;
}

inline Burst pack(const Bits& left, const Bits& middle, const Bits& right) {
    Burst out{};
    int at = 0;
    for (const Bits* part : {&left, &middle, &right})
        for (const int b : *part) out[at >> 3] |= b << (7 - (at & 7)), at++;
    return out;
}

inline Burst data_burst(const Info& info, const int colour_code, const int type, const uint64_t sync) {
    // Figure B.1
    std::vector<Bits> rows(9);
    Bits all(3);
    for (const int b : of_bytes(info.data(), 12)) all.push_back(b);
    for (int r = 0; r < 9; r++) rows[r] = coded(Bits(all.begin() + 11 * r, all.begin() + 11 * r + 11), kHamming15);
    rows.resize(13, Bits(15));
    for (int c = 0; c < 15; c++) {
        Bits column;
        for (int r = 0; r < 9; r++) column.push_back(rows[r][c]);
        column = coded(column, kHamming13);
        for (int r = 9; r < 13; r++) rows[r][c] = column[r];
    }
    Bits sent(196);
    for (int i = 1; i < 196; i++) sent[i * 181 % 196] = rows[(i - 1) / 15][(i - 1) % 15];
    Bits type_bits, left(sent.begin(), sent.begin() + 98), middle, right;
    append(type_bits, colour_code << 4 | type, 8);
    type_bits = coded(type_bits, kGolay20);
    left.insert(left.end(), type_bits.begin(), type_bits.begin() + 10);
    right.assign(type_bits.begin() + 10, type_bits.end());
    right.insert(right.end(), sent.begin() + 98, sent.end());
    append(middle, sync, 48);
    return pack(left, middle, right);
}

inline Burst voice_burst(const uint8_t* ambe27, const Bits& middle) {
    const Bits v = of_bytes(ambe27, 27);
    return pack(Bits(v.begin(), v.begin() + 108), middle, Bits(v.begin() + 108, v.end()));
}
inline Bits sync_bits(const uint64_t sync) {
    Bits out;
    append(out, sync, 48);
    return out;
}
inline Bits signalling(const int colour_code, const bool privacy, const int fragment, const uint32_t piece) {
    Bits e, out;
    append(e, colour_code << 3 | privacy << 2 | fragment, 7);
    e = coded(e, kResidue16);
    out.assign(e.begin(), e.begin() + 8);
    append(out, piece, 32);
    out.insert(out.end(), e.begin() + 8, e.end());
    return out;
}

// Figure B.3
inline std::array<uint32_t, 4> pieces(const Lc& lc) {
    const Bits v = of_bytes(lc.data(), 9);
    int sum = 0;
    for (const int x : lc) sum += x;
    std::vector<Bits> rows;
    size_t at = 0;
    for (int r = 0; r < 7; r++) {
        Bits row;
        for (int i = 0; i < (r < 2 ? 11 : 10); i++) row.push_back(v[at++]);
        if (r >= 2) row.push_back(sum % 31 >> (6 - r) & 1);
        rows.push_back(coded(row, kHamming16));
    }
    rows.push_back(Bits(16));
    for (int c = 0; c < 16; c++)
        for (int r = 0; r < 7; r++) rows[7][c] ^= rows[r][c];
    std::array<uint32_t, 4> out{};
    for (int i = 0; i < 128; i++) out[i / 32] = out[i / 32] << 1 | rows[i % 8][i / 8];
    return out;
}

// Figure B.9: the slot of the next burst; the 17 bits of other signalling stay 0.
inline std::array<uint8_t, 3> cach(const int slot) {
    Bits t;
    append(t, 8 | slot << 2, 4);
    t = coded(t, kHamming7);
    std::array<uint8_t, 3> out{};
    const int where[7] = {0, 4, 8, 12, 14, 18, 22};
    for (int i = 0; i < 7; i++) out[where[i] >> 3] |= t[i] << (7 - (where[i] & 7));
    return out;
}

}  // namespace dmr

#endif
