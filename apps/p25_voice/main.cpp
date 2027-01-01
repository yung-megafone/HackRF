/*
 * P25 Voice - external app entry point.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ui.hpp"
#include "ui_p25_voice.hpp"
#include "ui_navigation.hpp"
#include "external_app.hpp"

namespace ui::external_app::p25_voice {
void initialize_app(ui::NavigationView& nav) {
    nav.push<P25VoiceView>();
}
}  // namespace ui::external_app::p25_voice

extern "C" {

__attribute__((section(".external_app.app_p25_voice.application_information"), used)) application_information_t _application_information_p25_voice = {
    /*.memory_location = */ (uint8_t*)0x00000000,  // filled in by the exporter
    /*.externalAppEntry = */ ui::external_app::p25_voice::initialize_app,
    /*.header_version = */ CURRENT_HEADER_VERSION,
    /*.app_version = */ VERSION_MD5,

    /*.app_name = */ "P25 Voice",
    /*.bitmap_data = 16x16, 1 bit per pixel, LSB is the left pixel: a loudspeaker */
    {
        0x00, 0x00,
        0x80, 0x00,
        0xC0, 0x08,
        0xE0, 0x10,
        0xF0, 0x24,
        0xFE, 0x28,
        0xFE, 0x4A,
        0xFE, 0x4A,
        0xFE, 0x4A,
        0xFE, 0x4A,
        0xFE, 0x28,
        0xF0, 0x24,
        0xE0, 0x10,
        0xC0, 0x08,
        0x80, 0x00,
        0x00, 0x00},
    /*.icon_color = orange: not yet tested on air */ ui::Color::orange().v,
    /*.menu_location = */ app_location_t::RX,
    /*.desired_menu_position = */ -1,

    /*.m4_app_tag = baseband/targets.cmake */ {'P', 'P', '2', 'V'},
    /*.m4_app_offset = */ 0x00000000,  // filled in by the exporter
};
}
