// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// check_ota_notice.cpp — `--check otanotice`: the OTA notice blacks out the
// framebuffer before an upload is read (ui_notice.cpp).
//
// During POST /update every flash write starves the panel DMA (rule 22), and
// the panel then fetches real framebuffer pixels from the wrong place: the
// owner's photos show the dashboard repeated two or three times, offset
// sideways. If the framebuffer is one black field with the card in the
// middle, a misplaced fetch mostly lands black on black. So the contract is
// about pixels, and every expected value is worked out here from the
// constants, never read back from LVGL (CLAUDE.md rule 27):
//
//   card    384 wide (NTC_W), centred: x 208..591. Tall: 1 border + 24 pad
//           + one title line (font_id28, 24) + 10 gap + three body lines
//           (font_body18, 22 each; the body wraps to three lines at the 334 px
//           content width, so a longer body FAILS here on purpose and makes
//           someone look) + 24 pad + 1 border = 150, centred: y 165..314.
//   field   every pixel outside THAT box is RGB565 0x0000, exactly -- also
//           with a toast up, which lives on the same lv_layer_top() and was
//           created after the notice.
//   surface a padding pixel of the card is C_SURF, exactly.
//   ink     the title's rows (y 190..213) and the body's (y 224..289), inside
//           the content columns x 233..566, each hold at least kInkMin pixels
//           brighter than C_SURF: only the labels can put them there.
//   flush   showing it is ONE synchronous refresh of the whole screen:
//           800 x 480 = 384,000 px, flushed before the call returns, drawn
//           from exactly 1 invalidated area (rule 20: the field's own rect is
//           the screen, and every later invalidation falls inside it).
//           Showing it again flushes 0 px (rule 8); hiding it flushes 0 px
//           inside the call, and the next refresh restores the screen to the
//           frame it had before, byte for byte.
#include "check_ota_notice.h"
#include <cstdio>
#include <cstring>
#include <vector>
#include "../firmware/AirRadar/src/config.h"
#include "../firmware/AirRadar/src/ui/ui.h"
#include "../firmware/AirRadar/src/ui/ui_set_priv.h"   // toast()

long harnessFlushOf(void (*act)(), lv_area_t* box, int* areas);   // main.cpp

namespace {
// ui_notice.cpp's geometry and st_card's border, restated.
const int kCardW = 384;                          // NTC_W
const int kPad = 24;                             // NTC_PAD
const int kGap = 10;                             // NTC_GAP
const int kBorder = 1;                           // st_card border_width
const int kTitleLineH = 24;                      // font_id28 line_height
const int kBodyLineH = 22;                       // font_body18 line_height
const int kBodyLines = 3;                        // NTC_BODY at 334 px
const int kCardH = 2 * kBorder + 2 * kPad + kTitleLineH + kGap + kBodyLines * kBodyLineH;  // 150
const lv_area_t kCard = {(SCR_W - kCardW) / 2, (SCR_H - kCardH) / 2,                 // 208,165
                         (SCR_W - kCardW) / 2 + kCardW - 1, (SCR_H - kCardH) / 2 + kCardH - 1};
const int kContentX1 = kCard.x1 + kBorder + kPad;                    // 233
const int kContentX2 = kCard.x2 - kBorder - kPad;                    // 566
const int kTitleY1 = kCard.y1 + kBorder + kPad;                      // 190
const int kTitleY2 = kTitleY1 + kTitleLineH - 1;                     // 213
const int kBodyY1 = kTitleY2 + 1 + kGap;                             // 224
const int kBodyY2 = kBodyY1 + kBodyLines * kBodyLineH - 1;           // 289
// A padding pixel: mid-height, halfway into the left padding, clear of the
// border and of the 17 px corner radius.
const int kSurfX = kCard.x1 + kBorder + kPad / 2;                    // 221
const int kSurfY = (kCard.y1 + kCard.y2) / 2;                        // 239
const int kInkMin = 200;            // a few glyphs' strokes; measured far above
const int kShowAreas = 1;
const long kScreenPx = (long)SCR_W * SCR_H;      // 384,000
const uint16_t kBlack = 0x0000;

int s_bad = 0;
void expect(bool ok, const char* what) {
  printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
  if (!ok) s_bad++;
}

// The notice's field: the full-screen child of lv_layer_top() that holds the
// card. Found by shape, not by its text, so a card without labels is still
// found and judged by its pixels.
lv_obj_t* noticeField() {
  lv_obj_t* top = lv_layer_top();
  lv_obj_update_layout(top);
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(top); i++) {
    lv_obj_t* c = lv_obj_get_child(top, i);
    if (lv_obj_get_width(c) == SCR_W && lv_obj_get_height(c) == SCR_H &&
        lv_obj_get_child_cnt(c) > 0)
      return c;
  }
  return nullptr;
}

bool inside(const lv_area_t& a, int x, int y) {
  return x >= a.x1 && x <= a.x2 && y >= a.y1 && y <= a.y2;
}

