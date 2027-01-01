/*
 * What the NXDN Voice radio image tells the app.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __NXDN_VOICE_STATE_H__
#define __NXDN_VOICE_STATE_H__

#include <stdint.h>

namespace dv {

struct NxdnState {
    enum Activity : uint8_t { None, Idle, Control, Data, Voice, Ended };

    uint16_t to{0};
    uint16_t from{0};
    int16_t offset_hz{0};
    int16_t outer_hz{0};
    uint8_t ran{0};
    Activity activity{None};
    uint8_t cipher{0};  // 0 none, 1 scrambler, 2 DES, 3 AES
    uint8_t key_id{0};
    bool ids_known{false};
    bool group{true};
    bool emergency{false};
    bool full_rate{false};  // the other voice codec, which this app does not have
    bool playing{false};
};

}  // namespace dv

#endif
