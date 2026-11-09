// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// req_deadline.cpp — see req_deadline.h. RED STUB: the v7.3.0 behaviour (no
// header deadline, no byte cap).
#include "req_deadline.h"

void reqDeadlineInit(ReqDeadline& d) { d = ReqDeadline{0, 0, 0, 0, false, false}; }
void reqDeadlineArm(ReqDeadline& d, uint32_t, uint32_t, uint32_t) { reqDeadlineInit(d); }
void reqDeadlineDisarm(ReqDeadline& d) { reqDeadlineInit(d); }
bool reqDeadlineCheck(ReqDeadline&, uint32_t) { return false; }
size_t reqDeadlineAllow(const ReqDeadline&, size_t want) { return want; }
void reqDeadlineCount(ReqDeadline&, size_t) {}
