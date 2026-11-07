// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// fscache.cpp — see fscache.h and logic/fs_plan.h.
#include <Arduino.h>
#include <FFat.h>
#include <esp_partition.h>
#include "fscache.h"
#include "../logic/fs_plan.h"
#include "../logic/flash_gate.h"
#include "../config.h"

// Bytes inspected at each end. The head is where the FAT boot sector sits on
// a fresh volume; the tail holds wear levelling's state and config sectors.
// 16 KB of reads, once per boot -- reads, not writes (rule 22 is about writes).
static const size_t kProbeBytes = 4096;
static const int    kTailSectors = 3;

static bool    s_decided = false;
static bool    s_ok = false;
static FsState s_state = FS_STATE_UNDECIDED;   // fsCacheState()

static bool rangeErased(const esp_partition_t* p, size_t offset, size_t len, uint8_t* buf) {
  for (size_t done = 0; done < len; done += kProbeBytes) {
    if (esp_partition_read(p, offset + done, buf, kProbeBytes) != ESP_OK) return false;
    if (!fsBytesErased(buf, kProbeBytes)) return false;
  }
  return true;
}

bool fsCacheMount() {
  if (s_decided) return s_ok;
  s_decided = true;
  const esp_partition_t* p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                                      ESP_PARTITION_SUBTYPE_DATA_FAT,
                                                      FFAT_PARTITION_LABEL);
  bool head = false, tail = false;
  if (p && p->size >= kProbeBytes * (kTailSectors + 1)) {
    uint8_t* buf = (uint8_t*)malloc(kProbeBytes);
    if (buf) {
      head = rangeErased(p, 0, kProbeBytes, buf);
      tail = rangeErased(p, p->size - kProbeBytes * kTailSectors,
                         kProbeBytes * kTailSectors, buf);
      free(buf);
    }
  }
  const FsPlan plan = fsMountPlan(p != nullptr, head, tail);
  switch (plan) {
    case FS_PLAN_NONE:
      Serial.println("[fs] no FAT partition - caches off");
      s_ok = false;
      break;
    case FS_PLAN_FORMAT:
      Serial.println("[fs] erased partition - formatting the cache (first boot)");
      s_ok = FFat.begin(true);
      break;
    case FS_PLAN_MOUNT:
      s_ok = FFat.begin(false);
      // NOT formatted: the mount result cannot tell a damaged filesystem from
      // a transient fault, and formatting wipes every cache. Erase the
      // partition with a flash tool to start over.
      if (!s_ok) Serial.println("[fs] cache mount failed - caches off this boot, nothing wiped");
      break;
  }
  s_state = fsStateAfter(plan, s_ok);
  return s_ok;
}

const char* fsCacheState() { return fsStateName(s_state); }
bool fsCacheOk() { return fsStateUsable(s_state); }

static FlashGate s_gate = {0, false};
void fsFlashNote(uint32_t nowMs) { flashGateNote(s_gate, nowMs); }
bool fsFlashQuiet(uint32_t nowMs) { return flashGateQuiet(s_gate, nowMs, AR_FS_WRITE_GUARD_MS); }
FlashWriteStep fsFlashWriteStep(bool opened, uint32_t nowMs) {
  return flashGateWriteStep(s_gate, opened, nowMs, AR_FS_WRITE_GUARD_MS);
}
