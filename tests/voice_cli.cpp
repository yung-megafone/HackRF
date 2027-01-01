/*
 * PC side of the tests of the voice apps.
 *   voice_cli m17 KIND               Codec 2's bits on stdin -> an M17 transmission as dibits on stdout, 0xFF for no signal.
 *                                    KIND: 3200, 1600, late, late1600, text, relay, aes, data, packet, test, next
 *   voice_cli nxdn KIND              speech, 8 kHz, on stdin -> an NXDN transmission as dibits. KIND: nothing, late, des, unit,
 *                                    steal, next, wide, wide-late, wide-efr
 *   voice_cli tsdu NAC               lines of P25 control channel messages (TSBK, 20 hex digits each, up to 3) on stdin -> dibits
 *   voice_cli imbe                   P25 voice frames, 18 bytes each, on stdin -> speech, 8 kHz
 *   voice_cli ambe encode            speech, 8 kHz, on stdin -> AMBE+2 frames, 9 bytes each, on stdout
 *   voice_cli ambe decode            AMBE+2 frames -> speech. To stderr, per frame, how many bits were corrected
 *   voice_cli ambe pack|unpack       a frame's 49 bits, one per byte <-> the frame as sent
 *   voice_cli dmr PERCENT            DMR bursts with this many wrong bits through the receiver: for each field, how many in
 *                                    1000 came out right and how many wrong
 *   voice_cli codec2 3200|1600       Codec 2's bits on stdin -> speech, 8 kHz
 *   voice_cli play p25|m17|nxdn [KEYS or WIDTH]
 *                                    the channel's I/Q (P25) or discriminator samples on stdin -> the sound at 48 kHz on stdout, and the
 *                                    messages to the app on stderr, as host-ui "msg" commands. WIDTH for NXDN: 0 for 6.25 kHz, 1 for 12.5
 *   voice_cli keys KEYS              how many P25 keys were read, and the first wrong line
 *   voice_cli trunk CONTROL [HZ=FILE]... [hold=GROUP] [search] [skip=MS]
 *                                    a trunked system: the I/Q of each channel over the same time. What the
 *                                    follower does goes to stderr, the sound to stdout
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#include "ambe_encoder.hpp"
#include "dmr_air.hpp"
#include "dmr_burst.hpp"
#include "dv_keys.hpp"
#include "dv_speech_out.hpp"
#include "m17_call.hpp"
#include "m17_rx.hpp"
#include "m17_voice.hpp"
#include "nxdn_call.hpp"
#include "nxdn_rx.hpp"
#include "nxdn_voice.hpp"
#include "p25_linear_rx.hpp"
#include "p25_trunk.hpp"
#include "p25_tsdu.hpp"
#include "p25_voice.hpp"

struct Pc;
using Keys = dv::Keys<Pc, false>;
static void read_keys(Keys& keys, const char* name) {
    FILE* f = name ? fopen(name, "rb") : nullptr;
    if (!f) return;
    for (int c; (c = fgetc(f)) != EOF;) keys.read(c);
    keys.read('\n');
    fclose(f);
}

static std::vector<int16_t> input() {
    std::vector<int16_t> all;
    int16_t x[4096];
    for (size_t n; (n = fread(x, 2, 4096, stdin)) > 0;) all.insert(all.end(), x, x + n);
    return all;
}

static std::vector<uint8_t> out;  // dibits
static void silence(const int dibits) { out.insert(out.end(), dibits, 0xFF); }

static int send_m17(const std::string& how) {
    std::vector<uint8_t> bits, payload;
    for (int c; (c = getchar()) != EOF;) bits.push_back(c);
    const auto is = [&](const char* x) { return how.find(x) != std::string::npos; };
    m17::Call c{"@ALL", "AB1CDE/P", 5 << 7 | 1, {}};
    const bool half = is("1600");
    c.type |= half ? 6 : is("data") ? 2 : 4;
    if (is("text"))
        for (const auto& [control, text] : {std::pair{0x71, "Hello from th"}, {0x72, "e test bench,"}, {0x74, " over.       "}}) {
            c.meta.push_back({uint8_t(control)});
            c.meta.back().insert(c.meta.back().end(), text, text + 13);
        }
    if (is("relay")) {
        c.type |= 2 << 5;
        c.meta.push_back(m17::address("W2XYZ"));
        for (const uint8_t x : m17::address("M17-M17 C")) c.meta[0].push_back(x);
    }
    if (is("aes")) c.type |= 2 << 3 | 2 << 5, c.meta.push_back({1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14});
    if (is("late")) c.header = false, c.first = 8;
    if (half) {  // the other half of each frame is something else
        for (size_t at = 0; at + 8 <= bits.size(); at += 8) {
            payload.insert(payload.end(), &bits[at], &bits[at] + 8);
            payload.insert(payload.end(), 8, uint8_t(at * 37));
        }
    } else {
        payload = bits;
    }
    payload.resize((payload.size() + 15) / 16 * 16);
    m17::Transmitter tx{out};
    silence(300);
    if (is("test")) {
        for (int i = 0; i < 25; i++) tx.frame(0xDF55, m17::Bits(368, i & 1));
    } else if (is("packet")) {
        c.type &= ~7;
        c.packet(tx, std::vector<uint8_t>(400, 'x'));
    } else {
        c.end = !is("next");
        c.stream(tx, payload);
        if (is("next")) {
            silence(2400);
            c.end = true, c.from = "K9ZZ", c.to = "#TESTNET";
            c.stream(tx, payload);
        }
    }
    silence(2400);
    fwrite(out.data(), 1, out.size(), stdout);
    return 0;
}

static std::vector<uint8_t> encode_ambe(const std::vector<int16_t>& speech) {
    static dv::AmbeEncoder encoder;
    constexpr size_t kSize = dv::AmbeEncoder::kSamples;
    std::vector<uint8_t> frames;
    // Whole NXDN frames of four
    for (size_t at = 0; at < speech.size() + dv::AmbeEncoder::kDelay * kSize || frames.size() % 36; at += kSize) {
        int16_t x[kSize] = {};
        for (size_t i = 0; i < kSize && at + i < speech.size(); i++) x[i] = speech[at + i];
        uint8_t f[9];
        if (encoder.encode(x, f)) frames.insert(frames.end(), f, f + 9);
    }
    return frames;
}

static int send_nxdn(const std::string& how) {
    const auto speech = encode_ambe(input());
    const auto is = [&](const char* x) { return how.find(x) != std::string::npos; };
    nxdn::Call c{};
    c.from = 1234, c.to = 56789, c.call_type = 1;
    c.wide = is("wide"), c.full_rate = is("efr");
    c.header = !is("late"), c.release = !is("next");
    c.steal = is("steal") ? 20 : -1;
    if (is("des")) c.cipher = 2, c.key = 17;
    if (is("unit")) c.call_type = 4, c.cc = 0x80;
    // Before the first sync: 12 symbols that let the receiver settle.
    static const uint8_t preamble[12] = {1, 1, 1, 3, 1, 3, 1, 1, 3, 3, 3, 1};
    const nxdn::Transmitter tx{out, 9};
    const auto call = [&] {
        silence(300);
        out.insert(out.end(), preamble, preamble + 12);
        c.send(tx, speech);
    };
    call();
    if (is("next")) {
        silence(3600);
        c.from = 4321;
        call();
    }
    silence(1200);
    fwrite(out.data(), 1, out.size(), stdout);
    return 0;
}

// The app's part: gets a message after this time, as it has to draw the screen too.
static constexpr uint32_t kAppDelay = 48 * 25;

template <template <typename> class Voice, typename State>
struct Player {
    dv::KeyStream stream{};
    Keys app{};
    std::vector<std::pair<uint32_t, State>> messages{};
    const dv::KeyStream& keys() const { return stream; }
    void run_app() {
        while (!messages.empty() && samples - messages[0].first >= kAppDelay) {
            if constexpr (std::is_same_v<State, dv::P25State>) app.on_state(messages[0].second, stream);
            messages.erase(messages.begin());
        }
    }
    dv::SpeechOut speech{};
    Voice<Player> voice{*this};
    uint32_t samples{0};
    template <typename Frame>
    void on_frame(const Frame& f) { voice.feed(f, samples / 48); }
    void on_speech(const int16_t* x, const int n) { speech.write(x, n); }
    void on_state(const State& s) {
        messages.emplace_back(samples, s);
        fprintf(stderr, "msg 113 ");  // the messages' kId
        for (size_t i = 0; i < sizeof s; i++) fprintf(stderr, "%02x", reinterpret_cast<const uint8_t*>(&s)[i]);
        fprintf(stderr, "\n");
    }
};

template <typename Player, typename Receiver>
static int play(const char* key_file, const int width = 0) {
    static Player player;
    read_keys(player.app, key_file);
    static Receiver receiver{player};
    if constexpr (requires { receiver.select(Receiver::k6k25); }) receiver.select(static_cast<typename Receiver::Width>(width));
    const auto all = input();
    constexpr bool iq = requires { receiver.feed(0, 0); };
    constexpr size_t buffer = iq ? 64 : 32;
    for (size_t at = 0; at + buffer <= all.size(); at += buffer) {  // the device's buffers
        for (int i = 0; i < 32; i++, player.samples++) {
            if constexpr (iq)
                receiver.feed(all[at + 2 * i], all[at + 2 * i + 1]);
            else
                receiver.feed(all[at + i]);
        }
        player.run_app();
        int16_t x[32];
        player.speech.read(x, 32);
        fwrite(x, 2, 32, stdout);
    }
    return 0;
}

static int make_tsdu(const uint16_t nac) {
    char line[256];
    while (fgets(line, sizeof line, stdin)) {
        std::vector<Tsbk> messages;
        for (char* p = strtok(line, " \n"); p; p = strtok(nullptr, " \n")) {
            Tsbk m;
            for (int i = 0; i < 10; i++) m[i] = std::stoi(std::string(p + 2 * i, 2), nullptr, 16);
            messages.push_back(m);
        }
        const auto d = tsdu(nac, messages);
        fwrite(d.data(), 1, d.size(), stdout);
    }
    return 0;
}

struct System {
    dv::KeyStream stream{};
    const dv::KeyStream& keys() const { return stream; }
    dv::SpeechOut speech{};
    dv::P25Voice<System> voice{*this};
    dv::P25LinearRx<System> receiver{*this};
    dv::P25Trunk<System> trunk{*this};
    std::vector<std::pair<uint32_t, std::vector<int16_t>>> channels;
    const std::vector<int16_t>* tuned{nullptr};
    uint32_t samples{0};

    uint32_t ms() const { return samples / 48; }
    void on_frame(const dv::Frame& f) { voice.feed(f); }
    void on_speech(const int16_t* x, const int n) { speech.write(x, n); }
    void on_state(const dv::P25State& s) {
        const bool playing = s.playing;
        if (trunk.on_state(s)) fprintf(stderr, "%u found %u\n", ms(), trunk.control());
        if (playing != playing_) fprintf(stderr, "%u %s %u %u\n", ms(), playing ? "playing" : "silent", s.to, s.from);
        playing_ = playing;
        if (trunk.skipped() != skipped_) fprintf(stderr, "%u skipped %d %u\n", ms(), trunk.skipped(), trunk.skipped_group());
        skipped_ = trunk.skipped();
    }
    void tune(const uint32_t hz) {
        fprintf(stderr, "%u tune %u %u %u\n", ms(), hz, trunk.mode() == trunk.Following ? trunk.group() : 0, trunk.source());
        tuned = nullptr;
        for (const auto& c : channels)
            if (c.first == hz) tuned = &c.second;
    }
    bool playing_{false};
    int skipped_{0};
};

static int trunk(const int argc, char** argv) {
    static System s;
    size_t length = 0;
    uint32_t skip = 0;
    bool search = false;
    for (int i = 3; i < argc; i++) {
        const std::string a = argv[i];
        const auto at = a.find('=');
        const std::string name = a.substr(0, at), value = at == std::string::npos ? "" : a.substr(at + 1);
        if (name == "hold") s.trunk.hold(atoi(value.c_str()));
        else if (name == "skip") skip = atoi(value.c_str());
        else if (name == "search") search = true;
        else {
            FILE* f = fopen(value.c_str(), "rb");
            if (!f) return 2;
            std::vector<int16_t> x(1 << 24);
            x.resize(fread(x.data(), 2, x.size(), f));
            fclose(f);
            length = std::max(length, x.size() / 2);
            s.channels.emplace_back(strtoul(name.c_str(), nullptr, 10), std::move(x));
        }
    }
    s.trunk.start(strtoul(argv[2], nullptr, 10));
    if (search) s.trunk.search();
    uint32_t random = 1;
    for (; s.samples < length; s.samples++) {
        if (s.samples % 800 == 0) s.trunk.tick(s.ms());
        if (skip && s.ms() == skip) s.trunk.skip(), skip = 0;
        random = random * 1664525 + 1013904223;
        int16_t re = static_cast<int32_t>(random) >> 26, im = static_cast<int32_t>(random << 9) >> 26;
        if (s.tuned && s.samples < s.tuned->size() / 2) re += (*s.tuned)[2 * s.samples], im += (*s.tuned)[2 * s.samples + 1];
        s.receiver.feed(re, im);
        if (s.samples % 32 == 31) {
            int16_t x[32];
            s.speech.read(x, 32);
            fwrite(x, 2, 32, stdout);
        }
    }
    fprintf(stderr, "end nac %x system %x control %d\n", s.trunk.nac(), s.trunk.system(), s.trunk.heard_control());
    return 0;
}

static int ambe(const std::string& what) {
    using Frame = dv::AmbeFrame;
    static dv::AmbeDecoder decoder;
    constexpr size_t kSamples = dv::AmbeDecoder::kSamples;
    int16_t x[kSamples];
    uint8_t f[9], bits[Frame::kBits];
    if (what == "encode") {
        const auto frames = encode_ambe(input());
        fwrite(frames.data(), 1, frames.size(), stdout);
        return 0;
    }
    if (what == "pack") {
        while (fread(bits, 1, Frame::kBits, stdin) == Frame::kBits) Frame::pack(bits, f), fwrite(f, 1, 9, stdout);
        return 0;
    }
    while (fread(f, 1, 9, stdin) == 9) {
        if (what == "unpack") {
            Frame::unpack(f, bits);
            fwrite(bits, 1, Frame::kBits, stdout);
        } else {
            fprintf(stderr, "%d\n", Frame::unpack(f, bits).total);
            decoder.decode(f, nullptr, x);
            fwrite(x, 2, kSamples, stdout);
        }
    }
    return 0;
}

// The standard prints one burst with all its parity: figure D.1, the idle message.
static bool is_idle_as_printed() {
    static const char* const kFigure[13] = {
        "000111111110100", "100000111101101", "111110001011101", "110011001000101", "000100101000111",
        "111011010001101", "111100111110010", "001101100011101", "010100100010101", "010011100100011",
        "101100111101100", "001000010000100", "010010101110110"};
    const dmr::Info idle = {0xFF, 0x83, 0xDF, 0x17, 0x32, 0x09, 0x4E, 0xD1, 0xE7, 0xCD, 0x8A, 0x91};
    const auto b = dmr::data_burst(idle, 1, 9, dmr::kBaseData);
    for (int i = 0; i < 195; i++) {
        const int at = (i + 1) * 181 % 196, bit = at < 98 ? at : at + 68;
        if ((b[bit >> 3] >> (7 - bit % 8) & 1) != kFigure[i / 15][i % 15] - '0') return false;
    }
    uint8_t info[12];
    return dv::DmrAir<Pc>::payload(b.data(), info) && !memcmp(info, idle.data(), 12);
}

static int dmr_bursts(const double percent) {
    if (!is_idle_as_printed()) return 1;
    using Air = dv::DmrAir<Pc>;
    using Sync = Air::Sync;
    static const std::pair<uint64_t, Sync> kSyncs[] = {
        {dmr::kBaseVoice, Air::BaseVoice}, {dmr::kBaseData, Air::BaseData}, {dmr::kMobileVoice, Air::MobileVoice}, {dmr::kMobileData, Air::MobileData},
        {dmr::kSlot1Voice, Air::Slot1Voice}, {dmr::kSlot1Data, Air::Slot1Data}, {dmr::kSlot2Voice, Air::Slot2Voice}, {dmr::kSlot2Data, Air::Slot2Data}};
    std::mt19937 random{1};
    std::bernoulli_distribution wrong{percent / 100};
    const auto any = [&](const uint32_t below) { return random() % below; };
    const auto damage = [&](auto bytes) {
        for (auto& b : bytes)
            for (int i = 0; i < 8; i++) b ^= wrong(random) << i;
        return bytes;
    };
    enum { Sync_, Slot, Type, Header, End, Block, Signalling, Link, Count };
    static const char* const kNames[Count] = {"sync", "slot", "type", "header", "end", "block", "signalling", "link"};
    int right[Count]{}, bad[Count]{};
    const auto count = [&](const int field, const bool accepted, const bool same) { (same ? right : bad)[field] += accepted; };
    constexpr int kRounds = 5000;
    for (int n = 0; n < kRounds; n++) {
        const int cc = any(16), type = any(16), slot = any(2);
        const bool group = any(2);
        const uint32_t to = any(1 << 24), from = any(1 << 24);
        const auto& [word, sync] = kSyncs[any(8)];
        const auto lc = dmr::link_control(group ? dmr::kGroup : dmr::kUnit, any(256), to, from);
        const auto is_lc = [&](const uint8_t* x) {
            const auto a = Air::addresses(x);
            return !memcmp(x, lc.data(), 9) && a.valid && a.group == group && a.options == lc[2] && a.to == to && a.from == from;
        };
        uint8_t info[12];
        for (const auto& [field, mask] : {std::pair{Header, Air::VoiceHeaderMask}, {End, Air::TerminatorMask}}) {
            const auto b = damage(dmr::data_burst(dmr::with_parity(lc, mask), cc, type, word));
            const Sync got = Air::sync(b.data(), 4);
            count(Sync_, got != Air::NoSync, got == sync);
            const int t = Air::slot_type(b.data());
            count(Type, t >= 0, t == (cc << 4 | type));
            const bool good = Air::payload(b.data(), info) && Air::check_lc(info, mask);
            count(field, good, is_lc(info));
            if (Air::check_lc(info, mask) && Air::check_lc(info, mask == Air::TerminatorMask ? Air::VoiceHeaderMask : Air::TerminatorMask)) return 1;
        }
        std::array<uint8_t, 10> block;
        for (auto& x : block) x = any(256);
        const auto b = damage(dmr::data_burst(dmr::with_crc(block, Air::CsbkMask), cc, type, word));
        const bool whole = Air::payload(b.data(), info) && Air::check_crc(info, Air::CsbkMask);
        count(Block, whole, !memcmp(info, block.data(), 10));
        const int next = Air::slot(damage(dmr::cach(slot)).data());
        count(Slot, next >= 0, next == slot);

        Air::Pieces pieces;
        uint8_t speech[27], frames[3][9], got[9];
        for (auto& x : speech) x = any(256);
        bool complete = false;
        for (int i = 0; i < 4; i++) {
            const int fragment = i == 0 ? Air::First : i == 3 ? Air::Last : Air::Middle;
            const bool privacy = any(2);
            const auto sent = dmr::voice_burst(speech, dmr::signalling(cc, privacy, fragment, dmr::pieces(lc)[i]));
            Air::voice_frames(sent.data(), frames);
            if (memcmp(frames, speech, 27)) return 1;
            const auto v = damage(sent);
            Air::Emb e{};
            const bool good = Air::emb(v.data(), e);
            count(Signalling, good, e.colour_code == cc && e.privacy == privacy && e.fragment == fragment);
            complete = pieces.add(fragment, Air::embedded(v.data()), got);
        }
        count(Link, complete, is_lc(got));
    }
    static const int kTimes[Count] = {2, 1, 2, 1, 1, 1, 4, 1};
    for (int i = 0; i < Count; i++) printf("%s %.1f %.1f\n", kNames[i], right[i] * 1000. / kRounds / kTimes[i], bad[i] * 1000. / kRounds / kTimes[i]);
    return 0;
}

int main(int argc, char** argv) {
    const std::string mode = argc > 1 ? argv[1] : "", what = argc > 2 ? argv[2] : "";
    using P25 = Player<dv::P25Voice, dv::P25State>;
    using M17 = Player<dv::M17Voice, dv::M17State>;
    using Nxdn = Player<dv::NxdnVoice, dv::NxdnState>;
    const char* const key_file = argc > 3 ? argv[3] : nullptr;
    if (mode == "play" && what == "p25") return play<P25, dv::P25LinearRx<P25>>(key_file);
    if (mode == "play" && what == "m17") return play<M17, dv::M17Rx<M17>>(nullptr);
    if (mode == "play" && what == "nxdn") return play<Nxdn, dv::NxdnRx<Nxdn>>(nullptr, argc > 3 ? atoi(argv[3]) : 0);
    if (mode == "nxdn") return send_nxdn(what);
    if (mode == "m17" && argc == 3) return send_m17(what);
    if (mode == "tsdu") return make_tsdu(strtoul(what.c_str(), nullptr, 16));
    if (mode == "trunk" && argc >= 3) return trunk(argc, argv);
    if (mode == "ambe") return ambe(what);
    if (mode == "dmr" && argc == 3) return dmr_bursts(atof(argv[2]));
    if (mode == "imbe") {
        static dv::ImbeDecoder decoder;
        uint8_t f[18], bits[88];
        while (fread(f, 1, 18, stdin) == 18) {
            int16_t x[160];
            const auto errors = dv::imbe_channel(f, bits);
            decoder.decode(bits, errors, x);
            fwrite(x, 2, 160, stdout);
        }
        return 0;
    }
    if (mode == "codec2") {
        static codec2_decoder decoder;
        codec2_dec_init(&decoder);
        uint8_t in[8];
        while (fread(in, 1, 8, stdin) == 8) {
            int16_t x[320];
            if (what == "3200") codec2_dec_3200(&decoder, in, x);
            else codec2_dec_1600(&decoder, in, x);
            fwrite(x, 2, what == "3200" ? 160 : 320, stdout);
        }
        return 0;
    }
    if (mode == "keys" && argc == 3) {
        Keys keys;
        read_keys(keys, argv[2]);
        printf("%d %d\n", keys.count(), keys.wrong_line());
        return 0;
    }
    fprintf(stderr, "see the top of voice_cli.cpp\n");
    return 2;
}
