/*
 * P25 P2 Keyed - follows the Phase 2 calls of a P25 trunked system: clear ones, and those with the user's keys. Receive only.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ui_p25_p2_keyed.hpp"

#include "audio.hpp"
#include "baseband_api.hpp"
#include "file.hpp"
#include "portapack.hpp"
#include "portapack_shared_memory.hpp"
#include "string_format.hpp"

#include "dv_keystream.hpp"

#include "app_region.hpp"

using namespace portapack;

namespace ui::external_app::p25_p2_keyed {

static dv::KeyStream& key_stream() {
    return *reinterpret_cast<dv::KeyStream*>(shared_memory.bb_data.data);
}

void Radio::tune(const uint32_t hz, const uint8_t to_slot) {
    slot = to_slot;
    // For the radio image: where Phase 2's scrambler starts, then which slot, which makes it look at the former.
    auto& out = key_stream();
    volatile uint8_t* const seed = out.bytes + dv::KeyStream::kSeed;
    const uint32_t wacn = trunk->wacn(), site = static_cast<uint32_t>(trunk->system()) << 12 | trunk->nac();
    seed[0] = wacn >> 16;
    seed[1] = wacn >> 8;
    seed[2] = wacn;
    seed[3] = site >> 16;
    seed[4] = site >> 8;
    seed[5] = site;
    out.choice = slot;
    // Not through the frequency field, which goes on showing the control channel.
    receiver_model.set_target_frequency(hz);
}

void CallPanel::paint(Painter& painter) {
    const Trunk& trunk_ = *radio_.trunk;
    const auto* theme = Theme::getInstance();
    const auto &black = *theme->bg_darkest, &grey = *theme->fg_medium;
    const auto line = [&](const int n, const Style& style, const std::string& text, const Style* right_style = nullptr, const char* right = "") {
        dv::draw_line<P25P2KeyedView>(painter, screen_rect(), n, style, text, right_style, right);
    };
    const bool any = trunk_.group(), live = any && trunk_.mode() == Trunk::Following, playing = live && state_.playing;
    const auto& main = live ? black : grey;

    line(0, main, any ? "Talkgroup " + to_string_dec_uint(trunk_.group()) : "", playing ? theme->fg_green : &grey,
         !any ? "" : !live ? "ended" : playing ? "PLAYING" : "VOICE");
    line(1, main, any && trunk_.source() ? "From      " + to_string_dec_uint(trunk_.source()) : "", theme->fg_yellow,
         !live || !state_.key_known ? "" : state_.algorithm == Keys::P25Rc4 ? "ADP" : state_.algorithm == Keys::P25Aes128 ? "AES-128" : "AES-256");
    line(2, grey, live ? to_string_short_freq(trunk_.frequency()) + " MHz  Err " + to_string_dec_uint(state_.errors) + "%" +
                            "  slot " + to_string_dec_uint(radio_.slot)
                      : "");
    if (trunk_.held())
        line(3, *theme->fg_yellow, "Only talkgroup " + to_string_dec_uint(trunk_.held()));
    else
        line(3, grey, trunk_.skipped() == Trunk::Nothing ? "" : "Not " + to_string_dec_uint(trunk_.skipped_group()) + ": " +
                                (trunk_.skipped() == Trunk::Encrypted ? "encrypted"
                                 : trunk_.skipped() == Trunk::Phase1  ? "Phase 1"
                                 : trunk_.skipped() == Trunk::Phase2  ? "4 slots"
                                                                      : "no plan yet"));
}

P25P2KeyedView::P25P2KeyedView(NavigationView& nav)
    : nav_{nav} {
    // Not in the main firmware, so this starts the image that came with the app.
    load_keys();
    baseband::run_image({'P', 'P', '2', 'K'});

    add_children({&field_frequency,
                  &field_rf_amp,
                  &field_lna,
                  &field_vga,
                  &rssi,
                  &channel,
                  &field_volume,
                  &text_status,
                  &panel,
                  &button_hold,
                  &button_skip,
                  &button_search,
                  &console});
    text_status.set_style(Theme::getInstance()->fg_medium);

    field_frequency.updated = [this](const rf::Frequency f) {
        trunk_.start(f);
        after();
    };
    // The keypad starts with the frequency tuned to, which should not be that of a call.
    field_frequency.on_edit_shown = [this]() {
        trunk_.start(trunk_.control());
        after();
    };
    button_hold.on_select = [this](Button&) {
        trunk_.hold(trunk_.held() ? 0 : trunk_.group());
        after();
    };
    button_skip.on_select = [this](Button&) {
        trunk_.skip();
        after();
    };
    button_search.on_select = [this](Button&) {
        if (trunk_.mode() == Trunk::Searching)
            trunk_.start(trunk_.frequency());
        else
            trunk_.search();
        after();
    };

    // The mode only selects how the radio is tuned; this app's own M4 image does the rest.
    receiver_model.set_modulation(ReceiverModel::Mode::NarrowbandFMAudio);
    receiver_model.set_sampling_rate(3072000);
    receiver_model.set_baseband_bandwidth(1750000);
    receiver_model.set_squelch_level(0);
    trunk_.start(receiver_model.target_frequency());
    receiver_model.enable();

    audio::set_rate(audio::Rate::Hz_48000);
    audio::output::start();
    show_status();
    console.writeln(std::string{"P25 P2 Keyed, "} + dv::kP25Release);
    if (keys_.wrong_line())
        console.writeln("DVKEYS.TXT: error in line " + to_string_dec_uint(keys_.wrong_line()));
    else
        console.writeln("Keys: " + to_string_dec_uint(keys_.count()));
}

P25P2KeyedView::~P25P2KeyedView() {
    // This is what the settings keep.
    receiver_model.set_target_frequency(trunk_.control());
    audio::output::stop();
    receiver_model.disable();
    baseband::shutdown();
}

void P25P2KeyedView::focus() {
    field_frequency.focus();
}

void P25P2KeyedView::load_keys() {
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

void P25P2KeyedView::on_state(const dv::P25State& state) {
    keys_.on_state<true>(state, key_stream());  // first: the radio waits for it
    const bool found = trunk_.on_state(state);
    if (trunk_.mode() == Trunk::Following && state.activity == dv::P25State::Voice) state_ = state;
    if (found) field_frequency.set_value(trunk_.control());  // starts there
    after();
}

void P25P2KeyedView::on_frame_sync() {
    frames_++;
    trunk_.tick(frames_ * 50 / 3);
    if (trunk_.mode() != mode_) after();
    if (frames_ % 16 == 0) show_status();
}

// Shows what the follower did, and logs a call that it left.
void P25P2KeyedView::after() {
    if (mode_ == Trunk::Following && trunk_.mode() != mode_ && state_.playing)
        console.writeln(to_string_datetime(rtc_time::now(), HMS) + " " +
                        to_string_dec_uint(trunk_.group()) + "<" + to_string_dec_uint(trunk_.source()));
    if (trunk_.mode() != mode_) {
        state_ = {};
        mode_ = trunk_.mode();
        button_search.set_text(mode_ == Trunk::Searching ? "Stop" : "Search");
        show_status();
    }
    const bool held = trunk_.held();
    if (held != held_) button_hold.set_text(held ? "Free" : "Hold");  // only then: drawing it flickers
    held_ = held;
    panel.set_dirty();
}

void P25P2KeyedView::show_status() {
    std::string text;
    if (mode_ == Trunk::Searching)
        text = "Searching " + to_string_short_freq(trunk_.frequency());
    else if (!trunk_.heard_control())
        text = "No control channel here";
    else
        text = "NAC " + to_string_hex(trunk_.nac(), 3) + "  System " + to_string_hex(trunk_.system(), 3) +
               (mode_ == Trunk::Following ? "  call" : "  waiting");
    text_status.set(text);
}

}  // namespace ui::external_app::p25_p2_keyed
