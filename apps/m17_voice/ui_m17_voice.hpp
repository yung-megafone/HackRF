/*
 * M17 Voice - plays clear M17 calls and shows who is talking. Receive only.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __UI_M17_VOICE_H__
#define __UI_M17_VOICE_H__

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

#include "m17_message.hpp"
#include "dv_text.hpp"

namespace ui::external_app::m17_voice {

using State = dv::M17State;

// The text a radio sends along, in up to four parts that take turns.
class SentText {
   public:
    void clear() { *this = {}; }
    void add(const uint8_t* meta);
    bool complete() const { return wanted_ && (have_ & wanted_) == wanted_; }
    bool any() const { return have_; }
    std::string line(int n) const;  // of two

   private:
    static constexpr int kPart = 13;
    char text_[4 * kPart]{};
    uint8_t wanted_{0}, have_{0};
};

class CallPanel : public Widget {
   public:
    CallPanel(Rect parent_rect, const State& state, const SentText& text)
        : Widget{parent_rect}, state_{state}, text_{text} {}
    void paint(Painter& painter) override;

   private:
    const State& state_;
    const SentText& text_;
};

class M17VoiceView : public View {
   public:
    M17VoiceView(NavigationView& nav);
    ~M17VoiceView();

    void focus() override;
    std::string title() const override { return "M17 Voice"; };

   private:
    NavigationView& nav_;

    /* Order matters: the radio must have defaults before the saved settings load. */
    RxRadioState radio_state_{};
    app_settings::SettingsManager settings_{"rx_m17_voice", app_settings::Mode::RX};

    static constexpr uint8_t kLostAfter = 2;  // seconds

    State state_{};
    SentText text_{};
    uint8_t quiet_{kLostAfter};  // seconds since the last message
    SignalToken tick_token_{};

    void on_state(const State& state);
    void on_tick();
    void clear();

    RxFrequencyField field_frequency{{UI_POS_X(0), UI_POS_Y(0)}, nav_};
    RFAmpField field_rf_amp{{UI_POS_X(13), UI_POS_Y(0)}};
    LNAGainField field_lna{{UI_POS_X(15), UI_POS_Y(0)}};
    VGAGainField field_vga{{UI_POS_X(18), UI_POS_Y(0)}};
    RSSI rssi{{UI_POS_X(21), 0, UI_POS_WIDTH_REMAINING(24), 4}};
    Channel channel{{UI_POS_X(21), 5, UI_POS_WIDTH_REMAINING(24), 4}};
    AudioVolumeField field_volume{{UI_POS_X_RIGHT(2), UI_POS_Y(0)}};

    dv::SteadyText<M17VoiceView> text_signal{{UI_POS_X(0), UI_POS_Y(1), UI_POS_MAXWIDTH, UI_POS_HEIGHT(1)}, ""};
    CallPanel panel{{UI_POS_X(0), UI_POS_Y(2) + 8, UI_POS_MAXWIDTH, UI_POS_HEIGHT(6)}, state_, text_};
    Text text_heading{{UI_POS_X(0), UI_POS_Y(9) + 8, UI_POS_WIDTH(20), UI_POS_HEIGHT(1)}, "Finished calls"};
    Button button_clear{{UI_POS_X_RIGHT(7), UI_POS_Y(9) + 4, UI_POS_WIDTH(7), 24}, "Clear"};
    // One row less for the title bar: past the end of the screen, scrolling corrupts the display.
    Console console{{UI_POS_X(0), UI_POS_Y(11), UI_POS_MAXWIDTH, UI_POS_HEIGHT_REMAINING(12)}};

    MessageHandlerRegistration message_handler_state{
        M17StateMessage::kId,
        [this](const Message* const p) {
            on_state(static_cast<const M17StateMessage*>(p)->state);
        }};
};

}  // namespace ui::external_app::m17_voice

#endif
