/*
 * What the NXDN Voice radio image sends its app, as a firmware message.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __NXDN_MESSAGE_H__
#define __NXDN_MESSAGE_H__

#include "message.hpp"
#include "nxdn_voice_state.hpp"

// A new message ID would change the main firmware. Only the app on the screen gets messages, so TETRA's can be shared.
struct NxdnStateMessage : public Message {
    static constexpr ID kId = ID::TetraBsch;
    explicit NxdnStateMessage(const dv::NxdnState& state)
        : Message{kId}, state{state} {}
    dv::NxdnState state;
};
static_assert(sizeof(NxdnStateMessage) <= Message::MAX_SIZE);

#endif
