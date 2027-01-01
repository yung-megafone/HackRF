/*
 * M4 radio image of P25 Voice.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "voice_processor.hpp"

#include "p25_linear_rx.hpp"
#include "p25_message.hpp"
#include "p25_voice.hpp"

using Speech = SpeechThread<dv::P25Voice, P25StateMessage>;
using P25VoiceProcessor = VoiceProcessor<Speech, dv::P25LinearRx<Speech>>;

// It lives on the heap with 16 KB of radio samples; about 50 KB are free.
static_assert(sizeof(P25VoiceProcessor) < 28 * 1024);

int main() {
    EventDispatcher event_dispatcher{std::make_unique<P25VoiceProcessor>()};
    event_dispatcher.run();
    return 0;
}
