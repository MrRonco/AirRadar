// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// route_table.cpp — see route_table.h.
#include "route_table.h"
#include "text_valid.h"
#include <string.h>

static void copyField(char* dst, size_t cap, const char* src) {
  size_t i = 0;
  for (; src && src[i] && i + 1 < cap; i++) dst[i] = src[i];
  dst[i] = '\0';
}

void routeTableInit(RouteTable& t, RouteRec* storage, int cap) {
  t.recs = storage;
  t.cap = storage && cap > 0 ? cap : 0;
  t.n = 0;
}

static bool isAlnum(char c) {
  return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

void routeKeyFromCallsign(const char* cs, char out[sizeof(RouteRec::cs)]) {
  size_t n = 0;
  for (; cs && *cs && n + 1 < sizeof(RouteRec::cs); cs++) {
    if (!isAlnum(*cs)) continue;
    out[n++] = (*cs >= 'a' && *cs <= 'z') ? (char)(*cs - 'a' + 'A') : *cs;
  }
  out[n] = '\0';
}

int routeFind(const RouteTable& t, const char* key) {
  if (!key || !key[0]) return -1;
  for (int i = 0; i < t.n; i++)
    if (!strcmp(t.recs[i].cs, key)) return i;
  return -1;
}

static bool sameRecord(const RouteRec& r, const char* org, const char* dst, const char* air) {
  RouteRec want;
  memset(&want, 0, sizeof(want));
  copyField(want.org, sizeof(want.org), org);
  copyField(want.dst, sizeof(want.dst), dst);
  copyField(want.air, sizeof(want.air), air);
  return !strcmp(r.org, want.org) && !strcmp(r.dst, want.dst) && !strcmp(r.air, want.air);
}

// The fields as routeCleanResult() leaves them. Store refuses anything else,
// so the table can only ever hold clean records (S9).
static bool fieldsValid(const char* org, const char* dst, const char* air) {
  return textAirportValid(org) && textAirportValid(dst) &&
         textIsFree(air ? air : "", sizeof(RouteRec::air));
}

bool routeStore(RouteTable& t, const char* key, const char* org, const char* dst,
                const char* air) {
  if (!t.recs || t.cap <= 0 || !key || !key[0]) return false;
  if (!fieldsValid(org ? org : "", dst ? dst : "", air)) return false;
  int i = routeFind(t, key);
  if (i >= 0 && sameRecord(t.recs[i], org, dst, air)) return false;
  if (i < 0) {
    // Full: drop the oldest. Traffic turns over, and a stale entry costs one
    // needless lookup, not a wrong answer.
    if (t.n >= t.cap) {
      memmove(t.recs, t.recs + 1, (size_t)(t.cap - 1) * sizeof(RouteRec));
      t.n = t.cap - 1;
    }
    i = t.n;
  }
  RouteRec r;                       // built whole, then placed: never half-written
  memset(&r, 0, sizeof(r));
  copyField(r.cs, sizeof(r.cs), key);
  copyField(r.org, sizeof(r.org), org);
  copyField(r.dst, sizeof(r.dst), dst);
  copyField(r.air, sizeof(r.air), air);
  t.recs[i] = r;
  if (i == t.n) t.n++;
  return true;
}

void routeCleanResult(const char* org, const char* dst, const char* air,
                      char outOrg[sizeof(RouteRec::org)], char outDst[sizeof(RouteRec::dst)],
                      char outAir[sizeof(RouteRec::air)]) {
  copyField(outOrg, sizeof(RouteRec::org), textAirportValid(org) ? org : "");
  copyField(outDst, sizeof(RouteRec::dst), textAirportValid(dst) ? dst : "");
  textFreeClean(air, outAir, sizeof(RouteRec::air));
}
