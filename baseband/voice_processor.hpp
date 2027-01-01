/*
 * What the M4 radio images of the voice apps share: 12.5 kHz channel, receiver, a thread for the
 * speech decoder, sound. Included by one source file per image.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __VOICE_PROCESSOR_H__
#define __VOICE_PROCESSOR_H__

#include "audio_dma.hpp"
#include "baseband_processor.hpp"
#include "baseband_thread.hpp"
#include "dsp_decimate.hpp"
#include "dsp_demodulate.hpp"
#include "dsp_fir_taps.hpp"
#include "event_m4.hpp"
#include "portapack_shared_memory.hpp"
#include "rssi_thread.hpp"

#include "dv_keystream.hpp"
#include "dv_protocol.hpp"
#include "dv_speech_out.hpp"

#include <array>
#include <atomic>
#include <memory>

static WORKING_AREA(speech_thread_wa, 6144);

// The app writes there what it wants to hear, and what decrypts it.
static const dv::KeyStream& from_app() {
    return *reinterpret_cast<const dv::KeyStream*>(shared_memory.bb_data.data);
}
static uint8_t app_choice() { return from_app().choice; }

/* Speech decoding takes longer than the time between two buffers of samples, so it has its own
 * thread, which the receiver interrupts.
 * Voice<Sink> is dv::P25Voice, DmrVoice or NxdnVoice, StateMessage how its state goes to the app. */
template <template <typename> class Voice, typename StateMessage, typename Frame = dv::Frame, int kStartMs = 40>
class SpeechThread {
   public:
    SpeechThread() {
        // Below the main thread, so that the app can always stop this image.
        thread_ = chThdCreateStatic(speech_thread_wa, sizeof(speech_thread_wa), NORMALPRIO - 1, entry, this);
    }
    ~SpeechThread() {
        chThdTerminate(thread_);
        chEvtSignal(thread_, kFrameQueued);
        chThdWait(thread_);
    }
    SpeechThread(const SpeechThread&) = delete;
    SpeechThread& operator=(const SpeechThread&) = delete;

    // From the receiver, in the baseband thread.
    void on_frame(const Frame& frame) {
        const uint32_t n = queued_.load(std::memory_order_relaxed);
        if (n - taken_.load(std::memory_order_acquire) == kQueue) return;
        queue_[n % kQueue] = {frame, chTimeNow()};
        queued_.store(n + 1, std::memory_order_release);
        chEvtSignal(thread_, kFrameQueued);
    }
    bool read(int16_t* out, const int count) { return speech_.read(out, count); }

    // From the decoder, in this thread.
    template <typename State>
    void on_state(const State& state) {
        const StateMessage message{state};
        shared_memory.application_queue.push(message);
    }
    void on_speech(const int16_t* samples, const int count) { speech_.write(samples, count); }
    const dv::KeyStream& keys() const { return from_app(); }

   private:
    static constexpr uint32_t kQueue = 16;
    static constexpr eventmask_t kFrameQueued = 1;
    static_assert(CH_FREQUENCY == 1000);  // chTimeNow() is in ms

    struct Entry {
        Frame frame;
        uint32_t time_ms;
    };

    static msg_t entry(void* self) {
        static_cast<SpeechThread*>(self)->run();
        return 0;
    }
    void run() {
        while (!chThdShouldTerminate()) {
            const uint32_t n = taken_.load(std::memory_order_relaxed);
            if (n == queued_.load(std::memory_order_acquire)) {
                chEvtWaitAny(kFrameQueued);
                continue;
            }
            voice_.select(app_choice());
            voice_.feed(queue_[n % kQueue].frame, queue_[n % kQueue].time_ms);
            taken_.store(n + 1, std::memory_order_release);
        }
    }

    Voice<SpeechThread> voice_{*this};
    dv::SpeechOut<kStartMs> speech_{};
    std::array<Entry, kQueue> queue_{};
    std::atomic<uint32_t> queued_{0}, taken_{0};
    Thread* thread_{nullptr};
};

template <typename Speech, typename Receiver>
class VoiceProcessor : public BasebandProcessor {
   public:
    VoiceProcessor() {
        decim_0_.configure(taps_12k5_decim_0.taps);
        decim_1_.configure(taps_12k5_decim_1.taps);
        set_width(app_choice());
        if constexpr (!kLinear) demod_.configure(48000, 8192);  // full scale is 8192 Hz, so 4 per Hz
        audio::dma::init_audio_out();
        configured_ = true;
        baseband_thread_.start();
    }

    void execute(const buffer_c8_t& buffer) override {
        if (!configured_) return;

        if (kHasWidths && width_ != app_choice()) set_width(app_choice());

        const auto half = decim_0_.execute(buffer, dst_buffer_);
        const auto wide = decim_1_.execute(half, dst_buffer_);
        const auto channel = channel_filter_.execute(wide, dst_buffer_);
        feed_channel_stats(channel);

        if constexpr (kLinear) {
            for (size_t i = 0; i < channel.count; i++) receiver_.feed(channel.p[i].real(), channel.p[i].imag());
        } else {
            const auto audio = demod_.execute(channel, audio_buffer_);
            for (size_t i = 0; i < audio.count; i++) receiver_.feed(audio.p[i]);
        }

        // One buffer of radio samples lasts exactly as long as one of sound, 32 samples at 48 kHz.
        std::array<int16_t, 32> speech;
        speech_.read(speech.data(), speech.size());
        const auto out = audio::dma::tx_empty_buffer();
        for (size_t i = 0; i < out.count && i < speech.size(); i++) out.p[i].left = out.p[i].right = speech[i];
    }
    void on_message(const Message* const) override {}

   private:
    static constexpr size_t baseband_fs = 3072000;
    static constexpr bool kLinear = Receiver::kWantsIq;
    static constexpr bool kHasWidths = Receiver::kHasWidths;

    void set_width(const uint8_t width) {
        width_ = width;
        if constexpr (kHasWidths) {
            receiver_.select(width ? Receiver::k12k5 : Receiver::k6k25);
            if (!width) return channel_filter_.configure(Receiver::kNarrowChannel, 1);
        }
        channel_filter_.configure(taps_12k5_channel.taps, 1);
    }

    std::array<complex16_t, 512> dst_{};
    const buffer_c16_t dst_buffer_{dst_.data(), dst_.size()};
    std::array<int16_t, 32> audio_{};
    const buffer_s16_t audio_buffer_{audio_.data(), audio_.size()};

    dsp::decimate::FIRC8xR16x24FS4Decim8 decim_0_{};
    dsp::decimate::FIRC16xR16x32Decim8 decim_1_{};
    dsp::decimate::FIRAndDecimateComplex channel_filter_{};
    dsp::demodulate::FM demod_{};
    Speech speech_{};
    Receiver receiver_{speech_};
    uint8_t width_{0};
    bool configured_{false};

    /* NB: Threads should be the last members in the class definition. */
    BasebandThread baseband_thread_{baseband_fs, this, baseband::Direction::Receive, false};
    RSSIThread rssi_thread_{};
};

#endif
