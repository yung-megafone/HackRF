/*
 * What the DMR Voice radio image tells the app about one slot.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __DMR_VOICE_STATE_H__
#define __DMR_VOICE_STATE_H__

#include <stdint.h>

namespace dv {

struct DmrState {
    enum Activity : uint8_t { None, Idle, Control, Data, Voice, Ended };

    uint32_t to{0};
    uint32_t from{0};
    int16_t offset_hz{0};
    int16_t outer_hz{0};
    uint8_t index{0};  // 0, or 1 for slot 2
    uint8_t slot{0};   // 1 or 2, 0 where there are no slots (a radio's own signal)
    uint8_t colour_code{0};
    Activity activity{None};
    uint8_t algorithm{0};
    uint8_t key_id{0};
    bool ids_known{false};
    bool group{true};
    bool emergency{false};
    bool encrypted{false};
    bool key_known{false};  // algorithm and key_id were received
    bool playing{false};
    enum SyncKind : uint8_t { NoSync, Header, Following, AfterGap };
    uint8_t key_serial{0};  // of the superframe that the sync is for: see dv_keystream.hpp
    SyncKind sync_kind{NoSync};
    uint8_t sync[40]{};     // Header: its 4 bytes. Else of the superframe before: bytes 7 and 8 of each voice
                            // frame, the last burst's signalling
};

}  // namespace dv

#endif
