/*
 * The user's own keys: read from text, and made into the keystream of a call. Runs in the app.
 * No Mayhem headers, so the PC tests run exactly this code.
 *
 * One key a line, # starts a comment:
 *   P25 RC4 <key ID, hex> <10 hex digits>          (ADP)
 *   P25 AES <key ID, hex> <64 or 32 hex digits>
 *   DMR RC4 <key ID 1 - 255> <10 hex digits>       (Enhanced Privacy)
 *   DMR AES <key ID 1 - 255> <64 or 32 hex digits>
 *   DMR BP <key number 1 - 255>                    (Basic Privacy)
 *
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __DV_KEYS_H__
#define __DV_KEYS_H__

#include <stdint.h>
#include <string.h>

#include "dmr_voice_state.hpp"
#include "dv_keystream.hpp"
#include "p25_voice_state.hpp"

namespace dv {

// App: any type of the app's namespace, by which the linker keeps this code with the app.
template <typename App, bool kDmr>
class Keys {
   public:
    enum Algorithm : uint8_t { BP = 0x01, DmrRc4 = 0x21, DmrAes128 = 0x24, DmrAes256 = 0x25, P25Aes256 = 0x84, P25Aes128 = 0x89, P25Rc4 = 0xAA };

    // The file, character by character, and '\n' after the last.
    void read(const char c) {
        if (c != '\n') {
            if (length_ < sizeof(line_) - 1) line_[length_++] = c;
            return;
        }
        line_[length_] = 0;
        line_number_++;
        if (!parse(line_, length_ == sizeof(line_) - 1) && !wrong_line_) wrong_line_ = line_number_;
        length_ = 0;
    }
    bool has(const uint8_t algorithm, const uint16_t id) const { return find(algorithm, id); }
    int count() const { return count_; }            // of this app's system
    int wrong_line() const { return wrong_line_; }  // the first that could not be read, or 0

    template <bool kPhase2 = false>
    void on_state(const P25State& s, KeyStream& out) {
        if (!s.encrypted || s.key_serial == serial_) return;
        const bool next = s.key_serial == next_serial(serial_);
        serial_ = s.key_serial;
        if (s.sync_ok) {
            for (int i = 0; i < 2; i++) mi_[i] = word(s.sync + 4 * i);
        } else if (!next) {
            mi_[0] = mi_[1] = 0;  // lost: wait for the next one
        }
        if (!(mi_[0] | mi_[1])) return;
        uint8_t iv[16];
        for (int i = 0; i < 2; i++) put_word(iv + 4 * i, mi_[i]);
        for (int n = 0; n < 64; n++) {
            const uint32_t bit = (mi_[0] >> 31 ^ mi_[0] >> 29 ^ mi_[0] >> 13 ^ mi_[0] >> 5 ^ mi_[1] >> 26 ^ mi_[1] >> 14) & 1;
            mi_[0] = mi_[0] << 1 | mi_[1] >> 31;
            mi_[1] = mi_[1] << 1 | bit;
        }
        // The rest of the vector is also the next superframe's sync, should that not come in.
        for (int i = 0; i < 2; i++) put_word(iv + 8 + 4 * i, mi_[i]);
        const Key* k = find(s.algorithm, s.key_id);
        if (!k) return;
        const int half = s.key_serial & 1;
        // Before the voice of Phase 1: 11 bytes for the addresses, which are sent in the clear.
        stream(*k, iv, 8, kPhase2 ? 0 : 11, out.bytes + half * KeyStream::kP25, kPhase2 ? KeyStream::kDmr : 202);
        out.tag[half] = s.key_serial;
    }

    // Adds to the state what it found out: the algorithm and key of a call whose header was missed.
    void on_state(DmrState& s, KeyStream& out) {
        Call& c = calls_[s.index & 1];
        if (s.activity != DmrState::Voice || !s.encrypted) {
            c.algorithm = 0;
            c.basic = false;
            return;
        }
        if (s.key_known) c.algorithm = 0x20 | (s.algorithm & 7), c.id = s.key_id;
        if (s.key_serial != c.serial) {
            c.serial = s.key_serial;
            uint32_t mi = 0;
            if (s.sync_kind == DmrState::Header) {
                mi = word(s.sync);
            } else if (s.sync_kind != DmrState::NoSync) {
                mi = late_entry(s.sync);
                if (mi) {
                    identify(c, s.sync, mi);
                } else if (s.sync_kind == DmrState::Following && c.algorithm) {
                    mi = c.next;
                }
            }
            // Encrypted without a sync: Basic Privacy, which has none. Its speech can look like a sync by chance.
            if (!mi && s.sync_kind != DmrState::NoSync) c.basic = true;
            const bool basic = !mi || c.basic;
            c.next = mi;
            if (c.algorithm) {
                const bool rc4 = c.algorithm == DmrRc4;
                uint8_t iv[16];
                uint32_t v = mi;
                for (int i = 0; i < 4; i++) {
                    put_word(iv + 4 * i, v);
                    v = advance(v, rc4);
                    if (i == 0) c.next = v;
                }
                const Key* k = mi ? find(c.algorithm, c.id) : nullptr;
                if (k) answer(s, *k, iv, out);
            } else if (basic) {
                const Key* k = find(BP, -1);
                if (k) answer(s, *k, nullptr, out);
            }
        }
        if (c.algorithm) s.algorithm = c.algorithm, s.key_id = c.id, s.key_known = true;
    }

   private:
    static constexpr int kMax = 16;
    struct Key {
        uint16_t id;
        uint8_t algorithm;
        uint8_t bytes[32];
    };
    struct Call {
        uint32_t next{0};  // the sync expected
        uint8_t serial{0};
        uint8_t algorithm{0};
        uint8_t id{0};
        bool basic{false};
    };

    static uint32_t word(const uint8_t* b) { return static_cast<uint32_t>(b[0]) << 24 | b[1] << 16 | b[2] << 8 | b[3]; }
    static void put_word(uint8_t* b, const uint32_t v) {
        for (int i = 0; i < 4; i++) b[i] = v >> (24 - 8 * i);
    }
    static int digit(const char c) {
        if (c >= '0' && c <= '9') return c - '0';
        const char l = c | 32;
        return l >= 'a' && l <= 'f' ? l - 'a' + 10 : -1;
    }
    static bool blank(const char c) { return c == ' ' || c == '\t' || c == '\r' || c == ','; }
    static void next_word(const char*& p) {
        while (*p && !blank(*p)) p++;
        while (blank(*p)) p++;
    }

    bool parse(const char* p, const bool too_long) {
        while (blank(*p)) p++;
        if (!*p || *p == '#') return true;
        if (too_long) return false;
        const char system = *p | 32;
        if (system != 'p' && system != 'd') return false;
        const bool dmr = system == 'd';
        next_word(p);
        char type = *p | 32;
        if (type == 'a' && (p[1] | 32) == 'd') type = 'r';  // ADP
        next_word(p);
        if (p[0] == '0' && (p[1] | 32) == 'x') p += 2;
        Key k{};
        uint32_t id = 0;
        const int base = dmr ? 10 : 16;
        if (digit(*p) < 0) return false;
        for (; !blank(*p) && *p; p++) {
            const int d = digit(*p);
            if (d < 0 || d >= base) return false;
            id = id * base + d;
            if (id > (dmr ? 255u : 0xFFFFu)) return false;
        }
        int digits = 0;
        for (; *p && *p != '#'; p++) {
            if (blank(*p)) continue;
            const int d = digit(*p);
            if (d < 0 || digits == 64) return false;
            k.bytes[digits / 2] |= digits & 1 ? d : d << 4;
            digits++;
        }
        if (dmr && !id) return false;
        k.id = id;
        if (type == 'b' && dmr && !digits)
            k.algorithm = BP;
        else if (type == 'r' && digits == 10)
            k.algorithm = dmr ? DmrRc4 : P25Rc4;
        else if (type == 'a' && digits == 64)
            k.algorithm = dmr ? DmrAes256 : P25Aes256;
        else if (type == 'a' && digits == 32)
            k.algorithm = dmr ? DmrAes128 : P25Aes128;
        else
            return false;
        if (dmr != kDmr) return true;
        if (count_ == kMax) return false;
        keys_[count_++] = k;
        return true;
    }

    // id -1: any
    const Key* find(const uint8_t algorithm, const int id) const {
        for (int i = 0; i < count_; i++)
            if (keys_[i].algorithm == algorithm && (id < 0 || keys_[i].id == id)) return &keys_[i];
        return nullptr;
    }

    void answer(const DmrState& s, const Key& k, const uint8_t* iv, KeyStream& out) {
        const int part = (s.index & 1) * 2 + (s.key_serial & 1);
        uint8_t* const to = out.bytes + part * KeyStream::kDmr;
        if (iv) {
            stream(k, iv, 4, 0, to, KeyStream::kDmr);
        } else {
            const uint32_t v = basic_code(k.id), hi = v >> 8, lo = v & 0xFF;
            for (int i = 0; i < KeyStream::kDmr; i++) {
                const int n = i % 7;
                to[i] = n == 6 ? 0 : n & 1 ? (n == 1 ? lo & 0x0F : lo) : hi;
            }
        }
        out.tag[part] = s.key_serial;
    }

    // The 16 bits of a Basic Privacy key number: a code word, so the XOR of those of its bits.
    static uint32_t basic_code(const uint8_t number) {
        static constexpr uint16_t kBits[8] = {0x1F00, 0xE300, 0x2503, 0x4A05, 0x2618, 0x4B28, 0x2B49, 0x4D89};
        static constexpr uint16_t kOdd[4] = {0x010F, 0x0E03, 0x3205, 0x540A};
        const bool odd = number >> 4 == 13;  // these 16 have a code of their own
        uint32_t v = odd ? 0x84D0 : 0;
        for (int i = 0; i < (odd ? 4 : 8); i++)
            if (number >> i & 1) v ^= odd ? kOdd[i] : kBits[i];
        return v;
    }

    static uint32_t advance(uint32_t v, const bool rc4) {
        for (int n = 0; n < 32; n++) {
            const uint32_t bit = rc4 ? v >> 31 ^ v >> 3 ^ v >> 1 : v >> 31 ^ v >> 21 ^ v >> 1 ^ v;
            v = v << 1 | (bit & 1);
        }
        return v;
    }

    /* The sync of the next superframe is spread over this one, in the last 4 bits of its 18 voice frames:
     * 3 Golay (24,12) words. Bytes 7 and 8 of each frame as received; 0 if it is not valid. */
    static uint32_t late_entry(const uint8_t* raw) {
        uint32_t mi = 0, low = 0;
        for (int k = 0; k < 3; k++) {
            uint32_t w = 0;
            for (int burst = 0; burst < 6; burst++) {
                const uint8_t *b = raw + (burst * 3 + k) * 2, a = b[0], z = b[1];
                w = w << 4 | (z & 1) << 3 | (z >> 4 & 1) << 2 | (a & 1) << 1 | (a >> 4 & 1);
            }
            const int data = golay(w);
            if (data < 0) return 0;
            if (k < 2)
                mi = mi << 12 | data;
            else
                mi = mi << 8 | data >> 4, low = data & 15;
        }
        uint32_t crc = 0;
        for (int i = 31; i >= 0; i--) crc = (crc << 1 & 15) ^ ((crc >> 3 ^ mi >> i) & 1 ? 3 : 0);
        return (crc ^ 15) == low ? mi : 0;
    }
    static int golay(const uint32_t w) {
        static constexpr uint16_t kParity[12] = {0x8EB, 0x93E, 0xA97, 0xDC6, 0x367, 0x6CD, 0xD99, 0x3DA, 0x7B4, 0xF68, 0x63B, 0xC75};
        uint32_t code = 0;
        // All code words, each one bit of data from the one before.
        for (int n = 1;; n++) {
            uint32_t e = code ^ w;
            for (int i = 0; i < 3; i++) e &= e - 1;
            if (!e) return code >> 12;
            if (n == 4096) return -1;
            int i = 0;
            while (!(n >> i & 1)) i++;
            code ^= 0x1000u << i | kParity[i];
        }
    }

    /* The last burst of a superframe names algorithm and key, sent twice. Where it does not, the only key that
     * explains two syncs in a row. */
    void identify(Call& c, const uint8_t* raw, const uint32_t mi) {
        const uint32_t v = word(raw + 36);
        uint32_t first = 0, second = 0;
        for (int i = 0; i < 16; i++) {
            first = first << 1 | (v >> (31 - 2 * i) & 1);
            second = second << 1 | (v >> (30 - 2 * ((i + 8) & 15)) & 1);
        }
        const uint8_t algorithm = first >> 5 & 7, id = first >> 8;
        if (first == second && id && algorithm != 0 && algorithm != 3) {
            c.algorithm = 0x20 | algorithm;
            c.id = id;
        } else if (!c.algorithm) {
            for (int i = 0; i < count_; i++) {
                const Key& k = keys_[i];
                if (k.algorithm != BP && c.next && advance(c.next, k.algorithm == DmrRc4) == mi) {
                    c.algorithm = k.algorithm, c.id = k.id;
                    break;
                }
            }
        }
    }

    // `n` bytes of the key's stream from byte `skip` on. RC4 takes the first `sync` bytes of iv, AES (OFB) all 16.
    void stream(const Key& k, const uint8_t iv[16], const int sync, int skip, uint8_t* out, int n) {
        uint8_t s[256];
        if (k.algorithm == P25Rc4 || k.algorithm == DmrRc4) {
            for (int i = 0; i < 256; i++) s[i] = i;
            uint8_t j = 0;
            int at = 0;
            for (int i = 0; i < 256; i++) {
                j += s[i] + (at < 5 ? k.bytes[at] : iv[at - 5]);
                if (++at == 5 + sync) at = 0;
                swap(s[i], s[j]);
            }
            skip += 256;
            uint8_t i = 0;
            j = 0;
            while (n) {
                i++;
                j += s[i];
                swap(s[i], s[j]);
                if (skip)
                    skip--;
                else
                    *out++ = s[static_cast<uint8_t>(s[i] + s[j])], n--;
            }
            return;
        }
        uint8_t p = 1, q = 1;
        do {  // p runs through all numbers but 0, q is 1 / p
            p ^= twice(p);
            q ^= q << 1;
            q ^= q << 2;
            q ^= q << 4;
            if (q & 0x80) q ^= 9;
            const uint32_t r = q * 0x101u;
            s[p] = q ^ r >> 7 ^ r >> 6 ^ r >> 5 ^ r >> 4 ^ 0x63;
        } while (p != 1);
        s[0] = 0x63;

        const int words = k.algorithm == P25Aes256 || k.algorithm == DmrAes256 ? 8 : 4;
        const int rounds = words + 6;
        uint8_t round[240];
        memcpy(round, k.bytes, 4 * words);
        uint8_t constant = 1;
        for (int i = words; i < 4 * (rounds + 1); i++) {
            uint8_t* const w = round + 4 * i;
            uint8_t t[4];
            memcpy(t, w - 4, 4);
            if (i % words == 0) {
                const uint8_t first = t[0];
                for (int b = 0; b < 4; b++) t[b] = s[b == 3 ? first : t[b + 1]];
                t[0] ^= constant;
                constant = twice(constant);
            } else if (i % words == 4) {
                for (auto& b : t) b = s[b];
            }
            for (int b = 0; b < 4; b++) w[b] = w[b - 4 * words] ^ t[b];
        }
        uint8_t x[16];
        memcpy(x, iv, 16);
        skip += 16;
        while (true) {
            for (int r = 0; r <= rounds; r++) {
                if (r) {
                    uint8_t y[16];
                    for (int i = 0; i < 16; i++) y[i] = s[x[(i + 4 * (i & 3)) & 15]];
                    for (int c = 0; c < 16; c += 4)
                        for (int i = 0; i < 4; i++) {
                            const uint8_t a = y[c + i], b = y[c + (i + 1) % 4];
                            x[c + i] = r == rounds ? a : a ^ twice(a ^ b) ^ y[c] ^ y[c + 1] ^ y[c + 2] ^ y[c + 3];
                        }
                }
                for (int i = 0; i < 16; i++) x[i] ^= round[16 * r + i];
            }
            for (const uint8_t b : x) {
                if (skip) {
                    skip--;
                    continue;
                }
                *out++ = b;
                if (!--n) return;
            }
        }
    }
    static uint8_t twice(const uint8_t a) { return a << 1 ^ (a >> 7) * 0x1B; }
    static void swap(uint8_t& a, uint8_t& b) {
        const uint8_t t = a;
        a = b;
        b = t;
    }

    Key keys_[kMax]{};
    char line_[100];
    uint8_t length_{0};
    uint8_t count_{0};
    uint16_t line_number_{0};
    uint16_t wrong_line_{0};
    uint32_t mi_[2]{};  // P25
    uint8_t serial_{0};
    Call calls_[2]{};   // DMR
};

}  // namespace dv

#endif
