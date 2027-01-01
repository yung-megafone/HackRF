/*
 * 4-level FSK receiver for DMR and P25 Phase 1: FM discriminator samples in, dv::Frame out.
 * No hardware and no firmware headers, so the PC tests run exactly this code.
 *
 * The sync words use only the outer symbols. Correlating with them at every sample gives
 * the symbol timing, the carrier offset and the deviation in one step, so there is no loop
 * to settle: a single burst is enough. DMR is matched after a root raised cosine filter,
 * P25 after the one-symbol average its standard prescribes.
 *
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __DV_FSK4_RX_H__
#define __DV_FSK4_RX_H__

#include <cstddef>
#include <cstdint>

#include "dv_protocol.hpp"

namespace dv {

// Sum of n products, n even. The receiver spends most of its time here.
static inline int32_t dot(const int16_t* a, const int16_t* b, const int n) {
    int32_t sum = 0;
#ifdef __ARM_FEATURE_DSP
    for (const int16_t* const end = a + n; a != end; a += 2, b += 2) {
        uint32_t x, y;
        __builtin_memcpy(&x, a, 4);
        __builtin_memcpy(&y, b, 4);
        asm("smlad %0, %1, %2, %0" : "+r"(sum) : "r"(x), "r"(y));  // sum += x[0] * y[0] + x[1] * y[1]
    }
#else
    for (int i = 0; i < n; i++) sum += a[i] * b[i];
#endif
    return sum;
}

constexpr int kSampleRate = 48000;
constexpr int kSps = 10;     // samples per symbol, 4800 baud
constexpr int kPerHz = 4;    // input scale: 4 per Hz, so int16 holds +-8 kHz
constexpr int kSync = 24;    // symbols in a sync word

// Either mode can be left out to save 6 KB of RAM and some code.
template <typename Sink, bool kWithDmr = true, bool kWithP25 = true>
class Fsk4Rx {
   public:
    // For the radio image: I/Q or FM detector samples, a choice of channel widths.
    static constexpr bool kWantsIq = false, kHasWidths = false;

    explicit Fsk4Rx(Sink& sink) : sink_(sink) {
        // DMR's words are given as data syncs; the voice ones are their exact complement.
        static constexpr uint64_t words[kPatterns] = {
            0xDFF57D75DF5DULL,  // DMR base station
            0xD5D7F77FD757ULL,  // DMR mobile
            0xF7FDD5DDFD55ULL,  // DMR direct mode, slot 1
            0xD7557F5FF7F5ULL,  // DMR direct mode, slot 2
            0x5575F5FF77FFULL,  // P25
        };
        for (int p = 0; p < kPatterns; p++) {
            pattern_sum_[p] = 0;
            for (int i = 0; i < kSync; i++) {
                // dibit 01 is +3, 11 is -3
                pattern_[p][i] = (words[p] >> (2 * (kSync - 1 - i)) & 2) ? -1 : 1;
                pattern_sum_[p] += pattern_[p][i];
            }
        }
        if constexpr (kWithDmr)
            for (int i = 0; i <= kHalf; i++) taps_[kHalf - i] = taps_[kHalf + i] = kRrc[i];
    }

    void feed(const int16_t x) {
        // Each history is written twice so that any window in it is contiguous.
        raw_pos_ = raw_pos_ ? raw_pos_ - 1 : kTaps - 1;
        raw_[raw_pos_] = raw_[raw_pos_ + kTaps] = x;
        const int16_t* r = &raw_[raw_pos_];


        now_++;
        if (++phase_ == kSps) phase_ = 0, slot_ = slot_ == kSync - 1 ? 0 : slot_ + 1;
        if constexpr (kWithDmr) {
            put(DMR, clip((dot(r, taps_, kTaps - 1) + r[kTaps - 1] * taps_[kTaps - 1]) >> 14));
        }
        if constexpr (kWithP25) {
            box_ += x - r[kSps];
            put(P25, clip(box_ / kSps));
        }

        if (now_ < kHistory) return;
        search();
        if constexpr (kWithDmr) run_dmr();
        if constexpr (kWithP25) run_p25();
    }

   private:
    static_assert(kWithDmr || kWithP25);
    static constexpr int kPaths = kWithDmr + kWithP25;
    enum Path { P25 = 0, DMR = kPaths - 1 };
    static constexpr int kPatterns = 5;
    static constexpr int kTaps = 81;
    static constexpr int kHalf = kTaps / 2;
    static constexpr uint32_t kHistory = 1536;  // more than a DMR burst and its CACH, 1440
    static constexpr float kThreshold = 0.75f;  // squared correlation coefficient
    static constexpr int32_t kOuterMin = 1000 * kPerHz, kOuterMax = 2900 * kPerHz;
    static constexpr int32_t kOffsetMax = 2500 * kPerHz;
    static constexpr uint32_t kSlotTicks = 288 * kSps;  // the same slot's next burst, 60 ms
    static constexpr int kP25Chunk = 72;
    static constexpr int kP25Longest = 864 + kSync;  // from sync to sync, and time to notice the next one

    // Root raised cosine, alpha 0.2, 8 symbols, from the centre out, 1.14 fixed point.
    // Unit gain at the symbol for a transmitter with the same filter: tests/make_taps.py
    static constexpr int16_t kRrc[kHalf + 1] = {
#include "dv_rrc_taps.inc"
    };

    struct Comb {
        int16_t s[2 * kSync]{};
        int32_t sum{0};
        int64_t squares{0};
    };
    struct Level {
        int32_t offset{0};
        int32_t outer{0};
        uint8_t quality{0};
    };
    struct Peak {
        bool valid{false};
        uint32_t at{0};
        float score{0};
        int pattern{0};
        bool negative{false};
        Level level{};
    };
    struct Track {
        bool active{false};
        uint32_t end{0};   // sample of the last symbol of the burst awaited
        uint8_t burst{0};
        uint8_t left{0};
        Level level{};
    };

    static int16_t clip(const int32_t v) {
        return v > 32767 ? 32767 : v < -32768 ? -32768 : v;
    }
    void put(const Path path, const int16_t v) {
        const uint32_t i = now_ % kHistory;
        y_[path][i] = y_[path][i + kHistory] = v;
        // The same by symbol: the samples kSps apart, and their sums over a sync word.
        Comb& c = combs_[path][phase_];
        const int32_t old = c.s[slot_];
        c.s[slot_] = c.s[slot_ + kSync] = v;
        c.sum += v - old;
        c.squares += v * v - static_cast<int64_t>(old * old);
    }
    // Pointer to the sample `back` before `at`; valid for [0, back] after it.
    const int16_t* window(const Path path, const uint32_t at, const uint32_t back) const {
        return &y_[path][(at - back) % kHistory];
    }

    void search() {
        for (int path = 0; path < kPaths; path++) {
            const Comb& comb = combs_[path][phase_];
            const int16_t* s = &comb.s[slot_ + 1];
            const int32_t sum = comb.sum;
            // Never negative; the low bits do not matter, and 32 bits convert faster.
            const float energy = 256.0f * static_cast<float>(static_cast<uint32_t>((kSync * comb.squares - static_cast<int64_t>(sum) * sum) >> 8));
            // The weakest signal that could pass: skip the correlations on a quiet input.
            if (energy < static_cast<float>(kOuterMin) * kOuterMin * 400.0f) continue;

            const bool dmr = kWithDmr && path == DMR;
            const int first = dmr ? 0 : 4, last = dmr ? 4 : 5;
            for (int p = first; p < last; p++) {
                const int32_t c = dot(pattern_[p], s, kSync);
                const int32_t n = kSync * c - pattern_sum_[p] * sum;
                const int32_t d = kSync * kSync - pattern_sum_[p] * pattern_sum_[p];
                const float score = static_cast<float>(n) * static_cast<float>(n) / (static_cast<float>(d) * energy);
                if (score < kThreshold || (peak_.valid && score <= peak_.score)) continue;
                const int32_t slope = n / d;
                const int32_t outer = slope < 0 ? -slope : slope;
                const int32_t offset = (sum - slope * pattern_sum_[p]) / kSync;
                if (outer < kOuterMin || outer > kOuterMax || offset > kOffsetMax || offset < -kOffsetMax) continue;
                if (p == 4 && slope < 0) continue;  // P25 has no complemented sync
                peak_ = {true, now_, score, p, slope < 0, {offset, outer, static_cast<uint8_t>(score * 100.0f)}};
            }
        }
        // Half a symbol without a better match: that was the peak.
        if (peak_.valid && now_ - peak_.at >= kSps / 2) {
            peak_.valid = false;
            if constexpr (kWithDmr) {
                if (peak_.pattern != 4) return lock_dmr();
            }
            if constexpr (kWithP25) lock_p25();
        }
    }

    static int32_t distance(const uint32_t a, const uint32_t b) {
        const int32_t d = static_cast<int32_t>(a - b);
        return d < 0 ? -d : d;
    }

    void lock_dmr() {
        const uint32_t end = peak_.at + 54 * kSps;
        // The train this burst belongs to, else a free one, else the one with least to come.
        Track* t = nullptr;
        for (auto& k : tracks_)
            if (k.active && distance(k.end, end) <= 2 * kSps) t = &k;
        if (!t)
            for (auto& k : tracks_)
                if (!k.active) {
                    // Keep a train on its own index: its phase tells the two slots apart.
                    const uint32_t phase = (end - k.end) % kSlotTicks;
                    if (!t || phase <= 2 * kSps || phase >= kSlotTicks - 2 * kSps) t = &k;
                }
        if (!t) t = tracks_[0].left <= tracks_[1].left ? &tracks_[0] : &tracks_[1];
        // The complement of a data sync is a voice sync: five bursts without one follow.
        *t = {true, end, 0, static_cast<uint8_t>(peak_.negative ? 5 : 0), peak_.level};
    }

    void run_dmr() {
        for (auto& t : tracks_) {
            if (!t.active || static_cast<int32_t>(now_ - t.end) < 0) continue;
            Frame f{};
            f.kind = DMR_BURST;
            f.track = static_cast<uint8_t>(&t - tracks_);
            f.burst = t.burst;
            begin(f, t.level);
            const int16_t* y = window(DMR, t.end, 143 * kSps);
            for (int i = 0; i < 144; i++) add(f, slice(y[i * kSps], t.level));
            sink_.on_frame(f);
            if (t.left) {
                t.left--;
                t.burst++;
                t.end += kSlotTicks;
            } else {
                t.active = false;
            }
        }
    }

    void lock_p25() {
        level_ = peak_.level;
        if (p25_left_ > 0) {
            // Between two dibits of the running stream? Then only correct its clock.
            const int32_t behind = static_cast<int32_t>(next_ - peak_.at);  // when the next is due
            const int32_t slip = ((behind % kSps) + kSps + kSps / 2) % kSps - kSps / 2;
            if (slip >= -3 && slip <= 3) {
                next_ -= slip;
                p25_left_ = kP25Longest;
                return;
            }
            flush();
        }
        chunk_ = {};
        chunk_.kind = P25_START;
        begin(chunk_, level_);
        next_ = peak_.at - (kSync - 1) * kSps;
        p25_left_ = kP25Longest + kSync;
    }

    void run_p25() {
        while (p25_left_ > 0 && static_cast<int32_t>(now_ - next_) >= 0) {
            add(chunk_, slice(*window(P25, next_, 0), level_));
            next_ += kSps;
            if (--p25_left_ == 0 || chunk_.count == kP25Chunk) flush();
        }
    }

    void flush() {
        if (chunk_.count) sink_.on_frame(chunk_);
        chunk_ = {};
        chunk_.kind = P25_DIBITS;
        begin(chunk_, level_);
    }

    static void begin(Frame& f, const Level& level) {
        f.quality = level.quality;
        f.offset_hz = static_cast<int16_t>(level.offset / kPerHz);
        f.outer_hz = static_cast<int16_t>(level.outer / kPerHz);
    }
    static void add(Frame& f, const uint8_t dibit) {
        f.data[f.count >> 2] |= dibit << (6 - 2 * (f.count & 3));
        f.count++;
    }
    static uint8_t slice(const int32_t y, const Level& level) {
        const int32_t v = (y - level.offset) * 3, edge = level.outer * 2;
        return v >= edge ? 1 : v >= 0 ? 0 : v > -edge ? 2 : 3;
    }

    Sink& sink_;
    int16_t pattern_[kPatterns][kSync];
    int32_t pattern_sum_[kPatterns];

    int16_t taps_[kWithDmr ? kTaps : 1];
    int16_t raw_[2 * kTaps]{};
    int raw_pos_{0};
    int32_t box_{0};
    int16_t y_[kPaths][2 * kHistory]{};
    Comb combs_[kPaths][kSps]{};
    int phase_{0}, slot_{0};
    uint32_t now_{0};

    Peak peak_{};
    Track tracks_[2]{};
    Level level_{};
    Frame chunk_{};
    uint32_t next_{0};
    int p25_left_{0};
};

}  // namespace dv

#endif
