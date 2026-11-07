// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// main.cpp — runs AirRadar's UI in a window on a Mac.
//
// Two modes:
//   ./airradar-ui                 interactive: an 800x480 window, mouse = touch
//   ./airradar-ui --shot out.bmp  headless: render one frame and write a BMP
//
// The headless mode is not an afterthought. It means a UI change can be looked
// at without a display attached at all, which is the difference between "I can
// check this" and "I need the panel back".
//
// What this is NOT: a hardware simulator. Colours are sRGB on your monitor, not
// the panel's IPS; nothing here can tell you about DMA contention, repaint cost
// or whether a touch target suits a thumb. Those live on the device and are
// measured with /api/stalls. See desktop/README.md.
#include <SDL.h>
#include <cstdio>
#include <cstring>
#include <lvgl.h>
#include "Arduino.h"
#include "scenarios.h"
#include "checks.h"
#include "../firmware/AirRadar/src/config.h"
#include "../firmware/AirRadar/src/core/state.h"
#include "../firmware/AirRadar/src/core/units.h"
#include "../firmware/AirRadar/src/core/timezones.h"
#include "../firmware/AirRadar/src/ui/ui.h"
#include "../firmware/AirRadar/src/net/maptiles.h"
#include "fakemap.h"
#include "check_credit.h"
#include "check_cloud_credit.h"
#include "demo_home.h"

static SDL_Window*   s_win = nullptr;
static SDL_Renderer* s_ren = nullptr;
static SDL_Texture*  s_tex = nullptr;
static uint16_t      s_fb[SCR_W * SCR_H];        // our own copy, for --shot
static int           s_scenario = SCN_TYPICAL;

// LVGL hands us RGB565 (LV_COLOR_DEPTH 16, LV_COLOR_16_SWAP 0), which is
// exactly what the panel takes, so no conversion — the same bytes the device
// would push to its framebuffer land here.
// Flushed-pixel counter and bounding box, so a check can ask what a call
// actually repainted -- the harness analogue of /api/stalls' px and bbox.
static long     s_flushPx = 0;
static lv_area_t s_flushBox;
static void flushReset() {
  s_flushPx = 0;
  s_flushBox.x1 = s_flushBox.y1 = 32767;
  s_flushBox.x2 = s_flushBox.y2 = -1;
}

// The same count, narrowed to one box a check names (HarnessFb::watch).
static lv_area_t s_watchBox = {0, 0, -1, -1};
static long      s_watchPx = 0;
static void watchBox(const lv_area_t& a) { s_watchBox = a; s_watchPx = 0; }
static long watchedPx() { return s_watchPx; }

static void flush_cb(lv_disp_drv_t* drv, const lv_area_t* a, lv_color_t* px) {
  s_flushPx += (long)(a->x2 - a->x1 + 1) * (a->y2 - a->y1 + 1);
  lv_area_t in;
  if (_lv_area_intersect(&in, a, &s_watchBox))
    s_watchPx += (long)(in.x2 - in.x1 + 1) * (in.y2 - in.y1 + 1);
  if (a->x1 < s_flushBox.x1) s_flushBox.x1 = a->x1;
  if (a->y1 < s_flushBox.y1) s_flushBox.y1 = a->y1;
  if (a->x2 > s_flushBox.x2) s_flushBox.x2 = a->x2;
  if (a->y2 > s_flushBox.y2) s_flushBox.y2 = a->y2;
  for (int y = a->y1; y <= a->y2; y++) {
    const int w = a->x2 - a->x1 + 1;
    memcpy(&s_fb[y * SCR_W + a->x1], &px[(y - a->y1) * w], (size_t)w * 2);
  }
  lv_disp_flush_ready(drv);
}

static void mouse_cb(lv_indev_drv_t*, lv_indev_data_t* data) {
  int x = 0, y = 0;
  const Uint32 b = SDL_GetMouseState(&x, &y);
  data->point.x = (lv_coord_t)x;
  data->point.y = (lv_coord_t)y;
  data->state = (b & SDL_BUTTON(SDL_BUTTON_LEFT)) ? LV_INDEV_STATE_PRESSED
                                                  : LV_INDEV_STATE_RELEASED;
}

