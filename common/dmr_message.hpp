/*
 * What the DMR Voice radio image sends its app, as a firmware message.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __DMR_MESSAGE_H__
#define __DMR_MESSAGE_H__

#include "dmr_voice_state.hpp"
#include "message.hpp"

// A new message ID would change the main firmware. Only the app on the screen gets messages, so TETRA's can be shared.
struct DmrStateMessage : public Message {
    static constexpr ID kId = ID::TetraBsch;
    explicit DmrStateMessage(const dv::DmrState& state)
        : Message{kId}, state{state} {}
    dv::DmrState state;
};
static_assert(sizeof(DmrStateMessage) <= Message::MAX_SIZE);

#endif
