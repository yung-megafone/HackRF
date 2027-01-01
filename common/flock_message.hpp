/*
 * WTF: how a match gets from the radio image to the app.
 * Copyright (C) 2027 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __FLOCK_MESSAGE_H__
#define __FLOCK_MESSAGE_H__

#include "flock_match.hpp"
#include "message.hpp"

struct FlockHitMessage : public Message {
    static constexpr ID kId = ID::WifiBeacon;  // of an image that does not run along with this one
    FlockHitMessage()
        : Message{kId} {}
    flock::Hit hit{};
};

#endif
