/*
 * WTF: what a received Wi-Fi or Bluetooth LE frame says about its sender.
 * The signatures are facts published by What-The-Flock (WhatIsInCreedmoor, spuder), Flock You and NitekryDPaul; the code is new.
 * No firmware headers, so that the PC tests run it too.
 * Copyright (C) 2027 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __FLOCK_MATCH_H__
#define __FLOCK_MATCH_H__

#include <stdint.h>
#include <string.h>

namespace flock {

enum Level : uint8_t { Nothing, Lab, Possible, Likely };
enum Reason : uint8_t { None, LabBeacon, NetworkName, DeviceName, SerialAndMaker, SerialNumber, Maker, WifiPrefix, BatteryPrefix };

// What the radio image tells the app about a frame that matched.
struct Hit {
    uint8_t mac[6]{};
    uint8_t channel{0};  // Wi-Fi 1 to 14, Bluetooth 37 to 39
    int8_t db{0};        // below full scale
    Level level{Nothing};
    Reason reason{None};
    char name[33]{};
    bool bluetooth() const { return channel >= 37; }
};

// Shared with the radio image, at the start of shared_memory.bb_data.
struct Link {
    volatile uint32_t frames;  // received intact, matching or not
    volatile uint8_t channel;  // to receive; 0: none, while the app retunes
};

static constexpr char kLabName[] = "WTF-LAB-01";

struct Prefix {
    uint8_t mac[3];
};
static constexpr Prefix kWifiPrefixes[] = {
    {{0x70, 0xC9, 0x4E}}, {{0x3C, 0x91, 0x80}}, {{0xD8, 0xF3, 0xBC}}, {{0x80, 0x30, 0x49}}, {{0x14, 0x5A, 0xFC}},
    {{0x74, 0x4C, 0xA1}}, {{0x08, 0x3A, 0x88}}, {{0x9C, 0x2F, 0x9D}}, {{0x94, 0x08, 0x53}}, {{0xE4, 0xAA, 0xEA}}};
static constexpr Prefix kBatteryPrefixes[] = {
    {{0x58, 0x8E, 0x81}}, {{0xCC, 0xCC, 0xCC}}, {{0xEC, 0x1B, 0xBD}}, {{0x90, 0x35, 0xEA}}, {{0x04, 0x0D, 0x84}},
    {{0xF0, 0x82, 0xC0}}, {{0x1C, 0x34, 0xF1}}, {{0x38, 0x5B, 0x44}}, {{0x94, 0x34, 0x69}}, {{0xB4, 0xE3, 0xF9}}};
static constexpr uint16_t kMaker = 0x09C8;  // XUNTONG

inline char lower(const char c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

// word in lower case
inline bool contains(const char* text, const char* word) {
    for (; *text; ++text) {
        int i = 0;
        while (word[i] && lower(text[i]) == word[i]) ++i;
        if (!word[i]) return true;
    }
    return false;
}

inline bool known_name(const char* name) {
    return contains(name, "flock") || contains(name, "fs ext battery") || contains(name, "penguin") || contains(name, "pigvision");
}

inline bool serial_number(const char* name) {
    int n = 0;
    for (; name[n]; ++n)
        if (name[n] < '0' || name[n] > '9') return false;
    return n == 10;
}

inline void copy_name(char (&to)[33], const uint8_t* from, int length) {
    if (length > 32) length = 32;
    bool any = false;
    for (int i = 0; i < length; ++i) {
        any |= from[i] != 0;
        to[i] = from[i] >= 32 && from[i] < 127 ? static_cast<char>(from[i]) : '?';
    }
    to[any ? length : 0] = 0;  // hidden networks may send zeros
}

inline void judge_prefix(Hit& hit) {
    for (const auto& p : kWifiPrefixes)
        if (!memcmp(p.mac, hit.mac, 3)) hit.level = Possible, hit.reason = WifiPrefix;
    for (const auto& p : kBatteryPrefixes)
        if (!memcmp(p.mac, hit.mac, 3)) hit.level = Possible, hit.reason = BatteryPrefix;
}

// An 802.11 frame with a correct checksum, without it; channel is the one tuned to.
// length may be less than the frame had: then the end is missing.
inline bool match_wifi(const uint8_t* frame, const int length, const uint8_t channel, Hit& hit) {
    if (length < 24) return false;
    const int type = frame[0] >> 2 & 3, subtype = frame[0] >> 4;
    if (type != 0 && type != 2) return false;
    hit = {};
    hit.channel = channel;
    memcpy(hit.mac, frame + 10, 6);  // who sent it
    // Probe request; probe response and beacon start with 12 bytes of fixed fields.
    const int tags = type ? 0 : subtype == 4 ? 24 : subtype == 5 || subtype == 8 ? 36 : 0;
    for (int at = tags; tags && at + 2 <= length && at + 2 + frame[at + 1] <= length; at += 2 + frame[at + 1]) {
        const uint8_t* body = frame + at + 2;
        if (frame[at] == 0 && !hit.name[0]) copy_name(hit.name, body, frame[at + 1]);
        if (frame[at] == 3 && frame[at + 1] == 1 && body[0] >= 1 && body[0] <= 14) hit.channel = body[0];
    }
    const bool lab = !strcmp(hit.name, kLabName);
    // A phone that looks for the lab network is not the lab beacon.
    if (lab && subtype == 4) return false;
    if (lab)
        hit.level = Lab, hit.reason = LabBeacon;
    else if (known_name(hit.name))
        hit.level = Likely, hit.reason = NetworkName;
    else
        judge_prefix(hit);
    return hit.level != Nothing;
}

// A Bluetooth LE advertising packet with a correct checksum, without it: header, address, data.
inline bool match_bluetooth(const uint8_t* packet, const int length, const uint8_t channel, Hit& hit) {
    const int type = packet[0] & 15;
    // Advertisements and scan responses. In the others the first address is not the advertiser's.
    if (length < 8 || !(type == 0 || type == 1 || type == 2 || type == 4 || type == 6)) return false;
    hit = {};
    hit.channel = channel;
    for (int i = 0; i < 6; ++i) hit.mac[i] = packet[7 - i];
    bool maker = false;
    for (int at = 8; type != 1 && at + 1 < length && packet[at] && at + 1 + packet[at] <= length; at += 1 + packet[at]) {
        const uint8_t *body = packet + at + 2, kind = packet[at + 1], size = packet[at] - 1;
        if (kind == 8 || kind == 9) copy_name(hit.name, body, size);
        if (kind == 0xFF && size >= 2) maker |= (body[0] | body[1] << 8) == kMaker;
    }
    if (known_name(hit.name))
        hit.level = Likely, hit.reason = DeviceName;
    else if (maker && serial_number(hit.name))
        hit.level = Likely, hit.reason = SerialAndMaker;
    else if (serial_number(hit.name))
        hit.level = Possible, hit.reason = SerialNumber;
    else if (maker)
        hit.level = Possible, hit.reason = Maker;
    else if (!(packet[0] & 0x40))  // the start of a random address belongs to nobody
        judge_prefix(hit);
    return hit.level != Nothing;
}

}  // namespace flock

#endif
