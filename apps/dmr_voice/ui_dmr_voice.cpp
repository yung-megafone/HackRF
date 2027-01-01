/*
 * DMR Voice - plays DMR calls and shows who is talking. Receive only.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ui_dmr_voice.hpp"

#include "audio.hpp"
#include "baseband_api.hpp"
#include "file.hpp"
#include "portapack.hpp"
#include "portapack_shared_memory.hpp"
#include "string_format.hpp"

#include "app_region.hpp"

using namespace portapack;

namespace ui::external_app::dmr_voice {

static dv::KeyStream& key_stream() {
    return *reinterpret_cast<dv::KeyStream*>(shared_memory.bb_data.data);
}

static std::string key_text(const State& s) {
    if (!s.key_known) return s.playing ? "Basic Privacy" : "Encrypted";
    std::string name;
    switch (s.algorithm) {
        case 0x21: name = "RC4"; break;
        case 0x22: name = "DES"; break;
        case 0x24: name = "AES-128"; break;
        case 0x25: name = "AES-256"; break;
        default: name = "ALG " + to_string_hex(s.algorithm, 2);
    }
    return name + " key " + to_string_dec_uint(s.key_id);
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
    const Style* const grey = theme->fg_medium;
    const bool live = state_.activity == State::Voice;
    const auto r = screen_rect();

    std::string text;
    if (state_.slot) text = "Slot " + to_string_dec_uint(state_.slot) + "  ";
    text += "CC " + to_string_dec_uint(state_.colour_code);
    if (state_.activity == State::None) text.clear();
    dv::draw_line<DmrVoiceView>(painter, r, 0, *grey, text, live && state_.playing ? theme->fg_green : grey, activity_text(state_));
    text.clear();
    if (state_.ids_known)
        text = (state_.group ? "TG " : "To ") + to_string_dec_uint(state_.to) + "  from " + to_string_dec_uint(state_.from);
    dv::draw_line<DmrVoiceView>(painter, r, 1, live ? *theme->bg_darkest : *grey, text);
    text.clear();
    if (state_.encrypted) text = key_text(state_);
    dv::draw_line<DmrVoiceView>(painter, r, 2, *theme->fg_yellow, text, theme->fg_red, state_.emergency ? "EMERGENCY" : "");
}

DmrVoiceView::DmrVoiceView(NavigationView& nav)
    : nav_{nav} {
    // Not in the main firmware, so this starts the image that came with the app.
    load_keys();
    baseband::run_image({'P', 'D', 'M', 'V'});

    add_children({&field_frequency,
                  &field_rf_amp,
                  &field_lna,
                  &field_vga,
                  &rssi,
                  &channel,
                  &field_volume,
                  &text_signal,
                  &text_slot,
                  &options_slot,
                  &panel_1,
                  &panel_2,
                  &text_heading,
                  &button_clear,
                  &console});
    text_signal.set_style(Theme::getInstance()->fg_medium);
    text_slot.set_style(Theme::getInstance()->fg_medium);
    text_heading.set_style(Theme::getInstance()->fg_medium);

    field_frequency.updated = [this](rf::Frequency) { clear(); };
    options_slot.on_change = [](size_t, OptionsField::value_t slot) { listen_to(slot); };
    button_clear.on_select = [this](Button&) {
        clear();
        console.clear(true);
    };
    clear();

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

DmrVoiceView::~DmrVoiceView() {
    rtc_time::signal_tick_second -= tick_token_;
    audio::output::stop();
    receiver_model.disable();
    baseband::shutdown();
}

void DmrVoiceView::focus() {
    field_frequency.focus();
}

void DmrVoiceView::listen_to(const uint8_t slot) {
    // The radio image looks there before each burst.
    key_stream().choice = slot;
}

void DmrVoiceView::on_state(const State& received) {
    State state = received;
    keys_.on_state(state, key_stream());  // first: the radio waits for it
    const int i = state.index & 1;
    const State before = state_[i];
    const bool same_call = state.activity == State::Voice &&
                           (!state.ids_known || (state.to == before.to && state.from == before.from));
    state_[i] = state;
    quiet_[i] = 0;
    if (before.activity == State::Voice && before.ids_known && !same_call) {
        // 30 columns: 12:34:56 S1 16777215<16777215 is 29
        console.writeln(to_string_datetime(rtc_time::now(), HMS) + " " +
                        (before.slot ? "S" + to_string_dec_uint(before.slot) : std::string{"--"}) + " " +
                        to_string_dec_uint(before.to) + "<" + to_string_dec_uint(before.from));
        if (before.encrypted) console.writeln("  " + key_text(before));
        if (before.emergency) console.writeln("  EMERGENCY");
    }
    text_signal.set("Off " + to_string_dec_int(state.offset_hz) + " Dev " + to_string_dec_int(state.outer_hz));
    (i ? panel_2 : panel_1).set_dirty();
}

void DmrVoiceView::on_tick() {
    for (int i = 0; i < 2; i++) {
        if (quiet_[i] < kLostAfter && ++quiet_[i] == kLostAfter && state_[i].activity == State::Voice) {
            // The signal went away without an end.
            State ended = state_[i];
            ended.activity = State::Ended;
            ended.playing = false;
            on_state(ended);
            quiet_[i] = kLostAfter;
        }
    }
}

void DmrVoiceView::load_keys() {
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

void DmrVoiceView::clear() {
    state_[0] = state_[1] = {};
    std::string text = "Waiting for DMR";
    if (keys_.wrong_line())
        text = "Key error in line " + to_string_dec_uint(keys_.wrong_line());
    else if (keys_.count())
        text = "DMR  Keys: " + to_string_dec_uint(keys_.count());
    text_signal.set(text);
    panel_1.set_dirty();
    panel_2.set_dirty();
}

}  // namespace ui::external_app::dmr_voice
