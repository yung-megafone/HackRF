/*
 * Timing of the hold-to-power-off patch, on the firmware's own debounce code.
 * One tick is 1 ms on the device.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "hw/debounce.hpp"

#include <cstdio>
#include <cstdlib>

#define CHECK(x) \
    do { if (!(x)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

static HoldTimer<5000> hold;

/* Feeds n ticks; returns how many times the timer fired. */
static int feed(bool pressed, int n) {
    int fired = 0;
    while (n--) fired += hold.feed(pressed);
    return fired;
}

int main() {
    // Just short of 5 s does nothing, and two of them do not add up.
    CHECK(feed(true, 4999) == 0 && !hold.reached());
    CHECK(feed(false, 1) == 0);
    CHECK(feed(true, 4999) == 0 && !hold.reached());

    // It fires once at 5 s and stays reached, far beyond any 16-bit wrap.
    CHECK(feed(true, 1) == 1 && hold.reached());
    CHECK(feed(true, 200000) == 0 && hold.reached());
    CHECK(feed(false, 1) == 0 && !hold.reached());

    // Double and repeated taps never fire.
    for (int i = 0; i < 1000; ++i) CHECK(feed(true, 80) == 0 && feed(false, 80) == 0);
    CHECK(!hold.reached());

    std::puts("hold_timer: ok");
}
