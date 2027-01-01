/*
 * P25 Phase 1 data units (TIA-102.BAAA): dibits in, call details and voice channel bits out.
 * No Mayhem headers, so the PC tests run exactly this code.
 *
 * All codes are the published ones. BCH and Reed-Solomon share one decoder over GF(64): a BCH word is a Reed-Solomon
 * word whose symbols happen to be 0 or 1.
 *
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __P25_AIR_H__
#define __P25_AIR_H__

#include <stdint.h>
#include <string.h>

namespace dv {

/* GF(64), x^6 + x + 1. Words are given first symbol = highest power, roots alpha^1 ... alpha^kParity. */
class Gf64 {
   public:
    Gf64() {
        int x = 1;
        for (int i = 0; i < 63; i++) {
            power_[i] = power_[i + 63] = x;
            log_[x] = i;
            x = x << 1 ^ (x & 32 ? 0x43 : 0);
        }
    }

    // Corrects `word` in place. Returns how many symbols were wrong, or -1 and leaves it as it was.
    int correct(uint8_t* word, const int n, const int parity) const {
        static constexpr int kMax = 23;
        uint8_t syndrome[kMax]{}, locator[kMax + 1]{1}, before[kMax + 1]{1};
        bool clean = true;
        for (int i = 0; i < parity; i++) {
            uint8_t s = 0;
            for (int k = 0; k < n; k++) s = times(s, i + 1) ^ word[k];
            syndrome[i] = s;
            clean &= !s;
        }
        if (clean) return 0;

        // Berlekamp-Massey: the shortest recursion that makes the syndromes.
        int errors = 0, shift = 1;
        uint8_t last = 1;
        for (int i = 0; i < parity; i++) {
            uint8_t d = syndrome[i];
            for (int k = 1; k <= errors; k++) d ^= multiply(locator[k], syndrome[i - k]);
            if (!d) {
                shift++;
                continue;
            }
            uint8_t old[kMax + 1];
            memcpy(old, locator, sizeof(old));
            const uint8_t scale = divide(d, last);
            for (int k = 0; k + shift <= parity; k++) locator[k + shift] ^= multiply(scale, before[k]);
            if (2 * errors <= i) {
                errors = i + 1 - errors;
                memcpy(before, old, sizeof(before));
                last = d;
                shift = 1;
            } else {
                shift++;
            }
        }
        if (2 * errors > parity) return -1;

        uint8_t evaluator[kMax]{};
        for (int i = 0; i < errors; i++)
            for (int k = 0; k <= i; k++) evaluator[i] ^= multiply(locator[k], syndrome[i - k]);

        // Every root must be a place within the word, or the word was beyond repair.
        uint8_t place[kMax], value[kMax];
        int found = 0;
        for (int k = 0; k < n; k++) {
            const int inverse = (63 - (n - 1 - k)) % 63;
            uint8_t sum = 0, slope = 0, top = 0;
            for (int i = errors; i >= 0; i--) sum = times(sum, inverse) ^ locator[i];
            if (sum) continue;
            for (int i = 1; i <= errors; i += 2) slope ^= times(locator[i], inverse * (i - 1) % 63);
            for (int i = errors - 1; i >= 0; i--) top = times(top, inverse) ^ evaluator[i];
            if (!slope || found == errors) return -1;
            place[found] = k;
            value[found++] = divide(top, slope);
        }
        if (found != errors) return -1;
        for (int i = 0; i < found; i++) word[place[i]] ^= value[i];
        return found;
    }

   private:
    uint8_t times(const uint8_t a, const int exponent) const { return a ? power_[log_[a] + exponent] : 0; }
    uint8_t multiply(const uint8_t a, const uint8_t b) const { return a && b ? power_[log_[a] + log_[b]] : 0; }
    uint8_t divide(const uint8_t a, const uint8_t b) const { return a ? power_[log_[a] + 63 - log_[b]] : 0; }

    uint8_t power_[126];
    uint8_t log_[64]{};
};

/* Golay(23,12), generator x^11 + x^10 + x^6 + x^5 + x^4 + x^2 + 1. Every word is within 3 bits of exactly one
 * codeword; `wrong` is how many. Returns the codeword. */
inline uint32_t golay23(const uint32_t word, int& wrong) {
    const auto remainder = [](uint32_t x) {
        for (int i = 22; i >= 11; i--)
            if (x >> i & 1) x ^= 0xC75u << (i - 11);
        return x;
    };
    /* The code is cyclic: turned the right way, 3 errors or fewer are all in the 11 check bits, or all but one are,
     * with that one at either of two places in the middle. */
    static constexpr uint32_t kTry[3] = {0, 1u << 16, 1u << 17};
    const auto turn = [](const uint32_t x, const int by) { return (x << by | x >> (23 - by)) & 0x7FFFFF; };
    for (int by = 0; by < 23; by++) {
        const uint32_t turned = turn(word, by);
        for (const uint32_t flip : kTry) {
            const uint32_t check = remainder(turned ^ flip);
            const int count = __builtin_popcount(check) + (flip != 0);
            if (count > 3) continue;
            wrong = count;
            return turn(turned ^ flip ^ check, (23 - by) % 23);
        }
    }
    wrong = 4;  // cannot happen
    return word;
}

