/*
 * Include after the standard headers in every source file of the app.
 * The linker sorts code into apps by namespace. What the compiler names itself falls through
 * into the main firmware, which would then need a reflash for this app. This avoids those.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __APP_REGION_H__
#define __APP_REGION_H__

#include <stdint.h>

// Tables made out of switch statements (CSWTCH).
#pragma GCC optimize("no-tree-switch-conversion")

// Library functions that the main firmware lacks, or that would be linked in another order.
namespace ui::external_app::p25_p2_keyed {
static inline int popcount_u32(uint32_t v) {
    v -= v >> 1 & 0x55555555;
    v = (v & 0x33333333) + (v >> 2 & 0x33333333);
    return ((v + (v >> 4)) & 0x0F0F0F0F) * 0x01010101 >> 24;
}
static inline int popcount_u64(const uint64_t v) {
    return popcount_u32(static_cast<uint32_t>(v)) + popcount_u32(static_cast<uint32_t>(v >> 32));
}
}  // namespace ui::external_app::p25_p2_keyed
#define __builtin_popcount popcount_u32
#define __builtin_popcountll popcount_u64

#endif
