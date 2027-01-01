/*
 * M17 voice: dv::M17Frame in, call details and 8 kHz speech out. Clear calls only, Codec 2 at 3200 and 1600 bit/s.
 * No Mayhem headers, so the PC tests run exactly this code.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __M17_VOICE_H__
#define __M17_VOICE_H__

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "m17_rx.hpp"
#include "m17_voice_state.hpp"

extern "C" {
#include "codec2_dec.h"
}

namespace dv {

// Sink: on_state(const M17State&), and on_speech(const int16_t* samples, int count)
template <typename Sink>
class M17Voice {
   public:
    using Frame = M17Frame;

    explicit M17Voice(Sink& sink)
        : sink_{sink} {
        codec2_dec_init(&codec_);
    }

    void select(uint8_t) {}

    void feed(const M17Frame& in, const uint32_t now_ms) {
        if (now_ms - heard_ms_ > kForgetMs) {
            // Over, though nobody said so.
            if (busy()) state_.activity = M17State::Ended;
            chunks_ = 0;
        }
        const M17State before = state_;
        state_.offset_hz = in.offset_hz;
        state_.outer_hz = in.outer_hz;
        if (in.kind == M17Frame::LinkSetup || in.kind == M17Frame::Stream) read_bits(in);
        switch (in.kind) {
            case M17Frame::LinkSetup:
                on_setup_frame(now_ms);
                break;
            case M17Frame::Stream:
                on_stream(now_ms);
                break;
            case M17Frame::Packet:
                // Without a check that is read here: it only prolongs what a link setup frame announced.
                if (state_.activity == M17State::Packet && in.synced) heard_ms_ = now_ms;
                break;
            case M17Frame::Test:
                // Nothing in it is checked here, but noise does not look like six in a row, 0.2 s.
                tests_ = in.synced && in.quality >= 80 && now_ms - test_ms_ < 60 ? tests_ + 1 : 1;
                test_ms_ = now_ms;
                if (tests_ < 6) break;
                if (!busy()) state_ = {in.offset_hz, in.outer_hz, M17State::Test};
                heard_ms_ = now_ms;
                break;
        }
        // Changes at once, else four times a second for the signal's level
        state_.playing = playing();
        const bool changed = before.activity != state_.activity || before.playing != state_.playing || memcmp(before.to, state_.to, kSetup);
        if (changed || (heard_ms_ == now_ms && now_ms - told_ms_ >= 240 && busy())) {
            told_ms_ = now_ms;
            sink_.on_state(state_);
        }
        if (speech_) play();
    }

   private:
    static constexpr uint32_t kForgetMs = 1000;
    static constexpr int kSetup = 28;             // bytes of link setup data
    static constexpr int kSetupBits = 240;        // with check value
    static constexpr int kLich = 96;              // coded bits of the link setup chunk in a stream frame
    static constexpr int kBits = 2 * M17Frame::kSymbols;
    static constexpr int kRepeat = 3;             // lost frames that the last speech stands in for
    // Percent of the signal that contradicts what was read. Noise: 6 and more, 3 and more for link setup frames,
    // which have more bits left out. Calls at 6 dB SNR: up to 3, and 0.
    static constexpr int kGood = 5, kGoodSetup = 3;
    static_assert(sizeof(M17State) == 6 + kSetup && offsetof(M17State, to) == 6);

    bool busy() const { return state_.activity != M17State::None && state_.activity != M17State::Ended; }
    bool playing() const { return state_.activity == M17State::Voice && state_.cipher() == M17State::Clear; }

    // Symbols to bits as sent, positive for 0 and larger the surer; unscrambled and in order.
    void read_bits(const M17Frame& in) {
        static constexpr uint8_t scrambler[kBits / 8] = {
            0xD6, 0xB5, 0xE2, 0x30, 0x82, 0xFF, 0x84, 0x62, 0xBA, 0x4E, 0x96, 0x90, 0xD8, 0x98, 0xDD, 0x5D,
            0x0C, 0xC8, 0x52, 0x43, 0x91, 0x1D, 0xF8, 0x6E, 0x68, 0x2F, 0x35, 0xDA, 0x14, 0xEA, 0xCD, 0x76,
            0x19, 0x8D, 0xD5, 0x80, 0xD1, 0x33, 0x87, 0x13, 0x57, 0x18, 0x2D, 0x29, 0x78, 0xC3};
        for (int i = 0; i < kBits; i++) {
            const int at = (45 * i + 92 * i * i) % kBits;
            const int s = in.symbols[at >> 1];
            // The first bit is the sign, the second whether it is an outer level.
            const int v = at & 1 ? 2 * M17Frame::kUnit - (s < 0 ? -s : s) : s;
            bits_[i] = static_cast<int8_t>(scrambler[at >> 3] >> (7 - (at & 7)) & 1 ? -v : v);
        }
    }

    /* Undo puncturing and the convolutional code (K = 5, rate 1/2) by Viterbi's algorithm. Of the coded bits, the
     * third of each four was not sent (link setup, its pattern starting over after 61), or each 12th.
     * Returns the share of the signal, in percent, that contradicts the result. */
    int decode(const int8_t* in, const int bits, const bool setup, uint8_t* out) {
        int32_t cost[16], next[16], total = 0;
        for (int s = 0; s < 16; s++) cost[s] = s ? 1 << 20 : 0;
        int phase = 0;
        for (int i = 0; i < bits + 4; i++) {
            int32_t code[2];
            for (int32_t& c : code) {
                const bool sent = setup ? (phase & 3) != 2 : phase != 11;
                if (++phase == (setup ? 61 : 12)) phase = 0;
                c = sent ? *in++ : 0;
                total += c < 0 ? -c : c;
            }
            dropped_[i] = 0;
            for (int n = 0; n < 16; n++) {  // n: the last four bits, the newest lowest
                const int d = n & 1, d1 = n >> 1 & 1, d2 = n >> 2 & 1, d3 = n >> 3;
                int32_t best = INT32_MAX;
                for (int d4 = 0; d4 < 2; d4++) {
                    const int32_t a = d ^ d3 ^ d4 ? code[0] : -code[0], b = d ^ d1 ^ d2 ^ d4 ? code[1] : -code[1];
                    const int32_t c = cost[n >> 1 | d4 << 3] + (a > 0 ? a : 0) + (b > 0 ? b : 0);
                    if (c < best) {
                        best = c;
                        dropped_[i] = (dropped_[i] & ~(1 << n)) | d4 << n;
                    }
                }
                next[n] = best;
            }
            memcpy(cost, next, sizeof cost);
        }
        memset(out, 0, bits / 8);
        int s = 0;  // the last four bits sent are 0
        for (int i = bits + 3; i >= 0; i--) {
            if (i < bits) out[i >> 3] |= (s & 1) << (7 - (i & 7));
            s = s >> 1 | (dropped_[i] >> s & 1) << 3;
        }
        return cost[0] * 100 / (total + 1);
    }

    static bool check(const uint8_t* data) {
        uint16_t r = 0xFFFF;
        for (int i = 0; i < kSetupBits; i++) {
            const bool in = data[i >> 3] >> (7 - (i & 7)) & 1;
            r = (r >> 15 != in) ? r << 1 ^ 0x5935 : r << 1;
        }
        return r == 0;
    }

    static int ones(uint32_t v) {
        int n = 0;
        for (; v; v &= v - 1) n++;
        return n;
    }
    // Golay code (24, 12), up to three wrong bits. Returns the 12 data bits, or -1.
    static int golay(const int8_t* in) {
        static constexpr uint16_t parity[12] = {0x8EB, 0x93E, 0xA97, 0xDC6, 0x367, 0x6CD, 0xD99, 0x3DA, 0x7B4, 0xF68, 0x63B, 0xC75};
        uint32_t v = 0;
        for (int i = 0; i < 24; i++) v = v << 1 | (in[i] < 0);
        const int data = v >> 12;
        uint32_t s = v & 0xFFF;
        for (int i = 0; i < 12; i++)
            if (data >> i & 1) s ^= parity[i];
        if (ones(s) <= 3) return data;
        // Wrong data bits explain it if few parity bits are left.
        for (int i = 0; i < 12; i++) {
            const uint32_t a = s ^ parity[i];
            if (ones(a) <= 2) return data ^ 1 << i;
            for (int j = 0; j < i; j++) {
                const uint32_t b = a ^ parity[j];
                if (ones(b) <= 1) return data ^ 1 << i ^ 1 << j;
                for (int k = 0; k < j; k++)
                    if (b == parity[k]) return data ^ 1 << i ^ 1 << j ^ 1 << k;
            }
        }
        return -1;
    }

    void on_setup_frame(const uint32_t now_ms) {
        uint8_t data[kSetupBits / 8];
        if (decode(bits_, kSetupBits, true, data) >= kGoodSetup || !check(data)) return;
        // A new transmission, even if it is by the same station again.
        chunks_ = 0;
        frame_number_ = 0;
        heard_ms_ = now_ms;
        on_setup(data, true);
    }

    void on_setup(const uint8_t* data, const bool start) {
        const bool other = memcmp(state_.to, data, 13) || (state_.type[1] ^ data[13]) & 0x9F;
        memcpy(state_.to, data, kSetup);
        if (!start && busy() && !other) return;
        state_.activity = !(data[13] & 1) ? M17State::Packet : data[13] & 4 ? M17State::Voice : M17State::Data;
        lost_ = kRepeat;  // nothing to repeat yet
        codec2_dec_init(&codec_);
    }

    void on_stream(const uint32_t now_ms) {
        uint8_t data[18];
        const int wrong = decode(bits_ + kLich, 8 * sizeof data, false, data);
        const int number = data[0] << 8 | data[1];
        // The number expected is as good as a check value.
        const bool good = (number & 0x7FFF) == frame_number_ || wrong < kGood;
        frame_number_ = ((good ? number : frame_number_) + 1) & 0x7FFF;
        if (good) heard_ms_ = now_ms;
        read_chunk();
        if (state_.activity != M17State::Voice && state_.activity != M17State::Data) return;
        if (good && number & 0x8000) {
            speech_ = playing();
            memcpy(voice_, data + 2, sizeof voice_);
            state_.activity = M17State::Ended;
            chunks_ = 0;
            lost_ = 0;
            return;
        }
        if (!playing()) return;
        speech_ = true;
        if (good) {
            lost_ = 0;
            memcpy(voice_, data + 2, sizeof voice_);
        } else if (lost_ < kRepeat) {
            lost_++;
        }
    }

    // A sixth of the link setup data comes with each stream frame. Any six in a row will do.
    void read_chunk() {
        uint64_t v = 0;
        for (int i = 0; i < 4; i++) {
            const int part = golay(bits_ + 24 * i);
            if (part < 0) {
                chunks_ = 0;
                return;
            }
            v = v << 12 | static_cast<uint32_t>(part);
        }
        const int number = static_cast<int>(v) >> 5 & 7;
        if (number > 5) {
            chunks_ = 0;
            return;
        }
        if (number != next_chunk_) chunks_ = 0;
        next_chunk_ = number == 5 ? 0 : number + 1;
        for (int i = 0; i < 5; i++) setup_[number * 5 + i] = static_cast<uint8_t>(v >> (40 - 8 * i));
        // After six, each new one replaces its predecessor. When the metadata changed, that takes a full round.
        if (++chunks_ >= 6 && check(setup_)) on_setup(setup_, false);
    }

    void play() {
        speech_ = false;
        int16_t out[320];
        if (lost_ >= kRepeat) {
            memset(out, 0, sizeof out);
        } else if (state_.type[1] & 2) {
            codec2_dec_1600(&codec_, voice_, out);  // the other half of the frame is data
        } else {
            codec2_dec_3200(&codec_, voice_, out);
            codec2_dec_3200(&codec_, voice_ + 8, out + 160);
        }
        if (lost_)
            for (int16_t& x : out) x >>= lost_;
        sink_.on_speech(out, 320);
    }

    Sink& sink_;
    M17State state_{};
    int8_t bits_[kBits]{};
    uint16_t dropped_[kSetupBits + 4]{};
    uint8_t setup_[kSetupBits / 8]{};
    int chunks_{0}, next_chunk_{0};
    int frame_number_{0};
    uint8_t voice_[16]{};
    bool speech_{false};
    int lost_{kRepeat};
    uint32_t heard_ms_{0}, told_ms_{0}, test_ms_{0};
    int tests_{0};
    codec2_decoder codec_{};
};

}  // namespace dv

#endif
