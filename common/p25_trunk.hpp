/*
 * Follows the calls of a P25 trunked system: from the control channel to a call's channel and back.
 * No Mayhem headers, so the PC tests run exactly this code.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __P25_TRUNK_H__
#define __P25_TRUNK_H__

#include <stdint.h>

#include "p25_voice_state.hpp"

namespace dv {

/* Radio: void tune(uint32_t hz)
 * With kPhase2 the calls of Phase 2 are followed too, and it is void tune(uint32_t hz, uint8_t slot): 0 for Phase 1, else 1 or 2.
 * With kKeys encrypted calls are followed too: bool has_keys(), and bool has_key(uint8_t algorithm, uint16_t id).
 * Without kPhase1 the calls of Phase 1 are left out. */
template <typename Radio, bool kPhase2 = false, bool kKeys = false, bool kPhase1 = true>
class P25Trunk {
   public:
    enum Mode : uint8_t { Control, Following, Searching };
    enum Skipped : uint8_t { Nothing, Encrypted, Phase2, NoPlan, Phase1 };

    explicit P25Trunk(Radio& radio)
        : radio_{radio} {}

    // Another system, by its control channel.
    void start(const uint32_t control_hz) {
        control_ = control_hz;
        for (auto& p : plans_) p = {};
        for (auto& b : blocked_) b = {};
        nac_ = system_ = 0;
        wacn_ = 0;
        heard_control_ = false;
        listen_to_control();
    }

    // Looks for a control channel from here upwards.
    void search() {
        mode_ = Searching;
        // The bands of trunked systems in North America, else 10 MHz.
        low_ = in(control_, 769000000, 775000000)   ? 769006250
               : in(control_, 851000000, 869000000) ? 851012500
                                                    : control_;
        high_ = low_ == control_ ? low_ + 10000000 : low_ < 800000000 ? 775000000 : 869000000;
        tune(control_);
    }

    // Call about 60 times a second. Time wraps after 49 days.
    void tick(const uint32_t now) {
        now_ = now;
        if (mode_ == Searching && now_ - since_ > kDwell) {
            const uint32_t next = frequency_ + kStep;
            tune(next < high_ ? next : low_);
        }
        if (mode_ == Following && now_ - since_ > kHang) {
            // Nothing there: too weak, or no voice. Its grants go on, so leave it alone for a while.
            if (!heard_) block(group_, kSilentBlock);
            listen_to_control();
        }
        if (mode_ == Control && now_ - since_ > kLost) heard_control_ = false;
    }

    // Returns true if a control channel was found: control() is new then.
    bool on_state(const P25State& s) {
        if (now_ - tuned_ < kSettle) return false;  // still from the channel before
        if (mode_ == Following) {
            on_call(s);
            return false;
        }
        if (s.activity != P25State::Control || !s.blocks) return false;
        const bool found = mode_ == Searching;
        if (found) {
            start(frequency_);
            tuned_ = now_ - kSettle;
        }
        since_ = now_;
        nac_ = s.nac;
        heard_control_ = true;
        for (int i = 0; i < s.blocks && mode_ == Control; i++) on_block(s.block[i]);
        return found;
    }

    // Only this talkgroup, or 0 for all.
    void hold(const uint16_t group) {
        hold_ = group;
        if (mode_ == Following && hold_ && hold_ != group_) listen_to_control();
    }
    // Leaves the call, and its talkgroup alone for some minutes.
    void skip() {
        if (mode_ != Following) return;
        if (hold_ == group_) hold_ = 0;
        block(group_, kSkipBlock);
        listen_to_control();
    }

    Mode mode() const { return mode_; }
    Skipped skipped() const { return skipped_; }         // why the last grant was not followed
    uint16_t skipped_group() const { return skipped_group_; }
    bool heard_control() const { return heard_control_; }
    uint32_t control() const { return control_; }
    uint32_t frequency() const { return frequency_; }
    uint16_t group() const { return group_; }            // the call followed, or the last one
    uint32_t source() const { return source_; }
    uint16_t held() const { return hold_; }
    uint16_t nac() const { return nac_; }
    uint16_t system() const { return system_; }
    uint32_t wacn() const { return wacn_; }  // kPhase2: the network, of which the system is a part. 0: not known

   private:
    static constexpr uint32_t kSettle = 50;         // ms from tuning to the first message from there
    static constexpr uint32_t kDwell = 220;         // a control channel shows within two of its units of 75 ms
    static constexpr uint32_t kHang = 1500;         // without voice: the call is over
    static constexpr uint32_t kLost = 3000;
    static constexpr uint32_t kSilentBlock = 5000;
    static constexpr uint32_t kEncryptedBlock = 60000;
    static constexpr uint32_t kSkipBlock = 300000;
    static constexpr uint32_t kStep = 12500;

    struct Plan {
        uint32_t base{0};     // Hz
        uint32_t spacing{0};  // Hz
        uint8_t slots{0};     // 0: not known
    };
    struct Block {
        uint32_t since{0};
        uint32_t length{0};
        uint16_t group{0};
    };

    static bool in(const uint32_t f, const uint32_t low, const uint32_t high) { return f >= low && f < high; }
    static uint16_t u16(const uint8_t* b) { return b[0] << 8 | b[1]; }

    void tune(const uint32_t hz, [[maybe_unused]] const uint8_t slot = 0) {
        frequency_ = hz;
        tuned_ = since_ = now_;
        if constexpr (kPhase2)
            radio_.tune(hz, slot);
        else
            radio_.tune(hz);
    }
    void listen_to_control() {
        mode_ = Control;
        tune(control_);
    }

