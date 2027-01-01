/*
 * What the M17 Voice radio image sends its app, as a firmware message.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __M17_MESSAGE_H__
#define __M17_MESSAGE_H__

#include "m17_voice_state.hpp"
#include "message.hpp"

// A new message ID would change the main firmware. Only the app on the screen gets messages, so TETRA's can be shared.
struct M17StateMessage : public Message {
    static constexpr ID kId = ID::TetraBsch;
    explicit M17StateMessage(const dv::M17State& state)
        : Message{kId}, state{state} {}
    dv::M17State state;
};
static_assert(sizeof(M17StateMessage) <= Message::MAX_SIZE);

#endif
