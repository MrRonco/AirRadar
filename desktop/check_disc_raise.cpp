// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// check_disc_raise.cpp — `--check discraise`: nothing in the scope changes
// z-order at runtime, so no new aircraft and no ISS pass repaints the whole
// disc (CLAUDE.md rule 19).
//
// On the panel, /api/stalls showed refreshes of 188,356 px with bbox
// 183,23-616,456, about 0.1 s each. lv_obj_move_foreground() ends in
// lv_obj_invalidate(PARENT), and the scope raised the range numerals (and the
// ISS) every time its lazily grown blip pool reached a new high. Every
// expected value below is worked out from the constants before the run
// (rule 27), never read back from LVGL:
//
//   disc     s_clip is 2*SCOPE_R square at SCOPE_CX-SCOPE_R, SCOPE_CY-SCOPE_R:
//            188,28, 424 px. lvgl 8.3.11 grows every invalidated area by 5 px
//            (lv_obj_pos.c:833), so 183,23-616,456, 434 x 434 = 188,356 px.
//   z-order  s_clip's children, bottom to top, exactly: 3 rings and 6 bars of
//            chrome, the rose N E S W, all AR_MAX_TRACKS (40) blip holders,
//            the three range numerals, the ISS glyph and its label: 58. So
//            every holder sits above the rose and below every numeral (B10)
//            and the ISS from boot, and after every step the list is the same
//            objects in the same order.
//   holders  exactly as many shown as the scope draws aircraft (counted here
//            from scopeToScreen and the filters); every other one hidden, and
//            none shown at 0,0.
//   repaint  in the 3 ticks after each event, no invalidated area holds the
//            whole disc, no refresh flushes 188,356 px, and no refresh's bbox
//            covers 183,23-616,456. With nothing changing, 0 px inside the
//            disc (rule 8), with 6 aircraft and with all 40.
//   full     40 drawn and one replaced by a new aircraft in the same poll:
//            39 shown on that tick (the new one is acquired before the old one
//            is released at the end of the pass), 40 on the next. That is the
//            pool-full behaviour as it was; this check pins it unchanged.
#include "check_disc_raise.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "Arduino.h"
#include "check_util.h"
#include "../firmware/AirRadar/src/config.h"
#include "../firmware/AirRadar/src/core/state.h"
#include "../firmware/AirRadar/src/core/tracks.h"
#include "../firmware/AirRadar/src/ui/ui.h"

void harnessAdvanceMs(uint32_t ms);   // fakes.cpp

namespace {
using chk::expect;

const int kGrow = 5;                  // lvgl 8.3.11, lv_obj_pos.c:833
const lv_area_t kDisc = {SCOPE_CX - SCOPE_R - kGrow, SCOPE_CY - SCOPE_R - kGrow,
                         SCOPE_CX + SCOPE_R - 1 + kGrow, SCOPE_CY + SCOPE_R - 1 + kGrow};
const long kDiscPx = (long)(kDisc.x2 - kDisc.x1 + 1) * (kDisc.y2 - kDisc.y1 + 1);
const int kChrome = 3 + 6;            // scopeBuildRingsAndCross: rings, cross, ticks
const int kNumerals = 3;
const int kHolderKids = 5;            // glow, selRing, milBox, jet, lbl
const int kTicks = 3;                 // ticks watched after each event
const int kSettle = 40;

const HarnessFb* s_h = nullptr;
lv_obj_t* s_clip = nullptr;
std::vector<lv_obj_t*> s_order;       // s_clip's children at the start
bool s_discStored = false;

// ---- the scope's objects, found by shape -----------------------------------
lv_obj_t* findClip() {
  lv_obj_t* root = uiScreenRoot(SCR_MAIN);
  lv_obj_update_layout(root);
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(root); i++) {
    lv_obj_t* c = lv_obj_get_child(root, i);
    const lv_area_t a = chk::box(c);
    if (a.x1 == SCOPE_CX - SCOPE_R && a.y1 == SCOPE_CY - SCOPE_R &&
        lv_area_get_width(&a) == 2 * SCOPE_R && lv_area_get_height(&a) == 2 * SCOPE_R)
      return c;
  }
  return nullptr;
}

