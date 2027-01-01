/*
 * IMBE speech decoder of P25 Phase 1 (TIA-102.BABA): 144 channel bits to 20 ms of speech.
 * No Mayhem headers, so the PC tests run exactly this code. Written for the Cortex-M4: single precision, no tables
 * but the quantizer's, no library functions.
 *
 * The quantizer and the order of the bits are as in mbelib (ISC licence: see imbe_tables.inc). Speech is made as the
 * standard describes it: voiced harmonics as sinusoids, unvoiced bands as filtered noise, amplitudes smoothed while
 * there are many bit errors.
 *
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __IMBE_DECODER_H__
#define __IMBE_DECODER_H__

#include <stdint.h>
#include <string.h>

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

class ImbeDecoder {
   public:
    static constexpr int kSamples = 160;  // 20 ms

    ImbeDecoder() {
        for (int i = 0; i < 128; i++) cos_[i] = cosine(static_cast<uint32_t>(i) << 24);
        reset();
    }

    void reset() {
        last_ = Model{};
        last_.step = 2 * 32056047;  // the standard's start, 0.02985 pi
        last_.count = 30;
        drawn_ = last_;
        memset(phase_, 0, sizeof(phase_));
        memset(smooth_phase_, 0, sizeof(smooth_phase_));
        memset(tail_, 0, sizeof(tail_));
        error_rate_ = 0;
        loudness_ = 75000;
        limit_ = 20480;
        repeats_ = 0;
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
            const float rate = error_rate_;
            reset();
            error_rate_ = rate;
            memset(out, 0, kSamples * sizeof(*out));
            return;
        }
        last_ = now;
        enhance(now, errors);

        memset(sum_, 0, sizeof(sum_));
        noise(now);
        harmonics(now);
        drawn_ = now;
        for (int i = 0; i < kSamples; i++) {
            const float x = sum_[i];
            out[i] = x > 32767 ? 32767 : x < -32767 ? -32767 : static_cast<int16_t>(x);
        }
    }

   private:
    static constexpr int kMax = 56;   // harmonics
    static constexpr int kFade = 105; // the synthesis window: 1 up to 55 samples from its middle, then down to 0

    struct Model {
        uint32_t step{0};  // pitch, 2^32 = one turn per sample
        int count{0};      // of harmonics
        bool voiced[kMax + 2]{};
        float log2[kMax + 2]{};
        float size[kMax + 2]{};
    };

    static constexpr float kTurn = 1.0f / 4294967296.0f;

    static float window(const int n) { return n <= 55 ? 1.0f : n >= kFade ? 0.0f : 0.02f * (kFade - n); }

    static float root(const float x) { return __builtin_sqrtf(x); }

    static float cosine(const uint32_t phase) {
        // Folded to a quarter turn, where the series needs few terms.
        int32_t p = static_cast<int32_t>(phase);
        if (p < 0) p = p == INT32_MIN ? INT32_MAX : -p;
        const bool far = p > 1 << 30;
        if (far) p = INT32_MAX - p;
        const float x = p * 1.46291808e-9f, y = x * x;  // 2 pi / 2^32
        const float c = 1 - y * (0.5f - y * (4.16666418e-2f - y * (1.38888360e-3f - y * 2.47609e-5f)));
        return far ? -c : c;
    }
    static float sine(const uint32_t phase) { return cosine(phase - (1u << 30)); }

    static float power2(const float x) {
        const int whole = static_cast<int>(x + 128) - 128;
        const float f = (x - whole) * 0.69314718f;
        const float y = 1 + f * (1 + f * (0.5f + f * (0.16666667f + f * (4.1666667e-2f + f * (8.3333333e-3f + f * 1.3888889e-3f)))));
        const union {
            uint32_t i;
            float f;
        } scale{static_cast<uint32_t>(whole + 127) << 23};
        return y * scale.f;
    }

    uint32_t random() { return seed_ = seed_ * 1664525 + 1013904223; }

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

        // That was the change from the last frame, whose harmonics are stretched to fit.
        const float keep = count <= 15 ? 0.4f : count <= 24 ? 0.03f * count - 0.05f : 0.7f;
        float total = 0;
        for (int i = 1; i <= count; i++) {
            const int k = last_.count * i / count;
            const float part = static_cast<float>(last_.count * i - k * count) / count;
            const auto old = [&](const int j) { return last_.log2[j < 1 ? 1 : j > last_.count ? last_.count : j]; };
            m.log2[i] = keep * ((1 - part) * old(k) + part * old(k + 1));
            total += m.log2[i];
        }
        total /= count;
        for (int i = 1; i <= count; i++) {
            float x = m.log2[i] + change[i] - total;
            x = x < -20 ? -20 : x > 20 ? 20 : x;  // only after bit errors
            m.log2[i] = x;
            m.size[i] = power2(x);
        }
        return true;
    }

    static void inverse_dct(const float* in, float* out, const int n) {
        const uint32_t half = 0x80000000u / n;  // pi / n
        for (int j = 0; j < n; j++) {
            float s = in[0];
            for (int k = 1; k < n; k++) s += 2 * in[k] * cosine(half / 2 * (2 * j + 1) * k);
            out[j] = s;
        }
    }

    // Brings out the formants, keeps the energy, and holds back what bit errors made too loud.
    void enhance(Model& m, const ImbeErrors& errors) {
        float energy = 0, slope = 0;
        for (int l = 1; l <= m.count; l++) {
            const float e = m.size[l] * m.size[l];
            energy += e;
            slope += e * cosine(m.step * l);
        }
        const float a = energy * energy, b = slope * slope;
        if (a - b > 1e-6f * a && energy > 0) {
            const float scale = 0.96f * 0.5f / (m.step * kTurn * energy * (a - b));
            float after = 0;
            for (int l = 1; l <= m.count; l++) {
                if (8 * l > m.count) {
                    const float x = scale * (a + b - 2 * energy * slope * cosine(m.step * l));
                    const float w = root(m.size[l] * root(x > 0 ? x : 0));
                    m.size[l] *= w > 1.2f ? 1.2f : w < 0.5f ? 0.5f : w;
                }
                after += m.size[l] * m.size[l];
            }
            const float gain = root(energy / after);
            for (int l = 1; l <= m.count; l++) m.size[l] *= gain;
        }

        loudness_ = 0.95f * loudness_ + 0.05f * energy;
        if (loudness_ < 10000) loudness_ = 10000;
        const bool good = error_rate_ <= 0.005f;
        if (!(good && errors.total <= 4)) {
            const float r = root(root(loudness_));  // ^ 1/4
            float most = r * root(r);               // ^ 3/8
            if (error_rate_ <= 0.0125f && !errors.fifth)
                most *= 45.255f * power2(-400.0f * error_rate_);
            else
                most *= 1.414f;
            for (int l = 1; l <= m.count; l++) m.voiced[l] |= m.size[l] > most;
        }
        float total = 0;
        for (int l = 1; l <= m.count; l++) total += m.size[l];
        limit_ = good && errors.total <= 6 ? 20480 : 6000 - 300 * errors.total + limit_;
        if (limit_ < 0) limit_ = 0;
        if (limit_ > 20480) limit_ = 20480;
        if (total > limit_)
            for (int l = 1; l <= m.count; l++) m.size[l] *= limit_ / total;
    }

    void harmonics(const Model& m) {
        const Model& old = drawn_;
        int noisy = 0;
        for (int l = 1; l <= m.count; l++) noisy += !m.voiced[l];
        uint32_t before[kMax + 1];
        memcpy(before, phase_, sizeof(before));
        for (int l = 1; l <= kMax; l++) {
            smooth_phase_[l] += (old.step + m.step) * (kSamples / 2) * l;
            phase_[l] = smooth_phase_[l];
            // Fewer voiced harmonics, less order in the phases of the upper ones.
            if (l > m.count / 4) phase_[l] += static_cast<int32_t>(random()) / m.count * noisy;
        }
        const int most = m.count > old.count ? m.count : old.count;
        const int32_t drift = m.step - old.step;
        const bool steady = static_cast<uint32_t>(drift < 0 ? -drift : drift) < m.step / 10;
        for (int l = 1; l <= most; l++) {
            const bool is = l <= m.count && m.voiced[l], was = l <= old.count && old.voiced[l];
            // A harmonic above the other frame's highest counts as voiced there, with size 0.
            const bool joins = l > old.count, leaves = l > m.count;
            const float to = is ? 2 * m.size[l] : 0, from = was ? 2 * old.size[l] : 0;
            if (!is && !was) continue;
            if (l < 8 && steady && (is || leaves) && (was || joins)) {
                // One sinusoid that moves from the old pitch and size to the new ones.
                const int32_t off = phase_[l] - before[l] - (old.step + m.step) * (kSamples / 2) * l;
                const int32_t bend = drift * l / kSamples;
                uint32_t p = before[l], step = old.step * l + off / kSamples + bend / 2;
                const float grow = (to - from) / kSamples;
                for (int n = 0; n < kSamples; n++, p += step, step += bend) sum_[n] += (from + grow * n) * cosine(p);
                continue;
            }
            if (was) sinusoid(from, before[l], old.step * l, 0);
            if (is) sinusoid(to, phase_[l] - m.step * l * (kFade - 1), m.step * l, kSamples - kFade + 1);
        }
    }

    // Under the window's second half (from sample 0), or its first (from 56).
    void sinusoid(const float size, const uint32_t phase, const uint32_t step, const int from) {
        float c = cosine(phase), s = sine(phase);
        const float cs = cosine(step), ss = sine(step);
        for (int i = 0; i < kFade - 1; i++) {
            sum_[from + i] += size * window(from ? kFade - 1 - i : i) * c;
            const float t = c * cs - s * ss;
            s = s * cs + c * ss;
            c = t;
        }
    }

    void noise(const Model& m) {
        for (int n = 0; n < kFade; n++) {
            const float w = window(n), other = window(kSamples - n);
            sum_[n] = w * tail_[n] / (w * w + other * other);
        }
        memset(tail_, 0, sizeof(tail_));
        bool any = false;
        for (int l = 1; l <= m.count; l++) any |= !m.voiced[l];
        if (!any) return;

        for (int i = 0; i < 256; i++) {
            const int n = i < 128 ? i : 256 - i;
            re_[i] = n < kFade ? window(n) * static_cast<int32_t>(random()) * kTurn : 0;
            im_[i] = 0;
        }
        transform();
        // Each unvoiced band gets its size, the rest of the spectrum goes. It is symmetric: only half is looked at.
        const float width = 256 * (m.step * kTurn);
        const auto edge = [&](const int l) {
            const float x = width * (l - 0.5f);
            const int i = static_cast<int>(x);
            return i < x ? i + 1 : i;
        };
        int next = 0;
        const auto clear = [&](const int end) {
            for (; next < end; next++) scale(next, 0);
        };
        for (int l = 1; l <= m.count; l++) {
            if (m.voiced[l]) continue;
            const int a = edge(l), b = edge(l + 1) < 128 ? edge(l + 1) : 128;
            clear(a);
            float power = 0;
            for (int i = a; i < b; i++) power += re_[i] * re_[i] + im_[i] * im_[i];
            // 146.6433: the standard's, from its analysis window.
            const float gain = power > 0 ? 146.6433f * m.size[l] * root((b - a) / power) : 0;
            for (; next < b; next++) scale(next, gain);
        }
        clear(129);
        // Back: the same transform gives the samples in reverse order.
        transform();
        for (int n = 0; n < kFade; n++) tail_[n] = re_[(256 - n) & 255] * (1.0f / 256);
        for (int n = kSamples - kFade; n < kSamples; n++) {
            const float w = window(kSamples - n), other = window(n);
            sum_[n] += w * re_[kSamples - n] * (1.0f / 256) / (w * w + other * other);
        }
    }

    void scale(const int i, const float gain) {
        re_[i] *= gain, im_[i] *= gain;
        if (i && i < 128) re_[256 - i] *= gain, im_[256 - i] *= gain;
    }

    // 256 point Fourier transform, in place.
    void transform() {
        for (int i = 0, j = 0; i < 256; i++) {
            if (i < j) {
                float t = re_[i];
                re_[i] = re_[j], re_[j] = t;
                t = im_[i];
                im_[i] = im_[j], im_[j] = t;
            }
            int bit = 128;
            while (j & bit) j ^= bit, bit >>= 1;
            j |= bit;
        }
        for (int half = 1; half < 256; half *= 2)
            for (int k = 0; k < half; k++) {
                const int turn = k * (128 / half);
                const float c = cos_[turn], s = turn < 64 ? cos_[64 - turn] : cos_[turn - 64];
                for (int i = k; i < 256; i += 2 * half) {
                    const int j = i + half;
                    const float x = re_[j] * c + im_[j] * s, y = im_[j] * c - re_[j] * s;
                    re_[j] = re_[i] - x, im_[j] = im_[i] - y;
                    re_[i] += x, im_[i] += y;
                }
            }
    }

    Model last_{};   // as received: the next one is sent as changes to it
    Model drawn_{};  // as it was made into speech
    uint32_t smooth_phase_[kMax + 1], phase_[kMax + 1];
    float cos_[128], re_[256], im_[256];
    float tail_[kFade], sum_[kSamples];
    float error_rate_, loudness_, limit_;
    uint32_t seed_{1};
    int repeats_;
};

}  // namespace dv

#endif
