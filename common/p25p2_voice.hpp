/*
 * P25 Phase 2 voice, one of the two channels: dv::Frame in, call details and 8 kHz speech out. Clear calls, and those the app has the key of.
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

// Sink: on_state(const P25State&), on_speech(const int16_t* samples, int count), and with kKeys const KeyStream& keys()
// kKeys: also encrypted calls, with the key stream from the app.
template <typename Sink, bool kKeys = false>
class P25P2Voice {
   public:
    // Voice comes in lumps of 40 or 80 ms, with pauses of up to 120 ms in between.
    static constexpr int kStartMs = 95;

    explicit P25P2Voice(Sink& sink)
        : sink_{sink} {}

    void select(const uint8_t channel, const volatile uint8_t* seed) {
        air_.select(channel, seed);
        const uint8_t serial = state_.key_serial;
        state_ = {};
        if constexpr (kKeys) state_.key_serial = serial;
        privacy_ = Privacy::Unknown;
    }

    // The app must never see a number again soon, so this outlives the decoder.
    uint8_t serial() const { return state_.key_serial; }
    void set_serial(const uint8_t serial) { state_.key_serial = serial; }

    void feed(const Frame& in) {
        if (in.kind == P25_START) {
            // The stream was interrupted: this may be another call.
            air_.reset();
            privacy_ = Privacy::Unknown;
        }
        state_.offset_hz = in.offset_hz;
        for (int n = 0; n < in.count; n++) {
            const auto event = air_.feed(in.data[n >> 2] >> (6 - 2 * (n & 3)) & 3);
            if constexpr (kKeys)
                if (event != Air::Nothing) count(event == Air::Voice);
            if (event == Air::Mac) on_mac(air_.mac(), air_.mac_length());
            if (event == Air::Voice) on_voice();
        }
    }

   private:
    using Air = P25P2AirWith<kKeys>;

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
                if constexpr (kKeys) start(b);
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
                if constexpr (kKeys) part_ = kUnknown;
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

    /* A superframe of the encryption is 5 voice slots: 4 with 4 frames, then one with 2, which completes the sync of the next
     * superframe. The start message has that of the first, and says how many slots are in between.
     * Called for each event before all else: finds the key stream of this burst, and numbers the superframes. */
    void count(const bool voice) {
        key_ = nullptr;
        if (air_.gap()) part_ = kUnknown;
        if (!air_.voice_slot()) return;
        if (voice && state_.activity != P25State::Voice) new_call();
        const bool two = voice && air_.frames() == 2;
        if (voice && (two ? part_ != 4 : part_ < 0 || part_ > 3)) part_ = kUnknown;
        const bool known = part_ != kUnknown;
        if (voice && known && privacy_ == Privacy::Encrypted) {
            const KeyStream& keys = sink_.keys();
            const int half = state_.key_serial & 1;
            if (keys.tag[half] == state_.key_serial) key_ = keys.bytes + half * KeyStream::kP25 + 28 * part_;
        }
        if (known) part_++;
        if (!two && part_ != 5) return;
        part_ = 0;
        const bool sync_ok = two && air_.sync_ok();
        // Without a sync the app works it out from the last one. Not if superframes are missing: a number left out tells it.
        if (!known && !sync_ok) next();
        next();
        state_.sync_ok = sync_ok;
        if (sync_ok) air_.indicator(state_.sync);
        if (!voice && state_.activity == P25State::Voice) sink_.on_state(state_);
    }
    void start(const uint8_t* b) {
        // It is sent more than once.
        const bool same = state_.sync_ok && !memcmp(state_.sync, b + 1, sizeof(state_.sync));
        if (air_.voice_slot())
            part_ = -(b[0] >> 2 & 7);
        else if (!same)
            part_ = kUnknown;
        if (same || part_ == kUnknown) return;
        next();
        state_.sync_ok = true;
        memcpy(state_.sync, b + 1, sizeof(state_.sync));
    }
    void next() { state_.key_serial = next_serial(state_.key_serial); }

    void on_voice() {
        if (state_.activity != P25State::Voice) new_call();
        if (air_.sync_ok()) set_privacy(air_.algorithm(), air_.key_id());
        int wrong = 0;
        for (int i = 0; i < air_.frames(); i++) {
            uint8_t bits[AmbeFrame::kBits];
            wrong += AmbeFrame::unpack(air_.frame(i), bits).total;
        }
        state_.errors = wrong * 100 / (air_.frames() * 72);
        if constexpr (kKeys)
            if (privacy_ != Privacy::Encrypted) key_ = nullptr;
        state_.playing = privacy_ == Privacy::Clear || (kKeys && key_);
        sink_.on_state(state_);
        for (int i = 0; state_.playing && i < air_.frames(); i++) {
            int16_t speech[AmbeDecoder::kSamples];
            if constexpr (kKeys)
                ambe_.decode(air_.frame(i), key_ ? key_ + 7 * i : nullptr, speech);
            else
                ambe_.decode(air_.frame(i), nullptr, speech);
            sink_.on_speech(speech, AmbeDecoder::kSamples);
        }
    }

    void new_call() {
        const int16_t offset = state_.offset_hz;
        const uint8_t serial = state_.key_serial;
        state_ = {};
        state_.offset_hz = offset;
        if constexpr (kKeys) state_.key_serial = serial;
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
    Air air_{};
    AmbeDecoder ambe_{};
    P25State state_{};
    Privacy privacy_{Privacy::Unknown};
    // With kKeys:
    static constexpr int8_t kUnknown = -100;
    int8_t part_{kUnknown};  // of the superframe, 0 - 4: the next voice slot. Negative: that many slots before the first
    const uint8_t* key_{nullptr};
};

