/*
 * M17 receiver: FM discriminator samples in, dv::M17Frame out. 4800 symbols/s, four levels.
 * No hardware and no firmware headers, so the PC tests run exactly this code.
 *
 * A sync word has only 8 symbols, and noise looks like one now and then. That does no harm, as nothing is
 * shown or played before a check value was right. But it must not cover up a real sync: until a second one came
 * when it was due, a better match starts over. Later up to six in a row may be missed, as the standard says.
 *
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __M17_RX_H__
#define __M17_RX_H__

#include <cstdint>

namespace dv {

struct M17Frame {
    static constexpr int kSymbols = 184;  // without the sync
    static constexpr int kUnit = 32;      // the levels are +-1 and +-3 of these
    enum Kind : uint8_t { LinkSetup, Stream, Packet, Test };

    Kind kind;
    bool synced;        // false: no sync where it was due
    uint8_t quality;    // how well the last sync matched, percent
    int16_t offset_hz;  // carrier offset seen by the discriminator
    int16_t outer_hz;   // deviation of the outer symbols
    int8_t symbols[kSymbols];
};

template <typename Sink>
class M17Rx {
   public:
    // For the radio image: I/Q or FM detector samples, a choice of channel widths.
    static constexpr bool kWantsIq = false, kHasWidths = false;

    explicit M17Rx(Sink& sink)
        : sink_{sink} {}

    // At 48 kHz, 4 per Hz.
    void feed(const int16_t x) {
        raw_pos_ = raw_pos_ ? raw_pos_ - 1 : kTaps - 1;
        raw_[raw_pos_] = raw_[raw_pos_ + kTaps] = x;  // twice, so that any window is contiguous
        const int16_t* r = &raw_[raw_pos_];
        int32_t sum = static_cast<int32_t>(kFilter[0]) * r[kHalf];
        for (int i = 1; i <= kHalf; i++) sum += static_cast<int32_t>(kFilter[i]) * (r[kHalf - i] + r[kHalf + i]);
        y_[++now_ % kHistory] = clip(sum >> 14);
        if (filled_ < kHistory) {
            filled_++;
            return;
        }

        const bool due = tracking_ && count_ == M17Frame::kSymbols;
        if (due) {
            if (behind(due_ - kSlip) >= 0) match(kKeep);
            if (now_ == due_ + kSlip) resync();
            return;
        }
        if (tracking_ && behind(next_) >= 0) symbol(y(next_));
        if (tracking_ && confirmed_ && !missed_) return;
        match(tracking_ && !missed_ && level_.score > kFind ? level_.score : kFind);
        // Half a symbol without a better match: that was the peak.
        if (peak_.score > 0 && behind(peak_.at) >= kSps / 2) {
            level_ = peak_;
            confirmed_ = false;
            missed_ = 0;
            start(peak_.at);
        }
    }

   private:
    static constexpr int kPerHz = 4;
    static constexpr int kSps = 10;
    static constexpr int kSync = 8;
    static constexpr int kTaps = 81, kHalf = kTaps / 2;
    static constexpr uint32_t kHistory = 128;  // more than the sync word
    static constexpr int kSyncSpan = (kSync - 1) * kSps;
    static constexpr float kFind = 0.85f, kKeep = 0.55f;  // squared correlation coefficient
    static constexpr int kSlip = 2;                       // samples that a due sync may be off
    static constexpr int kMayMiss = 6;
    static constexpr int32_t kOffsetMax = 2000 * kPerHz;
    static constexpr int32_t kOuterMin = 1500 * kPerHz, kOuterMax = 3300 * kPerHz;
    // Link setup and packet. Their complements are stream and test.
    static constexpr int8_t kWords[2][kSync] = {{1, 1, 1, 1, -1, -1, 1, -1}, {1, -1, 1, 1, -1, -1, -1, -1}};

    static constexpr int16_t kFilter[kHalf + 1] = {
#include "m17_rrc_taps.inc"
    };

    struct Match {
        float score{0};
        uint32_t at{0};
        int32_t offset{0};
        int32_t outer{0};
        M17Frame::Kind kind{M17Frame::Stream};
    };

    static int16_t clip(const int32_t v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }
    int16_t y(const uint32_t at) const { return y_[at % kHistory]; }
    int32_t behind(const uint32_t at) const { return static_cast<int32_t>(now_ - at); }

    // Is the sample now the last symbol of a sync word? The best one stays in peak_.
    void match(const float threshold) {
        int32_t v[kSync], sum = 0;
        int64_t squares = 0;
        for (int i = 0; i < kSync; i++) {
            v[i] = y(now_ - kSyncSpan + i * kSps);
            sum += v[i];
            squares += v[i] * v[i];
        }
        const float energy = 256.0f * static_cast<float>(static_cast<int32_t>((kSync * squares - static_cast<int64_t>(sum) * sum) >> 8));
        for (int w = 0; w < 2; w++) {
            int32_t along = 0, words = 0;
            for (int i = 0; i < kSync; i++) along += kWords[w][i] * v[i], words += kWords[w][i];
            // Least squares of offset + slope * word
            const int32_t n = kSync * along - words * sum, d = kSync * kSync - words * words;
            const int32_t slope = n / d, outer = slope < 0 ? -slope : slope, offset = (sum - slope * words) / kSync;
            if (outer < kOuterMin || outer > kOuterMax || offset > kOffsetMax || offset < -kOffsetMax) continue;
            const float score = static_cast<float>(n) * static_cast<float>(n) / (static_cast<float>(d) * energy);
            if (score > threshold && score > peak_.score)
                peak_ = {score, now_, offset, outer, w ? slope > 0 ? M17Frame::Packet : M17Frame::Test : slope > 0 ? M17Frame::LinkSetup : M17Frame::Stream};
        }
    }

    void start(const uint32_t sync_end) {
        tracking_ = true;
        count_ = 0;
        next_ = sync_end + kSps;
        due_ = sync_end + (M17Frame::kSymbols + kSync) * kSps;
        peak_.score = 0;
        frame_.kind = level_.kind;
        frame_.synced = !missed_;
        frame_.quality = static_cast<uint8_t>(level_.score * 100.0f);
        frame_.offset_hz = static_cast<int16_t>(level_.offset / kPerHz);
        frame_.outer_hz = static_cast<int16_t>(level_.outer / kPerHz);
    }

    void symbol(const int32_t v) {
        next_ += kSps;
        const int32_t s = (v - level_.offset) * 3 * M17Frame::kUnit / level_.outer;
        frame_.symbols[count_++] = static_cast<int8_t>(s > 127 ? 127 : s < -127 ? -127 : s);
        if (count_ < M17Frame::kSymbols) return;
        peak_.score = 0;
        sink_.on_frame(frame_);
    }

    void resync() {
        if (peak_.score > 0) {
            confirmed_ = true;
            missed_ = 0;
            // Eight symbols are few: average over frames.
            peak_.offset = (level_.offset + peak_.offset) / 2;
            peak_.outer = (level_.outer + peak_.outer) / 2;
            level_ = peak_;
            start(peak_.at);
        } else if (confirmed_ && ++missed_ <= kMayMiss) {
            if (level_.kind == M17Frame::LinkSetup) level_.kind = M17Frame::Stream;
            start(due_);
        } else {
            tracking_ = false;
        }
    }

    Sink& sink_;
    int16_t raw_[2 * kTaps]{};
    int raw_pos_{0};
    int16_t y_[kHistory]{};
    uint32_t now_{0}, filled_{0}, next_{0}, due_{0};
    int count_{0}, missed_{0};
    bool tracking_{false};
    bool confirmed_{false};
    Match peak_{}, level_{};
    M17Frame frame_{};
};

}  // namespace dv

#endif
