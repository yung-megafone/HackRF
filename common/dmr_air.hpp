/*
 * DMR's bursts: what their fields are, and undoing the error correction. Receive only.
 * Written from ETSI TS 102 361-1 V2.7.1 (the clauses are named below) and, for the addresses, 102 361-2 V2.5.1.
 * No Mayhem headers, so the PC tests run exactly this code.
 *
 * Every code there comes from a polynomial, so this works with those and needs no tables. tests/dmr_burst.hpp sends with the
 * standard's tables instead.
 *
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __DMR_AIR_H__
#define __DMR_AIR_H__

#include <stdint.h>

namespace dv {

/* `Owner`: any type of the app that uses this. Its name ends up in the functions' names, by which the linker sorts code into apps.
 * A burst is 33 bytes, the first bit on the air in the high bit of the first. */
template <typename Owner>
struct DmrAir {
    // Table 9.2. Voice is odd, and the data sync after it is its complement in the sign of each symbol.
    enum Sync : uint8_t { NoSync = 0, BaseVoice, BaseData, MobileVoice, MobileData, Slot1Voice, Slot1Data, Slot2Voice, Slot2Data };
    static constexpr bool is_voice(const Sync s) { return s & 1; }
    static constexpr bool is_base(const Sync s) { return s == BaseVoice || s == BaseData; }

    // Table 9.22
    enum DataType : uint8_t {
        PrivacyHeader = 0, VoiceHeader = 1, Terminator = 2, Csbk = 3, DataHeader = 6, Rate34 = 8, Idle = 9, Rate1 = 10
    };
    // Table B.21: the check value is sent with these on top, which tells what it belongs to.
    enum Mask : uint16_t {
        PrivacyMask = 0x6969, CsbkMask = 0xA5A5, DataHeaderMask = 0xCCCC, VoiceHeaderMask = 0x96, TerminatorMask = 0x99
    };
    // Table 9.20
    enum Fragment : uint8_t { Single = 0, First = 1, Last = 2, Middle = 3 };

    struct Emb {
        uint8_t colour_code;
        bool privacy;  // "PI": power control in the standard; radios mark encrypted calls with it
        uint8_t fragment;
    };
    struct Addresses {
        bool valid;  // other messages in the same place carry names and positions
        bool group;
        uint8_t options;  // table 7.11: 0x80 emergency, 0x40 privacy
        uint32_t to, from;
    };

    static uint32_t bits(const uint8_t* b, const int at, const int count) {
        uint32_t v = 0;
        for (int i = at; i < at + count; i++) v = v << 1 | (b[i >> 3] >> (7 - (i & 7)) & 1);
        return v;
    }

    // The sync in the middle of the burst with at most `wrong` bits wrong.
    static Sync sync(const uint8_t* burst, const int wrong) {
        static constexpr uint32_t kVoice[4][2] = {{0x755FD7, 0xDF75F7}, {0x7F7D5D, 0xD57DFD}, {0x5D577F, 0x7757FF}, {0x7DFFD5, 0xF55D5F}};
        const uint32_t a = bits(burst, kMiddle, 24), b = bits(burst, kMiddle + 24, 24);
        for (int i = 0; i < 4; i++) {
            const uint32_t x = a ^ kVoice[i][0], y = b ^ kVoice[i][1];
            if (ones(x) + ones(y) <= wrong) return static_cast<Sync>(2 * i + 1);
            if (ones(x ^ 0xAAAAAA) + ones(y ^ 0xAAAAAA) <= wrong) return static_cast<Sync>(2 * i + 2);
        }
        return NoSync;
    }

    /* The slot, 0 or 1, of the burst after these 24 bits that base stations send between bursts (B.4.1); -1 if damaged.
     * The code could correct a bit, but would then take any word for a good one. */
    static int slot(const uint8_t* cach) {
        static constexpr uint8_t kAt[7] = {0, 4, 8, 12, 14, 18, 22};
        uint32_t v = 0;
        for (int i = 0; i < 7; i++) v = v << 1 | bits(cach, kAt[i], 1);
        return divide(v, 7, 0xB, 3) ? -1 : static_cast<int>(v >> 5 & 1);
    }

