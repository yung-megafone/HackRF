/*
 * Speech from harmonics, as the decoders of the MBE family have it in common: IMBE (P25 Phase 1) and AMBE+2 (DMR, NXDN).
 * Voiced harmonics as sinusoids, unvoiced bands as filtered noise, amplitudes smoothed while there are many bit errors,
 * as TIA-102.BABA describes it. No Mayhem headers, so the PC tests run exactly this code. Written for the Cortex-M4:
 * single precision, no tables, no library functions.
 *
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __MBE_SPEECH_H__
#define __MBE_SPEECH_H__

#include <stdint.h>
#include <string.h>

namespace dv {

class MbeSpeech {
   public:
    static constexpr int kSamples = 160;  // 20 ms

   protected:
    MbeSpeech() {
        for (int i = 0; i < 128; i++) cos_[i] = cosine(static_cast<uint32_t>(i) << 24);
    }

    // From the codec's first "last frame".
    void restart(const uint32_t step, const int count) {
        last_ = Model{};
        last_.step = step;
        last_.count = count;
        drawn_ = last_;
        memset(phase_, 0, sizeof(phase_));
        memset(smooth_phase_, 0, sizeof(smooth_phase_));
        memset(tail_, 0, sizeof(tail_));
        loudness_ = 75000;
        limit_ = 20480;
        repeats_ = 0;
    }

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

    static int16_t clip(const float x) { return x > 32767 ? 32767 : x < -32767 ? -32767 : static_cast<int16_t>(x); }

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

    /* `change` is what was sent: the difference to the last frame, whose harmonics are stretched to fit and count `keep`
     * times. Their mean does not count. */
    void predict(Model& m, const float* change, const float keep, const float offset) const {
        const int count = m.count;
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
            float x = m.log2[i] + change[i] - total + offset;
            x = x < -20 ? -20 : x > 20 ? 20 : x;  // only after bit errors
            m.log2[i] = x;
            m.size[i] = power2(x);
        }
    }

    static void inverse_dct(const float* in, float* out, const int n) {
        const uint32_t half = 0x80000000u / n;  // pi / n
        for (int j = 0; j < n; j++) {
            float s = in[0];
            for (int k = 1; k < n; k++) s += 2 * in[k] * cosine(half / 2 * (2 * j + 1) * k);
            out[j] = s;
        }
    }

    // `strong`: the errors were in bits that matter more.
    void speak(Model& m, const int errors, const bool strong, int16_t* out) {
        enhance(m, errors, strong);
        memset(sum_, 0, sizeof(sum_));
        noise(m);
        harmonics(m);
        drawn_ = m;
        for (int i = 0; i < kSamples; i++) out[i] = clip(sum_[i]);
    }

    Model last_{};  // as received: the next one is sent as changes to it
    float error_rate_{0};
    int repeats_{0};

   private:
    // Brings out the formants, keeps the energy, and holds back what bit errors made too loud.
    void enhance(Model& m, const int errors, const bool strong) {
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
        if (!(good && errors <= 4)) {
            const float r = root(root(loudness_));  // ^ 1/4
            float most = r * root(r);               // ^ 3/8
            if (error_rate_ <= 0.0125f && !strong)
                most *= 45.255f * power2(-400.0f * error_rate_);
            else
                most *= 1.414f;
            for (int l = 1; l <= m.count; l++) m.voiced[l] |= m.size[l] > most;
        }
        float total = 0;
        for (int l = 1; l <= m.count; l++) total += m.size[l];
        limit_ = good && errors <= 6 ? 20480 : 6000 - 300 * errors + limit_;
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

    Model drawn_{};  // as it was made into speech
    uint32_t smooth_phase_[kMax + 1], phase_[kMax + 1];
    float cos_[128], re_[256], im_[256];
    float tail_[kFade], sum_[kSamples];
    float loudness_, limit_;
    uint32_t seed_{1};
};

}  // namespace dv

#endif
