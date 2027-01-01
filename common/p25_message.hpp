/*
 * What the P25 Voice radio image sends its app, as a firmware message.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __P25_MESSAGE_H__
#define __P25_MESSAGE_H__

#include "message.hpp"
#include "p25_voice_state.hpp"

// A new message ID would change the main firmware. Only the app on the screen gets messages, so TETRA's can be shared.
struct P25StateMessage : public Message {
    static constexpr ID kId = ID::TetraBsch;
    explicit P25StateMessage(const dv::P25State& state)
        : Message{kId}, state{state} {}
    dv::P25State state;
};
static_assert(sizeof(P25StateMessage) <= Message::MAX_SIZE);

#endif