// One letter per child: c chrome, N E S W the rose, h a blip holder, # a range
// numeral, i the ISS glyph, I its label, ? anything else.
char kind(lv_obj_t* o) {
  if (lv_obj_check_type(o, &lv_label_class)) {
    const char* t = lv_label_get_text(o);
    if (!strcmp(t, "ISS")) return 'I';
    if (strlen(t) == 1 && strchr("NESW", t[0])) return t[0];
    if (*t && strspn(t, "0123456789") == strlen(t)) return '#';
    return '?';
  }
  if (lv_obj_check_type(o, &lv_img_class)) return 'i';
  if (!lv_obj_check_type(o, &lv_obj_class)) return '?';
  if (lv_obj_get_child_cnt(o) == 0) return 'c';
  return lv_obj_get_child_cnt(o) == kHolderKids ? 'h' : '?';
}

std::string layout() {
  std::string s;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(s_clip); i++) s += kind(lv_obj_get_child(s_clip, i));
  return s;
}

std::vector<lv_obj_t*> children() {
  std::vector<lv_obj_t*> v;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(s_clip); i++) v.push_back(lv_obj_get_child(s_clip, i));
  return v;
}

int holdersShown(bool* atOrigin) {
  int n = 0;
  if (atOrigin) *atOrigin = false;
  for (lv_obj_t* c : children()) {
    if (kind(c) != 'h' || lv_obj_has_flag(c, LV_OBJ_FLAG_HIDDEN)) continue;
    n++;
    if (atOrigin && lv_obj_get_x(c) == 0 && lv_obj_get_y(c) == 0) *atOrigin = true;
  }
  return n;
}

lv_obj_t* issLabel() {
  for (lv_obj_t* c : children())
    if (kind(c) == 'I') return c;
  return nullptr;
}

// Aircraft the scope will draw, by the scope's own two tests.
int drawn() {
  int n = 0;
  for (int i = 0; i < AR_MAX_TRACKS; i++) {
    float sx, sy;
    if (g_tracks[i].valid && trackPassesFilters(g_tracks[i]) &&
        scopeToScreen(g_tracks[i].lat, g_tracks[i].lon, sx, sy))
      n++;
  }
  return n;
}

// ---- traffic ----------------------------------------------------------------
void freshen() {
  for (int i = 0; i < AR_MAX_TRACKS; i++)
    if (g_tracks[i].valid) g_tracks[i].lastApiMs = millis();
}

int freeSlot() {
  for (int i = 0; i < AR_MAX_TRACKS; i++)
    if (!g_tracks[i].valid) return i;
  return -1;
}

// A copy of the first track, renamed and placed at bearing/distance from home.
void putAt(int slot, const char* hex, const char* flight, float brg, float km) {
  Track t = g_tracks[0];
  strlcpy(t.hex, hex, sizeof(t.hex));
  strlcpy(t.flight, flight, sizeof(t.flight));
  t.valid = true;
  t.lastApiMs = millis();
  const double R = 6371.0, br = brg * M_PI / 180.0, d = km / R;
  const double la1 = g_set.homeLat * M_PI / 180.0, lo1 = g_set.homeLon * M_PI / 180.0;
  const double la2 = asin(sin(la1) * cos(d) + cos(la1) * sin(d) * cos(br));
  const double lo2 = lo1 + atan2(sin(br) * sin(d) * cos(la1), cos(d) - sin(la1) * sin(la2));
  t.lat = la2 * 180.0 / M_PI;
  t.lon = lo2 * 180.0 / M_PI;
  g_tracks[slot] = t;
  tracksRebuildOrder();
}

// ---- measuring one tick -----------------------------------------------------
// The areas LVGL is about to draw, read before the refresh clears them. A
// stored area that holds the disc is the whole-disc repaint; a full-screen
// fallback (rule 20) holds it too.
void scanStored() {
  const lv_disp_t* d = lv_disp_get_default();
  for (int i = 0; i < d->inv_p; i++)
    if (_lv_area_is_in(&kDisc, &d->inv_areas[i], 0)) s_discStored = true;
}

