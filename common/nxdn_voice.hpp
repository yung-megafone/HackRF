/*
 * NXDN voice: dv::NxdnFrame in, call details and 8 kHz speech out. Clear calls only.
 * Conventional and Type-C systems; the half rate codec, which is AMBE+2 as in DMR.
 * No Mayhem headers, so the PC tests run exactly this code.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __NXDN_VOICE_H__
#define __NXDN_VOICE_H__

#include <stdint.h>

#include "ambe_decoder.hpp"
#include "nxdn_rx.hpp"
#include "nxdn_voice_state.hpp"

namespace dv {

// Sink: on_state(const NxdnState&), and on_speech(const int16_t* samples, int count)
template <typename Sink>
class NxdnVoice {
   public:
    using Frame = NxdnFrame;

    explicit NxdnVoice(Sink& sink)
        : sink_{sink} {}

    void select(uint8_t) {}  // the channel width is up to the receiver

    void feed(const NxdnFrame& in, const uint32_t now_ms) {
        frame_ = in;
        descramble();
        int lich = read_lich();
        // In a call it went on as before then: every frame alike, or every second one.
        const bool guessed = lich < 0 && state_.playing;
        if (guessed) lich = before_[1];
        before_[1] = before_[0];
        before_[0] = lich;
        if (lich < 0) return;
        if (now_ms - heard_ms_ > kForgetMs) {
            if (state_.activity == NxdnState::Voice) state_.activity = NxdnState::Ended;
            parts_ = 0;
            ran_sure_ = false;
        }
        state_.offset_hz = in.offset_hz;
        state_.outer_hz = in.outer_hz;

        const int channel = lich >> 5, kind = lich >> 3 & 3;
        // Which halves are voice: bit 0 the first, bit 1 the second.
        const int voice = kind == SuperFrame ? (lich >> 2 & 1) | (lich & 2) : 0;
        bool good = false;
        if (channel == 0 || kind == UserData) {
            // Messages that are not read. Only a parity bit says so: wait for a second one.
            good = unread_ == lich;
            unread_ = lich;
            if (good) state_.activity = channel == 0 ? NxdnState::Control : NxdnState::Data;
        } else {
            unread_ = -1;
            good = on_sacch(kind);
            if (kind != Idle) {
                for (int half = 0; half < 2; half++)
                    if (!guessed && !(voice >> half & 1)) good |= on_facch(half);
            }
        }
        if (good) heard_ms_ = now_ms;
        if (good && voice && state_.activity != NxdnState::Voice) start_call();

        state_.playing = state_.activity == NxdnState::Voice && state_.ids_known && !state_.cipher && !state_.full_rate;
        if (good) sink_.on_state(state_);
        if (state_.playing && voice) play(voice);
    }

   private:
    static constexpr uint32_t kForgetMs = 1000;  // three superframes of 320 ms: over, though nobody said so
    enum Kind { Single = 0, UserData = 1, SuperFrame = 2, Idle = 3 };
    enum Position { Lich = 0, Sacch = 16, Halves = 76, HalfBits = 144, AmbeBits = 72 };  // in bits after the sync

    // The sign of every symbol is scrambled with x^9 + x^4 + 1.
    void descramble() {
        unsigned r = 0xE4;
        for (int i = 0; i < NxdnFrame::kDibits; i++) {
            if (r & 1) frame_.data[i >> 2] ^= 0x80 >> (2 * (i & 3));
            r = r >> 1 | ((r ^ r >> 4) & 1) << 8;
        }
    }

    // What the frame holds: 7 bits, or -1 for damaged or not known.
    int read_lich() const {
        int v = 0;
        for (int i = 0; i < 16; i += 2) v = v << 1 | frame_.bit(Lich + i);
        const int parity = (v >> 7 ^ v >> 6 ^ v >> 5 ^ v >> 4) & 1;
        if (parity != (v & 1)) return -1;
        v >>= 1;
        const int channel = v >> 5;
        if (channel == 0) return v == 0x01 || v == 0x05 ? v : -1;  // from a control station
        // 3 is Type-D trunking and Japan's DCR, which are built differently.
        return channel == 3 ? -1 : v;
    }

    /* Undo interleaving, puncturing and the convolutional code (K = 5, rate 1/2) by Viterbi's algorithm.
     * `columns` were written along and `rows` across; in every `period` coded bits, `gap` was not sent. */
    void decode(const int at, const int bits, const int columns, const int rows, const int period, const int gap, uint8_t* out) const {
        uint8_t cost[16], next[16];
        uint16_t dropped[96];
        for (int s = 0; s < 16; s++) cost[s] = s ? 60 : 0;
        int taken = 0;
        for (int i = 0; i < bits; i++) {
            int code[2];  // 0, 1, or -1 for not sent
            for (int k = 0; k < 2; k++) {
                code[k] = -1;
                if ((2 * i + k) % period != gap) {
                    code[k] = frame_.bit(at + taken % columns * rows + taken / columns);
                    taken++;
                }
            }
            dropped[i] = 0;
            uint8_t least = 255;
            for (int n = 0; n < 16; n++) {  // n: the last four bits, the newest lowest
                const int d = n & 1, d1 = n >> 1 & 1, d2 = n >> 2 & 1, d3 = n >> 3;
                uint8_t best = 255;
                for (int d4 = 0; d4 < 2; d4++) {
                    const int g1 = d ^ d3 ^ d4, g2 = d ^ d1 ^ d2 ^ d4;
                    const uint8_t c = cost[n >> 1 | d4 << 3] + (code[0] == (g1 ^ 1)) + (code[1] == (g2 ^ 1));
                    if (c < best) {
                        best = c;
                        dropped[i] = (dropped[i] & ~(1 << n)) | d4 << n;
                    }
                }
                next[n] = best;
                if (best < least) least = best;
            }
            for (int n = 0; n < 16; n++) cost[n] = next[n] - least;
        }
        for (int i = 0; i < (bits + 7) / 8; i++) out[i] = 0;
        int s = 0;  // the last four bits sent are 0
        for (int i = bits - 1; i >= 0; i--) {
            out[i >> 3] |= (s & 1) << (7 - (i & 7));
            s = s >> 1 | (dropped[i] >> s & 1) << 3;
        }
    }

    // Is the check value of `width` bits after `bits` data bits right?
    static bool check(const uint8_t* data, const int bits, const int width, const unsigned poly) {
        const unsigned top = 1u << (width - 1), all = 2 * top - 1;
        unsigned r = all;
        for (int i = 0; i < bits + width; i++) {
            const unsigned in = data[i >> 3] >> (7 - (i & 7)) & 1;
            // Through the check value too: what is left is then 0.
            r = ((r & top) ? 1u : 0u) ^ in ? (r << 1 ^ poly) & all : r << 1 & all;
        }
        return r == 0;
    }

    // The slow channel in every frame: access number, and a quarter of a message.
    bool on_sacch(const int kind) {
        uint8_t v[5];
        decode(Sacch, 36, 12, 5, 6, 5, v);
        if (!check(v, 26, 6, 0x27)) {
            parts_ = 0;
            return false;
        }
        if ((v[0] & 0x3F) != ran_seen_) parts_ = 0;
        const bool good = on_ran(v[0] & 0x3F);
        const int part = 3 - (v[0] >> 6);
        if (kind != SuperFrame || part != parts_) parts_ = 0;
        if (kind != SuperFrame || part != parts_) return good;
        // 18 bits each
        for (int i = 0; i < 18; i++) {
            const int to = part * 18 + i, bit = v[(8 + i) >> 3] >> (7 - (i & 7)) & 1;
            uint8_t& b = message_[to >> 3];
            const uint8_t mask = 0x80 >> (to & 7);
            b = bit ? b | mask : b & ~mask;
        }
        if (++parts_ == 4) {
            parts_ = 0;
            on_message(message_);
        }
        return good;
    }

    // Its check lets one random frame in 64 pass, so believe a RAN when it comes a second time.
    bool on_ran(const int ran) {
        if (ran != ran_seen_) {
            ran_seen_ = ran;
            ran_sure_ = false;
            return false;
        }
        ran_sure_ = true;
        state_.ran = ran;
        return true;
    }

    // The fast channel, in place of voice.
    bool on_facch(const int half) {
        uint8_t v[12];
        decode(Halves + half * HalfBits, 96, 16, 9, 4, 1, v);
        if (!check(v, 80, 12, 0x80F)) return false;
        // This check can be trusted at once. But radios end a call with a RAN of 0, which is not the channel's.
        if (ran_seen_ >= 0 && state_.activity != NxdnState::Voice && state_.activity != NxdnState::Ended) {
            ran_sure_ = true;
            state_.ran = ran_seen_;
        }
        on_message(v);
        return true;
    }

    void on_message(const uint8_t* m) {
        switch (m[0]) {
            case 0x01:  // voice call
                on_call(m);
                break;
            case 0x03:  // initialization vector: only encrypted calls have one
                if (state_.activity == NxdnState::Voice && !state_.cipher) state_.ids_known = false;
                break;
            case 0x07:  // release
            case 0x08:
            case 0x11:  // disconnect
                if ((m[2] >> 5) == 2) break;  // unspecified: idle
                if (state_.activity != NxdnState::Voice && state_.activity != NxdnState::Ended) set_call(m);
                state_.activity = NxdnState::Ended;
                break;
            case 0x10:
                // 12.5 kHz channels send these within calls, and stations between them.
                if (state_.activity != NxdnState::Voice && state_.activity != NxdnState::Ended) state_.activity = NxdnState::Idle;
                break;
            default:
                break;
        }
    }

    void on_call(const uint8_t* m) {
        const uint16_t from = m[3] << 8 | m[4], to = m[5] << 8 | m[6];
        // Another call whose start, and the end of the one before, were not received?
        if (state_.activity != NxdnState::Voice || (state_.ids_known && (state_.from != from || state_.to != to))) start_call();
        set_call(m);
        state_.cipher = m[7] >> 6;
        state_.key_id = m[7] & 0x3F;
        state_.full_rate = (m[2] & 7) == 3;
    }

    void set_call(const uint8_t* m) {
        state_.ids_known = true;
        state_.emergency = m[1] & 0x80;
        state_.group = m[2] >> 5 < 4;
        state_.from = m[3] << 8 | m[4];
        state_.to = m[5] << 8 | m[6];
    }

    void start_call() {
        const NxdnState old = state_;
        state_ = {};
        state_.ran = old.ran;
        state_.offset_hz = old.offset_hz;
        state_.outer_hz = old.outer_hz;
        state_.activity = NxdnState::Voice;
        ambe_.reset();
    }

    void play(const int voice) {
        for (int i = 0; i < 4; i++) {
            int16_t speech[AmbeDecoder::kSamples] = {};  // 40 ms of a half that was taken for a message stay silent
            if (voice >> (i / 2) & 1) {
                uint8_t v[9] = {};
                for (int k = 0; k < AmbeBits; k++) v[k >> 3] |= frame_.bit(Halves + i * AmbeBits + k) << (7 - (k & 7));
                ambe_.decode(v, nullptr, speech);
            }
            sink_.on_speech(speech, AmbeDecoder::kSamples);
        }
    }

    Sink& sink_;
    NxdnFrame frame_{};
    NxdnState state_{};
    uint8_t message_[9]{};
    int parts_{0};
    int ran_seen_{-1};
    int unread_{-1};
    int before_[2]{-1, -1};  // what the last frames held, the newest first
    bool ran_sure_{false};
    uint32_t heard_ms_{0};
    AmbeDecoder ambe_{};
};

}  // namespace dv

#endif
