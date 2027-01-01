/*
 * M4 radio image of P25 P2 Keyed: the control channel, and calls of Phase 2, also encrypted ones.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "voice_processor.hpp"

#include "p25_linear_rx.hpp"
#include "p25_message.hpp"
#include "p25p2_voice.hpp"

template <typename Sink>
using Voice = dv::P25AnyVoice<Sink, true>;
using Speech = SpeechThread<Voice, P25StateMessage, dv::Frame, 95>;

// Changes between the phases when the app does.
class Receiver : public dv::P25LinearRx<Speech, dv::P25AnyTiming> {
   public:
    using Base = dv::P25LinearRx<Speech, dv::P25AnyTiming>;
    using Base::Base;
    void feed(const int16_t re, const int16_t im) {
        const uint8_t choice = app_choice();
        if (choice != choice_) select(choice);
        choice_ = choice;
        Base::feed(re, im);
    }

   private:
    uint8_t choice_{0};
};
using P25TrunkProcessor = VoiceProcessor<Speech, Receiver>;

// It lives on the heap with 16 KB of radio samples; about 46 KB are free.
static_assert(sizeof(P25TrunkProcessor) < 28 * 1024);

int main() {
    EventDispatcher event_dispatcher{std::make_unique<P25TrunkProcessor>()};
    event_dispatcher.run();
    return 0;
}
