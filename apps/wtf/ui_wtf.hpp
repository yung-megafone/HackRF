/*
 * WTF, What The Flock - listens for Wi-Fi and Bluetooth LE signatures of Flock Safety cameras. Receive only.
 * Copyright (C) 2027 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __UI_WTF_H__
#define __UI_WTF_H__

#include "app_settings.hpp"
#include "log_file.hpp"
#include "radio_state.hpp"
#include "rtc_time.hpp"
#include "ui.hpp"
#include "ui_navigation.hpp"
#include "ui_receiver.hpp"
#include "ui_widget.hpp"

#include "dv_text.hpp"
#include "flock_message.hpp"
#include "flock_tracker.hpp"

#include <memory>

namespace ui::external_app::wtf {

// Names of settings. Written where they are used, the linker would put them into the main firmware.
static constexpr char kRadios[] = "radios", kProfile[] = "profile", kSound[] = "sound", kLog[] = "log";

class WtfView;
using Tracker = flock::Tracker<WtfView>;

struct Shown {
    const Tracker& tracker;
    uint32_t now_ms;
};

// The device that matters most now.
class DevicePanel : public Widget {
   public:
    DevicePanel(Rect parent_rect, const Shown& shown)
        : Widget{parent_rect}, shown_{shown} {}
    void paint(Painter& painter) override;

   private:
    const Shown& shown_;
};

class DeviceList : public Widget {
   public:
    DeviceList(Rect parent_rect, const Shown& shown)
        : Widget{parent_rect}, shown_{shown} {}
    void paint(Painter& painter) override;

   private:
    const Shown& shown_;
};

class WtfView : public View {
   public:
    WtfView(NavigationView& nav);
    ~WtfView();

    void focus() override;
    std::string title() const override { return "What The Flock"; };

    // From the tracker.
    void on_first(const flock::Device& device) {
        beep_pause_ms_ = 0;  // beep at once
        log(device, "first");
    }
    void on_end(const flock::Device& device) { log(device, "end"); }

   private:
    /* Order matters: the radio must have defaults before the saved settings load. */
    RxRadioState radio_state_{2412000000, 14000000, 11000000, ReceiverModel::Mode::SpectrumAnalysis};
    uint8_t radios_{Tracker::Both};
    uint8_t profile_{Tracker::Balanced};
    bool sound_{true};
    bool logging_{false};
    app_settings::SettingsManager settings_{
        "rx_wtf",
        app_settings::Mode::RX,
        {
            {kRadios, &radios_},
            {kProfile, &profile_},
            {kSound, &sound_},
            {kLog, &logging_},
        }};

    Tracker tracker_{*this};
    Shown shown_{tracker_, 0};
    uint32_t syncs_{0};  // 60 a second
    uint32_t beep_ms_{0}, beep_pause_ms_{0};
    uint8_t tuned_{0};
    bool log_failed_{false};

    void on_hit(const flock::Hit& hit);
    void on_frame_sync();
    void restart();
    void tune();
    void beep();
    void show_status();
    void log(const flock::Device& device, const char* event);

    Labels labels{
        {{UI_POS_X(0), UI_POS_Y(0)}, "LNA:   VGA:   AMP:", Theme::getInstance()->fg_light->foreground},
        {{UI_POS_X(0), UI_POS_Y(1) + 4}, "Hear:", Theme::getInstance()->fg_light->foreground},
    };
    LNAGainField field_lna{{UI_POS_X(4), UI_POS_Y(0)}};
    VGAGainField field_vga{{UI_POS_X(11), UI_POS_Y(0)}};
    RFAmpField field_rf_amp{{UI_POS_X(18), UI_POS_Y(0)}};
    AudioVolumeField field_volume{{UI_POS_X_RIGHT(2), UI_POS_Y(0)}};
    OptionsField field_radios{
        {UI_POS_X(6), UI_POS_Y(1) + 4},
        9,
        {{"BT+Wi-Fi", Tracker::Both}, {"Bluetooth", Tracker::Bluetooth}, {"Wi-Fi", Tracker::Wifi}}};
    OptionsField field_profile{
        {UI_POS_X(16), UI_POS_Y(1) + 4},
        11,
        {{"P1 1/6/11", Tracker::Priority}, {"P2 balanced", Tracker::Balanced}, {"P3 all", Tracker::Wide}}};
    Checkbox check_sound{{UI_POS_X(0), UI_POS_Y(2) + 8}, 5, "Sound", true};
    Checkbox check_log{{UI_POS_X(10), UI_POS_Y(2) + 8}, 3, "Log", true};
    Button button_clear{{UI_POS_X_RIGHT(8), UI_POS_Y(2) + 8, UI_POS_WIDTH(8), 20}, "Clear"};

    dv::SteadyText<WtfView> text_status{{UI_POS_X(0), UI_POS_Y(4), UI_POS_MAXWIDTH, UI_POS_HEIGHT(1)}, ""};
    DevicePanel panel{{UI_POS_X(0), UI_POS_Y(5) + 4, UI_POS_MAXWIDTH, UI_POS_HEIGHT(5) + 12}, shown_};
    DeviceList list{{UI_POS_X(0), UI_POS_Y(11), UI_POS_MAXWIDTH, UI_POS_HEIGHT_REMAINING(12)}, shown_};

    MessageHandlerRegistration message_handler_hit{
        FlockHitMessage::kId,
        [this](const Message* const p) {
            on_hit(static_cast<const FlockHitMessage*>(p)->hit);
        }};
    MessageHandlerRegistration message_handler_frame_sync{
        Message::ID::DisplayFrameSync,
        [this](const Message* const) {
            on_frame_sync();
        }};
};

}  // namespace ui::external_app::wtf

#endif
