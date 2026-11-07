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

FsState fsStateAfter(FsPlan plan, bool mounted) {
  switch (plan) {
    case FS_PLAN_NONE:   return FS_STATE_NO_PARTITION;
    case FS_PLAN_FORMAT: return mounted ? FS_STATE_FORMATTED : FS_STATE_FORMAT_FAILED;
    case FS_PLAN_MOUNT:  return mounted ? FS_STATE_OK : FS_STATE_UNMOUNTABLE;
  }
  return FS_STATE_UNDECIDED;
}

const char* fsStateName(FsState s) {
  switch (s) {
    case FS_STATE_UNDECIDED:     return "undecided";
    case FS_STATE_OK:            return "ok";
    case FS_STATE_FORMATTED:     return "formatted";
    case FS_STATE_NO_PARTITION:  return "no_partition";
    case FS_STATE_UNMOUNTABLE:   return "unmountable";
    case FS_STATE_FORMAT_FAILED: return "format_failed";
  }
  return "?";
}

bool fsStateUsable(FsState s) { return s == FS_STATE_OK || s == FS_STATE_FORMATTED; }
