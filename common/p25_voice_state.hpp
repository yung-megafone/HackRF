/*
 * What the P25 Voice radio image tells the app.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __P25_VOICE_STATE_H__
#define __P25_VOICE_STATE_H__

#include <stdint.h>

namespace dv {

struct P25State {
    enum Activity : uint8_t { None, Idle, Control, Data, Voice, Ended };

    uint32_t to{0};
    uint32_t from{0};
    uint16_t nac{0};
    uint16_t key_id{0};
    int16_t offset_hz{0};
    Activity activity{None};
    uint8_t algorithm{0};
    bool ids_known{false};
    bool group{true};
    bool emergency{false};
    bool encrypted{false};
    bool key_known{false};  // algorithm and key_id were received
    bool playing{false};    // clear or decrypted, so it can be heard
    uint8_t errors{0};      // % of the voice bits that came in wrong
    uint8_t blocks{0};      // of a control channel (TSBK), without their checksums
    uint8_t block[3][10]{};
    uint8_t key_serial{0};  // of the superframe that the sync is for: see dv_keystream.hpp
    bool sync_ok{false};
    uint8_t sync[8]{};      // message indicator
};

}  // namespace dv

#endif