void oneTick() {
  harnessAdvanceMs(AR_UI_TICK_MS);
  freshen();
  uiTick(millis());
  lv_anim_refr_now();
  scanStored();
}

struct Meas { long px, discPx; lv_area_t box; bool stored; };

Meas measure() {
  lv_refr_now(nullptr);               // nothing pending when the watch starts
  s_discStored = false;
  s_h->watch(kDisc);
  Meas m;
  m.px = harnessFlushOf(oneTick, &m.box, nullptr);
  m.discPx = s_h->watched();
  m.stored = s_discStored;
  return m;
}

bool covers(const lv_area_t& b) {
  return b.x1 <= kDisc.x1 && b.y1 <= kDisc.y1 && b.x2 >= kDisc.x2 && b.y2 >= kDisc.y2;
}

void settle() { for (int i = 0; i < kSettle; i++) measure(); }

void show(const char* step, int i, const Meas& m) {
  printf("    %s tick %d: %ld px", step, i, m.px);
  if (m.px)
    printf(", bbox %d,%d-%d,%d, %ld inside the disc", m.box.x1, m.box.y1, m.box.x2, m.box.y2,
           m.discPx);
  printf("%s\n", m.stored ? "  << WHOLE DISC invalidated" : "");
}

void expectNoDiscIn(const char* step, bool stored, bool exact, bool cover) {
  char w[160];
  snprintf(w, sizeof(w), "%s: no invalidated area holds the disc, %d,%d-%d,%d", step, kDisc.x1,
           kDisc.y1, kDisc.x2, kDisc.y2);
  expect(!stored, w);
  snprintf(w, sizeof(w), "%s: no refresh flushes %ld px", step, kDiscPx);
  expect(!exact, w);
  snprintf(w, sizeof(w), "%s: no refresh's bbox covers the disc", step);
  expect(!cover, w);
}

// kTicks ticks after an event.
void expectNoDisc(const char* step) {
  bool stored = false, exact = false, cover = false;
  for (int i = 1; i <= kTicks; i++) {
    const Meas m = measure();
    show(step, i, m);
    stored |= m.stored;
    exact |= m.px == kDiscPx;
    cover |= covers(m.box);
  }
  expectNoDiscIn(step, stored, exact, cover);
}

// Rule 8 with the whole pool built: nothing changing, nothing inside the disc.
void expectQuiet(const char* step) {
  long inDisc = 0;
  for (int i = 1; i <= kTicks; i++) {
    const Meas m = measure();
    show(step, i, m);
    inDisc += m.discPx;
  }
  char w[160];
  snprintf(w, sizeof(w), "%s, nothing changing: 0 px inside the disc over %d ticks (rule 8)", step,
           kTicks);
  expect(inDisc == 0, w);
}

void expectState(const char* step) {
  bool atOrigin = false;
  const int shown = holdersShown(&atOrigin), want = drawn();
  printf("    %s: %d drawn, %d holders shown\n", step, want, shown);
  char w[160];
  snprintf(w, sizeof(w), "%s: z-order unchanged, the same %zu objects in the same order", step,
           s_order.size());
  expect(children() == s_order, w);
  snprintf(w, sizeof(w), "%s: %d holders shown, one per aircraft drawn; %d hidden", step, want,
           AR_MAX_TRACKS - want);
  expect(shown == want, w);
  snprintf(w, sizeof(w), "%s: no shown holder at 0,0", step);
  expect(!atOrigin, w);
}

// ---- the sequence -----------------------------------------------------------
void expectLayout() {
  const std::string want = std::string(kChrome, 'c') + "NESW" + std::string(AR_MAX_TRACKS, 'h') +
                           std::string(kNumerals, '#') + "iI";
  const std::string got = layout();
  printf("  s_clip children, bottom to top:\n    want %s\n    got  %s\n", want.c_str(), got.c_str());
  expect(got == want, "at boot: chrome, rose, all 40 holders, numerals, ISS (58 objects)");
  s_order = children();
  expectState("at boot");
}

