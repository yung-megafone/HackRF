/*
 * What the M17 Voice radio image tells the app.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __M17_VOICE_STATE_H__
#define __M17_VOICE_STATE_H__

#include <stdint.h>

namespace dv {

struct M17State {
    enum Activity : uint8_t { None, Voice, Data, Packet, Test, Ended };
    enum Cipher : uint8_t { Clear, Scrambler, Aes, Other };
    enum Meta : uint8_t { Text, Position, Callsigns };  // when not encrypted

    int16_t offset_hz{0};
    int16_t outer_hz{0};
    Activity activity{None};
    bool playing{false};
    // The link setup data as sent: called and calling station, type, metadata
    uint8_t to[6]{};
    uint8_t from[6]{};
    uint8_t type[2]{};
    uint8_t meta[14]{};

    int access_number() const { return (type[0] & 7) << 1 | type[1] >> 7; }
    int cipher() const { return type[1] >> 3 & 3; }
    int subtype() const { return type[1] >> 5 & 3; }  // key length, or what meta is
    bool is_signed() const { return type[0] >> 3 & 1; }
};

}  // namespace dv

#endif
