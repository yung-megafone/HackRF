/*
 * Bench Meter - running min/avg/max of channel power.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Integer only (the M0 has no FPU) and free of Mayhem headers, so the same
 * code is unit-tested on a PC by host-ui/test_meter_stats.cpp.
 */
#ifndef __BENCH_METER_STATS_H__
#define __BENCH_METER_STATS_H__

#include <cstdint>

namespace ui::external_app::bench_meter {

class MeterStats {
   public:
    void reset() {
        min_ = 0;
        max_ = 0;
        sum_ = 0;
        count_ = 0;
    }

    void add(int32_t db) {
        if (count_ == 0 || db < min_) min_ = db;
        if (count_ == 0 || db > max_) max_ = db;
        /* Halve the history before it can overflow. The average then slowly
         * favours new samples, which is fine for a meter left running. */
        if (count_ >= 1000000) {
            sum_ /= 2;
            count_ /= 2;
        }
        sum_ += db;
        ++count_;
    }

    bool empty() const { return count_ == 0; }
    int32_t min() const { return min_; }
    int32_t max() const { return max_; }
    uint32_t count() const { return count_; }

    /* Rounds to nearest. This averages dB values, not linear power. */
    int32_t avg() const {
        if (count_ == 0) return 0;
        const int32_t n = static_cast<int32_t>(count_);
        const int32_t half = sum_ < 0 ? -(n / 2) : n / 2;
        return (sum_ + half) / n;
    }

   private:
    int32_t min_{0};
    int32_t max_{0};
    int32_t sum_{0};
    uint32_t count_{0};
};

/* Maps db in [lo, hi] to 0..width pixels, clamped. */
inline int32_t bar_pixels(int32_t db, int32_t lo, int32_t hi, int32_t width) {
    if (db <= lo) return 0;
    if (db >= hi) return width;
    return (db - lo) * width / (hi - lo);
}

}  // namespace ui::external_app::bench_meter

#endif
