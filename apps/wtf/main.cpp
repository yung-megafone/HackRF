/*
 * WTF - external app entry point.
 * Copyright (C) 2027 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ui.hpp"
#include "ui_wtf.hpp"
#include "ui_navigation.hpp"
#include "external_app.hpp"

namespace ui::external_app::wtf {
void initialize_app(ui::NavigationView& nav) {
    nav.push<WtfView>();
}
}  // namespace ui::external_app::wtf

extern "C" {

__attribute__((section(".external_app.app_wtf.application_information"), used)) application_information_t _application_information_wtf = {
    /*.memory_location = */ (uint8_t*)0x00000000,  // filled in by the exporter
    /*.externalAppEntry = */ ui::external_app::wtf::initialize_app,
    /*.header_version = */ CURRENT_HEADER_VERSION,
    /*.app_version = */ VERSION_MD5,

    /*.app_name = */ "WTF",
    /*.bitmap_data = 16x16, 1 bit per pixel, LSB is the left pixel */
    {
        0x00, 0x00,
        0x00, 0x00,
        0x00, 0x00,
        0xD1, 0xF7,
        0x11, 0x11,
        0x11, 0x11,
        0x11, 0x11,
        0x15, 0x71,
        0x15, 0x11,
        0x15, 0x11,
        0x1B, 0x11,
        0x11, 0x11,
        0x00, 0x00,
        0x00, 0x00,
        0x00, 0x00,
        0x00, 0x00},
    /*.icon_color = orange: not yet tested on the device */ ui::Color::orange().v,
    /*.menu_location = */ app_location_t::RX,
    /*.desired_menu_position = */ -1,

    /*.m4_app_tag = */ {'P', 'W', 'T', 'F'},
    /*.m4_app_offset = */ 0x00000000,  // filled in by the exporter
};
}
