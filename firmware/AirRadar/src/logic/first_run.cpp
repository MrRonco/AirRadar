// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// first_run.cpp — see first_run.h.
#include "first_run.h"
#include "validate.h"

// The same test as the web console's (logic/validate), so the two entry
// points cannot disagree on what a location is.
bool firstRunLocationSet(double lat, double lon) { return homeLocationSet(lat, lon); }

FirstRunFacts firstRunLive(const FirstRunFacts& atStart, const FirstRunFacts& now) {
  return {now.wifiStored, now.locationSet, atStart.passwordSet};
}

bool firstRunActive(FirstRunStep s) { return s >= FR_WIFI && s <= FR_FEEDER; }
bool firstRunOptional(FirstRunStep s) { return s == FR_PASSWORD || s == FR_FEEDER; }

// The sequence as these facts make it. Steps are ordered by their enum value,
// so "before" and "after" work for a step that is not in it as well.
static int sequence(const FirstRunFacts& f, FirstRunStep out[4]) {
  int n = 0;
  out[n++] = FR_WIFI;
  out[n++] = FR_LOCATION;
  if (!f.passwordSet) out[n++] = FR_PASSWORD;
  out[n++] = FR_FEEDER;
  return n;
}

// The first required step whose fact is missing, or FR_DONE.
static FirstRunStep firstMissing(const FirstRunFacts& f) {
  if (!f.wifiStored) return FR_WIFI;
  if (!f.locationSet) return FR_LOCATION;
  return FR_DONE;
}

FirstRunStep firstRunStart(const FirstRunFacts& f) {
  const FirstRunStep m = firstMissing(f);
  return m == FR_DONE ? FR_OFF : m;
}

static FirstRunStep after(FirstRunStep cur, const FirstRunFacts& f) {
  FirstRunStep seq[4];
  const int n = sequence(f, seq);
  FirstRunStep next = FR_DONE;
  for (int i = n - 1; i >= 0; i--)
    if (seq[i] > cur) next = seq[i];
  // Never past a required step that is still missing (FR_DONE included).
  const FirstRunStep m = firstMissing(f);
  return m < next ? m : next;
}

static FirstRunStep before(FirstRunStep cur, const FirstRunFacts& f) {
  FirstRunStep seq[4];
  const int n = sequence(f, seq);
  FirstRunStep prev = cur;                     // the first step has no "back"
  for (int i = 0; i < n; i++)
    if (seq[i] < cur) prev = seq[i];
  return prev;
}

FirstRunStep firstRunNext(FirstRunStep cur, FirstRunEvent ev, const FirstRunFacts& f) {
  if (!firstRunActive(cur)) return cur == FR_DONE ? FR_DONE : FR_OFF;
  switch (ev) {
    case FRE_BACK:
      return before(cur, f);
    case FRE_SKIPPED:
      return firstRunOptional(cur) ? after(cur, f) : cur;
    case FRE_COMPLETED:
      // A required step is complete when its fact is, not when it says so:
      // after() never moves past a step whose fact is missing.
      return after(cur, f);
  }
  return cur;
}

FirstRunStep firstRunNextFrom(FirstRunStep cur, FirstRunStep from, FirstRunEvent ev,
                              const FirstRunFacts& f) {
  return from == cur ? firstRunNext(cur, ev, f) : cur;
}

bool firstRunProgress(FirstRunStep s, const FirstRunFacts& f, int* index, int* count) {
  if (!firstRunActive(s)) return false;
  FirstRunStep seq[4];
  const int n = sequence(f, seq);
  for (int i = 0; i < n; i++) {
    if (seq[i] != s) continue;
    *index = i + 1;
    *count = n;
    return true;
  }
  return false;
}

bool firstRunFieldSkips(FirstRunStep s, const char* entered) {

  if (!firstRunOptional(s)) return false;
  if (!entered) return true;
  for (const char* p = entered; *p; p++)
    if (*p != ' ' && *p != '\t') return false;
  return true;
}
