/*
 * Bench Meter - receive-only channel power meter with CSV logging.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ui_bench_meter.hpp"

#include "baseband_api.hpp"
#include "file_path.hpp"
#include "portapack.hpp"
#include "string_format.hpp"

using namespace portapack;

namespace ui::external_app::bench_meter {

void PowerBar::set(int32_t now_db, int32_t peak_db) {
    if (now_db == now_db_ && peak_db == peak_db_) return;
    now_db_ = now_db;
    peak_db_ = peak_db;
    set_dirty();  // ask for a repaint; never draw from here
}

void PowerBar::paint(Painter& painter) {
    const auto r = screen_rect();
    const int32_t now = bar_pixels(now_db_, floor_db, ceiling_db, r.width());
    const int32_t peak = bar_pixels(peak_db_, floor_db, ceiling_db, r.width() - 2);

    painter.fill_rectangle({r.left(), r.top(), now, r.height()}, Theme::getInstance()->fg_green->foreground);
    painter.fill_rectangle({r.left() + now, r.top(), r.width() - now, r.height()}, Theme::getInstance()->bg_dark->background);
    painter.fill_rectangle({r.left() + peak, r.top(), 2, r.height()}, Theme::getInstance()->fg_red->foreground);
}

BenchMeterView::BenchMeterView(NavigationView& nav)
    : nav_{nav} {
    add_children({&labels,
                  &field_frequency,
                  &field_lna,
                  &field_vga,
                  &field_rf_amp,
                  &text_now,
                  &bar,
                  &text_min,
                  &text_avg,
                  &text_max,
                  &button_reset,
                  &button_log,
                  &text_status});

    button_reset.on_select = [this](Button&) { reset(); };
    button_log.on_select = [this](Button&) { toggle_log(); };

    /* The M4 core runs a separate program. The narrowband FM one is used here
     * because it reports power inside a ~16 kHz channel. */
    baseband::run_image(spi_flash::image_tag_nfm_audio);
    receiver_model.set_modulation(ReceiverModel::Mode::NarrowbandFMAudio);
    receiver_model.set_nbfm_configuration(2);  // 16 kHz
    receiver_model.set_sampling_rate(3072000);
    receiver_model.set_baseband_bandwidth(1750000);
    receiver_model.enable();

    tick_token_ = rtc_time::signal_tick_second += [this]() { on_tick(); };
}

BenchMeterView::~BenchMeterView() {
    rtc_time::signal_tick_second -= tick_token_;
    receiver_model.disable();
    baseband::shutdown();
}

void BenchMeterView::focus() {
    field_frequency.focus();
}

void BenchMeterView::on_statistics(const ChannelStatistics& statistics) {
    const int32_t db = statistics.max_db;
    session_.add(db);
    second_.add(db);

    text_now.set(to_string_dec_int(db) + " dBFS");
    text_min.set(to_string_dec_int(session_.min()) + " dBFS");
    text_avg.set(to_string_dec_int(session_.avg()) + " dBFS");
    text_max.set(to_string_dec_int(session_.max()) + " dBFS");
    bar.set(db, session_.max());
}

void BenchMeterView::on_tick() {
    if (log_ && !second_.empty()) {
        const auto error = log_->write_raw(
            to_string_timestamp(rtc_time::now()) + "," +
            to_string_dec_int(receiver_model.target_frequency()) + "," +
            to_string_dec_int(receiver_model.lna()) + "," +
            to_string_dec_int(receiver_model.vga()) + "," +
            (receiver_model.rf_amp() ? "1," : "0,") +
            to_string_dec_int(second_.min()) + "," +
            to_string_dec_int(second_.avg()) + "," +
            to_string_dec_int(second_.max()));
        if (error) {
            log_.reset();
            button_log.set_text("Start log");
            text_status.set("SD write failed, log stopped");
        }
    }
    second_.reset();
}

void BenchMeterView::reset() {
    session_.reset();
    second_.reset();
    text_now.set("--");
    text_min.set("--");
    text_avg.set("--");
    text_max.set("--");
    bar.set(-100, -100);
}

void BenchMeterView::toggle_log() {
    if (log_) {
        log_.reset();  // closes the file
        button_log.set_text("Start log");
        text_status.set("Log off");
        return;
    }

    log_ = std::make_unique<LogFile>();
    if (log_->append(logs_dir / u"BENCHMTR.CSV") ||
        log_->write_raw("time,freq_hz,lna,vga,amp,min_dbfs,avg_dbfs,max_dbfs")) {
        log_.reset();
        text_status.set("Can't open log, check SD card");
        return;
    }
    second_.reset();  // the first row covers only time after Start
    button_log.set_text("Stop log");
    text_status.set("LOGS/BENCHMTR.CSV");
}

}  // namespace ui::external_app::bench_meter
