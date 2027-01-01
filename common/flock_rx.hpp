/*
 * WTF: Wi-Fi and Bluetooth LE receivers, samples to frames, for the radio image and the PC tests.
 * Both work on a continuous stream: no frame is lost between two buffers.
 * Copyright (C) 2027 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __FLOCK_RX_H__
#define __FLOCK_RX_H__

#include <stdint.h>
#include <string.h>

namespace flock {

// 10 log10(x), within 0.1
inline float to_db(const float x) {
    union {
        float f;
        uint32_t u;
    } v{x};
    const int exponent = static_cast<int>(v.u >> 23) - 127;
    v.u = (v.u & 0x7FFFFF) | 127u << 23;
    return 3.0103f * (exponent + (v.f - 1) * (1.3465f - 0.3465f * v.f));
}

inline int8_t level(const float power, const float full_scale) {
    const float db = power > 0 ? to_db(power / full_scale) : -100.0f;
    return static_cast<int8_t>(db < -100 ? -100 : db > 0 ? 0 : db - 0.5f);
}

struct Iq {
    int8_t i, q;
};

// Two 16-bit numbers in one word, here mostly I (low) and Q (high): what the M4 calculates in one step.
#ifdef __ARM_FEATURE_DSP
#define FLOCK_PAIR_OP(name, op)                                \
    inline uint32_t name(const uint32_t a, const uint32_t b) { \
        uint32_t r;                                            \
        asm(op " %0, %1, %2" : "=r"(r) : "r"(a), "r"(b));      \
        return r;                                              \
    }
FLOCK_PAIR_OP(add, "sadd16")
FLOCK_PAIR_OP(subtract, "ssub16")
FLOCK_PAIR_OP(add_turned, "sasx")        // a + jb
FLOCK_PAIR_OP(subtract_turned, "ssax")   // a - jb
FLOCK_PAIR_OP(dot_bits, "smuad")         // a.low b.low + a.high b.high
FLOCK_PAIR_OP(cross_bits, "smusdx")      // a.low b.high - a.high b.low
FLOCK_PAIR_OP(difference_bits, "smusd")  // a.low b.low - a.high b.high
#undef FLOCK_PAIR_OP
inline uint32_t even_bytes(const uint32_t a) {
    uint32_t r;
    asm("sxtb16 %0, %1" : "=r"(r) : "r"(a));
    return r;
}
inline uint32_t odd_bytes(const uint32_t a) {
    uint32_t r;
    asm("sxtb16 %0, %1, ror #8" : "=r"(r) : "r"(a));
    return r;
}
#else
inline int low(const uint32_t a) { return static_cast<int16_t>(a); }
inline int high(const uint32_t a) { return static_cast<int16_t>(a >> 16); }
inline uint32_t pair(const int l, const int h) { return (l & 0xFFFF) | static_cast<uint32_t>(h) << 16; }
inline uint32_t add(const uint32_t a, const uint32_t b) { return pair(low(a) + low(b), high(a) + high(b)); }
inline uint32_t subtract(const uint32_t a, const uint32_t b) { return pair(low(a) - low(b), high(a) - high(b)); }
inline uint32_t add_turned(const uint32_t a, const uint32_t b) { return pair(low(a) - high(b), high(a) + low(b)); }
inline uint32_t subtract_turned(const uint32_t a, const uint32_t b) { return pair(low(a) + high(b), high(a) - low(b)); }
inline uint32_t dot_bits(const uint32_t a, const uint32_t b) { return low(a) * low(b) + high(a) * high(b); }
inline uint32_t cross_bits(const uint32_t a, const uint32_t b) { return low(a) * high(b) - high(a) * low(b); }
inline uint32_t difference_bits(const uint32_t a, const uint32_t b) { return low(a) * low(b) - high(a) * high(b); }
inline uint32_t even_bytes(const uint32_t a) { return pair(static_cast<int8_t>(a), static_cast<int8_t>(a >> 16)); }
inline uint32_t odd_bytes(const uint32_t a) { return pair(static_cast<int8_t>(a >> 8), static_cast<int8_t>(a >> 24)); }
#endif
inline int dot(const uint32_t a, const uint32_t b) { return static_cast<int>(dot_bits(a, b)); }
inline int cross(const uint32_t a, const uint32_t b) { return static_cast<int>(cross_bits(a, b)); }
inline uint32_t two_samples(const Iq* p) {
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}

/* 802.11b at 1 Mbit/s, which is how networks announce themselves and devices look for them. 11 Msample/s: one
 * per chip. Calls sink.on_wifi(bytes, length, dB) for each frame with a correct checksum, without it; only the
 * first kKept bytes of a long one. */
