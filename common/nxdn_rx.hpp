/*
 * NXDN receiver: FM discriminator samples in, dv::NxdnFrame out. 6.25 kHz channels with 2400 symbols/s
 * and 12.5 kHz ones with 4800, one of them at a time.
 * No hardware and no firmware headers, so the PC tests run exactly this code.
 *
 * The sync word has only 10 symbols, too few to trust: noise and speech look like it now and then. So
 * the 8 symbols after it count too, which also use the outer levels only, and the next sync has to come
 * when it is due. Then up to three in a row may be missed.
 *
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __NXDN_RX_H__
#define __NXDN_RX_H__

#include <cstdint>

#include "nxdn_channel_taps.hpp"

namespace dv {

struct NxdnFrame {
    static constexpr int kDibits = 182;  // without the sync

    uint8_t quality;    // how well the sync matched, percent
    int16_t offset_hz;  // carrier offset seen by the discriminator
    int16_t outer_hz;   // deviation of the outer symbols
    uint8_t data[(kDibits + 3) / 4];  // first dibit in the high bits of the first byte, still scrambled

    int bit(const int i) const { return data[i >> 3] >> (7 - (i & 7)) & 1; }
};

template <typename Sink>
class NxdnRx {
   public:
    // For the radio image: I/Q or FM detector samples, a choice of channel widths.
    static constexpr bool kWantsIq = false, kHasWidths = true;

    enum Width : uint8_t { k6k25 = 0, k12k5 = 1 };
    static constexpr const auto& kNarrowChannel = taps_nxdn_6k25_channel;

    explicit NxdnRx(Sink& sink)
        : sink_{sink} {}

    void select(const Width width) {
        width_ = width;
        state_ = Search;
        peak_.score = 0;
        filled_ = 0;
    }

    // At 48 kHz, 4 per Hz.
    void feed(const int16_t x) {
        if (width_ == k12k5) return sample(x);
        // Half the rate, then both have 10 samples a symbol.
        odd_ = !odd_;
        if (odd_)
            held_ = x;
        else
            sample((held_ + x) >> 1);
    }

   private:
    static constexpr int kPerHz = 4;
    static constexpr int kSps = 10;
    static constexpr int kSync = 10;
    static constexpr int kTaps = 81, kHalf = kTaps / 2;
    static constexpr uint32_t kHistory = 128;  // more than the sync word
    static constexpr int kSyncSpan = (kSync - 1) * kSps;
    static constexpr int kLich = 8;
    static constexpr float kFind = 0.80f, kKeep = 0.55f;  // squared correlation coefficient
    static constexpr int kSlip = 2;                       // samples that a due sync may be off
    static constexpr int kMayMiss = 3;
    static constexpr int32_t kOffsetMax = 1500 * kPerHz;
    static constexpr int8_t kWord[kSync] = {-3, 1, -3, 3, -3, -3, 3, 3, -1, 3};

    /* Root raised cosine, as for DMR. MMDVM also undoes a sin(x) / x that it finds in transmitters. That is
     * 1 - 2 dB better with those, but fails with any other; this one works with all: tests/test_nxdn.py */
    static constexpr int16_t kFilter[kHalf + 1] = {
#include "dv_rrc_taps.inc"
    };

    enum State : uint8_t { Search, Symbols, AwaitSync };
    struct Match {
        float score{0};
        uint32_t at{0};
        int32_t offset{0};
        int32_t outer{0};
    };

    static int16_t clip(const int32_t v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }
    int16_t y(const uint32_t at) const { return y_[at % kHistory]; }

    void sample(const int16_t x) {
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

        switch (state_) {
            case Search:
                match(kFind);
                // Half a symbol without a better match: that was the peak.
                if (peak_.score > 0 && now_ - peak_.at >= kSps / 2) {
                    confirmed_ = false;
                    missed_ = 0;
                    level_ = peak_;
                    start(peak_.at);
                }
                break;
            case Symbols:
                if (static_cast<int32_t>(now_ - next_) >= 0) symbol(y(next_));
                break;
            case AwaitSync:
                if (static_cast<int32_t>(now_ - (due_ - kSlip)) >= 0) match(kKeep);
                if (now_ == due_ + kSlip) resync();
                break;
        }
    }

    // Is the sample now the last symbol of a sync word? The better one stays in peak_.
    void match(const float threshold) {
        int32_t sum = 0, along = 0;
        int64_t squares = 0;
        for (int i = 0; i < kSync; i++) {
            const int32_t v = y(now_ - kSyncSpan + i * kSps);
            sum += v;
            along += kWord[i] * v;
            squares += v * v;
        }
        // Least squares of offset + outer / 3 * word. The word adds up to 0, its squares to 74.
        const int32_t outer = along * 3 / 74, offset = sum / kSync;
        const int32_t nominal = (width_ == k6k25 ? 1050 : 2400) * kPerHz;
        // The filter makes the sync's few symbols look up to a fifth smaller.
        if (outer * 2 < nominal || outer * 3 > nominal * 4) return;
        if (offset > kOffsetMax || offset < -kOffsetMax) return;
        const float energy = static_cast<float>(static_cast<int32_t>((kSync * squares - static_cast<int64_t>(sum) * sum) >> 8)) * 256.0f;
        const float score = static_cast<float>(along) * static_cast<float>(along) * (kSync / 74.0f) / energy;
        if (score > threshold && score > peak_.score) peak_ = {score, now_, offset, outer};
    }

    void start(const uint32_t sync_end) {
        frame_ = {};
        count_ = 0;
        next_ = sync_end + kSps;
        due_ = sync_end + (NxdnFrame::kDibits + kSync) * kSps;
        peak_.score = 0;
        state_ = Symbols;
    }

    void symbol(const int32_t v) {
        next_ += kSps;
        if (count_ < kLich) {
            lich_[count_++] = v;
            if (count_ == kLich) check_lich();
            return;
        }
        add(v);
        if (++count_ < NxdnFrame::kDibits) return;
        frame_.quality = static_cast<uint8_t>(level_.score * 100.0f);
        frame_.offset_hz = static_cast<int16_t>(level_.offset / kPerHz);
        frame_.outer_hz = static_cast<int16_t>(level_.outer / kPerHz);
        sink_.on_frame(frame_);
        state_ = AwaitSync;
    }

    void check_lich() {
        int outer = 0;
        for (const int32_t v : lich_) {
            const int32_t d = v - level_.offset;
            outer += (d < 0 ? -d : d) * 3 > level_.outer * 2;
        }
        if (!confirmed_ && outer < kLich - 1) {
            state_ = Search;
            return;
        }
        const int at = count_;
        count_ = 0;
        for (const int32_t v : lich_) {
            add(v);
            count_++;
        }
        count_ = at;
    }

    void resync() {
        if (peak_.score > 0) {
            confirmed_ = true;
            missed_ = 0;
            // Ten symbols are few: average over frames.
            level_.offset += (peak_.offset - level_.offset) / 2;
            level_.outer += (peak_.outer - level_.outer) / 2;
            level_.score = peak_.score;
            start(peak_.at);
        } else if (confirmed_ && ++missed_ <= kMayMiss) {
            start(due_);
        } else {
            state_ = Search;
        }
    }

    void add(const int32_t v) {
        const int32_t d = (v - level_.offset) * 3, edge = level_.outer * 2;
        const int dibit = d >= edge ? 1 : d >= 0 ? 0 : d > -edge ? 2 : 3;
        frame_.data[count_ >> 2] |= dibit << (6 - 2 * (count_ & 3));
    }

    Sink& sink_;
    Width width_{k6k25};
    State state_{Search};
    bool odd_{false}, confirmed_{false};
    int16_t held_{0};
    int16_t raw_[2 * kTaps]{};
    int raw_pos_{0};
    int16_t y_[kHistory]{};
    uint32_t now_{0}, filled_{0}, next_{0}, due_{0};
    int count_{0}, missed_{0};
    int32_t lich_[kLich]{};
    Match peak_{}, level_{};
    NxdnFrame frame_{};
};

}  // namespace dv

#endif
