// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// fs_plan.cpp — see fs_plan.h.
#include "fs_plan.h"

bool fsBytesErased(const uint8_t* buf, size_t n) {
  if (!buf || n == 0) return false;
  for (size_t i = 0; i < n; i++)
    if (buf[i] != 0xFF) return false;
  return true;
}

FsPlan fsMountPlan(bool partitionFound, bool headBlank, bool tailBlank) {
  if (!partitionFound) return FS_PLAN_NONE;
  return (headBlank && tailBlank) ? FS_PLAN_FORMAT : FS_PLAN_MOUNT;
}