void newAircraft() {
  printf("  one new aircraft, 6 -> 7 drawn (a new high for a lazily grown pool)\n");
  putAt(freeSlot(), "aaaa01", "NEW001", 200, 100);
  expectNoDisc("new aircraft");
  expectState("new aircraft");
  settle();
  printf("  three new aircraft in one poll, 7 -> 10 drawn\n");
  putAt(freeSlot(), "aaaa04", "NEW004", 100, 80);
  putAt(freeSlot(), "aaaa05", "NEW005", 180, 40);
  putAt(freeSlot(), "aaaa06", "NEW006", 300, 140);
  expectNoDisc("burst of three");
  expectState("burst of three");
  settle();
}

void issPass() {
  printf("  the ISS comes into range\n");
  g_set.issEn = true;
  g_iss.valid = true;
  g_iss.lat = g_set.homeLat - 0.6;
  g_iss.lon = g_set.homeLon - 0.6;
  expectNoDisc("ISS appears");
  lv_obj_t* l = issLabel();
  expect(l && !lv_obj_has_flag(l, LV_OBJ_FLAG_HIDDEN), "ISS appears: its label is shown");
  expectState("ISS appears");
  settle();
  printf("  a new aircraft while the ISS is shown, 10 -> 11 drawn\n");
  putAt(freeSlot(), "aaaa07", "NEW007", 210, 180);
  expectNoDisc("new aircraft with the ISS");
  expectState("new aircraft with the ISS");
  g_iss.valid = false;
  settle();
}

// One new aircraft per tick until every track slot is drawn, then a turnover
// with the pool full.
void fullPool() {
  printf("  one new aircraft per tick until all %d are drawn\n", AR_MAX_TRACKS);
  bool stored = false, exact = false;
  char hex[8], fl[8];
  int k = 0;
  for (int slot; (slot = freeSlot()) >= 0; k++) {
    snprintf(hex, sizeof(hex), "bb%04x", k);
    snprintf(fl, sizeof(fl), "F%04d", k);
    putAt(slot, hex, fl, (float)(k * 13 % 360), 30.0f + (float)(k * 7 % 190));
    const Meas m = measure();
    stored |= m.stored;
    exact |= m.px == kDiscPx;
  }
  printf("    %d added, %d drawn\n", k, drawn());
  expect(drawn() == AR_MAX_TRACKS, "every track slot is drawn: 40");
  expectNoDiscIn("filling the pool", stored, exact, false);
  expectState("full pool");
  settle();
  expectQuiet("40 aircraft");
  printf("  pool full: the last aircraft replaced by a new one in the same poll\n");
  putAt(AR_MAX_TRACKS - 1, "cccc01", "NEWFUL", 45, 120);
  measure();
  expect(holdersShown(nullptr) == AR_MAX_TRACKS - 1, "that tick: 39 shown, the new one waits");
  measure();
  expect(holdersShown(nullptr) == AR_MAX_TRACKS, "the next tick: 40 shown");
  expectState("after the turnover");
}
}  // namespace

bool checkDiscRaise(const HarnessFb& h) {
  printf("check discraise\n");
  chk::s_bad = 0;
  s_h = &h;
  printf("  the disc's invalidation, from the constants: %d,%d-%d,%d = %ld px\n", kDisc.x1, kDisc.y1,
         kDisc.x2, kDisc.y2, kDiscPx);
  s_clip = findClip();
  if (!s_clip) {
    expect(false, "the scope's clip container is found");
    return false;
  }
  expectLayout();
  printf("  boot, typical traffic\n");
  expectNoDisc("boot");
  settle();
  expectQuiet("6 aircraft");
  newAircraft();
  issPass();
  fullPool();
  printf("%s discraise\n", chk::s_bad ? "FAIL" : "PASS");
  return chk::s_bad == 0;
}
