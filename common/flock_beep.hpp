/*
 * WTF: short beeps. The firmware's own ones end early: it counts their length in DMA transfers, whose size it changes meanwhile.
 * Here the sound hardware goes round a small buffer all the time. Every quarter of it holds the same whole waves, so that it can be
 * rewritten at any moment, and the loudness goes up and down in steps against clicks. No firmware headers, for the PC tests.
 * Copyright (C) 2027 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __FLOCK_BEEP_H__
#define __FLOCK_BEEP_H__

#include <stdint.h>

namespace flock {

class Beeper {
   public:
    static constexpr int kRate = 24000;
    static constexpr int kWave = 32;  // so tones are multiples of 750 Hz
    static constexpr int kFrames = 4 * kWave;

    void start(const uint32_t hz, const uint32_t ms, const uint32_t now_ms) {
        waves_ = (hz + 375) / 750;
        if (!waves_) waves_ = 1;
        length_ms_ = ms;
        start_ms_ = now_ms;
        on_ = true;
    }

    // To call at least every millisecond. Frame has left and right.
    template <typename Frame>
    void update(Frame (&out)[kFrames], const uint32_t now_ms) {
        if (now_ms == last_ms_) return;
        last_ms_ = now_ms;
        if (on_ && now_ms - start_ms_ >= length_ms_) on_ = false;
        const int step = on_ ? step_ + (step_ < kSteps) : step_ - (step_ > 0);
        if (step == step_) return;
        step_ = step;
        static constexpr int16_t sine[kWave] = {0, 195, 383, 556, 707, 831, 924, 981, 1000, 981, 924, 831, 707, 556, 383, 195,
                                                0, -195, -383, -556, -707, -831, -924, -981, -1000, -981, -924, -831, -707, -556, -383, -195};
        for (int k = 0; k < kFrames; ++k) out[k].left = out[k].right = sine[k * waves_ % kWave] * step * (24 / kSteps);
    }

   private:
    static constexpr int kSteps = 6;
    uint32_t waves_{1}, length_ms_{0}, start_ms_{0}, last_ms_{0};
    int step_{0};
    bool on_{false};
};

}  // namespace flock

#endif
