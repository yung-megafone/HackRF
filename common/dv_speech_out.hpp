/*
 * Speech from the decoder, which comes in 180 ms lumps, as a steady 48 kHz stream, all callers
 * about equally loud.
 * One thread writes, another reads. No Mayhem headers.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __DV_SPEECH_OUT_H__
#define __DV_SPEECH_OUT_H__

#include <atomic>
#include <cstdint>

namespace dv {

// kStartMs: how long the sound waits for more speech to come, so that it does not run out between two lumps.
template <int kStartMs = 40>
class SpeechOut {
   public:
    static constexpr int kUp = 6;  // 8 kHz to 48 kHz

    SpeechOut() {
        // Low-pass at 3.8 kHz: sinc times a Hann window, as kUp sets of kTaps.
        constexpr float pi = 3.14159265f;
        constexpr int n = kUp * kTaps;
        for (int i = 0; i < n; i++) {
            const float t = i - (n - 1) / 2.0f;
            const float x = 2 * pi * 3800 / 48000 * t;
            const float window = 0.5f + 0.5f * sine(pi / 2 + 2 * pi * t / n);
            taps_[i % kUp][i / kUp] = kUp * 2 * 3800 / 48000.0f * sine(x) / x * window;
        }
    }

    // Writer. Speech that does not fit is dropped.
    void write(const int16_t* samples, const int count) {
        uint32_t w = written_.load(std::memory_order_relaxed);
        const uint32_t r = read_.load(std::memory_order_acquire);
        const float gain = gain_, wanted = follow_level(samples, count);
        // Louder over the whole block, quieter within 2 ms: speech must not be clipped.
        const int ramp = wanted > gain ? count : 16;
        for (int i = 0; i < count && w - r < kSize; i++) {
            const float x = samples[i] * (i < ramp ? gain + (wanted - gain) * i / ramp : wanted);
            fifo_[w++ % kSize] = x > 32767 ? 32767 : x < -32768 ? -32768 : static_cast<int16_t>(x);
        }
        written_.store(w, std::memory_order_release);
    }

    // Reader, `count` samples at 48 kHz. Returns false if all of them are silence.
    bool read(int16_t* out, const int count) {
        const uint32_t waiting = written_.load(std::memory_order_acquire) - read_.load(std::memory_order_relaxed);
        if (!playing_ && waiting) {
            // Start late, so that the next lump comes before this one runs out.
            delay_ += count;
            if (delay_ >= kDelay) {
                playing_ = true;
                tail_ = kTaps;
            }
        }
        if (!playing_ && !tail_) {
            for (int i = 0; i < count; i++) out[i] = 0;
            return false;
        }
        for (int i = 0; i < count; i++) {
            if (phase_ == 0) next();
            float sum = 0;
            for (int k = 0; k < kTaps; k++) sum += taps_[phase_][k] * line_[(at_ + k) % kTaps];
            out[i] = sum > 32767 ? 32767 : sum < -32768 ? -32768 : static_cast<int16_t>(sum);
            phase_ = (phase_ + 1) % kUp;
        }
        return true;
    }

   private:
    static constexpr uint32_t kSize = 4096;  // half a second
    static constexpr int kTaps = 12;
    static constexpr int kDelay = 48000 * kStartMs / 1000;

    static constexpr float kLoud = 20000;   // where peaks end up
    static constexpr float kMaxGain = 16;   // 24 dB
    static constexpr float kPause = 100;    // lower peaks are no speech, and must not be raised
    static constexpr float kFall = 0.98f;   // per block of 20 ms: 9 dB a second

    // Writer. The gain for this block.
    float follow_level(const int16_t* samples, const int count) {
        float peak = 0;
        for (int i = 0; i < count; i++) {
            const float x = samples[i] < 0 ? -static_cast<float>(samples[i]) : samples[i];
            if (x > peak) peak = x;
        }
        if (peak > kPause) {
            level_ = peak > level_ * kFall ? peak : level_ * kFall;
            gain_ = kLoud / level_ < kMaxGain ? kLoud / level_ : kMaxGain;
        }
        return gain_;
    }

    static float sine(float x) {
        constexpr float pi = 3.14159265f;
        while (x > pi) x -= 2 * pi;
        while (x < -pi) x += 2 * pi;
        float term = x, sum = x;
        for (int k = 2; k < 18; k += 2) {
            term *= -x * x / static_cast<float>(k * (k + 1));
            sum += term;
        }
        return sum;
    }

    void next() {
        at_ = (at_ + kTaps - 1) % kTaps;
        const uint32_t r = read_.load(std::memory_order_relaxed);
        if (playing_ && written_.load(std::memory_order_acquire) != r) {
            line_[at_] = fifo_[r % kSize];
            read_.store(r + 1, std::memory_order_release);
            return;
        }
        // Ran out: let the filter ring out, then wait for enough again.
        playing_ = false;
        delay_ = 0;
        line_[at_] = 0;
        if (tail_) tail_--;
    }

    float level_{kLoud / 4};
    float gain_{4};

    float taps_[kUp][kTaps];
    float line_[kTaps]{};
    int at_{0};
    int phase_{0};
    int delay_{0};
    int tail_{0};
    bool playing_{false};

    int16_t fifo_[kSize]{};
    std::atomic<uint32_t> written_{0}, read_{0};
};

}  // namespace dv

#endif
