/*
 * AMBE+2 speech encoder, 3600x2450: 20 ms of speech to 72 channel bits. The counterpart of ambe_decoder.hpp, which the tests
 * make their calls with. No app uses it: it has not been fitted to the radio's processor. It is 60 ms behind.
 *
 * The quantizer is given by the format, how to find the numbers is not. Here: pitch from the correlation of the signal
 * with itself, as a path over several frames; then the spectrum is compared with that of a voice of this pitch, and
 * where they agree it is voiced.
 *
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __AMBE_ENCODER_H__
#define __AMBE_ENCODER_H__

#include <math.h>
#include <stdint.h>
#include <string.h>

#include "ambe_decoder.hpp"

namespace dv {

class AmbeEncoder : AmbeModel {
   public:
    using MbeSpeech::kSamples;
    static constexpr int kDelay = 3;  // frames

    AmbeEncoder() {
        for (int n = 0; n <= kHalf; n++) window_[n] = 0.54f + 0.46f * cosf(kPi * n / (kHalf + 1));
        for (int n = -kHalf; n <= kHalf; n++) window_power_ += window_[abs(n)] * window_[abs(n)];
        for (int i = 0; i <= kLobe * kFine; i++) {
            float sum = window_[0];
            for (int n = 1; n <= kHalf; n++) sum += 2 * window_[n] * cosf(2 * kPi * n * i / (kBins * kFine));
            lobe_[i] = sum;
        }
        for (int i = 0; i < kBins; i++) turn_[i] = cosf(2 * kPi * i / kBins);
        reset();
    }

    void reset() {
        start();
        memset(history_, 0, sizeof(history_));
        memset(best_, 0, sizeof(best_));
        memset(from_, 0, sizeof(from_));
        before_ = filtered_ = 0;
        frames_ = 0;
    }

    // False for the first kDelay frames, which give nothing yet.
    bool encode(const int16_t* in, uint8_t* out) {
        memmove(history_, history_ + kSamples, sizeof(history_) - kSamples * sizeof(float));
        for (int i = 0; i < kSamples; i++) {
            filtered_ = 0.97f * filtered_ + in[i] - before_;  // without what is under 40 Hz
            before_ = in[i];
            history_[kHistory - kSamples + i] = filtered_;
        }
        const int pitch = track();
        if (frames_ < kDelay) {
            frames_++;
            return false;
        }
        uint8_t index_bits[AmbeFrame::kBits];
        uint16_t b[kIndices];
        analyse(pitch, b);
        int left[kIndices];
        for (int i = 0; i < kIndices; i++) left[i] = kUpper[i] + kLower[i];
        each_bit([&](const int index, const int at) { index_bits[at] = b[index] >> --left[index] & 1; });
        Model now;
        read(index_bits, now);
        last_ = now;
        AmbeFrame::pack(index_bits, out);
        return true;
    }

   private:
    static constexpr float kPi = 3.14159265f;
    static constexpr int kAhead = 2;     // frames of pitch beyond the one that is encoded
    static constexpr int kHalf = 140;    // of the analysis window, to each side of its middle
    static constexpr int kBins = 512;
    static constexpr int kLobe = 6;      // bins to each side of a harmonic where the window's spectrum counts
    static constexpr int kFine = 16;     // its table's steps per bin
    static constexpr float kSpread = 3.0f;  // bins that a harmonic fills
    static constexpr int kPitches = 120;
    static constexpr int kReach = 200;   // of the pitch search, to each side
    static constexpr int kHistory = (kAhead + 1) * kSamples + 2 * kReach;

    // Where the middle of the window is for the frame this many behind the newest.
    const float* middle(const int behind) const { return history_ + kHistory - kReach - 1 - behind * kSamples; }

    // The pitch (b0) of the frame kAhead behind the newest, on the best path up to the newest.
    int track() {
        memmove(from_, from_ + 1, sizeof(from_) - sizeof(from_[0]));
        const float* x = middle(0);
        // How alike the signal is to itself a whole number of samples later.
        static constexpr int kLags = 126;
        float alike[kLags + 1]{};
        float low[2 * kReach + 1];  // below about 1 kHz, where the pitch shows best
        for (int n = -kReach; n <= kReach; n++) {
            float sum = 0;
            int count = 0;
            for (int k = -2; k <= 2; k++)
                if (n + k >= -kReach && n + k <= kReach) sum += x[n + k], count++;
            low[n + kReach] = sum / count;
        }
        for (int lag = 18; lag <= kLags; lag++) {
            float ab = 0, aa = 1000, bb = 1000;
            const int reach = lag < 60 ? 100 : 40 + lag;  // enough periods, but no more
            for (int n = -reach; n < reach; n++) {
                const int i = n - lag / 2 + kReach;
                if (i < 0 || i + lag > 2 * kReach) continue;
                ab += low[i] * low[i + lag], aa += low[i] * low[i], bb += low[i + lag] * low[i + lag];
            }
            alike[lag] = ab / sqrtf(aa * bb);
        }
        float now[kPitches];
        for (int i = 0; i < kPitches; i++) {
            const float lag = 1e6f / kPitch[i];
            const int whole = static_cast<int>(lag);
            const float part = lag - whole;
            // Twice the period fits just as well: prefer the shorter.
            const float fit = (1 - part) * alike[whole] + part * alike[whole + 1] - 0.0006f * i;
            float most = -1e9f;
            int at = i;
            for (int k = 0; k < kPitches; k++) {
                const float way = abs(i - k) * 0.012f;  // a step is 1.5 %
                const float sum = best_[k] - (way < 0.5f ? way : 0.5f);
                if (sum > most) most = sum, at = k;
            }
            now[i] = 0.9f * most + fit;
            from_[kAhead][i] = at;
        }
        memcpy(best_, now, sizeof(best_));
        int at = 0;
        for (int i = 1; i < kPitches; i++)
            if (best_[i] > best_[at]) at = i;
        for (int i = kAhead; i > 0; i--) at = from_[i][at];
        return at;
    }

    float lobe(const float bins) const {
        const float x = fabsf(bins) * kFine;
        const int i = static_cast<int>(x);
        return i >= kLobe * kFine ? 0 : lobe_[i] + (x - i) * (lobe_[i + 1] - lobe_[i]);
    }

    void spectrum() {
        const float* x = middle(kAhead);
        float even[kHalf + 1], odd[kHalf + 1];
        for (int n = 0; n <= kHalf; n++) {
            even[n] = (n ? x[n] + x[-n] : x[0]) * window_[n];
            odd[n] = (x[n] - x[-n]) * window_[n];
        }
        for (int i = 0; i <= kBins / 2; i++) {
            float re = 0, im = 0;
            for (int n = 0; n <= kHalf; n++) {
                const int at = i * n & (kBins - 1);
                re += even[n] * turn_[at];
                im -= odd[n] * turn_[(at - kBins / 4) & (kBins - 1)];
            }
            re_[i] = re, im_[i] = im;
        }
    }

    struct Band {
        float energy;  // of the bins around the harmonic
        float rest;    // what is left of it without the harmonic
    };
    Band band(const int l, const float turns) const {
        const float centre = l * turns * kBins, half = 0.5f * turns * kBins;
        int a = static_cast<int>(ceilf(centre - half)), b = static_cast<int>(ceilf(centre + half));
        if (b > kBins / 2) b = kBins / 2;
        float re = 0, im = 0, shape = 0, energy = 1e-3f;
        for (int i = a; i < b; i++) {
            const float w = lobe(i - centre);
            re += re_[i] * w, im += im_[i] * w, shape += w * w;
            energy += re_[i] * re_[i] + im_[i] * im_[i];
        }
        if (shape <= 0) return {energy, energy};
        return {energy, energy - (re * re + im * im) / shape};
    }

    // Narrow bands, of which few bins are independent, fit anything better: even noise leaves only this part of itself.
    float leeway(const float turns) const { return 1 - kSpread / (turns * kBins); }

    // How much of the lower spectrum a voice of this pitch does not explain.
    float misfit(const int pitch) const {
        const float turns = kPitch[pitch] * 1e-6f;
        float rest = 0, energy = 0;
        for (int l = 1; l <= count_of(pitch) && l * turns < 0.25f; l++) {
            const Band x = band(l, turns);
            rest += x.rest, energy += x.energy;
        }
        return rest / energy / leeway(turns);
    }

    template <int N, int D>
    static int nearest(const int16_t (&table)[N][D], const float* wanted, const int dimensions) {
        int at = 0;
        float least = 1e30f;
        for (int i = 0; i < N; i++) {
            float sum = 0;
            for (int k = 0; k < dimensions; k++) {
                const float d = wanted[k] - table[i][k] * (1.0f / 4096);
                sum += d * d;
            }
            if (sum < least) least = sum, at = i;
        }
        return at;
    }

    void analyse(const int rough, uint16_t* b) {
        spectrum();
        int pitch = rough;
        float least = 1e30f;
        for (int i = rough - 4; i <= rough + 4; i++) {
            if (i < 0 || i >= kPitches) continue;
            const float x = misfit(i) + 0.002f * abs(i - rough);
            if (x < least) least = x, pitch = i;
        }
        b[0] = pitch;
        const float turns = kPitch[pitch] * 1e-6f;
        const int count = count_of(pitch);

        Band bands[kMax + 2];
        float rest[8]{}, energy[8]{}, total = 0;
        for (int l = 1; l <= count; l++) {
            bands[l] = band(l, turns);
            const int k = static_cast<int>(16 * l * turns);
            rest[k] += bands[l].rest, energy[k] += bands[l].energy;
            total += bands[l].energy;
        }
        // Of the patterns there are, the one that does least harm.
        float harm = 1e30f;
        for (int i = 0; i < 17; i++) {
            const int pattern = i < 16 ? kVoiced[i] : 0;
            float sum = 0;
            for (int k = 0; k < 8; k++) {
                const float limit = 0.45f - 0.015f * k;
                const float wrong = rest[k] / (energy[k] + 1e-9f) / leeway(turns) - limit;  // > 0: noise
                if ((pattern >> k & 1) == (wrong > 0)) sum += fabsf(wrong) * sqrtf(energy[k] / total);
            }
            if (sum < harm) harm = sum, b[1] = i;
        }

        // The number sent stands for the same power, voiced or not.
        Model m;
        m.step = 4294967296.0f * turns;
        m.count = count;
        float wanted[kMax + 2], mean = 0;
        for (int l = 1; l <= count; l++) {
            // By its power: a voice that changes within the window is no exact sinusoid, and would come out too quiet.
            float size = sqrtf(bands[l].energy / (kBins * window_power_));
            if (size < 0.25f) size = 0.25f;
            wanted[l] = log2f(size);
            mean += wanted[l] / count;
        }
        const float gain = mean + 0.5f * log2f(count) - 0.5f * gain_;
        b[2] = 0;
        for (int i = 1; i < 32; i++)
            if (fabsf(kGain[i] * (1.0f / 4096) - gain) < fabsf(kGain[b[2]] * (1.0f / 4096) - gain)) b[2] = i;

        // What the decoder will not expect from the last frame, block by block.
        const float none[kMax + 2]{};
        predict(m, none, 0.65f, 0);
        int length[4], l = 1;
        blocks(count, length);
        float c[4][18], r[8], g[8];
        for (int i = 0; i < 4; i++) {
            const int n = length[i];
            for (int k = 0; k < n; k++) {
                c[i][k] = 0;
                for (int j = 0; j < n; j++) c[i][k] += (wanted[l + j] - mean - m.log2[l + j]) * cosf(kPi * k * (j + 0.5f) / n) / n;
            }
            r[2 * i] = c[i][0] + 1.41421356f * c[i][1];
            r[2 * i + 1] = c[i][0] - 1.41421356f * c[i][1];
            l += n;
        }
        for (int k = 0; k < 8; k++) {
            g[k] = 0;
            for (int i = 0; i < 8; i++) g[k] += r[i] * cosf(kPi * k * (i + 0.5f) / 8) / 8;
        }
        b[3] = nearest(kPrba24, g + 1, 3);
        b[4] = nearest(kPrba58, g + 4, 4);
        const auto more = [&](const int i) { return length[i] - 2 < 4 ? length[i] - 2 : 4; };
        b[5] = nearest(kHoc5, c[0] + 2, more(0));
        b[6] = nearest(kHoc6, c[1] + 2, more(1));
        b[7] = nearest(kHoc7, c[2] + 2, more(2));
        b[8] = nearest(kHoc8, c[3] + 2, more(3));
    }

    float window_[kHalf + 1], window_power_{0}, lobe_[kLobe * kFine + 1], turn_[kBins];
    float history_[kHistory];
    float before_, filtered_;
    float best_[kPitches];
    uint8_t from_[kAhead + 1][kPitches];
    float re_[kBins / 2 + 1], im_[kBins / 2 + 1];
    int frames_;
};

}  // namespace dv

#endif