struct P25Unit {
    enum Type : uint8_t { Header = 0, End = 3, Voice1 = 5, Control = 7, Voice2 = 10, Data = 12, EndWithLink = 15 };

    uint16_t nac{0};
    uint8_t type{0};

    uint8_t voice[9][18]{};  // Voice1, Voice2: 9 frames of 144 channel bits, c0 first

    bool link_ok{false};  // Voice1: link control
    uint8_t link[9]{};

    bool sync_ok{false};  // Header, Voice2: encryption sync
    uint8_t sync[9]{};
    uint8_t algorithm{0};
    uint16_t key_id{0};

    uint8_t blocks{0};  // Control: messages that came in without errors
    uint8_t block[3][10]{};
};

class P25Air {
   public:
    static constexpr uint8_t kClear = 0x80;  // algorithm: none

    void reset() {
        history_ = 0;
        count_ = -1;
    }

    // True when a data unit is complete: unit().
    bool feed(const uint8_t dibit) {
        history_ = history_ << 2 | dibit;
        if (__builtin_popcountll((history_ ^ kSync) & 0xFFFFFFFFFFFF) <= 4) {
            count_ = kSyncLength;
            kept_ = 0;
            length_ = 0;
            return false;
        }
        if (count_ < 0) return false;
        if (count_++ % 36 == 35) return false;  // a status symbol, not part of the unit
        data_[kept_++] = dibit;

        if (kept_ == kIdLength && !start()) {
            count_ = -1;
            return false;
        }
        if (!length_ || kept_ < length_) return false;
        if (unit_.type == P25Unit::Control && !control_block() && tried_ < 3) {
            length_ += kBlock;
            return false;
        }
        finish();
        count_ = -1;
        return true;
    }

    const P25Unit& unit() const { return unit_; }

   private:
    static constexpr uint64_t kSync = 0x5575F5FF77FF;
    static constexpr int kSyncLength = 24, kIdLength = 32, kBlock = 98;  // dibits

    uint32_t bits(const int dibit, const int count) const {
        uint32_t v = 0;
        for (int i = 0; i < count; i++) v = v << 2 | data_[kIdLength + dibit + i];
        return v;
    }

    // Network ID: 12 bits access code, 4 bits type, BCH(63,16) and a parity bit.
    bool start() {
        uint8_t word[63];
        for (int i = 0; i < 63; i++) word[i] = data_[i / 2] >> (1 - i % 2) & 1;
        if (gf_.correct(word, 63, 22) < 0) return false;
        unsigned id = 0;
        for (int i = 0; i < 16; i++) {
            if (word[i] > 1) return false;
            id = id << 1 | word[i];
        }
        const uint16_t nac = id >> 4;
        unit_.nac = nac;
        unit_.type = id & 15;
        unit_.link_ok = unit_.sync_ok = false;
        unit_.blocks = 0;
        tried_ = 0;
        switch (unit_.type) {
            case P25Unit::Header: length_ = 324; break;
            case P25Unit::Voice1:
            case P25Unit::Voice2: length_ = 784; break;
            case P25Unit::Control: length_ = kBlock; break;
            case P25Unit::End: length_ = 0; break;
            case P25Unit::EndWithLink: length_ = 144; break;
            case P25Unit::Data: length_ = 0; break;
            default: return false;
        }
        length_ += kIdLength;
        return true;
    }

    void finish() {
        if (unit_.type == P25Unit::Header) header();
        if (unit_.type == P25Unit::Voice1 || unit_.type == P25Unit::Voice2) voice();
    }

    // 36 symbols, each with the 12 check bits of a Golay(24,12) word whose other 6 data bits are zero; RS(36,20).
    void header() {
        uint8_t symbol[36];
        for (int i = 0; i < 36; i++) {
            const uint32_t word = bits(i * 9, 9);
            int wrong;
            symbol[i] = golay23(word >> 1, wrong) >> 11 & 63;
        }
        if (gf_.correct(symbol, 36, 16) < 0) return;
        uint8_t bytes[15];
        pack(symbol, bytes, 15);
        set_sync(bytes, bytes + 10);  // byte 9 is the manufacturer, 13 and 14 the talkgroup
    }

