/*
 * P25 Phase 1 voice: dv::Frame in, call details and 8 kHz speech out. Clear calls, and those the app has the key of.
 * No Mayhem headers, so the PC tests run exactly this code.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __P25_VOICE_H__
#define __P25_VOICE_H__

#include <stdint.h>
#include <string.h>

#include "dv_keystream.hpp"
#include "dv_protocol.hpp"
#include "imbe_decoder.hpp"
#include "p25_air.hpp"
#include "p25_voice_state.hpp"

namespace dv {

/* Sink: on_state(const P25State&), on_speech(const int16_t* samples, int count), and const KeyStream& keys()
 * kClearOnly: for the image that has Phase 2 too, and no room or use for keys. */
template <typename Sink, bool kClearOnly = false>
class P25Voice {
   public:
    explicit P25Voice(Sink& sink)
        : sink_{sink} {}

    void feed(const Frame& in, uint32_t /* now_ms */ = 0) {
        if (in.kind == DMR_BURST) return;
        if (in.kind == P25_START) {
            // The stream was interrupted: this may be another call.
            air_.reset();
            privacy_ = Privacy::Unknown;
        }
        state_.offset_hz = in.offset_hz;
        for (int n = 0; n < in.count && n < 144; n++) {
            const uint8_t dibit = in.data[n >> 2] >> (6 - 2 * (n & 3)) & 3;
            if (air_.feed(dibit)) on_data_unit(air_.unit());
        }
    }

    void select(uint8_t) {}  // P25 Phase 1 has no slots

   private:
    /* Only the encryption sync, in the header and every second voice unit, is proof either way. The
     * service bit is not set by all systems, so until a sync came in there is no sound. */
    enum class Privacy : uint8_t { Unknown, Clear, Encrypted };

    void on_data_unit(const P25Unit& f) {
        state_.nac = f.nac;
        switch (f.type) {
            case P25Unit::Header:
                new_call();
                set_privacy(f);
                break;
            case P25Unit::Voice1:
            case P25Unit::Voice2:
                if (state_.activity != P25State::Voice) new_call();
                decode_channel(f);
                state_.playing = decrypt(f.type == P25Unit::Voice2);
                if (f.type == P25Unit::Voice1)
                    set_addresses(f);
                else
                    set_privacy(f);
                if (privacy_ == Privacy::Clear) state_.playing = true;
                break;
            case P25Unit::End:
            case P25Unit::EndWithLink:
                // Repeaters fill idle time with these, so only a call can end.
                state_.activity = state_.activity == P25State::Voice || state_.activity == P25State::Ended
                                      ? P25State::Ended
                                      : P25State::Idle;
                break;
            case P25Unit::Control:
                state_.activity = P25State::Control;
                state_.blocks = f.blocks;
                memcpy(state_.block, f.block, sizeof(state_.block));
                break;
            case P25Unit::Data:
                state_.activity = P25State::Data;
                break;
            default:
                return;
        }
        if (state_.activity != P25State::Voice) {
            state_.playing = false;
            privacy_ = Privacy::Unknown;
        }
        sink_.on_state(state_);

        if (state_.playing && (f.type == P25Unit::Voice1 || f.type == P25Unit::Voice2)) {
            for (int i = 0; i < 9; i++) {
                int16_t speech[ImbeDecoder::kSamples];
                imbe_.decode(bits_[i], errors_[i], speech);
                sink_.on_speech(speech, ImbeDecoder::kSamples);
            }
        }
    }

    // The error correction is outside the encryption, so this rates the signal of any call.
    void decode_channel(const P25Unit& f) {
        int wrong = 0;
        for (int i = 0; i < 9; i++) {
            errors_[i] = imbe_channel(f.voice[i], bits_[i]);
            wrong += errors_[i].total;
        }
        state_.errors = wrong * 100 / (9 * 144);
    }

    // A superframe is an LDU1 and an LDU2, with the sync that came before it.
    bool decrypt([[maybe_unused]] const bool second) {
        if constexpr (kClearOnly) return false;
        const bool lost = !second && started_;  // the LDU2 with a new sync did not come in
        started_ = true;
        if (lost) synced_ = false;
        const KeyStream& keys = sink_.keys();
        const int half = state_.key_serial & 1;
        if (privacy_ != Privacy::Encrypted || !synced_ || keys.tag[half] != state_.key_serial) return false;
        const uint8_t* key = keys.bytes + half * KeyStream::kP25 + (second ? 101 : 0);
        for (int i = 0; i < 9; i++) {
            if (i == 8) key += 2;  // low speed data
            for (int b = 0; b < 88; b++) bits_[i][b] ^= key[b >> 3] >> (7 - (b & 7)) & 1;
            key += 11;
        }
        return true;
    }

    void new_call() {
        const P25State old = state_;
        state_ = {};
        state_.nac = old.nac;
        state_.offset_hz = old.offset_hz;
        state_.key_serial = old.key_serial;
        state_.activity = P25State::Voice;
        imbe_.reset();
    }

    void set_privacy(const P25Unit& f) {
        state_.key_serial = next_serial(state_.key_serial);
        state_.sync_ok = f.sync_ok;
        memcpy(state_.sync, f.sync, sizeof(state_.sync));
        started_ = false;
        synced_ = true;
        if (!f.sync_ok) return;
        privacy_ = f.algorithm == P25Air::kClear ? Privacy::Clear : Privacy::Encrypted;
        state_.encrypted = state_.key_known = privacy_ == Privacy::Encrypted;
        state_.algorithm = f.algorithm;
        state_.key_id = f.key_id;
    }

    void set_addresses(const P25Unit& f) {
        // Protected or manufacturer link control has no readable addresses. The top bit: protected.
        const uint8_t* link = f.link;
        const auto number = [&](const int at, const int bytes) {
            uint32_t v = 0;
            for (int i = 0; i < bytes; i++) v = v << 8 | link[at + i];
            return v;
        };
        const bool group = link[0] == 0x00;
        if (!f.link_ok || !(group || link[0] == 0x03) || link[1] > 1) return;
        state_.ids_known = true;
        state_.group = group;
        state_.emergency = link[2] & 0x80;
        if (privacy_ == Privacy::Unknown) state_.encrypted = link[2] & 0x40;
        state_.to = group ? number(4, 2) : number(3, 3);
        state_.from = number(6, 3);
    }

    Sink& sink_;
    P25AirWith<kClearOnly> air_{};
    ImbeDecoder imbe_{};
    uint8_t bits_[9][88]{};
    ImbeErrors errors_[9]{};
    P25State state_{};
    Privacy privacy_{Privacy::Unknown};
    bool synced_{false};   // state_.key_serial is that of the superframe coming in
    bool started_{false};  // its LDU1 came in
};

}  // namespace dv

#endif
