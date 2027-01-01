/*
 * M17 Voice - plays clear M17 calls and shows who is talking. Receive only.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ui_m17_voice.hpp"

#include "audio.hpp"
#include "baseband_api.hpp"
#include "portapack.hpp"
#include "portapack_shared_memory.hpp"
#include "string_format.hpp"

#include <cstring>

#include "app_region.hpp"

using namespace portapack;

namespace ui::external_app::m17_voice {

// An address is a callsign to the base of 40, the first character counting least.
static std::string callsign(const uint8_t* address) {
    uint64_t v = 0;
    for (int i = 0; i < 6; i++) v = v << 8 | address[i];
    constexpr uint64_t plain = 262144000000000, hashed = 268697600000000;  // 40^9, and 40^8 more
    if (v == 0xFFFFFFFFFFFF) return "@ALL";
    std::string out;
    if (v > plain && v < hashed) {
        out = "#";
        v -= plain;
    } else if (v >= plain) {
        return "?";
    }
    // Digit by digit, by hand: the app would need the library's 64 bit division.
    while (v) {
        uint32_t rest = 0;
        uint64_t quotient = 0;
        for (int bit = 47; bit >= 0; bit--) {
            rest = rest << 1 | (v >> bit & 1);
            quotient <<= 1;
            if (rest >= 40) rest -= 40, quotient |= 1;
        }
        v = quotient;
        out += static_cast<char>(rest == 0 ? ' ' : rest <= 26 ? 'A' + rest - 1 : rest <= 36 ? '0' + rest - 27 : rest == 37 ? '-' : rest == 38 ? '/' : '.');
    }
    return out;
}

static bool relayed(const State& s) { return s.cipher() == State::Clear && s.subtype() == State::Callsigns; }
// Who speaks. A repeater sends its own callsign as the caller's, and the speaker's besides.
static std::string speaker(const State& s) { return callsign(relayed(s) ? s.meta : s.from); }

static std::string key_text(const State& s) {
    if (s.cipher() == State::Aes) return "AES-" + to_string_dec_uint(128 + 64 * s.subtype());
    if (s.cipher() == State::Scrambler) return "Scrambler " + to_string_dec_uint(8 + 8 * s.subtype()) + " bit";
    return "Encrypted";
}

static const char* activity_text(const State& s) {
    switch (s.activity) {
        case State::Voice: return s.playing ? "PLAYING" : "muted";
        case State::Data: return "data";
        case State::Packet: return "packet";
        case State::Test: return "test signal";
        case State::Ended: return "ended";
        default: return "";
    }
}

void SentText::add(const uint8_t* meta) {
    const uint8_t wanted = meta[0] >> 4, part = meta[0] & 15;
    if (!part) return;
    for (int i = 0; i < 4; i++) {
        if (part != 1 << i) continue;
        for (int k = 0; k < kPart; k++) {
            const uint8_t c = meta[1 + k];
            text_[i * kPart + k] = c >= 32 && c < 127 ? c : c ? '?' : ' ';
        }
        have_ |= part;
        wanted_ = wanted;
    }
}

std::string SentText::line(const int n) const {
    std::string out;
    for (int i = n * 2 * kPart; i < (n + 1) * 2 * kPart; i++) out += have_ >> (i / kPart) & 1 ? text_[i] : ' ';
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

void CallPanel::paint(Painter& painter) {
    const auto* theme = Theme::getInstance();
    const auto &black = *theme->bg_darkest, &grey = *theme->fg_medium;
    const auto line = [&](const int n, const Style& style, const std::string& text, const Style* right_style = nullptr, const char* right = "") {
        dv::draw_line<M17VoiceView>(painter, screen_rect(), n, style, text, right_style, right);
    };
    const bool known = state_.type[1] != 0 || state_.type[0] != 0 || state_.from[5] != 0;
    const auto& main = state_.activity == State::Ended ? grey : black;
    const bool encrypted = known && state_.cipher() != State::Clear;

    line(0, grey, known ? "CAN " + to_string_dec_uint(state_.access_number()) + (state_.is_signed() ? " signed" : "") : "",
         state_.playing ? theme->fg_green : &grey, activity_text(state_));
    line(1, main, known ? "To   " + callsign(state_.to) : "");
    line(2, main, known ? "From " + speaker(state_) : "");
    if (known && relayed(state_)) {
        const std::string reflector = callsign(state_.meta + 6);
        line(3, grey, "Via  " + callsign(state_.from) + (reflector.empty() ? "" : ", " + reflector));
    } else {
        line(3, encrypted ? *theme->fg_yellow : grey, encrypted ? key_text(state_) : known && state_.subtype() == State::Position ? "Sends its position" : "");
    }
    line(4, main, text_.line(0));
    line(5, main, text_.line(1));
}

M17VoiceView::M17VoiceView(NavigationView& nav)
    : nav_{nav} {
    clear();
    // Not in the main firmware, so this starts the image that came with the app.
    baseband::run_image({'P', 'M', '1', 'V'});

    add_children({&field_frequency,
                  &field_rf_amp,
                  &field_lna,
                  &field_vga,
                  &rssi,
                  &channel,
                  &field_volume,
                  &text_signal,
                  &panel,
                  &text_heading,
                  &button_clear,
                  &console});
    text_signal.set_style(Theme::getInstance()->fg_medium);
    text_heading.set_style(Theme::getInstance()->fg_medium);

    field_frequency.updated = [this](rf::Frequency) { clear(); };
    button_clear.on_select = [this](Button&) {
        clear();
        console.clear(true);
    };

    // The mode only selects how the radio is tuned; this app's own M4 image does the rest.
    receiver_model.set_modulation(ReceiverModel::Mode::NarrowbandFMAudio);
    receiver_model.set_sampling_rate(3072000);
    receiver_model.set_baseband_bandwidth(1750000);
    receiver_model.set_squelch_level(0);
    receiver_model.enable();

    audio::set_rate(audio::Rate::Hz_48000);
    audio::output::start();

    tick_token_ = rtc_time::signal_tick_second += [this]() { on_tick(); };
}

M17VoiceView::~M17VoiceView() {
    rtc_time::signal_tick_second -= tick_token_;
    audio::output::stop();
    receiver_model.disable();
    baseband::shutdown();
}

void M17VoiceView::focus() {
    field_frequency.focus();
}

void M17VoiceView::on_state(const State& state) {
    const bool was_talking = state_.activity == State::Voice;
    const State before = state_;
    state_ = state;
    quiet_ = 0;
    const bool same = memcmp(state_.to, before.to, 12) == 0, starts = !was_talking && state_.activity == State::Voice;
    if (was_talking && !(same && state_.activity == State::Voice)) {
        // 30 columns: 12:34:56 AB1CDE/PM<M17-M17 C is 28
        console.writeln(to_string_datetime(rtc_time::now(), HMS) + " " + callsign(before.to) + "<" + speaker(before));
        if (before.cipher() != State::Clear) console.writeln("  " + key_text(before));
        if (text_.any()) {
            console.writeln("  " + text_.line(0));
            if (!text_.line(1).empty()) console.writeln("  " + text_.line(1));
        }
    }
    if (!same || starts) text_.clear();
    if (state_.activity != State::Test && state_.cipher() == State::Clear && state_.subtype() == State::Text) text_.add(state_.meta);
    text_signal.set("Offset " + to_string_dec_int(state_.offset_hz) + " Hz  Dev " + to_string_dec_int(state_.outer_hz));
    panel.set_dirty();
}

void M17VoiceView::on_tick() {
    if (quiet_ < kLostAfter && ++quiet_ == kLostAfter && state_.activity != State::None && state_.activity != State::Ended) {
        // The signal went away without an end.
        State ended = state_;
        ended.activity = State::Ended;
        ended.playing = false;
        on_state(ended);
        quiet_ = kLostAfter;
    }
}

void M17VoiceView::clear() {
    state_ = {};
    text_.clear();
    text_signal.set("Waiting for M17");
    panel.set_dirty();
}

}  // namespace ui::external_app::m17_voice
