/*
 * Bench Meter - external app entry point.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ui.hpp"
#include "ui_bench_meter.hpp"
#include "ui_navigation.hpp"
#include "external_app.hpp"

namespace ui::external_app::bench_meter {
void initialize_app(ui::NavigationView& nav) {
    nav.push<BenchMeterView>();
}
}  // namespace ui::external_app::bench_meter

extern "C" {

__attribute__((section(".external_app.app_bench_meter.application_information"), used)) application_information_t _application_information_bench_meter = {
    /*.memory_location = */ (uint8_t*)0x00000000,  // filled in by the exporter
    /*.externalAppEntry = */ ui::external_app::bench_meter::initialize_app,
    /*.header_version = */ CURRENT_HEADER_VERSION,
    /*.app_version = */ VERSION_MD5,

    /*.app_name = */ "Bench Meter",
    /*.bitmap_data = 16x16, 1 bit per pixel, LSB is the left pixel */
    {
        0x00, 0x00,
        0xFC, 0x3F,
        0x02, 0x40,
        0xE2, 0x47,
        0x1A, 0x58,
        0x06, 0x62,
        0x02, 0x41,
        0x82, 0x40,
        0x42, 0x40,
        0xC2, 0x43,
        0x02, 0x40,
        0xFE, 0x7F,
        0x02, 0x40,
        0x32, 0x4C,
        0xFC, 0x3F,
        0x00, 0x00},
    /*.icon_color = orange: not yet tested on hardware */ ui::Color::orange().v,
    /*.menu_location = */ app_location_t::RX,
    /*.desired_menu_position = */ -1,

    /*.m4_app_tag = portapack::spi_flash::image_tag_nfm_audio */ {'P', 'N', 'F', 'M'},
    /*.m4_app_offset = */ 0x00000000,  // filled in by the exporter
};
}