// Of Phase 1 only the control channel.
template <typename Sink>
class P25Control {
   public:
    explicit P25Control(Sink& sink)
        : sink_{sink} {}

    void feed(const Frame& in) {
        if (in.kind == P25_START) air_.reset();
        for (int n = 0; n < in.count; n++) {
            if (!air_.feed(in.data[n >> 2] >> (6 - 2 * (n & 3)) & 3)) continue;
            const P25Unit& f = air_.unit();
            P25State state{};
            state.nac = f.nac;
            state.offset_hz = in.offset_hz;
            state.activity = P25State::Control;
            state.blocks = f.blocks;
            memcpy(state.block, f.block, sizeof(state.block));
            sink_.on_state(state);
        }
    }

   private:
    Sink& sink_;
    P25AirWith<true, false> air_{};
};

/* What a trunked system sends: Phase 1 on the control channel, and calls of both kinds. The app's choice: 0 for Phase 1,
 * 1 or 2 for a slot of Phase 2, whose scrambler's seed it has put at the end of the KeyStream.
 * Only one of the decoders exists at a time: together they are too big.
 * kKeys: encrypted calls too, but those of Phase 2 only. */
template <typename Sink, bool kKeys = false>
class P25AnyVoice {
   public:
    explicit P25AnyVoice(Sink& sink)
        : sink_{sink} { new (place_) Phase1{sink_}; }
    P25AnyVoice(const P25AnyVoice&) = delete;
    P25AnyVoice& operator=(const P25AnyVoice&) = delete;

    void select(const uint8_t choice) {
        if (choice == choice_) return;
        if constexpr (kKeys)
            if (choice_) serial_ = as<Phase2>().serial();
        if (!choice)
            new (place_) Phase1{sink_};
        else if (!choice_)
            new (place_) Phase2{sink_};
        if constexpr (kKeys)
            if (choice) as<Phase2>().set_serial(serial_);
        if (choice) as<Phase2>().select(choice - 1, sink_.keys().bytes + KeyStream::kSeed);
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
    using Phase1 = std::conditional_t<kKeys, P25Control<Sink>, P25Voice<Sink, true>>;
    using Phase2 = P25P2Voice<Sink, kKeys>;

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
    uint8_t serial_{0};  // of the last call's key stream
    alignas(8) unsigned char place_[kSize];
};

}  // namespace dv

#endif
