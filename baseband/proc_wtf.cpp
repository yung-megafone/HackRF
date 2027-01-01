/*
 * M4 radio image of WTF: receives Wi-Fi or Bluetooth LE announcements, and tells the app about those that match.
 * Copyright (C) 2027 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "audio_dma.hpp"
#include "baseband_processor.hpp"
#include "baseband_thread.hpp"
#include "event_m4.hpp"
#include "portapack_shared_memory.hpp"

#include "flock_beep.hpp"
#include "flock_message.hpp"
#include "flock_rx.hpp"

#include <memory>

static flock::Link& link_to_app() {
    return *reinterpret_cast<flock::Link*>(shared_memory.bb_data.data);
}

class WtfProcessor : public BasebandProcessor {
   public:
    WtfProcessor() {
        link_to_app().frames = 0;
        audio::dma::init_audio_out(sound_, flock::Beeper::kWave);
        baseband_thread_.start();
    }

    void execute(const buffer_c8_t& buffer) override {
        static_assert(CH_FREQUENCY == 1000);  // chTimeNow() is in ms
        if (const uint32_t wanted = beep_hz_) {
            beep_hz_ = 0;
            beeper_.start(wanted, beep_ms_, chTimeNow());
        }
        beeper_.update(sound_, chTimeNow());

        const uint8_t wanted = link_to_app().channel;
        if (wanted != channel_) {
            channel_ = wanted;
            skip_ = 4;  // may still be from the channel before, or from while the radio settles
            if (bluetooth())
                bluetooth_.reset(wanted);
            else
                wifi_.reset();
        }
        if (!channel_ || (skip_ && skip_--)) return;
        const auto* samples = reinterpret_cast<const flock::Iq*>(buffer.p);
        if (bluetooth())
            bluetooth_.execute(samples, buffer.count);
        else
            wifi_.execute(samples, buffer.count);
    }

    void on_message(const Message* const message) override {
        if (message->id != Message::ID::AudioBeep) return;
        const auto& beep = *static_cast<const AudioBeepMessage*>(message);
        beep_ms_ = beep.duration_ms;
        beep_hz_ = beep.freq;  // last: execute() in the other thread waits for it
    }

    void on_wifi(const uint8_t* frame, const int length, const int8_t db) {
        report(db, flock::match_wifi(frame, length, channel_, message_.hit));
    }
    void on_bluetooth(const uint8_t* packet, const int length, const int8_t db) {
        report(db, flock::match_bluetooth(packet, length, channel_, message_.hit));
    }

   private:
    bool bluetooth() const { return channel_ >= 37; }
    void report(const int8_t db, const bool matched) {
        auto& link = link_to_app();
        link.frames = link.frames + 1;
        if (!matched) return;
        message_.hit.db = db;
        shared_memory.application_queue.push(message_);
    }

    uint8_t channel_{0};
    uint8_t skip_{0};
    FlockHitMessage message_{};
    volatile uint32_t beep_hz_{0}, beep_ms_{0};
    flock::Beeper beeper_{};
    audio::sample_t sound_[flock::Beeper::kFrames]{};
    flock::WifiRx<WtfProcessor> wifi_{*this};
    flock::BluetoothRx<WtfProcessor> bluetooth_{*this};
    BasebandThread baseband_thread_{11000000, this, baseband::Direction::Receive, false};
};

int main() {
    EventDispatcher event_dispatcher{std::make_unique<WtfProcessor>()};
    event_dispatcher.run();
    return 0;
}
