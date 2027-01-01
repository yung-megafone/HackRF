/*
 * Runs the receivers, the matching and the tracker of WTF on a PC.
 *   wtf_cli wifi|bluetooth <channel>   int8 I/Q on stdin, one line per frame and one per match
 *   wtf_cli match                      lines "wifi|bluetooth <channel> <hex>" on stdin
 *   wtf_cli beep <Hz> <ms> <us>       24 kHz samples
 *   wtf_cli scan <radios> <profile> <n>
 *   wtf_cli track <radios> <profile>   lines "<ms> <channel> <mac> <dB> <level> [name]", or "<ms>" alone
 * Copyright (C) 2027 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "flock_beep.hpp"
#include "flock_match.hpp"
#include "flock_rx.hpp"
#include "flock_tracker.hpp"

using namespace flock;

static std::string mac_text(const uint8_t* m) {
    char s[18];
    snprintf(s, sizeof(s), "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
    return s;
}
static void print_hit(const Hit& h) {
    printf("hit %d %d %s %d %s\n", h.level, h.reason, mac_text(h.mac).c_str(), h.channel, h.name);
}
static void print_frame(const char* kind, const uint8_t* p, int n, int db) {
    printf("%s %d ", kind, db);
    for (int k = 0; k < n; ++k) printf("%02x", p[k]);
    puts("");
}

struct Sink {
    uint8_t channel;
    void on_wifi(const uint8_t* p, int n, int8_t db) {
        print_frame("wifi", p, n, db);
        Hit h;
        if (match_wifi(p, n, channel, h)) print_hit(h);
    }
    void on_bluetooth(const uint8_t* p, int n, int8_t db) {
        print_frame("bluetooth", p, n, db);
        Hit h;
        if (match_bluetooth(p, n, channel, h)) print_hit(h);
    }
};

struct App {
    void on_first(const Device& d) { printf("first %s %d\n", mac_text(d.hit.mac).c_str(), d.first_db); }
    void on_end(const Device& d) {
        printf("end %s %d %d %d %u %u\n", mac_text(d.hit.mac).c_str(), d.first_db, d.peak_db, d.last_db, d.count, d.last_ms - d.first_ms);
    }
};

int main(int argc, char** argv) {
    const std::string what = argc > 1 ? argv[1] : "";
    if (what == "wifi" || what == "bluetooth") {
        Sink sink{static_cast<uint8_t>(atoi(argv[2]))};
        const auto wifi = std::make_unique<WifiRx<Sink>>(sink);
        const auto bluetooth = std::make_unique<BluetoothRx<Sink>>(sink);
        wifi->reset();
        bluetooth->reset(sink.channel);
        std::vector<Iq> block(2048);
        while (fread(block.data(), sizeof(Iq), block.size(), stdin) == block.size()) {
            if (what == "wifi")
                wifi->execute(block.data(), block.size());
            else
                bluetooth->execute(block.data(), block.size());
        }
    } else if (what == "match") {
        for (std::string line; std::getline(std::cin, line);) {
            std::istringstream in{line};
            std::string kind, hex;
            int channel;
            in >> kind >> channel >> hex;
            std::vector<uint8_t> p;
            for (size_t k = 0; k + 1 < hex.size(); k += 2) p.push_back(std::stoi(hex.substr(k, 2), nullptr, 16));
            Hit h;
            if (kind == "wifi" ? match_wifi(p.data(), p.size(), channel, h) : match_bluetooth(p.data(), p.size(), channel, h))
                print_hit(h);
            else
                puts("-");
        }
    } else if (what == "scan" || what == "track") {
        App app;
        Tracker<App> t{app};
        t.configure(atoi(argv[2]), atoi(argv[3]), 0);
        if (what == "scan") {
            for (uint32_t ms = 0, n = atoi(argv[4]); ms < n; ++ms) {
                t.tick(ms);
                printf("%d\n", t.channel());
            }
            return 0;
        }
        uint32_t now = 0;
        for (std::string line; std::getline(std::cin, line);) {
            std::istringstream in{line};
            uint32_t ms;
            int channel, db, lvl;
            std::string mac, name;
            in >> ms;
            for (; now < ms; ++now) t.tick(now), t.close_old(now);
            if (in >> channel >> mac >> db >> lvl) {
                Hit h{};
                h.channel = channel;
                h.db = db;
                h.level = static_cast<Level>(lvl);
                in >> name;
                snprintf(h.name, sizeof(h.name), "%s", name.c_str());
                for (int k = 0; k < 6; ++k) h.mac[k] = std::stoi(mac.substr(3 * k, 2), nullptr, 16);
                t.on_hit(h, 0, now);
            }
            const Device* d = t.current();
            printf("%u %d %d %s %d %d\n", now, t.channel(), t.locked(), d ? mac_text(d->hit.mac).c_str() : "-", d ? d->smooth_db : 0, d ? d->trend : 0);
        }
        for (int k = 0; const Device* d = t.recent(k); ++k) printf("recent %s %s\n", mac_text(d->hit.mac).c_str(), d->hit.name);
        t.close_all();
    } else if (what == "beep") {
        struct Frame {
            int16_t left, right;
        } ring[Beeper::kFrames]{};
        Beeper beeper;
        const int tick_us = atoi(argv[4]);
        for (int64_t k = 0, next_us = 0, started = 0; k < 24000 * 6 / 10; ++k) {
            for (; next_us <= k * 1000000 / 24000; next_us += tick_us) {
                const uint32_t ms = next_us / 1000;
                if (ms >= 100 + 300 * started && started < 2) beeper.start(atoi(argv[2]), atoi(argv[3]), ms), ++started;
                beeper.update(ring, ms);
            }
            printf("%d\n", ring[k % Beeper::kFrames].left);
        }
    } else {
        return 2;
    }
    return 0;
}
