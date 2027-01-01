/*
 * P25 P2 Keyed - external app entry point.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ui.hpp"
#include "ui_p25_p2_keyed.hpp"
#include "ui_navigation.hpp"
#include "external_app.hpp"

namespace ui::external_app::p25_p2_keyed {
void initialize_app(ui::NavigationView& nav) {
    nav.push<P25P2KeyedView>();
}
}  // namespace ui::external_app::p25_p2_keyed

extern "C" {

__attribute__((section(".external_app.app_p25_p2_keyed.application_information"), used)) application_information_t _application_information_p25_p2_keyed = {
    /*.memory_location = */ (uint8_t*)0x00000000,  // filled in by the exporter
    /*.externalAppEntry = */ ui::external_app::p25_p2_keyed::initialize_app,
    /*.header_version = */ CURRENT_HEADER_VERSION,
    /*.app_version = */ VERSION_MD5,

    /*.app_name = */ "P25 P2 Keyed",
    /*.bitmap_data = 16x16, 1 bit per pixel, LSB is the left pixel: a mast, and a key */
    {
        0x00, 0x00,
        0xC0, 0x03,
        0x30, 0x0C,
        0xC8, 0x13,
        0x24, 0x24,
        0x94, 0x29,
        0xD0, 0x0B,
        0xC0, 0x03,
        0x80, 0x01,
        0x80, 0x01,
        0xC0, 0x03,
        0x40, 0x02,
        0x40, 0x02,
        0x00, 0x0E,
        0xFC, 0x1B,
        0x54, 0x0E},
    /*.icon_color = orange: not yet tested on air */ ui::Color::orange().v,
    /*.menu_location = */ app_location_t::RX,
    /*.desired_menu_position = */ -1,

    /*.m4_app_tag = */ {'P', 'P', '2', 'K'},
    /*.m4_app_offset = */ 0x00000000,  // filled in by the exporter
};
}
