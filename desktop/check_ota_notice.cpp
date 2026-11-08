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
// about pixels, and every expected value is known before LVGL is asked
// (CLAUDE.md rule 27):
//
//   card    384 px wide (ui_notice.cpp's NTC_W), centred on an 800 px screen:
//           x 208..591, unchanged by this fix.
//   field   every pixel outside the card's box is RGB565 0x0000, exactly --
//           also with a toast up, which lives on the same lv_layer_top() and
//           was created after the notice.
//   ink     inside the card some pixels are not black (its text).
//   flush   showing it is ONE synchronous refresh of the whole screen:
//           800 x 480 = 384,000 px, flushed before the call returns.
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
const int kCardW = 384;                         // ui_notice.cpp NTC_W
const int kCardX1 = (SCR_W - kCardW) / 2;       // 208
const int kCardX2 = kCardX1 + kCardW - 1;       // 591
const long kScreenPx = (long)SCR_W * SCR_H;     // 384,000
const uint16_t kBlack = 0x0000;
const char* const kTitle = "UPDATING FIRMWARE";

int s_bad = 0;
void expect(bool ok, const char* what) {
  printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
  if (!ok) s_bad++;
}

lv_obj_t* findLabel(lv_obj_t* o, const char* text) {
  if (lv_obj_check_type(o, &lv_label_class) && !strcmp(lv_label_get_text(o), text)) return o;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); i++)
    if (lv_obj_t* f = findLabel(lv_obj_get_child(o, i), text)) return f;
  return nullptr;
}

lv_area_t cardBox() {
  lv_area_t a = {0, 0, -1, -1};
  lv_obj_t* t = findLabel(lv_layer_top(), kTitle);
  if (!t) return a;
  lv_obj_update_layout(lv_layer_top());
  lv_obj_get_coords(lv_obj_get_parent(t), &a);
  return a;
}

bool inside(const lv_area_t& a, int x, int y) {
  return x >= a.x1 && x <= a.x2 && y >= a.y1 && y <= a.y2;
}

// Pixels outside `card` that are not black, and pixels inside it that are not.
void countPixels(const uint16_t* fb, const lv_area_t& card, long* outLit, long* inLit) {
  *outLit = *inLit = 0;
  for (int y = 0; y < SCR_H; y++)
    for (int x = 0; x < SCR_W; x++) {
      if (fb[y * SCR_W + x] == kBlack) continue;
      if (inside(card, x, y)) (*inLit)++;
      else (*outLit)++;
    }
}

void noticeOn() { uiUpdateNotice(true); }
void nothing() {}

// The notice's pixels: black outside the card, ink inside it.
void expectField(const HarnessFb& h, const char* when) {
  const lv_area_t card = cardBox();
  long outLit = 0, inLit = 0;
  countPixels(h.fb, card, &outLit, &inLit);
  printf("  %s: card %d,%d-%d,%d; %ld lit px outside it, %ld inside\n", when, card.x1, card.y1,
         card.x2, card.y2, outLit, inLit);
  char what[128];
  snprintf(what, sizeof(what), "%s: every pixel outside the card is black", when);
  expect(card.x2 >= card.x1 && outLit == 0, what);
  snprintf(what, sizeof(what), "%s: the card has ink", when);
  expect(inLit > 0, what);
}

// Shown on the plain main screen: one full-screen flush inside the call, the
// field, the card where it always was, change-cached, and a clean restore.
void plainRun(const HarnessFb& h) {
  const lv_area_t screen = {0, 0, SCR_W - 1, SCR_H - 1};
  h.redraw();
  const std::vector<uint16_t> before(h.fb, h.fb + kScreenPx);
  // Inside the call: /update reads the body as soon as it returns, and
  // nothing repaints after that.
  h.watch(screen);
  uiUpdateNotice(true);
  const long shownPx = h.watched();
  printf("  shown: %ld px flushed inside the call\n", shownPx);
  expect(shownPx == kScreenPx, "showing it flushes the whole screen, 384,000 px, before returning");
  const long restPx = harnessFlushOf(nothing, nullptr, nullptr);
  expect(restPx == 0, "and leaves nothing pending");
  const lv_area_t card = cardBox();
  expect(card.x1 == kCardX1 && card.x2 == kCardX2, "the card is where it was, x 208..591");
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
  if (!findLabel(lv_layer_top(), kTitle)) {
    printf("  FAIL  no notice on lv_layer_top()\n");
    return false;
  }
  plainRun(h);
  toastRun(h);
  printf("%s otanotice\n", s_bad ? "FAIL" : "PASS");
  return s_bad == 0;
}