static void present() {
  SDL_UpdateTexture(s_tex, nullptr, s_fb, SCR_W * 2);
  SDL_RenderClear(s_ren);
  SDL_RenderCopy(s_ren, s_tex, nullptr, nullptr);
  SDL_RenderPresent(s_ren);
}

// 24-bit BMP, bottom-up — byte-identical in shape to what /screen.bmp serves,
// so the same tooling reads both.
static bool writeBmp(const char* path) {
  FILE* f = fopen(path, "wb");
  if (!f) { fprintf(stderr, "cannot write %s\n", path); return false; }
  const int rowBytes = SCR_W * 3, imgBytes = rowBytes * SCR_H;
  uint8_t hdr[54] = {0};
  hdr[0] = 'B'; hdr[1] = 'M';
  const uint32_t total = 54 + imgBytes;
  memcpy(&hdr[2], &total, 4);
  const uint32_t off = 54; memcpy(&hdr[10], &off, 4);
  const uint32_t dib = 40; memcpy(&hdr[14], &dib, 4);
  const int32_t w = SCR_W, h = SCR_H; memcpy(&hdr[18], &w, 4); memcpy(&hdr[22], &h, 4);
  const uint16_t planes = 1, bpp = 24; memcpy(&hdr[26], &planes, 2); memcpy(&hdr[28], &bpp, 2);
  memcpy(&hdr[34], &imgBytes, 4);
  fwrite(hdr, 1, 54, f);
  uint8_t* row = new uint8_t[rowBytes];
  for (int y = SCR_H - 1; y >= 0; y--) {
    for (int x = 0; x < SCR_W; x++) {
      const uint16_t c = s_fb[y * SCR_W + x];
      row[x * 3 + 0] = (uint8_t)((c & 0x001F) << 3);          // B
      row[x * 3 + 1] = (uint8_t)(((c >> 5) & 0x3F) << 2);     // G
      row[x * 3 + 2] = (uint8_t)(((c >> 11) & 0x1F) << 3);    // R
    }
    fwrite(row, 1, rowBytes, f);
  }
  delete[] row;
  fclose(f);
  return true;
}

// --screen update: the OTA notice's contract (R4-C2). /update holds loop()
// for up to AR_WEB_UPLOAD_TOTAL_MS, so nothing repaints after the notice is
// shown: it must be on the panel when the call RETURNS, and it must be the
// only thing drawn. Showing it again must flush nothing (change-cached), and
// hiding it must not flush inside the call -- that repaint is the next tick's.
static bool checkUpdateNotice() {
  int bad = 0;
  auto expect = [&bad](bool ok, const char* what) {
    printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) bad++;
  };
  // lv_refr_now, not lv_timer_handler: the latter skips the refresh until
  // the refresh period has elapsed, which would make every "flushes nothing"
  // below pass vacuously.
  lv_refr_now(nullptr);                 // nothing left pending
  flushReset();
  uiUpdateNotice(true);
  const long shownPx = s_flushPx;
  const lv_area_t box = s_flushBox;
  printf("  shown: %ld px, bbox %d,%d-%d,%d\n", shownPx, box.x1, box.y1, box.x2, box.y2);
  expect(shownPx > 0, "the notice is flushed before the call returns");
  expect(shownPx < (long)SCR_W * SCR_H / 4, "and it is the only thing flushed");
  expect(box.x1 > 0 && box.y1 > 0 && box.x2 < SCR_W - 1 && box.y2 < SCR_H - 1,
         "its bounding box is a card, not the screen");
  flushReset();
  uiUpdateNotice(true);
  lv_refr_now(nullptr);
  expect(s_flushPx == 0, "showing it again repaints nothing");
  flushReset();
  uiUpdateNotice(false);
  expect(s_flushPx == 0, "hiding it flushes nothing inside the call");
  lv_refr_now(nullptr);
  expect(s_flushPx > 0, "the next refresh repaints what it covered");
  uiUpdateNotice(true);                 // leave it up for the screenshot
  return bad == 0;
}

