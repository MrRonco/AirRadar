// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// map_refresh.h — the one map entry point that needs no LVGL.
//
// net/maptiles.h includes <lvgl.h>, and every translation unit that does adds
// one more copy of lvgl's lv_obj_style.h:94 warning to a build whose warning
// count is a baseline. svc/net_services needs only this call, so it lives
// here, and maptiles.h includes this header rather than declaring it again:
// one declaration, nothing to drift.
#pragma once

void mapRequestRefresh();              // call on boot / range / location change