    bool has_keys() const {
        if constexpr (kKeys)
            return radio_.has_keys();
        else
            return false;
    }
    bool has_key([[maybe_unused]] const P25State& s) const {
        if constexpr (kKeys)
            return radio_.has_key(s.algorithm, s.key_id);
        else
            return false;
    }

    void on_call(const P25State& s) {
        if (s.activity == P25State::Control && s.blocks) return listen_to_control();  // the channel has another use now
        if (s.activity != P25State::Voice) return;
        since_ = now_;
        heard_ = true;
        if (s.ids_known) source_ = s.from;
        if (s.encrypted && s.key_known && !has_key(s)) {
            note(Encrypted, group_);
            block(group_, kEncryptedBlock);
            listen_to_control();
        }
    }

    void on_block(const uint8_t* b) {
        const uint8_t opcode = b[0] & 0x3F;
        if (b[1] == 0x90) {  // Motorola: grants to patched talkgroups
            if (opcode == 0x02) grant(u16(b + 3), u16(b + 5), b[2], source(b));
            if (opcode == 0x03) {
                grant(u16(b + 2), u16(b + 4), 0, 0);
                grant(u16(b + 6), u16(b + 8), 0, 0);
            }
            return;
        }
        if (b[1] > 1) return;
        switch (opcode) {
            case 0x00:  // group voice grant
                grant(u16(b + 3), u16(b + 5), b[2], source(b));
                break;
            case 0x02:  // calls going on
                grant(u16(b + 2), u16(b + 4), 0, 0);
                grant(u16(b + 6), u16(b + 8), 0, 0);
                break;
            case 0x03:
                grant(u16(b + 4), u16(b + 8), b[2], 0);
                break;
            case 0x33:  // channel plans: TDMA, VHF/UHF, others
            case 0x34:
            case 0x3D: {
                Plan& p = plans_[b[2] >> 4];
                p.base = (static_cast<uint32_t>(u16(b + 6)) << 16 | u16(b + 8)) * 5;
                p.spacing = (u16(b + 4) & 0x3FF) * 125;
                const uint8_t type = b[2] & 15;
                p.slots = opcode != 0x33 || type < 3 ? 1 : type == 4 ? 4 : 2;
                break;
            }
            case 0x3A:  // this site
                system_ = u16(b + 3) & 0xFFF;
                break;
            case 0x3B:  // this network
                if constexpr (kPhase2) {
                    wacn_ = static_cast<uint32_t>(u16(b + 3)) << 4 | b[5] >> 4;
                    system_ = u16(b + 5) & 0xFFF;
                }
                break;
        }
    }
    static uint32_t source(const uint8_t* b) { return static_cast<uint32_t>(b[7]) << 16 | u16(b + 8); }

    void grant(const uint16_t channel, const uint16_t group, const uint8_t service, const uint32_t from) {
        if (mode_ != Control || !group || channel == 0xFFFF || (hold_ && group != hold_)) return;
        for (const auto& b : blocked_)
            if (b.group == group && now_ - b.since < b.length) return;
        if (service & 0x40 && !has_keys()) return note(Encrypted, group);  // else the call says with which key
        const Plan& p = plans_[channel >> 12];
        if (!p.slots) return note(NoPlan, group);  // sent every few seconds
        const bool shared = p.slots > 1;
        if (shared && (!kPhase2 || p.slots != 2)) return note(Phase2, group);
        if (!kPhase1 && !shared) return note(Phase1, group);
        // The scrambler of Phase 2 starts from the numbers of network and system.
        if (shared && !wacn_) return note(NoPlan, group);
        note(Nothing, 0);
        group_ = group;
        source_ = from;
        heard_ = false;
        mode_ = Following;
        const uint16_t number = channel & 0xFFF;
        // Two calls share a frequency there, so its channel numbers count both.
        if (kPhase2 && shared)
            tune(p.base + (number >> 1) * p.spacing, 1 + (number & 1));
        else
            tune(p.base + number * p.spacing);
    }

    void note(const Skipped why, const uint16_t group) {
        skipped_ = why;
        skipped_group_ = group;
    }
    void block(const uint16_t group, const uint32_t length) {
        // In place of the same, else of the one that has the least time left.
        Block* at = &blocked_[0];
        for (auto& b : blocked_) {
            if (b.group == group) {
                at = &b;
                break;
            }
            if (left(b) < left(*at)) at = &b;
        }
        *at = {now_, length, group};
    }
    uint32_t left(const Block& b) const { return now_ - b.since < b.length ? b.length - (now_ - b.since) : 0; }

    Radio& radio_;
    Mode mode_{Control};
    Skipped skipped_{Nothing};
    bool heard_control_{false};
    bool heard_{false};  // voice, on the channel of the grant
    uint16_t skipped_group_{0};
    uint16_t group_{0};
    uint16_t hold_{0};
    uint16_t nac_{0};
    uint16_t system_{0};
    uint32_t wacn_{0};
    uint32_t source_{0};
    uint32_t control_{0};
    uint32_t frequency_{0};
    uint32_t low_{0}, high_{0};  // of the search
    uint32_t now_{0};
    uint32_t tuned_{0};
    uint32_t since_{0};  // the last sign of what we are here for
    Plan plans_[16]{};
    Block blocked_[16]{};
};

}  // namespace dv

#endif