// The whole screen, now: what a check needs between two states.
static void redrawAll() {
  lv_obj_invalidate(lv_scr_act());
  lv_refr_now(nullptr);
}

// What act() repainted, for the checks (check_util.h): the pixels flushed,
// their bounding box, and how many areas act() invalidated before the
// refresh joined them (rule 20 counts those against LV_INV_BUF_SIZE).
long harnessFlushOf(void (*act)(), lv_area_t* box, int* areas) {
  lv_refr_now(nullptr);
  flushReset();
  act();
  if (areas) *areas = lv_disp_get_default()->inv_p;
  lv_refr_now(nullptr);
  if (box) *box = s_flushBox;
  return s_flushPx;
}

// The settings tab whose label reads NAME, case-insensitively, tapped.
static bool openTab(const char* name) {
  lv_obj_t* root = uiScreenRoot(SCR_SETTINGS);
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(root); i++) {
    lv_obj_t* t = lv_obj_get_child(root, i);
    if (lv_obj_get_width(t) != SET_TAB_W || lv_obj_get_height(t) != SET_TAB_H) continue;
    lv_obj_t* l = lv_obj_get_child(t, 0);
    if (l && lv_obj_check_type(l, &lv_label_class) && !strcasecmp(lv_label_get_text(l), name)) {
      lv_event_send(t, LV_EVENT_CLICKED, nullptr);
      for (int k = 0; k < 4; k++) { lv_timer_handler(); SDL_Delay(10); }
      return true;
    }
  }
  return false;
}

static void banner() {
  printf("\nAirRadar UI harness — %dx%d\n", SCR_W, SCR_H);
  printf("  1..%d  scenario      SPACE  next scenario\n", SCN_COUNT);
  printf("  s      save shot.bmp  m/g/?  main / settings / legend      q  quit\n");
  for (int i = 0; i < SCN_COUNT; i++) printf("    %d  %s\n", i + 1, scenarioName(i));
  printf("\nnow: %s\n", scenarioName(s_scenario));
}

