/*
 * DMR Voice - plays DMR calls and shows who is talking. Receive only.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __UI_DMR_VOICE_H__
#define __UI_DMR_VOICE_H__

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

#include "dmr_message.hpp"
#include "dv_keys.hpp"
#include "dv_text.hpp"

namespace ui::external_app::dmr_voice {

using State = dv::DmrState;

class CallPanel : public Widget {
   public:
    CallPanel(Rect parent_rect, const State& state)
        : Widget{parent_rect}, state_{state} {}
    void paint(Painter& painter) override;

   private:
    const State& state_;
};

class DmrVoiceView : public View {
   public:
    DmrVoiceView(NavigationView& nav);
    ~DmrVoiceView();

    void focus() override;
    std::string title() const override { return "DMR Voice"; };

   private:
    NavigationView& nav_;

    /* Order matters: the radio must have defaults before the saved settings load. */
    RxRadioState radio_state_{};
    app_settings::SettingsManager settings_{"rx_dmr_voice", app_settings::Mode::RX};

    static constexpr uint8_t kLostAfter = 2;  // seconds

    State state_[2]{};
    uint8_t quiet_[2]{kLostAfter, kLostAfter};  // seconds since the last message
    SignalToken tick_token_{};

    dv::Keys<DmrVoiceView, true> keys_{};

    void load_keys();
    void on_state(const State& state);
    void on_tick();
    void clear();
    static void listen_to(uint8_t slot);

    RxFrequencyField field_frequency{{UI_POS_X(0), UI_POS_Y(0)}, nav_};
    RFAmpField field_rf_amp{{UI_POS_X(13), UI_POS_Y(0)}};
    LNAGainField field_lna{{UI_POS_X(15), UI_POS_Y(0)}};
    VGAGainField field_vga{{UI_POS_X(18), UI_POS_Y(0)}};
    RSSI rssi{{UI_POS_X(21), 0, UI_POS_WIDTH_REMAINING(24), 4}};
    Channel channel{{UI_POS_X(21), 5, UI_POS_WIDTH_REMAINING(24), 4}};
    AudioVolumeField field_volume{{UI_POS_X_RIGHT(2), UI_POS_Y(0)}};

    dv::SteadyText<DmrVoiceView> text_signal{{UI_POS_X(0), UI_POS_Y(1), UI_POS_WIDTH(20), UI_POS_HEIGHT(1)}, ""};
    Text text_slot{{UI_POS_X_RIGHT(9), UI_POS_Y(1), UI_POS_WIDTH(4), UI_POS_HEIGHT(1)}, "Slot"};
    OptionsField options_slot{{UI_POS_X_RIGHT(4), UI_POS_Y(1)}, 4, {{"Auto", 0}, {"1", 1}, {"2", 2}}};
    CallPanel panel_1{{UI_POS_X(0), UI_POS_Y(2) + 8, UI_POS_MAXWIDTH, UI_POS_HEIGHT(3)}, state_[0]};
    CallPanel panel_2{{UI_POS_X(0), UI_POS_Y(6), UI_POS_MAXWIDTH, UI_POS_HEIGHT(3)}, state_[1]};
    Text text_heading{{UI_POS_X(0), UI_POS_Y(9) + 8, UI_POS_WIDTH(20), UI_POS_HEIGHT(1)}, "Finished calls"};
    Button button_clear{{UI_POS_X_RIGHT(7), UI_POS_Y(9) + 4, UI_POS_WIDTH(7), 24}, "Clear"};
    // One row less for the title bar: past the end of the screen, scrolling corrupts the display.
    Console console{{UI_POS_X(0), UI_POS_Y(11), UI_POS_MAXWIDTH, UI_POS_HEIGHT_REMAINING(12)}};

    MessageHandlerRegistration message_handler_state{
        DmrStateMessage::kId,
        [this](const Message* const p) {
            on_state(static_cast<const DmrStateMessage*>(p)->state);
        }};
};

}  // namespace ui::external_app::dmr_voice

#endif
