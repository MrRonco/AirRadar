// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// text_valid.cpp — see text_valid.h.
#include "text_valid.h"
#include <string.h>

static bool isDigit(char c) { return c >= '0' && c <= '9'; }
static bool isUpper(char c) { return c >= 'A' && c <= 'Z'; }
static bool isLower(char c) { return c >= 'a' && c <= 'z'; }
static bool isHex(char c) { return isDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }

static bool identOk(char c) { return isDigit(c) || isUpper(c) || isLower(c) || c == ' ' || c == '-'; }
static bool freeOk(char c) {
  if (c < 0x20 || c > 0x7E) return false;
  return c != '<' && c != '>' && c != '"' && c != '\'' && c != '&';
}

// Copy the characters `keep` accepts, up to cap-1 of them.
static void filterCopy(const char* in, char* out, size_t cap, bool (*keep)(char)) {
  if (!out || cap == 0) return;
  size_t n = 0;
  for (; in && *in && n + 1 < cap; in++)
    if (keep(*in)) out[n++] = *in;
  out[n] = '\0';
}

bool textHexClean(const char* in, char out[8]) {
  out[0] = '\0';
  if (!in) return false;
  size_t n = 0;
  if (*in == '~') out[n++] = *in++;
  for (int i = 0; i < 6; i++) {
    if (!isHex(in[i])) { out[0] = '\0'; return false; }
    out[n++] = (in[i] >= 'A' && in[i] <= 'F') ? (char)(in[i] - 'A' + 'a') : in[i];
  }
  if (in[6] != '\0') { out[0] = '\0'; return false; }
  out[n] = '\0';
  return true;
}

void textSquawkClean(const char* in, char* out, size_t cap) {
  if (!out || cap == 0) return;
  out[0] = '\0';
  if (!in || cap < 5) return;
  for (int i = 0; i < 4; i++)
    if (in[i] < '0' || in[i] > '7') return;
  if (in[4] != '\0') return;
  memcpy(out, in, 4);
  out[4] = '\0';
}

// Identifiers additionally lose surrounding spaces. readsb pads `flight` to
// eight characters ("AMX004  "), and the padding is not part of the callsign:
// a label hung left of its blip is right-aligned so the text ends at the
// glyph, and the spaces ended there instead -- a 16 px gap. Leading spaces are
// skipped before they are copied so they cannot spend the output's capacity;
// trailing ones are cut after filtering, so a dropped character cannot shield
// one, and after truncation, so a cut that lands on a space leaves none.
void textIdentClean(const char* in, char* out, size_t cap) {
  if (!out || cap == 0) return;
  size_t n = 0;
  for (; in && *in && n + 1 < cap; in++) {
    if (!identOk(*in)) continue;
    if (n == 0 && *in == ' ') continue;
    out[n++] = *in;
  }
  while (n > 0 && out[n - 1] == ' ') n--;
  out[n] = '\0';
}
void textFreeClean(const char* in, char* out, size_t cap) { filterCopy(in, out, cap, freeOk); }
void textDigitsClean(const char* in, char* out, size_t cap) { filterCopy(in, out, cap, isDigit); }

bool textAirportValid(const char* s) {
  if (!s) return false;
  const size_t n = strnlen(s, 5);
  if (n == 0) return true;
  if (n < 3 || n > 4) return false;
  for (size_t i = 0; i < n; i++)
    if (!isDigit(s[i]) && !isUpper(s[i])) return false;
  return true;
}

bool textIsFree(const char* s, size_t cap) {
  if (!s) return false;
  for (size_t i = 0; i < cap; i++) {
    if (s[i] == '\0') return true;
    if (!freeOk(s[i])) return false;
  }
  return false;                          // no terminator inside the field
}
