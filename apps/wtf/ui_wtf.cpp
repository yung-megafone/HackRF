/*
 * WTF, What The Flock - listens for Wi-Fi and Bluetooth LE signatures of Flock Safety cameras. Receive only.
 * Copyright (C) 2027 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ui_wtf.hpp"

#include "audio.hpp"
#include "baseband_api.hpp"
#include "file_path.hpp"
#include "portapack.hpp"
#include "portapack_shared_memory.hpp"
#include "string_format.hpp"

#include "app_region.hpp"

using namespace portapack;

namespace ui::external_app::wtf {

static flock::Link& link_to_radio() {
    return *reinterpret_cast<flock::Link*>(shared_memory.bb_data.data);
}

static const char* reason_text(const flock::Reason reason) {
    switch (reason) {
        case flock::LabBeacon: return "Test beacon";
        case flock::NetworkName: return "Network name";
        case flock::DeviceName: return "Device name";
        case flock::SerialAndMaker: return "Serial number + maker";
        case flock::SerialNumber: return "Name like a serial number";
        case flock::Maker: return "Maker code 09C8";
        case flock::WifiPrefix: return "Address of a Wi-Fi part";
        case flock::BatteryPrefix: return "Address of a battery part";
        default: return "";
    }
}

static std::string channel_text(const uint8_t channel) {
    return (channel >= 37 ? "B" : "W") + to_string_dec_uint(channel, 2, '0');
}

static const Style& level_style(const flock::Level level) {
    const auto* theme = Theme::getInstance();
    return level == flock::Likely ? *theme->fg_red : level == flock::Possible ? *theme->fg_yellow : *theme->fg_cyan;
}

void DevicePanel::paint(Painter& painter) {
    const auto* theme = Theme::getInstance();
    const Style &plain = *theme->bg_darkest, &grey = *theme->fg_medium;
    const auto r = screen_rect();
    const auto line = [&](const int n, const Style& style, const std::string& text, const Style* right_style = nullptr, const char* right = "") {
        dv::draw_line<WtfView>(painter, r, n, style, text, right_style, right);
    };
    const flock::Device* const d = shown_.tracker.current();
    const Rect bar{r.left(), r.top() + 4 * 16 + 4, r.width(), 12};
    if (!d) {
        line(0, grey, "Nothing found yet");
        for (int n = 1; n < 4; ++n) line(n, grey, "");
        painter.fill_rectangle(bar, theme->bg_dark->background);
        return;
    }
    const bool fresh = shown_.tracker.fresh(*d, shown_.now_ms);
    const Style& colour = level_style(d->hit.level);
    const Style title{colour.font, fresh ? colour.foreground : theme->bg_dark->background, fresh ? Color::black() : colour.foreground};
    line(0, title, d->hit.level == flock::Likely ? " LIKELY FLOCK" : d->hit.level == flock::Possible ? " Possibly Flock" : " LAB: your test beacon", &title, fresh ? "" : "silent ");
    line(1, fresh ? plain : grey, d->hit.name[0] ? d->hit.name : reason_text(d->hit.reason));
    line(2, grey, to_string_mac_address(d->hit.mac, 6, false), &grey, d->hit.bluetooth() ? "Bluetooth" : ("Wi-Fi " + to_string_dec_uint(d->hit.channel)).c_str());
    line(3, fresh ? plain : grey, to_string_dec_int(d->smooth_db) + " dB  peak " + to_string_dec_int(d->peak_db),
         d->trend >= 2 ? theme->fg_green : theme->fg_orange, !fresh ? "" : d->trend >= 2 ? "CLOSER" : d->trend <= -2 ? "FARTHER" : "");

    const auto pixels = [&](const int db) {
        const int x = (db + 100) * bar.width() / 70;  // -100 to -30
        return x < 0 ? 0 : x > bar.width() - 2 ? bar.width() - 2 : x;
    };
    const int now = fresh ? pixels(d->smooth_db) : 0, peak = pixels(d->peak_db);
    const Color back = theme->bg_dark->background;
    painter.fill_rectangle({bar.left(), bar.top(), now, bar.height()}, colour.foreground);
    if (peak > now) painter.fill_rectangle({bar.left() + now, bar.top(), peak - now, bar.height()}, back);
    painter.fill_rectangle({bar.left() + peak, bar.top(), 2, bar.height()}, plain.foreground);
    painter.fill_rectangle({bar.left() + peak + 2, bar.top(), bar.width() - peak - 2, bar.height()}, back);
}

void DeviceList::paint(Painter& painter) {
    const auto r = screen_rect();
    const Style& grey = *Theme::getInstance()->fg_medium;
    for (int n = 0; n < r.height() / 16; ++n) {
        const flock::Device* const d = shown_.tracker.recent(n);
        if (!d) {
            dv::draw_line<WtfView>(painter, r, n, grey, "");
            continue;
        }
        std::string text = d->hit.name[0] ? std::string{d->hit.name} : to_string_mac_address(d->hit.mac, 6, false);
        text.resize(17, ' ');
        const uint32_t age = (shown_.now_ms - d->last_ms) / 1000;
        text += " " + channel_text(d->hit.channel) + " " + to_string_dec_int(d->last_db, 4);
        const std::string right = age < 60 ? to_string_dec_uint(age) + "s" : age < 6000 ? to_string_dec_uint(age / 60) + "m" : ">1h";
        dv::draw_line<WtfView>(painter, r, n, level_style(d->hit.level), text, &grey, right.c_str());
    }
}

WtfView::WtfView(NavigationView&) {
    link_to_radio().channel = 0;
    // Not in the main firmware, so this starts the image that came with the app.
    baseband::run_image({'P', 'W', 'T', 'F'});

    add_children({&labels,
                  &field_lna,
                  &field_vga,
                  &field_rf_amp,
                  &field_volume,
                  &field_radios,
                  &field_profile,
                  &check_sound,
                  &check_log,
                  &button_clear,
                  &text_status,
                  &panel,
                  &list});
    text_status.set_style(Theme::getInstance()->fg_medium);

    if (radios_ > Tracker::Wifi) radios_ = Tracker::Both;
    if (profile_ < Tracker::Priority || profile_ > Tracker::Wide) profile_ = Tracker::Balanced;
    field_radios.set_by_value(radios_);
    field_profile.set_by_value(profile_);
    check_sound.set_value(sound_);
    check_log.set_value(logging_);
    field_radios.on_change = [this](size_t, OptionsField::value_t v) {
        radios_ = v;
        restart();
    };
    field_profile.on_change = [this](size_t, OptionsField::value_t v) {
        profile_ = v;
        restart();
    };
    check_sound.on_select = [this](Checkbox&, bool v) { sound_ = v; };
    check_log.on_select = [this](Checkbox&, bool v) {
        logging_ = v;
        log_failed_ = false;
    };
    button_clear.on_select = [this](Button&) {
        tracker_.clear();
        panel.set_dirty();
        list.set_dirty();
    };

    // This mode receives exactly where it is tuned to.
    receiver_model.set_modulation(ReceiverModel::Mode::SpectrumAnalysis);
    receiver_model.enable();
    audio::set_rate(audio::Rate::Hz_24000);
    audio::output::start();
    restart();
}

WtfView::~WtfView() {
    tracker_.close_all();
    audio::output::stop();
    receiver_model.disable();
    baseband::shutdown();
}

void WtfView::focus() {
    field_radios.focus();
}

void WtfView::restart() {
    tracker_.configure(radios_, profile_, shown_.now_ms);
    tune();
    show_status();
}

void WtfView::tune() {
    const uint8_t channel = tracker_.channel();
    if (channel == tuned_) return;
    const bool bluetooth = channel >= 37;
    link_to_radio().channel = 0;
    if (!tuned_ || bluetooth != (tuned_ >= 37)) {
        receiver_model.set_sampling_rate(bluetooth ? 4000000 : 11000000);
        receiver_model.set_baseband_bandwidth(bluetooth ? 3500000 : 14000000);
    }
    // For Bluetooth 1 MHz beside the channel, as the receiver wants it.
    const int mhz = channel == 37 ? 2401 : channel == 38 ? 2425 : channel == 39 ? 2479 : 2407 + 5 * channel;
    receiver_model.set_target_frequency(mhz * 1000000LL);
    tuned_ = channel;
    link_to_radio().channel = channel;
}

void WtfView::on_hit(const flock::Hit& hit) {
    // About dBm, but not calibrated. It stays the same when the user changes the gain.
    const int gain = receiver_model.lna() + receiver_model.vga() + (receiver_model.rf_amp() ? 14 : 0);
    tracker_.on_hit(hit, gain, shown_.now_ms);
    tune();
}

void WtfView::on_frame_sync() {
    shown_.now_ms = ++syncs_ * 50 / 3;
    tracker_.tick(shown_.now_ms);
    tune();
    beep();
    if (syncs_ % 10 == 0) {
        show_status();
        panel.set_dirty();
    }
    if (syncs_ % 60 == 5) {
        tracker_.close_old(shown_.now_ms);
        list.set_dirty();
    }
}

void WtfView::beep() {
    const flock::Device* const d = tracker_.current();
    if (!sound_ || !d || !tracker_.fresh(*d, shown_.now_ms)) return;
    if (shown_.now_ms - beep_ms_ < beep_pause_ms_) return;
    beep_ms_ = shown_.now_ms;
    // Half way to the new pace at each beep: single packets vary too much for a steady rhythm.
    const uint32_t pace = Tracker::beep_ms(d->smooth_db);
    beep_pause_ms_ = beep_pause_ms_ ? (beep_pause_ms_ + pace) / 2 : pace;
    baseband::request_audio_beep(d->hit.level == flock::Likely ? 2250 : d->hit.level == flock::Possible ? 1500 : 750, 24000, 60);
}

void WtfView::show_status() {
    const uint8_t channel = tracker_.channel();
    std::string text = log_failed_ ? "No log: SD? " : tracker_.locked() ? "Staying on " : "Scanning ";
    text += channel >= 37 ? "BT " : "Wi-Fi ";
    text += to_string_dec_uint(channel);
    const std::string heard = to_string_dec_uint(link_to_radio().frames) + " heard";
    const size_t columns = text_status.parent_rect().width() / 8;
    if (text.size() + heard.size() < columns) text.resize(columns - heard.size(), ' ');
    text_status.set(text + heard);
}

void WtfView::log(const flock::Device& device, const char* event) {
    if (!logging_ || log_failed_) return;
    const auto path = logs_dir / u"WTF.CSV";
    const bool is_new = !std::filesystem::file_exists(path);
    LogFile file;
    std::string name{device.hit.name};
    for (char& c : name)
        if (c == '"') c = '\'';
    log_failed_ = file.append(path) ||
                  (is_new && file.write_raw("time,event,verdict,why,radio,channel,address,name,first_db,peak_db,last_db,seconds,packets")) ||
                  file.write_raw(to_string_timestamp(rtc_time::now()) + "," + event + "," +
                                 (device.hit.level == flock::Likely ? "likely," : device.hit.level == flock::Possible ? "possible," : "LAB,") +
                                 reason_text(device.hit.reason) + (device.hit.bluetooth() ? ",Bluetooth," : ",Wi-Fi,") +
                                 to_string_dec_uint(device.hit.channel) + "," + to_string_mac_address(device.hit.mac, 6, false) + ",\"" + name + "\"," +
                                 to_string_dec_int(device.first_db) + "," + to_string_dec_int(device.peak_db) + "," + to_string_dec_int(device.last_db) + "," +
                                 to_string_dec_uint((device.last_ms - device.first_ms) / 1000) + "," + to_string_dec_uint(device.count));
}

}  // namespace ui::external_app::wtf
