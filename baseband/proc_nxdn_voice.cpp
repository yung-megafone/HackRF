/*
 * M4 radio image of NXDN Voice.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "voice_processor.hpp"

#include "nxdn_message.hpp"
#include "nxdn_rx.hpp"
#include "nxdn_voice.hpp"

using Speech = SpeechThread<dv::NxdnVoice, NxdnStateMessage, dv::NxdnFrame>;
using NxdnVoiceProcessor = VoiceProcessor<Speech, dv::NxdnRx<Speech>>;

// It lives on the heap with 16 KB of radio samples; about 46 KB are free.
static_assert(sizeof(NxdnVoiceProcessor) < 28 * 1024);

int main() {
    EventDispatcher event_dispatcher{std::make_unique<NxdnVoiceProcessor>()};
    event_dispatcher.run();
    return 0;
}