// Relative brightness of one RGB565 pixel, channels expanded to 8 bits.
long luma(uint16_t c) {
  const long r = (c >> 11) << 3, g = ((c >> 5) & 0x3F) << 2, b = (c & 0x1F) << 3;
  return 2126 * r + 7152 * g + 722 * b;
}

long litOutsideCard(const uint16_t* fb) {
  long n = 0;
  for (int y = 0; y < SCR_H; y++)
    for (int x = 0; x < SCR_W; x++)
      if (!inside(kCard, x, y) && fb[y * SCR_W + x] != kBlack) n++;
  return n;
}

// Pixels of rows [y1, y2], content columns only, brighter than the surface.
long inkIn(const uint16_t* fb, int y1, int y2) {
  const long surf = luma(C_SURF.full);
  long n = 0;
  for (int y = y1; y <= y2; y++)
    for (int x = kContentX1; x <= kContentX2; x++)
      if (luma(fb[y * SCR_W + x]) > surf) n++;
  return n;
}

void noticeOn() { uiUpdateNotice(true); }
void nothing() {}

// The notice's pixels against the box worked out above.
void expectField(const HarnessFb& h, const char* when) {
  const long outLit = litOutsideCard(h.fb);
  const uint16_t surf = h.fb[kSurfY * SCR_W + kSurfX];
  const long titleInk = inkIn(h.fb, kTitleY1, kTitleY2);
  const long bodyInk = inkIn(h.fb, kBodyY1, kBodyY2);
  printf("  %s: %ld lit px outside 208,165-591,314; surface 0x%04x; ink title %ld, body %ld\n",
         when, outLit, surf, titleInk, bodyInk);
  char what[128];
  snprintf(what, sizeof(what), "%s: every pixel outside 208,165-591,314 is black", when);
  expect(outLit == 0, what);
  snprintf(what, sizeof(what), "%s: the card's padding is C_SURF", when);
  expect(surf == C_SURF.full, what);
  snprintf(what, sizeof(what), "%s: the title's rows hold its ink (at least %d px)", when, kInkMin);
  expect(titleInk >= kInkMin, what);
  snprintf(what, sizeof(what), "%s: the body's rows hold its ink (at least %d px)", when, kInkMin);
  expect(bodyInk >= kInkMin, what);
}

// The card object's box, as LVGL laid it out, against the arithmetic.
void expectCardBox() {
  lv_obj_t* f = noticeField();
  lv_area_t a = {0, 0, -1, -1};
  if (f) lv_obj_get_coords(lv_obj_get_child(f, 0), &a);
  printf("  card laid out at %d,%d-%d,%d\n", a.x1, a.y1, a.x2, a.y2);
  expect(a.x1 == kCard.x1 && a.y1 == kCard.y1 && a.x2 == kCard.x2 && a.y2 == kCard.y2,
         "the card is 384 x 150 at 208,165-591,314");
}

// Shown on the plain main screen: one full-screen flush inside the call from
// one area, the field, the card where the arithmetic puts it, change-cached,
// and a clean restore.
void plainRun(const HarnessFb& h) {
  const lv_area_t screen = {0, 0, SCR_W - 1, SCR_H - 1};
  h.redraw();
  const std::vector<uint16_t> before(h.fb, h.fb + kScreenPx);
  // Inside the call: /update reads the body as soon as it returns, and
  // nothing repaints after that.
  h.watch(screen);
  uiUpdateNotice(true);
  const long shownPx = h.watched();
  const int areas = h.areas();
  printf("  shown: %ld px flushed inside the call, from %d area(s)\n", shownPx, areas);
  expect(shownPx == kScreenPx, "showing it flushes the whole screen, 384,000 px, before returning");
  expect(areas == kShowAreas, "from exactly 1 invalidated area (rule 20)");
  expect(harnessFlushOf(nothing, nullptr, nullptr) == 0, "and leaves nothing pending");
  expectCardBox();
  expectField(h, "shown");
  expect(harnessFlushOf(noticeOn, nullptr, nullptr) == 0, "showing it again flushes 0 px");
  h.watch(screen);
  uiUpdateNotice(false);
  expect(h.watched() == 0, "hiding it flushes 0 px inside the call");
  expect(lv_disp_get_default()->inv_p > 0, "it only invalidates");
  lv_refr_now(nullptr);
  expect(memcmp(before.data(), h.fb, kScreenPx * 2) == 0,
         "the next refresh restores the frame it covered, byte for byte");
}

// A toast is the one object created on lv_layer_top() after the notice, so it
// would sit above the field unless the notice is brought to the front.
void toastRun(const HarnessFb& h) {
  toast("Saved");
  h.redraw();
  uiUpdateNotice(true);
  expectField(h, "over a toast");
  uiUpdateNotice(false);
  lv_refr_now(nullptr);
}
}  // namespace

bool checkOtaNotice(const HarnessFb& h) {
  printf("check otanotice\n");
  s_bad = 0;
  if (!noticeField()) {
    printf("  FAIL  no notice field on lv_layer_top()\n");
    return false;
  }
  plainRun(h);
  toastRun(h);
  printf("%s otanotice\n", s_bad ? "FAIL" : "PASS");
  return s_bad == 0;
}
