/*
 * WTF: which channel to listen on, and what is known about each device heard.
 * The channel profiles and the lock are those of What-The-Flock. No firmware headers, so that the PC tests run it too.
 * Copyright (C) 2027 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __FLOCK_TRACKER_H__
#define __FLOCK_TRACKER_H__

#include "flock_match.hpp"

namespace flock {

struct Device {
    Hit hit{};  // the last one; level and reason are the best so far
    uint32_t first_ms{0}, last_ms{0};
    uint32_t count{0};  // of this encounter; 0: no such device
    int16_t first_db{0}, peak_db{0}, last_db{0};
    int16_t smooth_db{0};
    int8_t trend{0};  // -3 to 3, from 2 on it is called closer
    bool open{false};  // the encounter still goes on

    // Averages over a second, to tell a trend from the ups and downs of single packets.
    uint32_t window_ms{0}, moved_ms{0};
    int32_t window_sum{0}, window_count{0};
    int16_t window_before{0};
    bool has_before{false};
};

// App: any type of the app's namespace, by which the linker keeps this code with the app.
// App::on_first(device) is called when an encounter starts and App::on_end(device) when it is over.
template <typename App>
class Tracker {
   public:
    enum Radios : uint8_t { Both, Bluetooth, Wifi };
    enum Profile : uint8_t { Priority = 1, Balanced = 2, Wide = 3 };

    static constexpr int kDevices = 20;
    static constexpr uint32_t kFreshMs = 3000;  // a round over all channels takes less than two seconds
    static constexpr uint32_t kEncounterMs = 30000;
    static constexpr uint32_t kLockIdleMs = 1800, kLockMaxMs = 4500, kLockPauseMs = 500, kSecondMs = 1200;

    explicit Tracker(App& app)
        : app_{app} {}

    void configure(const uint8_t radios, const uint8_t profile, const uint32_t now) {
        radios_ = radios;
        profile_ = profile;
        locked_ = false;
        step_ = 0;
        slot_ms_ = now;
        channel_ = channel_at(0);
    }

    uint8_t channel() const { return channel_; }
    bool locked() const { return locked_; }

    void tick(const uint32_t now) {
        if (locked_) {
            if (now - lock_last_ms_ < kLockIdleMs && now - lock_ms_ < kLockMaxMs) return;
            locked_ = false;
            pause_ms_ = now;
            paused_ = true;
        } else if (now - slot_ms_ < (channel_ < 37 && profile_ == Wide ? 110 : 125)) {
            return;
        }
        slot_ms_ = now;
        channel_ = channel_at(++step_);
    }

    void close_old(const uint32_t now) {
        for (auto& d : devices_)
            if (d.open && now - d.last_ms >= kEncounterMs) close(d);
    }
    void close_all() {
        for (auto& d : devices_)
            if (d.open) close(d);
    }
    void clear() {
        close_all();
        for (auto& d : devices_) d = {};
        current_ = nullptr;
        locked_ = false;
    }

    // adjust_db: what the gain settings add
    void on_hit(const Hit& hit, const int adjust_db, const uint32_t now) {
        Device& d = find(hit);
        const int db = hit.db - adjust_db;
        const bool again = d.open && now - d.last_ms <= kSecondMs && d.hit.channel == hit.channel;
        const bool first = !d.open;
        if (first) {
            if (d.count) d = {};  // a new encounter with a device that was away
            d.open = true;
            d.first_ms = d.window_ms = now;
            d.first_db = d.peak_db = d.smooth_db = db;
        }
        Hit merged = hit;
        if (!merged.name[0]) memcpy(merged.name, d.hit.name, sizeof(merged.name));
        if (d.hit.level > hit.level) merged.level = d.hit.level, merged.reason = d.hit.reason;
        d.hit = merged;
        ++d.count;
        if (db > d.peak_db) d.peak_db = db;
        d.smooth_db = db > d.smooth_db ? db : (d.smooth_db * 3 + db) / 4;
        d.last_db = db;
        follow_trend(d, db, now);
        d.last_ms = now;

        if (!current_ || &d == current_ || now - current_->last_ms > kFreshMs || d.hit.level > current_->hit.level ||
            (d.hit.level == current_->hit.level && d.smooth_db >= current_->smooth_db + 6))
            current_ = &d;
        if (first) app_.on_first(d);

        // A prefix alone is a weak hint, which has to come twice.
        if (locked_) {
            if (!memcmp(lock_mac_, hit.mac, 6)) lock_last_ms_ = now;
        } else if ((hit.level != Possible || again) && hit.channel != 14 && !(paused_ && now - pause_ms_ < kLockPauseMs)) {
            paused_ = false;
            locked_ = true;
            lock_ms_ = lock_last_ms_ = now;
            memcpy(lock_mac_, hit.mac, 6);
            channel_ = hit.channel;  // a strong network is also heard on the channels beside its own
        }
    }

    // The one to show on top: the likeliest, then the strongest of those heard lately.
    const Device* current() const { return current_; }
    bool fresh(const Device& d, const uint32_t now) const { return d.count && now - d.last_ms <= kFreshMs; }

    // The n-th last heard, or null
    const Device* recent(const int n) const {
        const Device* found = nullptr;
        for (int k = 0; k <= n; ++k) {
            const Device* next = nullptr;
            for (const auto& d : devices_)
                if (d.count && (!found || older(d, *found)) && (!next || older(*next, d))) next = &d;
            if (!next) return nullptr;
            found = next;
        }
        return found;
    }

    // Between two beeps: shorter the stronger, as What-The-Flock does it.
    static int beep_ms(const int db) {
        static constexpr int8_t at[] = {-95, -90, -80, -70, -60, -50, -46};
        static constexpr int16_t ms[] = {3000, 2600, 1800, 1100, 565, 263, 125};
        if (db <= at[0]) return ms[0];
        for (int k = 1; k < 7; ++k)
            if (db <= at[k]) return ms[k - 1] + (db - at[k - 1]) * (ms[k] - ms[k - 1]) / (at[k] - at[k - 1]);
        return ms[6];
    }

   private:
    bool older(const Device& a, const Device& b) const {
        return a.last_ms != b.last_ms ? a.last_ms < b.last_ms : &a > &b;
    }

    uint8_t wifi_channel(const uint32_t step) const {
        if (profile_ == Wide) return 1 + step % 13;
        const uint32_t slot = profile_ == Balanced ? step % 7 : step % 6;
        if (slot < 6) return 1 + 5 * (slot % 3);
        // 2 3 4 5 7 8 9 10 12 13
        const uint32_t other = step / 7 % 10;
        return 2 + other + (other >= 4) + (other >= 8);
    }
    uint8_t channel_at(const uint32_t step) const {
        if (radios_ == Bluetooth) return 37 + step % 3;
        if (radios_ == Wifi) return wifi_channel(step);
        const uint32_t wifi = profile_ == Wide ? 13 : profile_ == Balanced ? 7 : 6;
        const uint32_t slot = step % (3 + wifi), round = step / (3 + wifi);
        return slot < 3 ? 37 + slot : wifi_channel(round * wifi + slot - 3);
    }

    Device& find(const Hit& hit) {
        Device* oldest = nullptr;
        for (auto& d : devices_) {
            if (d.count && !memcmp(d.hit.mac, hit.mac, 6) && d.hit.bluetooth() == hit.bluetooth()) return d;
            if (!oldest || (oldest->count && (!d.count || older(d, *oldest)))) oldest = &d;
        }
        if (oldest->open) close(*oldest);
        if (oldest == current_) current_ = nullptr;
        *oldest = {};
        return *oldest;
    }

    void close(Device& d) {
        d.open = false;
        app_.on_end(d);
    }

    static void follow_trend(Device& d, const int db, const uint32_t now) {
        if (d.count > 1 && now - d.last_ms > 10000) {  // what was before says nothing any more
            d.has_before = false;
            d.trend = 0;
            d.window_count = d.window_sum = 0;
            d.window_ms = now;
        }
        if (d.window_count && now - d.window_ms >= 1000) {
            const int mean = d.window_sum / d.window_count;
            if (!d.has_before) {
                d.window_before = mean;
                d.has_before = true;
            } else if (mean >= d.window_before + 3) {
                d.trend = d.trend <= 0 ? 1 : d.trend < 3 ? d.trend + 1 : 3;
                d.window_before = mean;
                d.moved_ms = now;
            } else if (mean <= d.window_before - 3) {
                d.trend = d.trend >= 0 ? -1 : d.trend > -3 ? d.trend - 1 : -3;
                d.window_before = mean;
                d.moved_ms = now;
            } else if (now - d.moved_ms >= 5000) {
                d.trend = 0;
            }
            d.window_count = d.window_sum = 0;
            d.window_ms = now;
        }
        d.window_sum += db;
        ++d.window_count;
    }

    App& app_;
    Device devices_[kDevices]{};
    Device* current_{nullptr};
    uint8_t radios_{Both}, profile_{Balanced}, channel_{37};
    uint32_t step_{0}, slot_ms_{0};
    bool locked_{false}, paused_{false};
    uint32_t lock_ms_{0}, lock_last_ms_{0}, pause_ms_{0};
    uint8_t lock_mac_[6]{};
};

}  // namespace flock

#endif
