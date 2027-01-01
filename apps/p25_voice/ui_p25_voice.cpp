/*
 * P25 Voice - plays P25 Phase 1 calls and shows who is talking. Receive only.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ui_p25_voice.hpp"

#include "audio.hpp"
#include "baseband_api.hpp"
#include "file.hpp"
#include "portapack.hpp"
#include "portapack_shared_memory.hpp"
#include "string_format.hpp"

#include "app_region.hpp"

using namespace portapack;

namespace ui::external_app::p25_voice {

static dv::KeyStream& key_stream() {
    return *reinterpret_cast<dv::KeyStream*>(shared_memory.bb_data.data);
}

static std::string key_text(const State& s) {
    if (!s.key_known) return "Encrypted";
    std::string name;
    switch (s.algorithm) {
        case 0x81: name = "DES"; break;
        case 0x84: name = "AES-256"; break;
        case 0x89: name = "AES-128"; break;
        case 0xAA: name = "ADP"; break;
        default: name = "ALG " + to_string_hex(s.algorithm, 2);
    }
    return name + " key 0x" + to_string_hex(s.key_id, 4);
}

static const char* activity_text(const State& s) {
    switch (s.activity) {
        case State::Idle: return "idle";
        case State::Control: return "control";
        case State::Data: return "data";
        case State::Voice: return s.playing ? "PLAYING" : s.encrypted ? "muted" : "VOICE";
        case State::Ended: return "ended";
        default: return "";
    }
}

void CallPanel::paint(Painter& painter) {
    const auto* theme = Theme::getInstance();
    const auto &black = *theme->bg_darkest, &grey = *theme->fg_medium;
    const auto line = [&](const int n, const Style& style, const std::string& text, const Style* right_style = nullptr, const char* right = "") {
        dv::draw_line<P25VoiceView>(painter, screen_rect(), n, style, text, right_style, right);
    };
    const bool live = state_.activity == State::Voice, ids = state_.ids_known;
    const auto& main = live ? black : grey;

    line(0, grey, state_.activity == State::None ? "" : "NAC " + to_string_hex(state_.nac, 3), state_.playing ? theme->fg_green : &grey, activity_text(state_));
    line(1, main, ids ? (state_.group ? "Talkgroup " : "To radio  ") + to_string_dec_uint(state_.to) : "");
    line(2, main, ids ? "From      " + to_string_dec_uint(state_.from) : "");
    line(3, *theme->fg_yellow, state_.encrypted ? key_text(state_) : "", theme->fg_red, state_.emergency ? "EMERGENCY" : "");
}

P25VoiceView::P25VoiceView(NavigationView& nav)
    : nav_{nav} {
    // Not in the main firmware, so this starts the image that came with the app.
    load_keys();
    baseband::run_image({'P', 'P', '2', 'V'});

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
    clear();
    console.writeln(std::string{"P25 Voice, "} + dv::kP25Release);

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

P25VoiceView::~P25VoiceView() {
    rtc_time::signal_tick_second -= tick_token_;
    audio::output::stop();
    receiver_model.disable();
    baseband::shutdown();
}

void P25VoiceView::focus() {
    field_frequency.focus();
}

void P25VoiceView::on_state(const State& state) {
    keys_.on_state(state, key_stream());  // first: the radio waits for it
    const bool was_talking = state_.activity == State::Voice;
    const State before = state_;
    state_ = state;
    quiet_ = 0;
    if (was_talking && state_.activity != State::Voice && before.ids_known) {
        // 30 columns: 12:34:56 16777215<16777215 is 26
        console.writeln(to_string_datetime(rtc_time::now(), HMS) + " " +
                        to_string_dec_uint(before.to) + "<" + to_string_dec_uint(before.from));
        if (before.encrypted) console.writeln("  " + key_text(before));
        if (before.emergency) console.writeln("  EMERGENCY");
    }
    std::string text = "Offset " + to_string_dec_int(state_.offset_hz) + " Hz";
    if (state_.activity == State::Voice) text += "  Err " + to_string_dec_uint(state_.errors) + "%";
    text_signal.set(text);
    panel.set_dirty();
}

void P25VoiceView::on_tick() {
    if (quiet_ < kLostAfter && ++quiet_ == kLostAfter && state_.activity == State::Voice) {
        // The signal went away without an end.
        State ended = state_;
        ended.activity = State::Ended;
        ended.playing = false;
        on_state(ended);
        quiet_ = kLostAfter;
    }
}

void P25VoiceView::load_keys() {
    memset(shared_memory.bb_data.data, 0, sizeof(dv::KeyStream));
    File file;
    if (file.open(u"/DVKEYS.TXT")) return;
    char text[64];
    while (true) {
        const auto n = file.read(text, sizeof(text));
        if (!n || !*n) break;
        for (size_t i = 0; i < *n; i++) keys_.read(text[i]);
    }
    keys_.read('\n');
}

void P25VoiceView::clear() {
    state_ = {};
    std::string text = "Waiting for P25";
    if (keys_.wrong_line())
        text = "DVKEYS.TXT: error in line " + to_string_dec_uint(keys_.wrong_line());
    else if (keys_.count())
        text += "  Keys: " + to_string_dec_uint(keys_.count());
    text_signal.set(text);
    panel.set_dirty();
}

}  // namespace ui::external_app::p25_voice
