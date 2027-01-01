/*
 * NXDN Voice - plays clear NXDN calls and shows who is talking. Receive only.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __UI_NXDN_VOICE_H__
#define __UI_NXDN_VOICE_H__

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

#include "dv_text.hpp"
#include "nxdn_message.hpp"

namespace ui::external_app::nxdn_voice {

using State = dv::NxdnState;

// A plain literal would go into the main firmware.
extern const char kWideName[5];

class CallPanel : public Widget {
   public:
    CallPanel(Rect parent_rect, const State& state)
        : Widget{parent_rect}, state_{state} {}
    void paint(Painter& painter) override;

   private:
    const State& state_;
};

class NxdnVoiceView : public View {
   public:
    NxdnVoiceView(NavigationView& nav);
    ~NxdnVoiceView();

    void focus() override;
    std::string title() const override { return "NXDN Voice"; };

   private:
    NavigationView& nav_;

    uint8_t wide_{0};  // the channel: 0 for 6.25, 1 for 12.5 kHz

    /* Order matters: the radio must have defaults before the saved settings load. */
    RxRadioState radio_state_{};
    app_settings::SettingsManager settings_{"rx_nxdn_voice", app_settings::Mode::RX, {{std::string_view{kWideName, 4}, &wide_}}};

    static constexpr uint8_t kLostAfter = 2;  // seconds

    State state_{};
    uint8_t quiet_{kLostAfter};  // seconds since the last message
    SignalToken tick_token_{};

    void on_state(const State& state);
    void on_tick();
    void clear();
    void set_width(uint8_t wide);

    RxFrequencyField field_frequency{{UI_POS_X(0), UI_POS_Y(0)}, nav_};
    RFAmpField field_rf_amp{{UI_POS_X(13), UI_POS_Y(0)}};
    LNAGainField field_lna{{UI_POS_X(15), UI_POS_Y(0)}};
    VGAGainField field_vga{{UI_POS_X(18), UI_POS_Y(0)}};
    RSSI rssi{{UI_POS_X(21), 0, UI_POS_WIDTH_REMAINING(24), 4}};
    Channel channel{{UI_POS_X(21), 5, UI_POS_WIDTH_REMAINING(24), 4}};
    AudioVolumeField field_volume{{UI_POS_X_RIGHT(2), UI_POS_Y(0)}};

    dv::SteadyText<NxdnVoiceView> text_signal{{UI_POS_X(0), UI_POS_Y(1), UI_POS_WIDTH(20), UI_POS_HEIGHT(1)}, ""};
    OptionsField options_width{{UI_POS_X_RIGHT(8), UI_POS_Y(1)}, 8, {{"6.25 kHz", 0}, {"12.5 kHz", 1}}};
    CallPanel panel{{UI_POS_X(0), UI_POS_Y(2) + 8, UI_POS_MAXWIDTH, UI_POS_HEIGHT(4)}, state_};
    Text text_heading{{UI_POS_X(0), UI_POS_Y(7) + 8, UI_POS_WIDTH(20), UI_POS_HEIGHT(1)}, "Finished calls"};
    Button button_clear{{UI_POS_X_RIGHT(7), UI_POS_Y(7) + 4, UI_POS_WIDTH(7), 24}, "Clear"};
    // One row less for the title bar: past the end of the screen, scrolling corrupts the display.
    Console console{{UI_POS_X(0), UI_POS_Y(9), UI_POS_MAXWIDTH, UI_POS_HEIGHT_REMAINING(10)}};

    MessageHandlerRegistration message_handler_state{
        NxdnStateMessage::kId,
        [this](const Message* const p) {
            on_state(static_cast<const NxdnStateMessage*>(p)->state);
        }};
};

}  // namespace ui::external_app::nxdn_voice

#endif