template <typename Sink>
class WifiRx {
   public:
    static constexpr int kKept = 256;
    static constexpr int kBlock = 2048;

    explicit WifiRx(Sink& sink)
        : sink_{sink} {}

    void reset() {
        state_ = Search;
        at_ = kTail;
        memset(seam_, 0, sizeof(seam_));
    }

    // count: kSeam to kBlock
    void execute(const Iq* in, const int count) {
        // Across the seam in a copy, the rest in place.
        memcpy(seam_ + kTail, in, kSeam * sizeof(Iq));
        process(seam_, kTail + kSeam);
        process(in - kTail, kTail + count);
        memcpy(seam_, in + count - kTail, kTail * sizeof(Iq));
        at_ -= count;
    }

   private:
    enum State : uint8_t { Search, Sync, Header, Payload };
    static constexpr int kTail = 128;
    static constexpr int kSeam = 256;
    static constexpr int kSearchSymbols = 8;
    static constexpr int kWindow = 11 * kSearchSymbols + 11;
    static constexpr int kStep = 680;  // the sync field is 1408 samples long

    struct Z {
        int i, q;
        int power() const { return i * i + q * q; }
    };

    void process(const Iq* samples, const int end) {
        for (;;) {
            if (state_ == Search) {
                if (at_ + kWindow > end) break;
                search(samples);
                continue;
            }
            int symbols = (end - at_ - 1) / 11;
            if (symbols <= 0) break;
            const int most = state_ == Payload ? 8 - (count_ & 7) : 8;
            if (symbols > most) symbols = most;
            uint32_t bits = receive(samples, symbols);
            if (symbols == 8 && state_ == Payload) {
                uint32_t crc = crc_ ^ bits;
                for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320 & -(crc & 1));
                crc_ = crc;
                byte_ = bits;
                count_ += 8;
                on_byte();
                continue;
            }
            for (int k = 0; k < symbols && state_ != Search; ++k, bits >>= 1) on_bit(bits & 1);
        }
    }

    // The sum of eleven samples times + - + + - + + + - - -. What is constant in them comes out at 1/11 of a signal as strong.
    static inline __attribute__((always_inline)) Z despread(const Iq* p) {
        const uint32_t a = two_samples(p), b = two_samples(p + 2), c = two_samples(p + 4), d = two_samples(p + 6), e = two_samples(p + 8);
        constexpr uint32_t ones = 0x00010001;
        const uint32_t i = subtract(add(even_bytes(b), even_bytes(d)), even_bytes(e)), q = subtract(add(odd_bytes(b), odd_bytes(d)), odd_bytes(e));
        const uint32_t di = subtract(even_bytes(a), even_bytes(c)), dq = subtract(odd_bytes(a), odd_bytes(c));
        return {static_cast<int>(dot_bits(i, ones) + difference_bits(di, ones)) - p[10].i,
                static_cast<int>(dot_bits(q, ones) + difference_bits(dq, ones)) - p[10].q};
    }

    // Is there a symbol clock? One of the eleven positions then stands out.
    void search(const Iq* samples) {
        uint32_t sum = 0, best = 0;
        int best_phase = 0;
        for (int phase = 0; phase < 11; ++phase) {
            uint32_t power = 0;
            const Iq* p = samples + at_ + phase;
            for (int k = 0; k < kSearchSymbols; ++k, p += 11) power += despread(p).power();
            sum += power;
            if (power > best) best = power, best_phase = phase;
        }
        if (best * 10ull < (sum - best) * 3ull || best < 8 * 11) {
            at_ += kStep;
            return;
        }
        at_ += best_phase;
        before_ = despread(samples + at_);
        at_ += 11;
        turn_i_ = before_.power(), turn_q_ = 0;
        state_ = Sync;
        scrambler_ = 0;
        shift_ = 0;
        count_ = ones_ = 0;
        early_ = late_ = prompt_ = 0;
        level_ = 0;
        ticks_ = 0;
    }

    // That many bits, the first one lowest.
    uint32_t receive(const Iq* samples, const int symbols) {
        uint32_t out = 0, ticks = ticks_, scrambler = scrambler_;
        const Iq* p = samples + at_;
        Z before = before_;
        float turn_i = turn_i_, turn_q = turn_q_, level = level_;
        for (int k = 0; k < symbols; ++k) {
            const Z now = despread(p);
            const int power = now.power();
            level += power;
            if (!(ticks & 7)) {  // follow the sender's clock
                early_ += despread(p - 1).power();
                late_ += despread(p + 1).power();
                prompt_ += power;
            }
            p += 11;
            if (!(++ticks & 127)) {
                const int enough = prompt_ + prompt_ / 8;
                if (early_ > enough && early_ > late_)
                    --p;
                else if (late_ > enough)
                    ++p;
                early_ = late_ = prompt_ = 0;
            }
            // Each bit is a turn of the phase by 0 or 180 degrees, plus what the frequency error adds.
            const float i = now.i * before.i + now.q * before.q, q = now.q * before.i - now.i * before.q;
            before = now;
            const uint32_t raw = i * turn_i + q * turn_q < 0;
            const float rate = raw ? -0.0625f : 0.0625f;
            turn_i += i * rate - turn_i * 0.0625f;
            turn_q += q * rate - turn_q * 0.0625f;
            out |= ((raw ^ scrambler >> 3 ^ scrambler >> 6) & 1) << k;
            scrambler = scrambler << 1 | raw;
        }
        at_ = p - samples;
        ticks_ = ticks, scrambler_ = scrambler;
        before_ = before;
        turn_i_ = turn_i, turn_q_ = turn_q, level_ = level;
        return out;
    }

    void on_bit(const uint32_t bit) {
        if (state_ == Sync) {
            shift_ = (shift_ >> 1 | bit << 15) & 0xFFFF;
            if (ones_ < 16) ones_ = bit ? ones_ + 1 : 0;
            ++count_;
            if (shift_ == 0xF3A0 && ones_ >= 16) {
                state_ = Header;
                count_ = 0;
                crc_ = 0xFFFF;
                header_ = 0;
            } else if (count_ > 160 || (count_ == 40 && ones_ < 16)) {
                state_ = Search;
            }
        } else if (state_ == Header) {
            crc_ = ((crc_ << 1) ^ ((crc_ >> 15 & 1) != bit ? 0x1021 : 0)) & 0xFFFF;
            header_ |= static_cast<uint64_t>(bit) << count_;
            if (++count_ < 48) return;
            const int signal = header_ & 0xFF, us = header_ >> 16 & 0xFFFF;
            length_ = us / 8;
            // 10: 1 Mbit/s. The shortest frame with a sender that is of interest has 28 bytes.
            if (crc_ != 0x1D0F || signal != 10 || us % 8 || length_ < 28 || length_ > 2346) {
                state_ = Search;
                return;
            }
            state_ = Payload;
            count_ = 0;
            byte_ = 0;
            crc_ = 0xFFFFFFFF;
        } else {
            byte_ |= bit << (count_ & 7);
            crc_ = (crc_ >> 1) ^ ((crc_ ^ bit) & 1 ? 0xEDB88320 : 0);
            if (!(++count_ & 7)) on_byte();
        }
    }

    void on_byte() {
        const int n = count_ / 8;
        if (n <= kKept) frame_[n - 1] = byte_;
        byte_ = 0;
        if (n < length_) return;
        state_ = Search;
        // What is left when the checksum itself has gone through as well.
        if (crc_ == 0xDEBB20E3)
            sink_.on_wifi(frame_, length_ - 4 < kKept ? length_ - 4 : kKept, level(level_ / ticks_, 121.0f * 127 * 127));
    }

    Sink& sink_;
    State state_{Search};
    uint8_t byte_{0};
    uint32_t scrambler_{0}, shift_{0}, ticks_{0}, crc_{0};
    int at_{kTail}, count_{0}, ones_{0}, length_{0};
    int early_{0}, late_{0}, prompt_{0};
    uint64_t header_{0};
    float level_{0}, turn_i_{1}, turn_q_{0};
    Z before_{0, 0};
    uint8_t frame_[kKept]{};
    alignas(4) Iq seam_[kTail + kSeam]{};
};