int main(int argc, char** argv) {
  const char* shot = nullptr;
  const char* screen = "main";
  int tintNum = 0;
  bool imperial = false;
  const char* tabName = nullptr;
  const char* mapFile = nullptr;
  const char* check = nullptr;
  const char* firstRun = nullptr;
  bool openConsole = false;
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--shot") && i + 1 < argc) shot = argv[++i];
    else if (!strcmp(argv[i], "--scenario") && i + 1 < argc) s_scenario = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--screen") && i + 1 < argc) screen = argv[++i];
    // --tint N exercises F1(b): maptiles.cpp's TINT_LUM_NUM over a fixed /10.
    // The harness can show the RELATIVE effect of this knob, never the correct
    // absolute value -- the synthetic map's base brightness is invented.
    else if (!strcmp(argv[i], "--tint") && i + 1 < argc) tintNum = atoi(argv[++i]);
    // --imperial renders the whole UI in the other unit system. Worth a flag
    // rather than a keypress: every unit-bearing reading has to be checked for
    // width at once, and "155 MI" is not the same size as "250 KM".
    else if (!strcmp(argv[i], "--imperial")) imperial = true;
    // --tab NAME opens a settings tab (radar, display, network, system) by
    // tapping it, the way a finger would. It replaced --scroll: the pages do
    // not scroll, so a tab is the unit of review.
    else if (!strcmp(argv[i], "--tab") && i + 1 < argc) tabName = argv[++i];
    // --map FILE swaps the synthetic ground for a real one: an 800x480
    // little-endian RGB565 dump written by firmware/tools/tintpreview.py
    // --rgb565, i.e. real provider tiles through maptiles.cpp's tone, tint and lens.
    // For publishable images, where a made-up coastline would undersell what
    // the panel actually draws; keep the synthetic ground for layout work.
    else if (!strcmp(argv[i], "--map") && i + 1 < argc) mapFile = argv[++i];
    // --open-console renders the device as it ships: no Web & API password,
    // so the "WEB CONSOLE OPEN" banner shows above the disc. Off by default
    // because that banner is a warning about one device's configuration, and
    // it does not belong on every published image of the product.
    else if (!strcmp(argv[i], "--open-console")) openConsole = true;
    // --legacy-map credits the ground as a kept older-recipe file would be
    // (CARTO's credit, code review C-L1) instead of the configured provider.
    else if (!strcmp(argv[i], "--legacy-map")) fakeMapSetLegacy(true);
    // --check NAME drives the real screens through a behaviour sequence and
    // exits non-zero on a failed expectation (checks.cpp). Headless.
    else if (!strcmp(argv[i], "--check") && i + 1 < argc) check = argv[++i];
    // --firstrun STEP renders a first-run screen (wifi, wifipass, location,
    // password, feeder), reached from an erased state through the real
    // handlers rather than by poking the screen into place.
    else if (!strcmp(argv[i], "--firstrun") && i + 1 < argc) firstRun = argv[++i];
  }
  if (check && !shot) shot = "";        // headless: no window for a check

  if (SDL_Init(shot ? 0 : SDL_INIT_VIDEO) != 0) {
    fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
    return 1;
  }

  lv_init();
  static lv_disp_draw_buf_t db;
  static lv_color_t buf[SCR_W * 60];
  lv_disp_draw_buf_init(&db, buf, nullptr, SCR_W * 60);
  static lv_disp_drv_t dd;
  lv_disp_drv_init(&dd);
  dd.draw_buf = &db; dd.flush_cb = flush_cb;
  dd.hor_res = SCR_W; dd.ver_res = SCR_H;
  lv_disp_drv_register(&dd);

  if (!shot) {
    static lv_indev_drv_t id;
    lv_indev_drv_init(&id);
    id.type = LV_INDEV_TYPE_POINTER; id.read_cb = mouse_cb;
    lv_indev_drv_register(&id);
  }

  // Real firmware, from here down.
  settingsLoad();
  // A public, well-known place -- London Heathrow's reference point -- and
  // never anywhere near a real installation. Preferences is an in-memory map
  // here, so nothing real is ever loaded: no SSID, no feeder host, no device
  // IP. A harness screenshot is publishable as-is, which the device's own
  // /screen.bmp is not: its clock, traffic and distances are enough to
  // trilaterate the receiver from public ADS-B history. The README images are
  // rendered here for that reason, and tools/policy-check.sh fails if this
  // ever moves off AR_DEMO_LAT/LON in desktop/demo_home.h.
  g_set.homeLat = AR_DEMO_LAT; g_set.homeLon = AR_DEMO_LON;
  g_set.rangeKm = 250;
  // A configured device has a Web & API password, and with one set the panel
  // shows no "web console open" banner. Only its presence is ever read (the
  // banner and the settings row test the length), so the value is a
  // placeholder that never leaves this process. Set before uiInit() so the
  // settings row is built reading "set", not "off".
  if (!openConsole) g_set.panelPass = "placeholder";
  g_wifiUp = true;
  themeInit();
  mapBegin();          // same order as the firmware's setup()
  if (tintNum > 0) fakeMapSetTint(tintNum, 10);
  if (mapFile && !fakeMapLoadRaw(mapFile)) return 1;
  if (imperial) g_set.units = AR_UNITS_IMPERIAL;
  uiInit();
  scenarioApply(s_scenario);
  uiTick(millis());
  if (check && !strcmp(check, "cloudcredit")) {
    const HarnessFb h = {s_fb, redrawAll, watchBox, watchedPx};
    return checkCloudCredit(h) ? 0 : 1;
  }
  if (check) return runCheck(check) ? 0 : 1;
  if (firstRun && !runFirstRunTo(firstRun)) return 1;

  if (shot) {
    if (!strcmp(screen, "settings")) uiShow(SCR_SETTINGS);
    else if (!strcmp(screen, "legend")) helpToggle();
    else if (!strcmp(screen, "tz")) {
      // Reaches SCR_PICKER through the real settings code path rather than a
      // harness-only shortcut, so what is rendered is what a tap produces.
      static const char* names[kTimezoneCount];
      for (int i = 0; i < kTimezoneCount; i++) names[i] = kTimezones[i].name;
      pickerOpen("TIME ZONE", names, kTimezoneCount,
                 tzIndexOf(g_set.tz.c_str()), nullptr);
    }
    for (int i = 0; i < 8; i++) { lv_timer_handler(); SDL_Delay(20); }
    if (tabName && !openTab(tabName)) {
      fprintf(stderr, "no settings tab %s\n", tabName);
      return 1;
    }
    uiTick(millis());
    lv_timer_handler();
    if (!strcmp(screen, "update") && !checkUpdateNotice()) {
      fprintf(stderr, "update notice check FAILED\n");
      return 1;
    }
    if (!strcmp(screen, "credit") && !checkCredit(s_fb, redrawAll)) {
      fprintf(stderr, "credit check FAILED\n");
      return 1;
    }
    // --screen map writes the base-map layer alone -- ground, tint, coverage
    // lens and the bezel engraved into it -- with no LVGL chrome on top.
    if (!strcmp(screen, "map")) {
      const uint16_t* m = fakeMapBuf();
      if (!m) { fprintf(stderr, "no map buffer\n"); return 1; }
      memcpy(s_fb, m, sizeof(s_fb));
    }
    const bool ok = writeBmp(shot);
    printf("%s %s (%s / %s)\n", ok ? "wrote" : "FAILED", shot, screen, scenarioName(s_scenario));
    return ok ? 0 : 1;
  }

  s_win = SDL_CreateWindow("AirRadar UI harness", SDL_WINDOWPOS_CENTERED,
                           SDL_WINDOWPOS_CENTERED, SCR_W, SCR_H, SDL_WINDOW_SHOWN);
  s_ren = SDL_CreateRenderer(s_win, -1, SDL_RENDERER_ACCELERATED);
  s_tex = SDL_CreateTexture(s_ren, SDL_PIXELFORMAT_RGB565,
                            SDL_TEXTUREACCESS_STREAMING, SCR_W, SCR_H);
  banner();

  bool run = true;
  uint32_t lastTick = 0;
  while (run) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_QUIT) run = false;
      if (e.type == SDL_KEYDOWN) {
        const SDL_Keycode k = e.key.keysym.sym;
        if (k == SDLK_q || k == SDLK_ESCAPE) run = false;
        else if (k >= SDLK_1 && k < SDLK_1 + SCN_COUNT) {
          s_scenario = k - SDLK_1;
          scenarioApply(s_scenario);
          printf("scenario: %s\n", scenarioName(s_scenario));
        } else if (k == SDLK_SPACE) {
          s_scenario = (s_scenario + 1) % SCN_COUNT;
          scenarioApply(s_scenario);
          printf("scenario: %s\n", scenarioName(s_scenario));
        } else if (k == SDLK_s) {
          writeBmp("shot.bmp");
          printf("wrote shot.bmp\n");
        } else if (k == SDLK_m) uiShow(SCR_MAIN);
        else if (k == SDLK_g)   uiShow(SCR_SETTINGS);
        else if (k == SDLK_SLASH) helpToggle();
      }
    }
    const uint32_t now = millis();
    if (now - lastTick >= AR_UI_TICK_MS) { uiTick(now); lastTick = now; }
    lv_timer_handler();
    present();
    SDL_Delay(5);
  }
  SDL_Quit();
  return 0;
}
