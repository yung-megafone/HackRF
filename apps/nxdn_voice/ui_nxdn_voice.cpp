/*
 * NXDN Voice - plays clear NXDN calls and shows who is talking. Receive only.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ui_nxdn_voice.hpp"

#include "audio.hpp"
#include "baseband_api.hpp"
#include "portapack.hpp"
#include "portapack_shared_memory.hpp"
#include "string_format.hpp"

#include "app_region.hpp"

using namespace portapack;

namespace ui::external_app::nxdn_voice {

const char kWideName[5] = "wide";

static std::string key_text(const State& s) {
    std::string name;
    switch (s.cipher) {
        case 1: name = "Scrambler"; break;
        case 2: name = "DES"; break;
        default: name = "AES"; break;
    }
    return name + " key " + to_string_dec_uint(s.key_id);
}

static const char* activity_text(const State& s) {
    switch (s.activity) {
        case State::Idle: return "idle";
        case State::Control: return "control";
        case State::Data: return "data";
        case State::Voice: return s.playing ? "PLAYING" : s.cipher || s.full_rate ? "muted" : "VOICE";
        case State::Ended: return "ended";
        default: return "";
    }
}

void CallPanel::paint(Painter& painter) {
    const auto* theme = Theme::getInstance();
    const auto &black = *theme->bg_darkest, &grey = *theme->fg_medium;
    const auto line = [&](const int n, const Style& style, const std::string& text, const Style* right_style = nullptr, const char* right = "") {
        dv::draw_line<NxdnVoiceView>(painter, screen_rect(), n, style, text, right_style, right);
    };
    const bool live = state_.activity == State::Voice, ids = state_.ids_known;
    const auto& main = live ? black : grey;

    line(0, grey, state_.activity == State::None ? "" : "RAN " + to_string_dec_uint(state_.ran), live && state_.playing ? theme->fg_green : &grey, activity_text(state_));
    line(1, main, ids ? (state_.group ? "Talkgroup " : "To radio  ") + to_string_dec_uint(state_.to) : "");
    line(2, main, ids ? "From      " + to_string_dec_uint(state_.from) : "");
    line(3, *theme->fg_yellow, state_.cipher ? key_text(state_) : state_.full_rate ? "Full rate codec" : "", theme->fg_red, state_.emergency ? "EMERGENCY" : "");
}

NxdnVoiceView::NxdnVoiceView(NavigationView& nav)
    : nav_{nav} {
    set_width(wide_);
    // Not in the main firmware, so this starts the image that came with the app.
    baseband::run_image({'P', 'N', 'X', 'V'});

    add_children({&field_frequency,
                  &field_rf_amp,
                  &field_lna,
                  &field_vga,
                  &rssi,
                  &channel,
                  &field_volume,
                  &text_signal,
                  &options_width,
                  &panel,
                  &text_heading,
                  &button_clear,
                  &console});
    text_signal.set_style(Theme::getInstance()->fg_medium);
    text_heading.set_style(Theme::getInstance()->fg_medium);

    field_frequency.updated = [this](rf::Frequency) { clear(); };
    options_width.set_selected_index(wide_);
    options_width.on_change = [this](size_t, OptionsField::value_t wide) { set_width(wide); };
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

NxdnVoiceView::~NxdnVoiceView() {
    rtc_time::signal_tick_second -= tick_token_;
    audio::output::stop();
    receiver_model.disable();
    baseband::shutdown();
}

void NxdnVoiceView::focus() {
    field_frequency.focus();
}

void NxdnVoiceView::on_state(const State& state) {
    const bool was_talking = state_.activity == State::Voice;
    const State before = state_;
    state_ = state;
    quiet_ = 0;
    const bool same_call = state_.activity == State::Voice &&
                           (!state_.ids_known || (state_.to == before.to && state_.from == before.from));
    if (was_talking && before.ids_known && !same_call) {
        // 30 columns: 12:34:56 16777215<16777215 is 26
        console.writeln(to_string_datetime(rtc_time::now(), HMS) + " " +
                        to_string_dec_uint(before.to) + "<" + to_string_dec_uint(before.from));
        if (before.cipher) console.writeln("  " + key_text(before));
        if (before.emergency) console.writeln("  EMERGENCY");
    }
    text_signal.set("Off " + to_string_dec_int(state_.offset_hz) + " Dev " + to_string_dec_int(state_.outer_hz));
    panel.set_dirty();
}

void NxdnVoiceView::on_tick() {
    if (quiet_ < kLostAfter && ++quiet_ == kLostAfter && state_.activity == State::Voice) {
        // The signal went away without an end.
        State ended = state_;
        ended.activity = State::Ended;
        ended.playing = false;
        on_state(ended);
        quiet_ = kLostAfter;
    }
}

void NxdnVoiceView::set_width(const uint8_t wide) {
    wide_ = wide ? 1 : 0;
    // The radio image looks there before each buffer.
    *const_cast<volatile uint8_t*>(&shared_memory.bb_data.data[0]) = wide_;
    clear();
}

void NxdnVoiceView::clear() {
    state_ = {};
    text_signal.set("Waiting for NXDN");
    panel.set_dirty();
}

}  // namespace ui::external_app::nxdn_voice
