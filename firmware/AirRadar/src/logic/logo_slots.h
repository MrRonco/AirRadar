// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// logo_slots.h — the logo RAM cache's slot table and its launch decision,
// as plain data (net/logos.cpp keeps the pixels; this keeps who owns them).
//
// Since v7.3.0 the RAM slots are the only logo tier (rule 22), so a slot
// thrown away is a logo gone until the network gives it back. Review
// SEC-M1: the launch path evicted the LRU slot -- key overwritten, state
// PENDING -- and only THEN asked whether the TLS gate was open. With the
// gate shut and all slots full, every new airline cost a good logo and
// fetched nothing, and all of them could go in about 12 minutes. Now every
// check that can refuse a launch runs first, and a slot changes hands only
// once the fetch task exists (logoLaunch()).
//
// Loop context only, like the rest of net/logos.cpp's state.
#pragma once
#include <stdint.h>
#include "backoff.h"

enum LogoState : uint8_t { LOGO_UNKNOWN = 0, LOGO_PENDING, LOGO_OK, LOGO_MISS };

struct LogoEntry {
  char      key[4];     // ICAO prefix, "" = free
  LogoState state;
  uint32_t  lastUse;    // millis() of the last touch: LRU order
  Backoff   bad;        // armed by bodies that are not a usable logo
};

void logoEntriesInit(LogoEntry* e, int n);
int  logoFind(const LogoEntry* e, int n, const char* key);   // -1 if absent

// How long ago a slot was used, wrap-safe (review SEC-L3: comparing raw
// millis() inverted the LRU order at the 49.7-day wrap). A signed difference:
// a stamp a little AHEAD of now (millis() taken later in the same pass) is
// age 0, and a slot untouched for more than ~24.8 days also reads as 0 --
// it may outlive a fresher one once, never break anything.
uint32_t logoAge(uint32_t nowMs, uint32_t lastUseMs);

// The slot a fetch for `key` would use: the key's own (an UNKNOWN retry
// never takes two slots), else a free one, else the oldest by logoAge.
// Touches nothing.
int logoSlotFor(const LogoEntry* e, int n, const char* key, uint32_t nowMs);

// The side effects a launch needs, in the order logoLaunch() asks for them.
class LogoLaunchPort {
 public:
  virtual ~LogoLaunchPort() {}
  virtual bool gateOpen() = 0;              // tlsGateOpen(), loop context (rule 11)
  virtual bool pixReady(int slot) = 0;      // the slot's pixel buffer exists or was made
  virtual bool spawn(int slot) = 0;         // the fetch task was created for it
};

enum LogoLaunch : uint8_t {
  LOGOL_GATE_SHUT,      // nothing touched; back right off
  LOGOL_NO_PIX,         // nothing touched; no buffer for the slot
  LOGOL_SPAWN_FAILED,   // nothing touched; heap too fragmented for a task
  LOGOL_STARTED,        // *outSlot now holds `key`, PENDING, touched at nowMs
};

// One launch for `key`. Every refusal leaves every entry exactly as it was;
// only a created task claims the slot (and a new airline in it gets a fresh
// backoff of badMs..badCapMs). *outSlot is the slot used, or -1.
LogoLaunch logoLaunch(LogoEntry* e, int n, const char* key, uint32_t nowMs,
                      LogoLaunchPort& port, uint32_t badMs, uint32_t badCapMs,
                      int* outSlot);

// How long before another lookup may start after this outcome (review
// SEC-L1: a failed spawn had no cooldown, so the selected aircraft's tick
// retried it at UI rate). 0 = no cooldown.
uint32_t logoLaunchRetryMs(LogoLaunch r, uint32_t gateShutMs, uint32_t spawnFailMs);
