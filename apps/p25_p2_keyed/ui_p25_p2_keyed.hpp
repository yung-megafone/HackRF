/*
 * P25 P2 Keyed - follows the Phase 2 calls of a P25 trunked system: clear ones, and those with the user's keys. Receive only.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __UI_P25_P2_KEYED_H__
#define __UI_P25_P2_KEYED_H__

#include "app_settings.hpp"
#include "radio_state.hpp"
#include "rtc_time.hpp"
#include "ui.hpp"
#include "ui_channel.hpp"
#include "ui_freq_field.hpp"
#include "ui_navigation.hpp"
#include "ui_receiver.hpp"
#include "ui_rssi.hpp"
#include "ui_widget.hpp"

#include "dv_keys.hpp"
#include "dv_text.hpp"
#include "p25_message.hpp"
#include "p25_release.hpp"
#include "p25_trunk.hpp"

namespace ui::external_app::p25_p2_keyed {

class P25P2KeyedView;
using Keys = dv::Keys<P25P2KeyedView, false>;

struct Radio {
    const Keys& keys;
    const dv::P25Trunk<Radio, true, true, false>* trunk;
    uint8_t slot;  // 0 for the control channel
    void tune(uint32_t hz, uint8_t slot);
    bool has_keys() const { return keys.count(); }
    bool has_key(const uint8_t algorithm, const uint16_t id) const { return keys.has(algorithm, id); }
};
using Trunk = dv::P25Trunk<Radio, true, true, false>;

class CallPanel : public Widget {
   public:
    CallPanel(Rect parent_rect, const Radio& radio, const dv::P25State& state)
        : Widget{parent_rect}, radio_{radio}, state_{state} {}
    void paint(Painter& painter) override;

   private:
    const Radio& radio_;
    const dv::P25State& state_;
};

class P25P2KeyedView : public View {
   public:
    P25P2KeyedView(NavigationView& nav);
    ~P25P2KeyedView();

    void focus() override;
    std::string title() const override { return "P25 P2 Keyed"; };

   private:
    NavigationView& nav_;

    /* Order matters: the radio must have defaults before the saved settings load. */
    RxRadioState radio_state_{};
    app_settings::SettingsManager settings_{"rx_p25_p2_keyed", app_settings::Mode::RX};

    Keys keys_{};
    Radio radio_{keys_, &trunk_, 0};
    Trunk trunk_{radio_};
    dv::P25State state_{};  // of the call
    Trunk::Mode mode_{Trunk::Control};
    bool held_{false};  // as button_hold shows it
    uint32_t frames_{0};  // 60 a second

    void load_keys();
    void on_state(const dv::P25State& state);
    void on_frame_sync();
    void after();
    void show_status();

    RxFrequencyField field_frequency{{UI_POS_X(0), UI_POS_Y(0)}, nav_};
    RFAmpField field_rf_amp{{UI_POS_X(13), UI_POS_Y(0)}};
    LNAGainField field_lna{{UI_POS_X(15), UI_POS_Y(0)}};
    VGAGainField field_vga{{UI_POS_X(18), UI_POS_Y(0)}};
    RSSI rssi{{UI_POS_X(21), 0, UI_POS_WIDTH_REMAINING(24), 4}};
    Channel channel{{UI_POS_X(21), 5, UI_POS_WIDTH_REMAINING(24), 4}};
    AudioVolumeField field_volume{{UI_POS_X_RIGHT(2), UI_POS_Y(0)}};

    dv::SteadyText<P25P2KeyedView> text_status{{UI_POS_X(0), UI_POS_Y(1), UI_POS_MAXWIDTH, UI_POS_HEIGHT(1)}, ""};
    CallPanel panel{{UI_POS_X(0), UI_POS_Y(2) + 8, UI_POS_MAXWIDTH, UI_POS_HEIGHT(4)}, radio_, state_};
    Button button_hold{{UI_POS_X(0), UI_POS_Y(7), UI_POS_WIDTH(9), 28}, "Hold"};
    Button button_skip{{UI_POS_X(10), UI_POS_Y(7), UI_POS_WIDTH(9), 28}, "Skip"};
    Button button_search{{UI_POS_X(20), UI_POS_Y(7), UI_POS_WIDTH(9), 28}, "Search"};
    // One row less for the title bar: past the end of the screen, scrolling corrupts the display.
    Console console{{UI_POS_X(0), UI_POS_Y(9), UI_POS_MAXWIDTH, UI_POS_HEIGHT_REMAINING(10)}};

    MessageHandlerRegistration message_handler_state{
        P25StateMessage::kId,
        [this](const Message* const p) {
            on_state(static_cast<const P25StateMessage*>(p)->state);
        }};
    MessageHandlerRegistration message_handler_frame_sync{
        Message::ID::DisplayFrameSync,
        [this](const Message* const) {
            on_frame_sync();
        }};
};

}  // namespace ui::external_app::p25_p2_keyed

#endif
