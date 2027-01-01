/*
 * M4 radio image of DMR Voice.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "voice_processor.hpp"

#include "dmr_message.hpp"
#include "dmr_voice.hpp"
#include "dv_fsk4_rx.hpp"

using Speech = SpeechThread<dv::DmrVoice, DmrStateMessage>;
using DmrVoiceProcessor = VoiceProcessor<Speech, dv::Fsk4Rx<Speech, true, false>>;

// It lives on the heap with 16 KB of radio samples; about 46 KB are free.
static_assert(sizeof(DmrVoiceProcessor) < 28 * 1024);

int main() {
    EventDispatcher event_dispatcher{std::make_unique<DmrVoiceProcessor>()};
    event_dispatcher.run();
    return 0;
}
