/*
 * P25 Phase 2 voice, one of the two channels: dv::Frame in, call details and 8 kHz speech out. Clear calls only.
 * No Mayhem headers, so the PC tests run exactly this code.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __P25P2_VOICE_H__
#define __P25P2_VOICE_H__

#include <stdint.h>

#include <new>
#include <type_traits>

#include "ambe_decoder.hpp"
#include "dv_keystream.hpp"
#include "dv_protocol.hpp"
#include "p25_voice.hpp"
#include "p25_voice_state.hpp"
#include "p25p2_air.hpp"

namespace dv {

// Sink: on_state(const P25State&), on_speech(const int16_t* samples, int count)
template <typename Sink>
class P25P2Voice {
   public:
    // Voice comes in lumps of 40 or 80 ms, with pauses of up to 120 ms in between.
    static constexpr int kStartMs = 95;

    explicit P25P2Voice(Sink& sink)
        : sink_{sink} {}

    void select(const uint8_t channel, const volatile uint8_t* seed) {
        air_.select(channel, seed);
        state_ = {};
        privacy_ = Privacy::Unknown;
    }

    void feed(const Frame& in) {
        if (in.kind == P25_START) {
            // The stream was interrupted: this may be another call.
            air_.reset();
            privacy_ = Privacy::Unknown;
        }
        state_.offset_hz = in.offset_hz;
        for (int n = 0; n < in.count; n++) {
            const auto event = air_.feed(in.data[n >> 2] >> (6 - 2 * (n & 3)) & 3);
            if (event == P25P2Air::Mac) on_mac(air_.mac(), air_.mac_length());
            if (event == P25P2Air::Voice) on_voice();
        }
    }

   private:
    // As in Phase 1, there is no sound until the call itself said that it is clear.
    enum class Privacy : uint8_t { Unknown, Clear, Encrypted };
    enum Mac : uint8_t { Start = 1, End = 2, Idle = 3, Active = 4, Hangtime = 6 };

    void on_mac(const uint8_t* b, const int length) {
        const uint8_t kind = b[0] >> 5;
        switch (kind) {
            case Start:
                if (state_.activity != P25State::Voice) new_call();
                set_privacy(b[10], b[11] << 8 | b[12]);
                set_addresses(u16(b + 16), u24(b + 13));
                break;
            case Active:
                user(b, length);
                if (state_.activity != P25State::Voice) return;
                break;
            case End:
            case Idle:
            case Hangtime:
                state_.activity = state_.activity == P25State::Voice || state_.activity == P25State::Ended
                                      ? P25State::Ended
                                      : P25State::Idle;
                state_.playing = false;
                privacy_ = Privacy::Unknown;
                break;
            default:
                return;
        }
        sink_.on_state(state_);
    }

    // Who talks, which is the first message of those sent during a call.
    void user(const uint8_t* b, const int length) {
        if (length < 8 || (b[1] != 0x01 && b[1] != 0x21)) return;
        if (state_.activity != P25State::Voice) return;
        state_.emergency = b[2] & 0x80;
        set_addresses(u16(b + 3), u24(b + 5));
    }

    void on_voice() {
        if (state_.activity != P25State::Voice) new_call();
        if (air_.sync_ok()) set_privacy(air_.algorithm(), air_.key_id());
        int wrong = 0;
        for (int i = 0; i < air_.frames(); i++) {
            uint8_t bits[AmbeFrame::kBits];
            wrong += AmbeFrame::unpack(air_.frame(i), bits).total;
        }
        state_.errors = wrong * 100 / (air_.frames() * 72);
        state_.playing = privacy_ == Privacy::Clear;
        sink_.on_state(state_);
        for (int i = 0; state_.playing && i < air_.frames(); i++) {
            int16_t speech[AmbeDecoder::kSamples];
            ambe_.decode(air_.frame(i), nullptr, speech);
            sink_.on_speech(speech, AmbeDecoder::kSamples);
        }
    }

    void new_call() {
        const int16_t offset = state_.offset_hz;
        state_ = {};
        state_.offset_hz = offset;
        state_.activity = P25State::Voice;
        ambe_.reset();
    }

    void set_privacy(const uint8_t algorithm, const uint16_t key_id) {
        privacy_ = algorithm == P25Air::kClear ? Privacy::Clear : Privacy::Encrypted;
        state_.encrypted = state_.key_known = privacy_ == Privacy::Encrypted;
        state_.algorithm = algorithm;
        state_.key_id = key_id;
    }

    void set_addresses(const uint16_t group, const uint32_t source) {
        if (!group) return;
        state_.ids_known = true;
        state_.to = group;
        state_.from = source;
    }

    static uint16_t u16(const uint8_t* b) { return b[0] << 8 | b[1]; }
    static uint32_t u24(const uint8_t* b) { return static_cast<uint32_t>(b[0]) << 16 | u16(b + 1); }

    Sink& sink_;
    P25P2Air air_{};
    AmbeDecoder ambe_{};
    P25State state_{};
    Privacy privacy_{Privacy::Unknown};
};

/* What a trunked system sends: Phase 1 on the control channel, and calls of both kinds. The app's choice: 0 for Phase 1,
 * 1 or 2 for a slot of Phase 2, whose scrambler's seed it has put where the keystream would be.
 * Only one of the decoders exists at a time: together they are too big. */
template <typename Sink>
class P25AnyVoice {
   public:
    explicit P25AnyVoice(Sink& sink)
        : sink_{sink} { new (place_) Phase1{sink_}; }
    P25AnyVoice(const P25AnyVoice&) = delete;
    P25AnyVoice& operator=(const P25AnyVoice&) = delete;

    void select(const uint8_t choice) {
        if (choice == choice_) return;
        if (!choice)
            new (place_) Phase1{sink_};
        else if (!choice_)
            new (place_) Phase2{sink_};
        if (choice) as<Phase2>().select(choice - 1, sink_.keys().bytes);
        choice_ = choice;
        started_ = false;
    }
    void feed(const Frame& in, uint32_t /* now_ms */ = 0) {
        started_ |= in.kind == P25_START;
        if (!started_) return;  // still from before
        if (choice_)
            as<Phase2>().feed(in);
        else
            as<Phase1>().feed(in);
    }

   private:
    using Phase1 = P25Voice<Sink, true>;
    using Phase2 = P25P2Voice<Sink>;

    template <typename T>
    T& as() {
        static_assert(std::is_trivially_destructible_v<T>);
        return *std::launder(reinterpret_cast<T*>(place_));
    }
    static constexpr size_t kSize =
        sizeof(Phase1) > sizeof(Phase2) ? sizeof(Phase1) : sizeof(Phase2);

    Sink& sink_;
    uint8_t choice_{0};
    bool started_{false};
    alignas(8) unsigned char place_[kSize];
};

}  // namespace dv

#endif
