/*
 * AMBE+2 speech decoder, 3600x2450: 72 channel bits to 20 ms of speech. For DMR, and NXDN at half rate.
 * No Mayhem headers, so the PC tests run exactly this code. mbe_speech.hpp makes the speech.
 *
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __AMBE_DECODER_H__
#define __AMBE_DECODER_H__

#include <stdint.h>
#include <string.h>

#include "ambe_codec.hpp"
#include "mbe_speech.hpp"

namespace dv {

// The numbers of a frame as harmonics. The encoder follows with the same code what the decoder will have.
class AmbeModel : protected MbeSpeech, protected AmbeTables {
   protected:
    void start() {
        restart(64112094, 30);  // as IMBE
        gain_ = 0;
    }

    // False if it is no speech.
    bool read(const uint8_t* bits, Model& m) {
        uint16_t b[kIndices]{};
        each_bit([&](const int index, const int at) { b[index] = b[index] << 1 | bits[at]; });
        const bool silence = b[0] == 124 || b[0] == 125;
        if (b[0] >= 120 && !silence) return false;
        const float turns = silence ? 1.0f / 32 : kPitch[b[0]] * 1e-6f;
        m.step = 4294967296.0f * turns;
        const int count = silence ? 14 : count_of(b[0]);
        m.count = count;
        const int voiced = silence || b[1] > 15 ? 0 : kVoiced[b[1]];
        for (int l = 1; l <= count; l++) m.voiced[l] = voiced >> static_cast<int>(16 * l * turns) & 1;

        constexpr float kUnit = 1.0f / 4096;
        gain_ = kGain[b[2]] * kUnit + 0.5f * gain_;

        // The shape: 8 values, two for each block of harmonics, and up to 4 more for each.
        float g[8] = {0}, r[8];
        int shape[7];
        kAmbePacked.read24(b[3], shape);
        kAmbePacked.read58(b[4], shape + 3);
        for (int i = 0; i < 7; i++) g[1 + i] = shape[i] * kUnit;
        inverse_dct(g, r, 8);
        float change[kMax + 2], mean = 0;
        int length[4], l = 1;
        blocks(count, length);
        for (int i = 0; i < 4; i++) {
            float c[18]{0.5f * (r[2 * i] + r[2 * i + 1]), 0.35355339f * (r[2 * i] - r[2 * i + 1])};
            const int16_t* more = hoc(i, b[5 + i]);
            for (int k = 2; k < length[i] && k < 6; k++) c[k] = more[k - 2] * kUnit;
            inverse_dct(c, change + l, length[i]);
            mean += c[0] * length[i];  // the others add up to nothing
            l += length[i];
        }
        predict(m, change, 0.65f, gain_ - 0.5f * log2_of(count) - mean / count);
        const float quieter = unvoiced(turns);
        for (int i = 1; i <= count; i++)
            if (!m.voiced[i]) m.size[i] *= quieter;
        return true;
    }

    // Of 9 to 56.
    static float log2_of(const int n) {
        int whole = 5;
        while (n < 1 << whole) whole--;
        const float x = static_cast<float>(n) / (1 << whole), y = (x - 1) / (x + 1), z = y * y;
        return whole + 2.8853901f * y * (1 + z * (0.33333333f + z * (0.2f + z * 0.14285714f)));
    }

    float gain_{0};  // log2
};

class AmbeDecoder : AmbeModel {
   public:
    using MbeSpeech::kSamples;

    AmbeDecoder() { reset(); }

    void reset() {
        start();
        error_rate_ = 0;
    }

    // `key`: 49 bits to XOR with, from the highest of the first byte on, or null.
    void decode(const uint8_t* frame, const uint8_t* key, int16_t* out) {
        uint8_t bits[AmbeFrame::kBits];
        const auto errors = AmbeFrame::unpack(frame, bits);
        for (int i = 0; key && i < AmbeFrame::kBits; i++) bits[i] ^= key[i >> 3] >> (7 - (i & 7)) & 1;

        error_rate_ = 0.95f * error_rate_ + 0.001064f * errors.total;
        const bool usable = errors.first < 4 && !(errors.first >= 2 && errors.total >= 6);
        if (usable && tone(bits, out)) return;
        Model now;
        if (usable && read(bits, now)) {
            repeats_ = 0;
        } else {
            now = last_;
            repeats_++;
        }
        if (repeats_ > 3 || error_rate_ > 0.096f) {
            start();
            memset(out, 0, kSamples * sizeof(*out));
            return;
        }
        last_ = now;
        speak(now, errors.total, false, out);
    }

   private:
    /* A frame can be a tone instead: 6 ones, the upper 6 bits of its level, its number four times, the last bit of
     * the level, 4 zeros. */
    bool tone(const uint8_t* bits, int16_t* out) {
        const auto take = [&](const int at, const int count) {
            int v = 0;
            for (int i = 0; i < count; i++) v = v << 1 | bits[at + i];
            return v;
        };
        if (take(0, 6) != 63) return false;
        const int number = take(12, 8);
        if (take(20, 8) != number || take(28, 8) != number || take(36, 8) != number) return false;
        int hz[2] = {0, 0};
        if (number >= 5 && number <= 122) {
            hz[0] = number * 125 / 4;
        } else if (number >= 128 && number < 144) {
            static constexpr uint16_t kRow[4] = {697, 770, 852, 941}, kColumn[4] = {1209, 1336, 1477, 1633};
            static constexpr uint8_t kKey[16] = {13, 0, 1, 2, 4, 5, 6, 8, 9, 10, 3, 7, 11, 15, 12, 14};  // 0 - 9, A - D, *, #
            const int key = kKey[number - 128];
            hz[0] = kRow[key >> 2], hz[1] = kColumn[key & 3];
        } else if (number >= 160 && number < 164) {  // dial, ring, busy, another dial tone
            static constexpr uint16_t kCall[4][2] = {{350, 440}, {440, 480}, {480, 620}, {350, 490}};
            hz[0] = kCall[number - 160][0], hz[1] = kCall[number - 160][1];
        } else {
            return false;
        }
        const int level = take(6, 6) << 1 | bits[44];
        const float size = 32767 * power2((level - 127) * kToneStep);
        for (int i = 0; i < kSamples; i++) {
            float x = 0;
            for (int k = 0; k < 2; k++) {
                if (!hz[k]) continue;
                tone_phase_[k] += static_cast<uint32_t>(hz[k]) * 536871;  // 2^32 / 8000
                x += size * sine(tone_phase_[k]);
            }
            out[i] = clip(x);
        }
        repeats_ = 0;
        return true;
    }
    static constexpr float kToneStep = 0.118f;  // of log2: 0.71 dB

    uint32_t tone_phase_[2]{};
};

}  // namespace dv

#endif