/* Bluetooth LE advertising packets at 1 Mbit/s. 4 Msample/s, tuned 1 MHz below the channel: then the receiver's own
 * constant falls into a gap of the filter. Calls sink.on_bluetooth(header, address and data, length, dB) for each
 * packet with a correct checksum. */
template <typename Sink>
class BluetoothRx {
   public:
    static constexpr int kBlock = 2048;

    explicit BluetoothRx(Sink& sink)
        : sink_{sink} {}

    void reset(const uint8_t channel) {
        whitening_ = channel | 0x40;
        memset(sums_, 0, sizeof(sums_));
        memset(last_, 0, sizeof(last_));
        sum_ = 0;
        at_ = kTail;
        length_ = 0;
        forget();
    }

    // count a multiple of 4, up to kBlock
    void execute(const Iq* in, const int count) {
        filter(in, count);
        const int end = kTail + count;
        for (;;) {
            if (length_) {
                if (at_ >= end) break;
                on_bit(turned(at_) > 0);
                at_ += kSymbol;
            } else {
                // Two of the four possible timings are enough to find a packet.
                const int found = scan(found_bits_[0], at_, end - kAhead), other = scan(found_bits_[1], at_ + 2, found + 2);
                at_ = other < found + 2 ? other : found;
                if (at_ >= end - kAhead) break;
                start();
            }
        }
        memmove(sums_, sums_ + count, kTail * sizeof(sums_[0]));
        at_ -= count;
    }

