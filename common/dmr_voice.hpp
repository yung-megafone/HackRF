/*
 * DMR voice: dv::Frame in, call details of both slots and 8 kHz speech of one out. Clear calls, and those the
 * app has the key of.
 * No Mayhem headers, so the PC tests run exactly this code.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __DMR_VOICE_H__
#define __DMR_VOICE_H__

#include <stdint.h>
#include <string.h>

#include "ambe_decoder.hpp"
#include "dmr_air.hpp"
#include "dmr_voice_state.hpp"
#include "dv_keystream.hpp"
#include "dv_protocol.hpp"

namespace dv {

// Sink: on_state(const DmrState&), on_speech(const int16_t* samples, int count), and const KeyStream& keys()
template <typename Sink>
class DmrVoice {
   public:
    explicit DmrVoice(Sink& sink)
        : sink_{sink} {
        for (int i = 0; i < 2; i++) slots_[i].state.index = i;
    }

    // The slot to listen to: 1, 2, or 0 for the one that talks first, until it ends.
    void select(const uint8_t slot) { wanted_ = slot; }

    void feed(const Frame& in, const uint32_t now_ms) {
        if (in.kind != DMR_BURST) return;
        const uint8_t* burst = in.data + 3;
        const int track = in.track & 1;
        if (in.burst == 0) slot_of_track_[track] = find_slot(in, burst, slot_of_track_[track]);
        if (slot_of_track_[track] == kUnknown) return;

        Slot& s = slots_[slot_of_track_[track] == 2];
        if (s.state.activity == DmrState::Voice && now_ms - s.heard_ms > kForgetMs) end_call(s);
        s.state.offset_hz = in.offset_hz;
        s.state.outer_hz = in.outer_hz;
        const bool voice_sync = in.burst == 0 && Air::is_voice(sync_);
        const bool voice = voice_sync || in.burst;
        uint8_t frames[3][AmbeFrame::kBytes];
        if (voice) {
            Air::voice_frames(burst, frames);
            for (int i = 0; i < 3; i++) memcpy(&s.state.sync[(in.burst * 3 + i) * 2], &frames[i][7], 2);
        }
        bool news;
        if (voice_sync) {
            // The first burst after the one with the sync; when a superframe was lost, that is an old one.
            s.synced = now_ms - s.heard_ms < kGapMs;
            s.embedded.reset();
            news = false;  // a sync word alone can be chance
        } else {
            news = in.burst == 0 ? on_data(s, burst) : on_voice(s, burst, in.burst);
        }
        if (news || (voice_sync && s.state.activity == DmrState::Voice)) {
            s.heard_ms = now_ms;
            s.state.slot = slot_of_track_[track];
        }

        const bool was_playing = s.state.playing;
        const uint8_t* key = keystream(s);
        choose(s, now_ms, key);
        if (in.burst == 5) {
            // The next superframe's sync is complete. It uses other memory than this one's.
            const uint32_t last = Air::embedded(burst);
            for (int i = 0; i < 4; i++) s.state.sync[36 + i] = last >> (24 - 8 * i);
            s.state.key_serial = next_serial(s.state.key_serial);
            s.state.sync_kind = s.synced ? DmrState::Following : DmrState::AfterGap;
            news = s.state.activity == DmrState::Voice;
        }
        if (news || was_playing != s.state.playing) sink_.on_state(s.state);
        if (s.state.playing && voice) play(frames, s.state.encrypted ? key + in.burst * 21 : nullptr);
    }

   private:
    using Air = DmrAir<Sink>;
    static constexpr uint32_t kForgetMs = 800;  // more than a superframe lost: over, though nobody said so
    static constexpr uint32_t kGapMs = 250;     // bursts of a slot are 60 ms apart; two may be unreadable
    static constexpr uint8_t kNoCode = 0xFF, kUnknown = 0xFF;

    struct Slot {
        DmrState state{};
        typename Air::Pieces embedded{};
        uint32_t heard_ms{0};
        uint8_t last_cc{kNoCode};
        uint8_t privacy_bursts{0};    // in a row
        bool privacy_header{false};
        bool synced{false};           // key_serial is that of the superframe coming in
    };

    const uint8_t* keystream(const Slot& s) {
        const KeyStream& keys = sink_.keys();
        const int part = s.state.index * 2 + (s.state.key_serial & 1);
        return s.synced && keys.tag[part] == s.state.key_serial ? keys.bytes + part * KeyStream::kDmr : nullptr;
    }

    // 1 or 2, 0 for a signal without slots, or kUnknown.
    uint8_t find_slot(const Frame& in, const uint8_t* burst, const uint8_t before) {
        sync_ = Air::sync(burst, 4);
        if (sync_ == Air::NoSync) return kUnknown;
        if (Air::is_base(sync_)) {
            const int slot = Air::slot(in.data);
            if (slot >= 0) return slot + 1;
            return before == 0 ? kUnknown : before;
        }
        if (sync_ == Air::Slot1Voice || sync_ == Air::Slot1Data) return 1;
        if (sync_ == Air::Slot2Voice || sync_ == Air::Slot2Data) return 2;
        return 0;
    }

    // Returns true if the burst was valid.
    bool on_data(Slot& s, const uint8_t* burst) {
        uint8_t info[12];
        const int slot_type = Air::slot_type(burst), type = slot_type & 15;
        if (slot_type < 0 || type == Air::Rate34 || type == Air::Rate1 || !Air::payload(burst, info)) return false;
        DmrState& c = s.state;
        switch (type) {
            case Air::VoiceHeader:
                if (!Air::check_lc(info, Air::VoiceHeaderMask)) return false;
                start_call(s);
                set_addresses(s, info);
                break;
            case Air::PrivacyHeader:
                if (!Air::check_crc(info, Air::PrivacyMask)) return false;
                start_call(s);
                s.privacy_header = c.encrypted = c.key_known = true;
                c.algorithm = info[0];
                c.key_id = info[2];
                c.key_serial = next_serial(c.key_serial);
                c.sync_kind = DmrState::Header;
                memcpy(c.sync, info + 3, 4);
                break;
            case Air::Terminator:
                if (!Air::check_lc(info, Air::TerminatorMask)) return false;
                if (c.activity != DmrState::Voice && c.activity != DmrState::Ended) start_call(s);
                set_addresses(s, info);
                end_call(s);
                break;
            case Air::Csbk:
                if (!Air::check_crc(info, Air::CsbkMask)) return false;
                c.activity = DmrState::Control;
                break;
            case Air::DataHeader:
                if (!Air::check_crc(info, Air::DataHeaderMask)) return false;
                c.activity = DmrState::Data;
                break;
            case Air::Idle:
                // Between calls a base station sends these; leave "ended" on the screen.
                if (c.activity != DmrState::Ended) c.activity = DmrState::Idle;
                break;
            default:
                return false;
        }
        c.colour_code = s.last_cc = slot_type >> 4;
        return true;
    }

    // Bursts B - F: the colour code, and the addresses in pieces over B - E.
    bool on_voice(Slot& s, const uint8_t* burst, const int n) {
        typename Air::Emb emb;
        if (!Air::emb(burst, emb)) return false;
        uint8_t lc[9];
        const bool complete = n <= 4 && s.embedded.add(emb.fragment, Air::embedded(burst), lc);
        const uint8_t cc = emb.colour_code;
        if (s.last_cc != cc) {  // the check passes one random word in many: wait for a second
            s.last_cc = cc;
            return false;
        }
        start_call(s);
        s.state.colour_code = cc;
        // One alone may be a reception error, and would mute the rest of a clear call.
        s.privacy_bursts = emb.privacy ? s.privacy_bursts + 1 : 0;
        if (s.privacy_bursts >= 2) s.privacy_bursts = 2, s.privacy_header = s.state.encrypted = true;
        if (complete) set_addresses(s, lc);
        return true;
    }

    void start_call(Slot& s) {
        if (s.state.activity != DmrState::Voice) reset_call(s);
    }

    void reset_call(Slot& s) {
        if (playing_ == s.state.index) playing_ = -1;  // choose() decides again
        const DmrState old = s.state;
        s.state = {};
        s.state.index = old.index;
        s.state.slot = old.slot;
        s.state.colour_code = old.colour_code;
        s.state.offset_hz = old.offset_hz;
        s.state.outer_hz = old.outer_hz;
        memcpy(s.state.sync, old.sync, sizeof(old.sync));  // of the superframe coming in
        s.state.key_serial = next_serial(old.key_serial);  // not the last call's keystream
        s.state.activity = DmrState::Voice;
        s.privacy_header = false;
        s.privacy_bursts = 0;
    }

    void end_call(Slot& s) {
        s.state.activity = DmrState::Ended;
    }

    void set_addresses(Slot& s, const uint8_t* lc) {
        const auto v = Air::addresses(lc);
        // Other opcodes carry talker alias and position, not addresses.
        if (!v.valid) return;
        DmrState& c = s.state;
        // Another call whose start, and the end of the one before, were not received.
        if (c.ids_known && (c.to != v.to || c.from != v.from || c.group != v.group)) reset_call(s);
        c.ids_known = true;
        c.group = v.group;
        c.emergency = v.options & 0x80;
        c.encrypted = (v.options & 0x40) || s.privacy_header;
        c.to = v.to;
        c.from = v.from;
    }

    /* A call plays once its addresses came in, which also say whether it is private. If anything says
     * that it is encrypted, it needs a key. */
    void choose(Slot& s, const uint32_t now_ms, const uint8_t* key) {
        const int i = s.state.index;
        if (playing_ >= 0 && playing_ != i && now_ms - slots_[playing_].heard_ms > kForgetMs) {
            Slot& lost = slots_[playing_];
            end_call(lost);
            stop(lost);
            sink_.on_state(lost.state);
        }
        const bool clear = s.state.activity == DmrState::Voice && s.state.ids_known && (!s.state.encrypted || key);
        const bool allowed = wanted_ == 0 || s.state.slot == 0 || s.state.slot == wanted_;
        if (playing_ == i && !(clear && allowed)) {
            stop(s);
        } else if (playing_ < 0 && clear && allowed) {
            playing_ = i;
            s.state.playing = true;
            ambe_.reset();
        }
    }

    void stop(Slot& s) {
        s.state.playing = false;
        playing_ = -1;
    }

    void play(const uint8_t frames[3][AmbeFrame::kBytes], const uint8_t* key) {
        for (int i = 0; i < 3; i++) {
            int16_t speech[AmbeDecoder::kSamples];
            ambe_.decode(frames[i], key ? key + 7 * i : nullptr, speech);
            sink_.on_speech(speech, AmbeDecoder::kSamples);
        }
    }

    Sink& sink_;
    Slot slots_[2]{};
    uint8_t slot_of_track_[2]{kUnknown, kUnknown};
    typename Air::Sync sync_{Air::NoSync};
    int playing_{-1};
    volatile uint8_t wanted_{0};
    AmbeDecoder ambe_{};
};

}  // namespace dv

#endif