    // Clause 6.2, Golay (20,8): colour code << 4 | DataType, or -1.
    static int slot_type(const uint8_t* burst) {
        return nearest(bits(burst, kMiddle - 10, 10) << 10 | bits(burst, kMiddle + 48, 10), 8, 0xC75, 11, 3);
    }

    // Clause 6.1, quadratic residue (16,7,6)
    static bool emb(const uint8_t* burst, Emb& out) {
        const int v = nearest(bits(burst, kMiddle, 8) << 8 | bits(burst, kMiddle + 40, 8), 7, 0x139, 8, 2);
        if (v < 0) return false;
        out = {static_cast<uint8_t>(v >> 3), (v >> 2 & 1) != 0, static_cast<uint8_t>(v & 3)};
        return true;
    }
    static uint32_t embedded(const uint8_t* burst) { return bits(burst, kMiddle + 8, 32); }

    static void voice_frames(const uint8_t* burst, uint8_t (*out)[9]) {
        for (int i = 0; i < 27; i++) {
            const int at = i * 8;
            out[i / 9][i % 9] = at + 8 <= kMiddle   ? bits(burst, at, 8)
                                : at >= kMiddle     ? bits(burst, at + 48, 8)
                                                    : bits(burst, at, 4) << 4 | bits(burst, kMiddle + 48, 4);
        }
    }

    /* The 96 bits of a data burst, BPTC (196,96) of B.1.1: 9 rows of 11 bits, Hamming codes along and across.
     * False if something is wrong that they cannot correct. */
    static bool payload(const uint8_t* burst, uint8_t* out) {
        uint16_t row[13]{};
        for (int i = 0; i < 13 * 15; i++) {
            const int sent = (i + 1) * 181 % 196;
            row[i / 15] = row[i / 15] << 1 | bits(burst, sent < 98 ? sent : sent + 68, 1);
        }
        bool good = false;
        for (int round = 0; round < 5 && !good; round++) {
            good = true;
            for (int c = 0; c < 15; c++) {
                uint32_t v = 0;
                for (int r = 0; r < 13; r++) v = v << 1 | (row[r] >> c & 1);
                const int wrong = hamming(v, 13);
                if (wrong) good = false;
                if (wrong > 0) row[13 - wrong] ^= 1 << c;
            }
            for (int r = 0; r < 13; r++) {
                const int wrong = hamming(row[r], 15);
                if (wrong) good = false;
                if (wrong > 0) row[r] ^= 1 << (wrong - 1);
            }
        }
        for (int i = 0; i < 12; i++) out[i] = 0;
        for (int i = 0; i < 96; i++) {
            const int at = i + 3;  // after three reserved bits
            out[i >> 3] |= (row[at / 11] >> (14 - at % 11) & 1) << (7 - (i & 7));
        }
        return good;
    }

    // Reed-Solomon (12,9) of B.3.6, as a check only: 9 bytes of link control and 3 of parity.
    static bool check_lc(const uint8_t* lc, const Mask mask) {
        for (int root = 1; root <= 3; root++) {
            uint8_t sum = 0;
            for (int i = 0; i < 12; i++) {
                for (int k = 0; k < root; k++) sum = sum << 1 ^ (sum & 0x80 ? 0x1D : 0);
                sum ^= i < 9 ? lc[i] : lc[i] ^ mask;
            }
            if (sum) return false;
        }
        return true;
    }

    // CRC-CCITT of B.3.8: 10 bytes and the check value.
    static bool check_crc(const uint8_t* block, const Mask mask) {
        uint32_t crc = 0;
        for (int i = 0; i < 80; i++) crc = (crc << 1 ^ ((crc >> 15 ^ bits(block, i, 1)) & 1 ? 0x1021 : 0)) & 0xFFFF;
        return (crc ^ 0xFFFF ^ mask) == bits(block, 80, 16);
    }

    static Addresses addresses(const uint8_t* lc) {
        const int opcode = lc[0] & 0x3F;
        return {opcode == 0 || opcode == 3, opcode == 0, lc[2], bits(lc, 24, 24), bits(lc, 48, 24)};
    }

