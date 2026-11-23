// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// net_kind.cpp — see net_kind.h.
#include "net_kind.h"

const char* netKindName(NetKind k) {
  switch (k) {
    case NK_FEEDER: return "feeder";
    case NK_ROUTE:  return "route";
    case NK_WX:     return "wx";
    case NK_ISS:    return "iss";
    case NK_LOGO:   return "logo";
    case NK_MAP:    return "mapfetch";
    case NK_COUNT:  break;
  }
  return "?";
}
