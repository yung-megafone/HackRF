/* Low-pass for a 6.25 kHz channel at 48 kHz, 1.16 fixed point: made by tests/make_taps.py */
#ifndef __NXDN_CHANNEL_TAPS_H__
#define __NXDN_CHANNEL_TAPS_H__

#include <array>
#include <cstdint>

constexpr std::array<int16_t, 64> taps_nxdn_6k25_channel{{
    22, 11, -15, -53, -99, -140, -164, -154, -101, 0, 140, 298,
    443, 535, 536, 417, 169, -193, -623, -1049, -1378, -1511, -1361, -864,
    0, 1202, 2659, 4243, 5797, 7153, 8157, 8690, 8690, 8157, 7153, 5797,
    4243, 2659, 1202, 0, -864, -1361, -1511, -1378, -1049, -623, -193, 169,
    417, 536, 535, 443, 298, 140, 0, -101, -154, -164, -140, -99,
    -53, -15, 11, 22}};

#endif
