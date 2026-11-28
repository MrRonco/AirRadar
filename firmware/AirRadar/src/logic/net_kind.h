// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// net_kind.h — the six kinds of network task, for logic/net_reap and
// logic/net_cap (rule 45).
//
// The order is core/stall.h's busy-bit order (BUSY_FEEDER = 1 << NK_FEEDER,
// ...), which net/net_tasks.cpp asserts, so a mask of kinds and a mask of
// busy bits are the same number.
#pragma once
#include <stdint.h>

enum NetKind : uint8_t { NK_FEEDER = 0, NK_ROUTE, NK_WX, NK_ISS, NK_LOGO, NK_MAP, NK_COUNT };

// Every kind but the feeder is optional: the cap may defer it.
static const uint8_t kNetOptionalMask = (uint8_t)(((1u << NK_COUNT) - 1u) & ~(1u << NK_FEEDER));

// The FreeRTOS task name of each kind ("feeder", "route", "wx", "iss", "logo",
// "mapfetch"): the names the heap trap prints and the HIL items count.
// "?" for anything out of range.
const char* netKindName(NetKind k);