   private:
    static constexpr uint32_t kAccess = 0x8E89BED6;
    static constexpr int kSymbol = 4;
    static constexpr int kAhead = 4;    // to look for a better timing
    static constexpr int kTail = 144;  // 32 bits, one more for the first one's turn, and kAhead

    // Down by 1 MHz, and the sum of the last four samples.
    void filter(const Iq* in, const int count) {
        uint32_t sum = sum_, l0 = last_[0], l1 = last_[1], l2 = last_[2], l3 = last_[3];
        uint32_t* out = sums_ + kTail;
        for (const Iq* const end = in + count; in != end; in += 4, out += 4) {
            const uint32_t a = two_samples(in), b = two_samples(in + 2);
            const uint32_t ai = even_bytes(a), aq = odd_bytes(a), bi = even_bytes(b), bq = odd_bytes(b);
            const uint32_t s0 = (ai & 0xFFFF) | aq << 16, s1 = ai >> 16 | (aq & 0xFFFF0000), s2 = (bi & 0xFFFF) | bq << 16, s3 = bi >> 16 | (bq & 0xFFFF0000);
            out[0] = sum = subtract(add(sum, s0), l0);
            out[1] = sum = add_turned(subtract_turned(sum, s1), l1);
            out[2] = sum = add(subtract(sum, s2), l2);
            out[3] = sum = subtract_turned(add_turned(sum, s3), l3);
            l0 = s0, l1 = s1, l2 = s2, l3 = s3;
        }
        sum_ = sum, last_[0] = l0, last_[1] = l1, last_[2] = l2, last_[3] = l3;
    }

