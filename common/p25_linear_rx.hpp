/*
 * P25 receiver, Phase 1 and the base stations of Phase 2, also for sites where several towers send
 * the same signal (simulcast): the channel's I/Q at 48 kHz in, dv::Frame out. No Mayhem headers, so the PC tests run exactly this code.
 *
 * Copies of the signal that arrive tens of microseconds apart cancel at some frequencies, and an FM
 * detector cannot undo that. This one treats a symbol as what it is in both of P25's modulations, a
 * step in phase of +-45 or +-135 degrees, and undoes the echoes with an adaptive filter. The filter
 * learns from the 20 or 24 known symbols of each sync word and goes on with those it decides itself.
 *
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __P25_LINEAR_RX_H__
#define __P25_LINEAR_RX_H__

#include <cmath>
#include <cstdint>

#include "dv_protocol.hpp"

namespace dv {

struct P25Phase1Timing {
    static constexpr int sps = 10;  // samples per symbol
    static constexpr int sync = 24;
    static constexpr uint64_t word = 0x5575F5FF77FFULL;
    static constexpr int longest = 864 + sync;  // from sync to sync, and time to notice the next one
    static constexpr bool offset = true;        // measure how far off the tuning is
};

// Either phase. Phase 2 has 6000 symbols a second, and syncs at 2 of every 4 slots of 180 symbols.
struct P25AnyTiming {
    void select(const bool phase2) {
        *this = phase2 ? P25AnyTiming{8, 20, 0x575D57F7FFULL, 7 * 180 + 20} : P25AnyTiming{};
    }
    int sps{P25Phase1Timing::sps};
    int sync{P25Phase1Timing::sync};
    uint64_t word{P25Phase1Timing::word};
    int longest{P25Phase1Timing::longest};
    static constexpr bool offset = false;  // takes 900 bytes
};

template <typename Sink, typename Timing = P25Phase1Timing>
class P25LinearRx {
   public:
    // For the radio image: I/Q or FM detector samples, a choice of channel widths.
    static constexpr bool kWantsIq = true, kHasWidths = false;

    explicit P25LinearRx(Sink& sink)
        : sink_{sink} {}

    void feed(const int16_t re, const int16_t im) {
        now_++;
        const C x{static_cast<float>(re), static_cast<float>(im)};
        at(now_) = x;
        // Only the phase of the step counts: fading must not weight the symbols.
        const C step = x * conj(at(now_ - timing_.sps));
        steps_[now_ % kHistory] = step * (1 / std::sqrt(power(step) + 1e-9f));
        if (now_ < kHistory) return;
        // A signal that comes in well shows its syncs in the symbols; speech could look like one here.
        if (passes_) {
            if (now_ % kPassEvery == 0) train();
            return;
        }
        if (left_ == 0 || error_ > kGood) search();
        // One at a time: after training there is a backlog.
        if (!passes_ && left_ > 0 && static_cast<int32_t>(now_ - next_) >= delay()) symbol();
    }

    // With P25AnyTiming: which of the two phases to receive from now on.
    void select(const bool phase2) {
        timing_.select(phase2);
        left_ = passes_ = 0;
        best_ = 0;
        now_ = 0;
        chunk_ = {};
    }

   private:
    struct C {
        float re{0}, im{0};
        C operator*(const C& b) const { return {re * b.re - im * b.im, re * b.im + im * b.re}; }
        C operator*(const float b) const { return {re * b, im * b}; }
        C operator+(const C& b) const { return {re + b.re, im + b.im}; }
        C operator-(const C& b) const { return {re - b.re, im - b.im}; }
    };
    static C conj(const C& a) { return {a.re, -a.im}; }
    static float power(const C& a) { return a.re * a.re + a.im * a.im; }

    static constexpr uint32_t kHistory = 512;  // more than the sync word, delay() and the training
    static constexpr int kTaps = 7;
    static constexpr int kSpacing = 4;  // samples between taps
    static constexpr int kReach = kTaps / 2 * kSpacing;
    uint32_t peak_wait() const { return timing_.sps / 2; }
    int delay() const { return kReach + timing_.sps / 2 + 1; }  // a sync is known before its last symbol is due
    static constexpr int kChunk = 72;
    static constexpr float kThreshold = 0.8f;  // of a perfect sync; a row of equal symbols has 0.71
    static constexpr float kGood = 0.2f;  // error power; the nearest wrong symbol is at 2
    static constexpr int kPasses = 12;    // over the sync word
    // All at once they take longer than the device can wait for the next samples.
    static constexpr int kPassEvery = 16;  // samples
    static constexpr float kLearn = 0.5f;  // how fast the filter follows there,
    static constexpr float kFollow = 0.08f;  // and in between
    static constexpr float kPhase = 0.5f;  // with less, deviations 10 % off fail
    static constexpr float kFrequency = 0.003f;

    C& at(const uint32_t t) { return x_[t % kHistory]; }
    // Was symbol i of the sync word a step of +135 degrees? The others are -135.
    bool up(const int i) const { return !(timing_.word >> (2 * (timing_.sync - 1 - i)) & 2); }
    static C turn(const uint8_t dibit) {
        constexpr float r = 0.70710678f;
        return {dibit & 1 ? -r : r, dibit & 2 ? -r : r};  // 01 +135, 00 +45, 10 -45, 11 -135
    }

    void search() {
        C all{}, ups{};
        for (int i = 0; i < timing_.sync; i++) {
            const C& s = steps_[(now_ - (timing_.sync - 1 - i) * timing_.sps) % kHistory];
            all = all + s;
            if (up(i)) ups = ups + s;
        }
        // Sum of the steps, each turned back by what it should be: -(all + j (ups - downs)) / sqrt 2
        const C signs = ups * 2 - all;
        const C sum{-(all.re - signs.im), -(all.im + signs.re)};
        const float score = power(sum) * (0.5f / (timing_.sync * timing_.sync));
        // Beyond +-1200 Hz a row of equal symbols would look like this too.
        if (sum.re > 0 && score > kThreshold * kThreshold && score > best_) {
            best_ = score;
            peak_ = now_;
            offset_ = sum * (1 / std::sqrt(power(sum)));
        }
        if (best_ > 0 && now_ - peak_ >= peak_wait()) {
            lock();
            best_ = 0;
        }
    }

    void lock() {
        const int32_t slip = (static_cast<int32_t>(next_ - peak_) % timing_.sps + timing_.sps + timing_.sps / 2) % timing_.sps - timing_.sps / 2;
        const bool aligned = left_ > 0 && slip >= -(timing_.sps / 3) && slip <= timing_.sps / 3;
        spin_ = conj(offset_);
        // Of a running signal, some symbols of the sync word are still to come.
        first_ = aligned ? timing_.sync - static_cast<int32_t>(peak_ - next_ + timing_.sps / 2) / timing_.sps : 1;
        passes_ = kPasses;
        for (auto& w : taps_) w = {};
        if (aligned) {
            left_ = timing_.longest;
            return;
        }
        flush();
        chunk_.kind = P25_START;
        left_ = timing_.longest + timing_.sync;
    }

    // Learns the filter from the sync word, one pass a call, then gets ready for its symbol `first_`, 1 - 24.
    void train() {
        const uint32_t start = peak_ - timing_.sync * timing_.sps;
        passes_--;
        carrier_ = {1, 0};
        last_ = {1, 0};
        for (int i = 0; i <= timing_.sync; i++) {
            if (i) last_ = last_ * turn(up(i - 1) ? 1 : 3);
            adapt(start + i * timing_.sps, last_ - filter(start + i * timing_.sps), kLearn);
            carrier_ = carrier_ * spin_;
        }
        if (passes_) return;
        carrier_ = {1, 0};
        last_ = {1, 0};
        for (int i = 0; i < first_; i++) {
            if (i) last_ = last_ * turn(up(i - 1) ? 1 : 3);
            carrier_ = carrier_ * spin_;
        }
        next_ = start + first_ * timing_.sps;
        error_ = 0;
    }

    C filter(const uint32_t t) {
        C sum{};
        for (int k = 0; k < kTaps; k++) sum = sum + taps_[k] * at(t - kReach + k * kSpacing);
        return sum * carrier_;
    }
    void adapt(const uint32_t t, const C& error, const float speed) {
        float energy = 1e-9f;
        for (int k = 0; k < kTaps; k++) energy += power(at(t - kReach + k * kSpacing));
        const C by = error * conj(carrier_) * (speed / energy);
        for (int k = 0; k < kTaps; k++) taps_[k] = taps_[k] + by * conj(at(t - kReach + k * kSpacing));
    }

    void symbol() {
        const C y = filter(next_);
        const C step = y * conj(last_);
        const uint8_t dibit = (step.re < 0 ? 1 : 0) | (step.im < 0 ? 2 : 0);
        last_ = last_ * turn(dibit);
        last_ = last_ * (1.5f - 0.5f * power(last_));  // keep it at length 1
        const C error = last_ - y;
        error_ += (power(error) - error_) * 0.03f;
        adapt(next_, error, kFollow);
        const float lead = (y * conj(last_)).im;
        spin_ = spin_ * C{1, -kFrequency * lead};
        spin_ = spin_ * (1.5f - 0.5f * power(spin_));
        carrier_ = carrier_ * spin_ * C{1, -kPhase * lead};
        carrier_ = carrier_ * (1.5f - 0.5f * power(carrier_));
        next_ += timing_.sps;

        recent_ = (recent_ << 2 | dibit) & ((1ULL << 2 * timing_.sync) - 1);
        if (__builtin_popcountll(recent_ ^ timing_.word) <= 4) left_ = timing_.longest;
        chunk_.data[chunk_.count >> 2] |= dibit << (6 - 2 * (chunk_.count & 3));
        chunk_.count++;
        if (--left_ == 0 || chunk_.count == kChunk) flush();
    }

    void flush() {
        if (chunk_.count) {
            if constexpr (Timing::offset)
                chunk_.offset_hz = static_cast<int16_t>(std::atan2(offset_.im, offset_.re) * (48000 / timing_.sps / 6.2831853f));
            sink_.on_frame(chunk_);
        }
        chunk_ = {};
        chunk_.kind = P25_DIBITS;
    }

    static_assert(25 * 10 + kReach + 10 / 2 + (kPasses + 1) * kPassEvery < kHistory);  // Phase 1 needs more than Phase 2

    Sink& sink_;
    Timing timing_{};
    C x_[kHistory]{};
    C steps_[kHistory]{};
    uint32_t now_{0};

    float best_{0};
    uint32_t peak_{0};
    C offset_{1, 0};  // the carrier's turn in one symbol, at the last sync

    C taps_[kTaps]{};
    C carrier_{1, 0};  // turns the filter's output back
    C spin_{1, 0};     // by this much more each symbol
    C last_{1, 0};     // the last symbol decided
    float error_{0};   // power of what is left between the symbols and the ideal ones
    int passes_{0};    // of the training, still to do
    int first_{1};
    uint32_t next_{0};
    int left_{0};
    uint64_t recent_{0};  // the last symbols
    Frame chunk_{};
};

}  // namespace dv

#endif
