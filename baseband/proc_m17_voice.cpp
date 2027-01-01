/*
 * M4 radio image of M17 Voice.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "voice_processor.hpp"

#include "m17_message.hpp"
#include "m17_rx.hpp"
#include "m17_voice.hpp"

using Speech = SpeechThread<dv::M17Voice, M17StateMessage, dv::M17Frame>;
using M17VoiceProcessor = VoiceProcessor<Speech, dv::M17Rx<Speech>>;

// It lives on the heap with 16 KB of radio samples; about 46 KB are free.
static_assert(sizeof(M17VoiceProcessor) < 28 * 1024);

int main() {
    EventDispatcher event_dispatcher{std::make_unique<M17VoiceProcessor>()};
    event_dispatcher.run();
    return 0;
}