    void voice() {
        static constexpr uint16_t kVoiceAt[9] = {0, 72, 164, 256, 348, 440, 532, 624, 712};
        // Channel bits are spread over the frame, 12 at a time, in this order.
        static constexpr uint8_t kSpread[12] = {0, 24, 48, 72, 96, 120, 25, 1, 73, 49, 121, 97};
        memset(unit_.voice, 0, sizeof(unit_.voice));
        for (int f = 0; f < 9; f++)
            for (int i = 0; i < 144; i++) {
                const uint8_t dibit = data_[kIdLength + kVoiceAt[f] + i / 2];
                const int to = kSpread[i % 12] + 2 * (i / 12);
                unit_.voice[f][to >> 3] |= (dibit >> (1 - i % 2) & 1) << (7 - (to & 7));
            }
        // Between the voice frames 2 to 8: 24 symbols of 6 bits, each with 4 check bits of a Hamming code.
        uint8_t symbol[24];
        for (int i = 0; i < 24; i++) symbol[i] = hamming(bits(kVoiceAt[2 + i / 4] - 20 + i % 4 * 5, 5));
        const bool first = unit_.type == P25Unit::Voice1;
        const bool ok = gf_.correct(symbol, 24, first ? 12 : 8) >= 0;
        if (!ok) return;
        uint8_t bytes[12];
        pack(symbol, bytes, 12);
        if (first) {
            memcpy(unit_.link, bytes, sizeof(unit_.link));
            unit_.link_ok = true;
        } else {
            set_sync(bytes, bytes + 9);
        }
    }

    void set_sync(const uint8_t* sync, const uint8_t* key) {
        memcpy(unit_.sync, sync, sizeof(unit_.sync));
        unit_.algorithm = key[0];
        unit_.key_id = key[1] << 8 | key[2];
        unit_.sync_ok = true;
    }

    static void pack(const uint8_t* symbol, uint8_t* bytes, const int count) {
        for (int i = 0; i < count; i++) {
            const int at = i * 8 / 6, skip = i * 8 % 6;
            bytes[i] = ((symbol[at] << 6 | symbol[at + 1]) >> (4 - skip));
        }
    }

    // Hamming(10,6): 6 data bits, then 4 checks. Returns the data.
    static uint8_t hamming(const uint32_t word) {
        static constexpr uint8_t kChecks[10] = {1, 2, 4, 8, 0b1100, 0b0011, 0b0111, 0b1011, 0b1101, 0b1110};  // of bits 0 - 9
        uint8_t s = 0;
        for (int i = 0; i < 10; i++)
            if (word >> i & 1) s ^= kChecks[i];
        for (int i = 4; s && i < 10; i++)
            if (s == kChecks[i]) return (word ^ 1u << i) >> 4 & 63;
        return word >> 4 & 63;
    }

    /* A control channel message: 12 bytes, rate 1/2 trellis code, 98 dibits interleaved. Returns whether it is the
     * last one of the unit. Viterbi: of each of the 4 states, the path with the fewest wrong bits. */
    bool control_block() {
        // The 4 bits sent for (state, input).
        static constexpr uint8_t kSent[4][4] = {{2, 12, 1, 15}, {14, 0, 13, 3}, {9, 7, 10, 4}, {5, 11, 6, 8}};
        const uint8_t* d = data_ + kIdLength + tried_ * kBlock;
        tried_++;
        uint8_t from[49];  // 2 bits for each state
        uint16_t cost[4] = {0, 1000, 1000, 1000};
        for (int i = 0; i < 49; i++) {
            // Pairs of dibits are sent in the order 0, 4, 8, ..., 48, 1, 5, ...
            const int row = i % 4, at = 2 * ((row ? 13 + (row - 1) * 12 : 0) + i / 4);
            const uint8_t got = d[at] << 2 | d[at + 1];
            uint16_t next[4];
            from[i] = 0;
            for (int to = 0; to < 4; to++) {
                int best = 0;
                next[to] = 0xFFFF;
                for (int s = 0; s < 4; s++) {
                    const uint16_t c = cost[s] + __builtin_popcount(got ^ kSent[s][to]);
                    if (c < next[to]) next[to] = c, best = s;
                }
                from[i] |= best << (2 * to);
            }
            memcpy(cost, next, sizeof(cost));
        }
        uint8_t bytes[12]{};
        int state = 0;  // the last input is 0
        for (int i = 48; i > 0; i--) {
            state = from[i] >> (2 * state) & 3;
            bytes[(i - 1) / 4] |= state << (6 - 2 * ((i - 1) % 4));
        }
        uint16_t crc = 0;
        for (int i = 0; i < 80; i++) {
            const bool bit = (bytes[i / 8] >> (7 - i % 8) & 1) ^ crc >> 15;
            crc = crc << 1 ^ (bit ? 0x1021 : 0);
        }
        if (uint16_t(~crc) != (bytes[10] << 8 | bytes[11])) return false;
        if (!(bytes[0] & 0x40)) memcpy(unit_.block[unit_.blocks++], bytes, 10);  // not if encrypted
        return bytes[0] & 0x80;
    }

    Gf64 gf_{};
    P25Unit unit_{};
    uint64_t history_{0};
    int16_t count_{-1};  // dibits since the start of the sync word, -1: none
    int16_t kept_{0};    // in data_
    int16_t length_{0};  // that data_ needs, 0: not known yet
    uint8_t tried_{0};
    uint8_t data_[32 + 784]{};
};

}  // namespace dv

#endif