    void forget() { memset(found_bits_, 0, sizeof(found_bits_)); }

    static inline __attribute__((always_inline)) bool fits(uint32_t& bits, const int turned) {
        bits = bits >> 1 | (static_cast<uint32_t>(turned) & 0x80000000);
        uint32_t wrong = bits ^ ~kAccess;
        wrong &= wrong - 1;  // one error less
        wrong &= wrong - 1;
        return !wrong;
    }

    // Where an access address ends, or the first place from end on. bits has a 1 for each 0 received.
    int scan(uint32_t (&bits)[2], int at, const int end) {
        uint32_t low = bits[0], high = bits[1], before = sums_[at - kSymbol];
        for (; at < end; at += kSymbol) {
            // Assuming that the sender's frequency is 50 kHz too low, and too high: errors of up to 100 kHz are usual.
            const uint32_t now = sums_[at];
            const int with = dot(now, before), turn = cross(before, now) * 2, shift = (with >> 1) + (with >> 3);
            before = now;
            if (fits(low, turn + shift) | fits(high, turn - shift)) break;
        }
        bits[0] = low, bits[1] = high;
        return at;
    }

    // How far the phase turned during the bit that ends there, without what the frequency error adds.
    float turned(const int at) const {
        const uint32_t now = sums_[at], before = sums_[at - kSymbol];
        return cross(before, now) * ref_i_ - dot(now, before) * ref_q_;
    }

    // An access address ends about here.
    void start() {
        float best = -1;
        int best_at = at_;
        for (int at = at_ - 1; at < at_ + kAhead; ++at) {
            int i = 0, q = 0;
            uint32_t power = 0;
            for (int k = 0; k < 32; ++k) {
                const uint32_t now = sums_[at - kSymbol * (31 - k)], before = sums_[at - kSymbol * (32 - k)];
                const int c = cross(before, now), d = dot(now, before);
                power += dot(now, now);
                if (kAccess >> k & 1)
                    i += c, q -= d;
                else
                    i -= c, q += d;
            }
            const float fi = i, fq = q, quality = fi * fi + fq * fq;
            if (quality <= best) continue;
            best = quality;
            best_at = at;
            ref_i_ = fi, ref_q_ = fq;
            power_ = power / 32.0f;
        }
        at_ = best_at + kSymbol;
        length_ = -1;  // not known yet
        count_ = 0;
        byte_ = 0;
        crc_ = 0xAAAAAA;
        white_ = whitening_;
    }

    void stop() {
        length_ = 0;
        forget();
    }

    void on_bit(uint32_t bit) {
        bit ^= white_ & 1;
        // x^7 + x^4 + 1
        white_ = white_ >> 1 ^ (white_ & 1 ? 0x44 : 0);
        crc_ = (crc_ >> 1) ^ ((crc_ ^ bit) & 1 ? 0xDA6000 : 0);
        byte_ |= bit << (count_ & 7);
        if (++count_ & 7) return;
        const int n = count_ / 8;
        packet_[n - 1] = byte_;
        byte_ = 0;
        if (n == 2) {
            length_ = packet_[1] + 2 + 3;
            if (packet_[1] < 6 || packet_[1] > 37) stop();  // not an advertisement as of Bluetooth 4
        } else if (n == length_) {
            stop();
            if (!crc_) sink_.on_bluetooth(packet_, n - 3, level(power_, 16.0f * 127 * 127));
        }
    }

    Sink& sink_;
    uint32_t sum_{0}, last_[4]{}, found_bits_[2][2]{}, crc_{0};
    int at_{kTail}, length_{0}, count_{0};
    float ref_i_{1}, ref_q_{0}, power_{0};
    uint8_t whitening_{0}, white_{0}, byte_{0};
    uint8_t packet_[42]{};
    uint32_t sums_[kTail + kBlock]{};
};

}  // namespace flock

#endif
