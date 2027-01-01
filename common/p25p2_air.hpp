/*
 * P25 Phase 2 (TDMA), from the base station: dibits in, one of its two channels out as signalling messages and voice
 * frames. No Mayhem headers, so the PC tests run exactly this code.
 *
 * The signal is a row of slots of 30 ms. Each begins with 20 dibits that are a sync word or the slot's number, and
 * 12 slots are a superframe. Most of a slot is scrambled with a sequence made from the numbers of the system.
 *
 * The standard (TIA-102.BBAC) was not at hand: the format is as the receivers OP25 and DSD-FME have it. The code is our own.
 *
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __P25P2_AIR_H__
#define __P25P2_AIR_H__

#include <stdint.h>
#include <string.h>

#include "p25_air.hpp"

namespace dv {

// kKeys: also tell what is needed to keep count of the voice bursts, as the key stream depends on it.
template <bool kKeys = false>
class P25P2AirWith {
   public:
    enum Event : uint8_t { Nothing, Voice, Mac, Lost };  // Lost: one of our slots for voice, and not readable. Only with kKeys
    static constexpr int kSlots = 12, kSlot = 180, kHead = 20;  // the last two in dibits
    static constexpr int kSeed = 6;                             // bytes: 4 bits 0, WACN 20, system 12, NAC 12

    // Channel 0 or 1.
    void select(const uint8_t channel, const volatile uint8_t* seed) {
        channel_ = channel;
        uint64_t v = 0;
        for (int i = 0; i < kSeed; i++) v = v << 8 | seed[i];
        for (auto& b : scramble_) {
            b = v >> 36;
            for (int i = 0; i < 8; i++) v = v << 1 | ((v >> 43 ^ v >> 33 ^ v >> 19 ^ v >> 14 ^ v >> 8 ^ v >> 3) & 1);
        }
        reset();
    }
    void reset() {
        history_ = 0;
        count_ = -1;
        slot_ = -1;
        if constexpr (kKeys) gap_ = true;
        memset(sync_, 0, sizeof(sync_));
    }

    // Voice: frame(), frames(), and maybe encryption. Mac: mac().
    Event feed(const uint8_t dibit) {
        history_ = (history_ << 2 | dibit) & 0xFFFFFFFFFF;
        if (count_ != kHead - 1 && __builtin_popcountll(history_ ^ kSync) <= 4) {
            count_ = kHead - 1;
            slot_ = -1;
            if constexpr (kKeys) gap_ = true;
        }
        if (count_ < 0) return Nothing;
        data_[count_++] = dibit;
        if (count_ == kHead) number();
        if (count_ < kSlot) return Nothing;
        count_ = 0;
        return burst();
    }

    int frames() const { return frames_; }
    const uint8_t* frame(const int i) const { return frame_[i]; }
    // Came in with this voice burst: which encryption the next ones have.
    bool sync_ok() const { return sync_ok_; }
    uint8_t algorithm() const { return sync_[0] << 2 | sync_[1] >> 4; }
    uint16_t key_id() const { return (sync_[1] & 15) << 12 | sync_[2] << 6 | sync_[3]; }

    // The first 8 bytes of the message indicator; the ninth is always 0.
    void indicator(uint8_t* out) const {
        for (int i = 0; i < 8; i++) {
            const int at = 4 + i * 8 / 6, skip = i * 8 % 6;
            out[i] = (sync_[at] << 6 | sync_[at + 1]) >> (4 - skip);
        }
    }

    // Of the slot that the last event was for: one of the 5 in a superframe that can have voice.
    bool voice_slot() const { return slot_ < 10; }
    // Once true if slots may have gone uncounted before this event.
    bool gap() {
        const bool was = gap_;
        gap_ = false;
        return was;
    }

    const uint8_t* mac() const { return mac_; }
    int mac_length() const { return mac_length_; }  // bytes

   private:
    static constexpr uint64_t kSync = 0x575D57F7FF;

    uint8_t clear(const int i) const {
        const int at = slot_ * kSlot + i - 10;
        return data_[i] ^ (scramble_[at >> 2] >> (6 - 2 * (at & 3)) & 3);
    }

    // The head of a slot: number in the superframe, by a (40,9) code of which 7 bits are used.
    void number() {
        static constexpr uint64_t kZero = 0x184229D461;  // the word for 0
        static constexpr uint64_t kRow[7] = {0x00343D8597, 0x0058CBAA4E, 0x009DA3A171, 0x09048D9B72, 0x020807F7FF, 0x0C00DED18E, 0x100F4B1758};
        if (slot_ >= 0) slot_ = (slot_ + 1) % kSlots;
        int best = 8, value = 0;
        for (int v = 0; v < 128; v++) {
            uint64_t word = kZero ^ history_;
            for (int i = 0; i < 7; i++)
                if (v >> i & 1) word ^= kRow[i];
            const int wrong = __builtin_popcountll(word);
            if (wrong < best) best = wrong, value = v;
        }
        const int channel = value >> 5, third = value >> 3 & 3;
        if (best == 8 || channel > 1 || third > 2) return;
        // A bad one must not move a count that runs.
        if (slot_ < 0 || best <= 3) {
            if constexpr (kKeys) gap_ |= slot_ != third * 4 + channel;
            slot_ = third * 4 + channel;
        }
    }

    Event unreadable() const { return kKeys && slot_ < 10 ? Lost : Nothing; }

    Event burst() {
        if (slot_ < 0 || ((slot_ ^ slot_ / 10) & 1) != channel_) return Nothing;
        // What it is, in the clear: 4 bits of an (8,4) code.
        const uint8_t type = data_[20] << 6 | data_[57] << 4 | data_[142] << 2 | data_[179];
        static constexpr uint8_t kTypes[6] = {0x00, 0x65, 0x39, 0xC6, 0x9A, 0xFF};
        int is = 0;
        while (is < 6 && __builtin_popcount(type ^ kTypes[is]) > 1) is++;
        if (slot_ < 10) {
            // Each of the 4 bursts of 4 frames has a quarter of the encryption sync, and the one of 2 its check symbols.
            if (is != 1) memmove(sync_, sync_ + 4, 12), symbols(94, 4, sync_ + 12);
            if (is < 2) return voice(is == 1);
        }
        if (is < 2 || is > 5) return unreadable();
        return signalling(is >= 4, !(is & 1));
    }

    // `count` symbols of 6 bits from a dibit on.
    void symbols(int at, const int count, uint8_t* out) const {
        for (int i = 0; i < count; i++) {
            if (at == 142) at++;  // part of the type
            out[i] = clear(at) << 4 | clear(at + 1) << 2 | clear(at + 2);
            at += 3;
        }
    }

    Event voice(const bool two) {
        static constexpr uint8_t kAt[4] = {21, 58, 106, 143};
        frames_ = two ? 2 : 4;
        memset(frame_, 0, sizeof(frame_));
        for (int f = 0; f < frames_; f++)
            for (int i = 0; i < 36; i++) frame_[f][i >> 2] |= clear(kAt[f] + i) << (6 - 2 * (i & 3));
        sync_ok_ = false;
        if (two) {
            uint8_t word[16 + 28];
            memcpy(word, sync_, 16);
            symbols(94, 28, word + 16);
            sync_ok_ = gf_.correct<true>(word, sizeof(word), 28) >= 0;
            if (sync_ok_) memcpy(sync_, word, 16);
        }
        return Voice;
    }

    // Fast: in place of voice. Slow: in the 2 slots of a superframe that never have voice.
    Event signalling(const bool fast, const bool scrambled) {
        const int sent = fast ? 45 : 52, missing = fast ? 9 : 6, info = fast ? 26 : 30;
        uint8_t word[58]{};
        for (int i = 0, at = 21; i < 3 * sent; i++) {
            if (at == 57 || at == 142) at++;
            if (fast && at == 89) at = 110;
            word[i / 3] = word[i / 3] << 2 | (scrambled ? clear(at) : data_[at]);
            at++;
        }
        if (gf_.correct<true>(word, sent + missing, 28, missing) < 0) return unreadable();
        mac_length_ = (info * 6 - 12) / 8;
        memset(mac_, 0, sizeof(mac_));
        uint16_t check = 0;
        for (int i = 0; i < info * 6; i++) {
            const int bit = word[i / 6] >> (5 - i % 6) & 1;
            if (i < 8 * mac_length_) {
                mac_[i >> 3] |= bit << (7 - (i & 7));
                check = (check << 1 ^ ((check >> 11 ^ bit) & 1 ? 0x897 : 0)) & 0xFFF;
            } else {
                if ((check >> 11 ^ bit ^ 1) & 1) return unreadable();  // sent inverted
                check <<= 1;
            }
        }
        return Mac;
    }

    Gf64 gf_{};
    uint64_t history_{0};
    int16_t count_{-1};  // dibits of this slot, -1: where it begins is not known
    int8_t slot_{-1};    // in the superframe, -1: not known
    uint8_t channel_{0};
    uint8_t frames_{0};
    bool sync_ok_{false};
    bool gap_{true};
    uint8_t mac_length_{0};
    uint8_t mac_[21]{};
    uint8_t sync_[16]{};
    uint8_t frame_[4][9]{};
    uint8_t data_[kSlot]{};
    uint8_t scramble_[kSlots * kSlot / 4]{};
};
using P25P2Air = P25P2AirWith<>;

}  // namespace dv

#endif
