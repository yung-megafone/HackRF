/*
 * Bench Meter - receive-only channel power meter with CSV logging.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __UI_BENCH_METER_H__
#define __UI_BENCH_METER_H__

#include "app_settings.hpp"
#include "log_file.hpp"
#include "message.hpp"
#include "meter_stats.hpp"
#include "radio_state.hpp"
#include "rtc_time.hpp"
#include "ui.hpp"
#include "ui_freq_field.hpp"
#include "ui_navigation.hpp"
#include "ui_receiver.hpp"
#include "ui_widget.hpp"

#include <memory>
#include <string>

namespace ui::external_app::bench_meter {

/* A custom widget: everything you see on screen is a paint() override. */
class PowerBar : public Widget {
   public:
    PowerBar(Rect parent_rect)
        : Widget{parent_rect} {}

    void set(int32_t now_db, int32_t peak_db);
    void paint(Painter& painter) override;

   private:
    static constexpr int32_t floor_db = -100;
    static constexpr int32_t ceiling_db = 0;
    int32_t now_db_{floor_db};
    int32_t peak_db_{floor_db};
};

class BenchMeterView : public View {
   public:
    BenchMeterView(NavigationView& nav);
    ~BenchMeterView();

    void focus() override;
    std::string title() const override { return "Bench Meter"; };

   private:
    NavigationView& nav_;

    /* Order matters: the radio must have defaults before the saved settings load. */
    RxRadioState radio_state_{};
    app_settings::SettingsManager settings_{"rx_bench_meter", app_settings::Mode::RX};

    MeterStats session_{};  // since Reset
    MeterStats second_{};   // since the last CSV row
    std::unique_ptr<LogFile> log_{};
    SignalToken tick_token_{};

    void on_statistics(const ChannelStatistics& statistics);
    void on_tick();
    void reset();
    void toggle_log();

    Labels labels{
        {{UI_POS_X(0), UI_POS_Y(0)}, "Freq:", Theme::getInstance()->fg_light->foreground},
        {{UI_POS_X(17), UI_POS_Y(0)}, "MHz", Theme::getInstance()->fg_light->foreground},
        {{UI_POS_X(0), UI_POS_Y(1)}, "LNA:    VGA:    AMP:", Theme::getInstance()->fg_light->foreground},
        {{UI_POS_X(0), UI_POS_Y(3)}, "Now:", Theme::getInstance()->fg_light->foreground},
        {{UI_POS_X(0), UI_POS_Y(6)}, "Min:", Theme::getInstance()->fg_light->foreground},
        {{UI_POS_X(0), UI_POS_Y(7)}, "Avg:", Theme::getInstance()->fg_light->foreground},
        {{UI_POS_X(0), UI_POS_Y(8)}, "Max:", Theme::getInstance()->fg_light->foreground},
    };

    RxFrequencyField field_frequency{{UI_POS_X(6), UI_POS_Y(0)}, nav_};
    LNAGainField field_lna{{UI_POS_X(4), UI_POS_Y(1)}};
    VGAGainField field_vga{{UI_POS_X(12), UI_POS_Y(1)}};
    RFAmpField field_rf_amp{{UI_POS_X(20), UI_POS_Y(1)}};

    Text text_now{{UI_POS_X(5), UI_POS_Y(3), UI_POS_WIDTH(12), UI_POS_HEIGHT(1)}, "--"};
    PowerBar bar{{UI_POS_X(0), UI_POS_Y(4) + 4, UI_POS_MAXWIDTH, UI_POS_HEIGHT(1)}};
    Text text_min{{UI_POS_X(5), UI_POS_Y(6), UI_POS_WIDTH(12), UI_POS_HEIGHT(1)}, "--"};
    Text text_avg{{UI_POS_X(5), UI_POS_Y(7), UI_POS_WIDTH(12), UI_POS_HEIGHT(1)}, "--"};
    Text text_max{{UI_POS_X(5), UI_POS_Y(8), UI_POS_WIDTH(12), UI_POS_HEIGHT(1)}, "--"};

    Button button_reset{{UI_POS_X(1), UI_POS_Y(10), UI_POS_WIDTH(13), UI_POS_HEIGHT(2)}, "Reset"};
    Button button_log{{UI_POS_X(16), UI_POS_Y(10), UI_POS_WIDTH(13), UI_POS_HEIGHT(2)}, "Start log"};
    Text text_status{{UI_POS_X(0), UI_POS_Y(13), UI_POS_MAXWIDTH, UI_POS_HEIGHT(1)}, "Log off"};

    MessageHandlerRegistration message_handler_statistics{
        Message::ID::ChannelStatistics,
        [this](const Message* const p) {
            on_statistics(static_cast<const ChannelStatisticsMessage*>(p)->statistics);
        }};
};

}  // namespace ui::external_app::bench_meter

#endif
