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

#endif
