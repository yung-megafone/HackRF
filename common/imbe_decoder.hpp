/*
 * IMBE speech decoder of P25 Phase 1 (TIA-102.BABA): 144 channel bits to 20 ms of speech.
 * No Mayhem headers, so the PC tests run exactly this code.
 *
 * The quantizer and the order of the bits are as in mbelib (ISC licence: see imbe_tables.inc). mbe_speech.hpp makes
 * the speech.
 *
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __IMBE_DECODER_H__
#define __IMBE_DECODER_H__

#include <stdint.h>
#include <string.h>

#include "mbe_speech.hpp"
#include "p25_air.hpp"

namespace dv {

struct ImbeErrors {
    uint8_t first{0};  // corrected in c0
    uint8_t fifth{0};  // in c4
    uint8_t total{0};
};

/* Undoes the error correction: 18 bytes to 88 bits, one a byte. */
inline ImbeErrors imbe_channel(const uint8_t* in, uint8_t* bits) {
    /* Hamming(15,11): each check covers the bits of its mask. */
    static constexpr uint16_t kCheck[4] = {0x7F08, 0x78E4, 0x66D2, 0x55B1};
    ImbeErrors errors;
    int at = 0;
    const auto take = [&](const int count) {
        uint32_t v = 0;
        for (int i = 0; i < count; i++, at++) v = v << 1 | (in[at >> 3] >> (7 - (at & 7)) & 1);
        return v;
    };
    const auto put = [&](const uint32_t v, const int count) {
        for (int i = count - 1; i >= 0; i--) *bits++ = v >> i & 1;
    };
    uint32_t scramble = 0;
    const auto mask = [&](const int count) {
        uint32_t v = 0;
        for (int i = 0; i < count; i++) {
            scramble = (173 * scramble + 13849) & 0xFFFF;
            v = v << 1 | scramble >> 15;
        }
        return v;
    };
    for (int word = 0; word < 4; word++) {
        int wrong;
        const uint32_t v = take(23), m = word ? mask(23) : 0;
        const uint32_t data = golay23(v ^ m, wrong) >> 11;
        if (!word) {
            errors.first = wrong;
            scramble = data << 4;
        }
        errors.total += wrong;
        put(data, 12);
    }
    for (int word = 4; word < 7; word++) {
        uint32_t v = take(15);
        v ^= mask(15);
        const auto checks = [](const uint32_t x) {
            int s = 0;
            for (const uint16_t c : kCheck) s = s << 1 | (__builtin_popcount(x & c) & 1);
            return s;
        };
        if (const int s = checks(v)) {
            int i = 0;
            while (checks(1u << i) != s) i++;  // a perfect code: every sum is that of one bit
            v ^= 1u << i;
            errors.total++;
            if (word == 4) errors.fifth = 1;
        }
        put(v >> 4, 11);
    }
    put(take(7), 7);
    return errors;
}

class ImbeDecoder : MbeSpeech {
   public:
    using MbeSpeech::kSamples;

    ImbeDecoder() { reset(); }

    void reset() {
        restart(2 * 32056047, 30);  // the standard's start, 0.02985 pi
        error_rate_ = 0;
    }

    void decode(const uint8_t* bits, const ImbeErrors& errors, int16_t* out) {
        error_rate_ = 0.95f * error_rate_ + 0.000365f * errors.total;
        Model now;
        const bool usable = !(errors.first >= 2 && errors.total >= 10 + 40 * error_rate_) && read(bits, now);
        if (usable) {
            repeats_ = 0;
        } else {
            now = last_;
            repeats_++;
        }
        if (repeats_ > 3 || error_rate_ > 0.0875f) {
            restart(2 * 32056047, 30);
            memset(out, 0, kSamples * sizeof(*out));
            return;
        }
        last_ = now;
        speak(now, errors.total, errors.fifth, out);
    }

   private:
    // False if it is no speech: silence, or a pitch that does not exist.
    bool read(const uint8_t* bits, Model& m) const {
#include "imbe_tables.inc"
        unsigned pitch = 0;
        for (int i = 0; i < 6; i++) pitch = pitch << 1 | bits[i];
        pitch = pitch << 2 | bits[85] << 1 | bits[86];
        if (pitch > 207) return false;
        const unsigned divisor = 2 * pitch + 79;
        m.step = 4294967296.0f * 4 / divisor;
        const int count = 9254 * ((divisor + 2) / 8) / 10000;
        m.count = count;
        const int bands = count < 37 ? (count + 2) / 3 : 12;

        uint8_t width[kMax + 2];  // of b3 ...
        int at = 0;
        for (int l = 9; l < count; l++) at += l - 1;
        for (int i = 0; i < count - 1; i++, at++) width[3 + i] = kBits[at >> 1] >> (at & 1 ? 0 : 4) & 15;

        /* After the pitch come the top 3 bits of b2, then the bits of b3 on, all their highest first; after 39 of
         * them the voicing and two more of b2. The last one of b2 is at the end. */
        uint16_t value[kMax + 2]{};
        uint16_t voicing = 0;
        const uint8_t* in = bits + 6;
        for (int i = 0; i < 3; i++) value[2] = value[2] << 1 | *in++;
        int seen = 0;
        for (int b = 9; b >= 0; b--)
            for (int i = 3; i <= count + 1; i++) {
                if (b >= width[i]) continue;
                value[i] = value[i] << 1 | *in++;
                if (++seen != 39) continue;
                for (int k = 0; k < bands; k++) voicing = voicing << 1 | *in++;
                for (int k = 0; k < 2; k++) value[2] = value[2] << 1 | *in++;
            }
        value[2] = value[2] << 1 | *in;
        for (int l = 1; l <= count; l++) {
            const int band = (l + 2) / 3 < bands ? (l + 2) / 3 : bands;
            m.voiced[l] = voicing >> (bands - band) & 1;
        }

        // Each coefficient has a uniform quantizer: a step for its bits times a spread for its place.
        static constexpr float kStep[11] = {0, 1.2f, 0.85f, 0.65f, 0.4f, 0.28f, 0.15f, 0.08f, 0.04f, 0.02f, 0.01f};
        static constexpr float kGainSpread[5] = {0.31f, 0.201f, 0.168f, 0.145f, 0.132f};
        static constexpr float kSpread[9] = {0.307f, 0.241f, 0.207f, 0.19f, 0.179f, 0.173f, 0.165f, 0.17f, 0.17f};
        const auto level = [&](const int i, const float spread) {
            const int n = width[i];
            return n ? kStep[n] * spread * (value[i] - (1 << (n - 1)) + 0.5f) : 0.0f;
        };
        float gain[6] = {kGain[value[2]]}, mean[6];
        for (int i = 0; i < 5; i++) gain[i + 1] = level(3 + i, kGainSpread[i]);
        inverse_dct(gain, mean, 6);
        float change[kMax + 2];
        int l = 1, b = 8;
        for (int block = 0; block < 6; block++) {
            const int n = (count + block) / 6;
            float c[10] = {mean[block]};
            for (int k = 1; k < n; k++) c[k] = level(b++, kSpread[k - 1]);
            inverse_dct(c, change + l, n);
            l += n;
        }

        predict(m, change, count <= 15 ? 0.4f : count <= 24 ? 0.03f * count - 0.05f : 0.7f, 0);
        return true;
    }
};

}  // namespace dv

#endif