    /* Link control in pieces, over four bursts of each superframe (B.2.1): 7 rows of 11 bits in Hamming (16,11,4) and one of
     * parity, sent column by column. */
    class Pieces {
       public:
        void reset() { count_ = 0; }
        // True when this was the last one and `lc`, 9 bytes, is complete.
        bool add(const int fragment, const uint32_t piece, uint8_t* lc) {
            if (fragment == First) count_ = 0;
            const int due = count_ == 0 ? First : count_ == 3 ? Last : Middle;
            if (fragment != due) {
                count_ = 0;
                return false;
            }
            piece_[count_++] = piece;
            if (count_ < 4) return false;
            count_ = 0;
            return decode(lc);
        }

       private:
        bool decode(uint8_t* lc) const {
            uint16_t row[8]{}, parity = 0;
            for (int i = 0; i < 128; i++) row[i & 7] = row[i & 7] << 1 | (piece_[i >> 5] >> (31 - (i & 31)) & 1);
            int bad = -1;
            for (int r = 0; r < 7; r++) {
                if (!correct(row[r])) {
                    if (bad >= 0) return false;
                    bad = r;
                }
            }
            for (const uint16_t r : row) parity ^= r;
            if (bad >= 0) {  // the others and the parity tell what it was
                row[bad] ^= parity;
                if (hamming(row[bad] >> 1, 15) || (ones(row[bad]) & 1)) return false;
            } else if (ones(parity) > 2) {
                return false;  // more than errors in the parity itself: a row was corrected to another word, 4 bits away
            }
            for (int i = 0; i < 9; i++) lc[i] = 0;
            int at = 0, sum = 0, check = 0;
            for (int r = 0; r < 7; r++) {
                const int count = r < 2 ? 11 : 10;
                for (int i = 0; i < count; i++, at++) lc[at >> 3] |= (row[r] >> (15 - i) & 1) << (7 - (at & 7));
                if (r >= 2) check = check << 1 | (row[r] >> 5 & 1);
            }
            for (int i = 0; i < 9; i++) sum += lc[i];
            return sum % 31 == check;
        }
        static bool correct(uint16_t& row) {
            const int wrong = hamming(row >> 1, 15);
            const bool odd = ones(row) & 1;
            if (!wrong) {
                row ^= odd;  // the parity bit itself
                return true;
            }
            if (!odd) return false;  // two
            row ^= 1 << wrong;
            return true;
        }
        uint32_t piece_[4]{};
        int count_{0};
    };

   private:
    static constexpr int kMiddle = 108;  // sync or embedded signalling, 48 bits

    static int ones(uint32_t v) {
        int n = 0;
        for (; v; v &= v - 1) n++;
        return n;
    }

    // What is left of `v`, of this many bits, when divided by the polynomial.
    static uint32_t divide(uint32_t v, const int count, const uint32_t polynomial, const int degree) {
        for (int i = count - 1; i >= degree; i--)
            if (v >> i & 1) v ^= polynomial << (i - degree);
        return v;
    }

    // A code with a parity bit on top: the data of the word that differs in at most `wrong` bits, or -1.
    static int nearest(const uint32_t word, const int data_bits, const uint32_t polynomial, const int degree, const int wrong) {
        for (int i = 0; i < 1 << data_bits; i++) {
            uint32_t v = static_cast<uint32_t>(i) << degree;
            v |= divide(v, data_bits + degree, polynomial, degree);
            v = v << 1 | (ones(v) & 1);
            if (ones(v ^ word) <= wrong) return i;
        }
        return -1;
    }

    // Hamming code of x^4 + x + 1: the wrong bit, counted from 1 at the lowest; 0 for none, -1 if it is not in the word.
    static int hamming(const uint32_t v, const int count) {
        const uint32_t left = divide(v, count, 0x13, 4);
        if (!left) return 0;
        uint32_t power = 1;
        for (int i = 1; i <= count; i++) {
            if (power == left) return i;
            power = power << 1 ^ (power & 8 ? 0x13 : 0);
        }
        return -1;
    }
};

}  // namespace dv

#endif
