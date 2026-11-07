// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ============================================================
//  ui_scope.cpp — AirRadar v7 radar scope (centre element of SCR_MAIN)
//  Circular clipped map + range rings + crosshair + animated blip pool + ISS.
//
//  Threading: everything here runs in loop() context (core 1) — the only
//  context allowed to touch LVGL and g_tracks (see core/state.h).
//  Each blip lives in one invisible 34x34 "holder" container; position glides
//  animate the holder only, so glow/jet/rings/label always move together.
// ============================================================
#include <math.h>
#include <string.h>
#include "ui.h"
#include "../core/units.h"
#include "../core/tracks.h"
#include "../net/enrich.h"
#include "../net/maptiles.h"

// ---------- file-local geometry / look constants ----------
static const int SCOPE_X0     = SCOPE_CX - SCOPE_R;   // clip origin on screen
static const int SCOPE_Y0     = SCOPE_CY - SCOPE_R;
static const int SCOPE_D      = SCOPE_R * 2;
static const int RING_MID_D   = SCOPE_D * 2 / 3;
static const int RING_INNER_D = SCOPE_D / 3;
static const lv_opa_t RING_OPA_FULL  = 140;
static const lv_opa_t RING_OPA_MID   = 66;
static const lv_opa_t RING_OPA_INNER = 46;
static const lv_opa_t CROSS_OPA      = 120;
static const lv_opa_t TICK_OPA       = 200;
static const int   TICK_LEN      = 12;
// Compass letters sit this far from centre: inside the 12 px cardinal tick
// and the 9 px bezel majors, with air between.
static const int   ROSE_R        = SCOPE_R - 26;
static const float DIAG_45       = 0.70710678f; // sin/cos of 45 deg
static const int   RING_LBL_INSET = 14;         // range labels sit inside their ring
static const int   HOLDER_SZ    = 34;           // = glow / selection-ring size
static const int   HOLDER_HALF  = HOLDER_SZ / 2;
static const int   JET_SZ       = 26;           // img_jet, pivot at centre
static const int   MIL_BOX_SZ   = 30;
// ONE line, sized to a callsign. It used to be 118x28 to hold a second line
// ("FL330 · 147 km") that only the SELECTED target ever showed -- and both of
// those values sit in the Selected card in 22 px type, where they are far more
// legible than 11 px mono over a map. Dropping the line removed the redundancy
// AND the clipping: the box is now 9 monospace glyphs, which covers every ICAO
// flight id (max 7) and every registration fallback.
static const int   LBL_W        = 72;
static const int   LBL_H        = 14;           // one F_MONO11 line
static const lv_opa_t SEL_RING_OPA = 210;
// The credit has to be legible, not prominent -- it is a licence obligation,
// not a reading, so it takes the meta rank: C_MUTE, at FULL opacity. At 150
// it measured 1.48:1 against the ground under it (C-M2); desktop's
// `--screen credit` holds every line to 3:1.
static const lv_opa_t ATTRIB_OPA   = LV_OPA_COVER;
static const lv_opa_t MIL_BOX_OPA  = 170;
static const int   LBL_OFF_X    = HOLDER_SZ + 4; // label beside the jet
static const int   LBL_OFF_Y    = 10;
// The label sits on whichever side keeps it inside the disc. Targets in the
// eastern third used to have their callsign shaved by the clip container --
// and because the selected target carried the widest label, the failure landed
// on the element that most needs to look authoritative.
//
// Rule 12: the holder must BOUND its children, so supporting a left-side label
// means a symmetric holder. Sized from the blip centre outward, that is
// LBL_GAP + LBL_W each way. Net area against the old asymmetric box is +14%,
// because halving the height pays back most of the extra width -- but it IS an
// increase in per-glide invalidation and wants a /api/stalls check on hardware.
static const int   LBL_GAP      = LBL_OFF_X - HOLDER_HALF;   // 21 px from centre
// The holder must BOUND every child. lv_obj_move_to() invalidates only the
// holder's own rect (lv_obj_move_children_by shifts children without
// invalidating them), so a label hanging outside it left a stale ghost at the
// old position on every glide. That ghost used to be scrubbed by an unrelated
// 4 Hz full-scope repaint; once that was fixed the ghost would have shown.
// Bounding the children also lets us drop LV_OBJ_FLAG_OVERFLOW_VISIBLE, which
// forced LVGL to draw all 13 holders even for invalid areas they don't touch.
// The jet is rotated by heading, so its drawn bounding box is the 26 px image
// diagonal (~37 px), not 26 — at 45 deg it overflows the 34 px cluster box by
// ~1.4 px on each side. With OVERFLOW_VISIBLE gone the parent clips children,
// so the cluster gets a pad and the blip centre moves to HOLDER_CX.
static const int   CLUSTER_PAD  = 3;
// The blip centre inside the holder. X and Y are NOT the same any more: the
// holder became symmetric horizontally to allow a left-side label, but its
// height is unchanged, so reusing CX for the vertical placement would hoist
// every blip by 73 px.
static const int   HOLDER_CX    = LBL_GAP + LBL_W;
static const int   HOLDER_CY    = CLUSTER_PAD + HOLDER_HALF;
static const int   HOLDER_W     = 2 * HOLDER_CX;
static const int   HOLDER_H     = (CLUSTER_PAD + LBL_OFF_Y + LBL_H
                                     > 2 * CLUSTER_PAD + HOLDER_SZ)
                                    ? (CLUSTER_PAD + LBL_OFF_Y + LBL_H)
                                    : (2 * CLUSTER_PAD + HOLDER_SZ);
static const int   MOVE_EPS_PX  = 3;            // ignore sub-blip jitter
static const uint32_t BLINK_HALF_MS = 500;      // emergency blink half period
static const lv_opa_t COAST_OPA = 150;
static const lv_opa_t BLINK_HI  = 255;
static const lv_opa_t BLINK_LO  = 90;
static const int   ISS_W = 22, ISS_H = 12;      // img_iss dimensions (theme.h)
static const int   ISS_LBL_GAP  = 4;
static const uint32_t GESTURE_CLICK_GUARD_MS = 600; // swallow click after swipe
static const uint32_t POOL_WARN_MIN_MS = 5000;  // rate-limit pool-full log
// Label decluttering. Drawing a callsign on every blip produced an unreadable
// pile-up; "nearest N" was no better, because the nearest targets are by
// definition clustered around the centre of the scope. So the rule is spatial:
// walk targets nearest-first and grant a label only when nothing already
// labelled sits within LABEL_MIN_SEP_PX. Selection, watchlist and emergency
// are granted unconditionally and are seeded first so they win any contest.
// The clash test used to be isotropic -- dx^2 + dy^2 < 46^2 -- while the ink it
// protects is a wide, short rectangle: LBL_GAP + LBL_W across and one line
// tall. Wrong shape in BOTH directions, so two labels 60 px apart horizontally
// passed the test and overprinted, while labels that would have stacked
// perfectly well vertically were refused. The test is now the ink's own box.
static const int LABEL_CLASH_Y = LBL_H + 4;   // vertical band two labels share
// A range numeral is at most three monospace digits -- 24 px, not the 72 px of
// a callsign -- and it sits centred on its anchor. Testing it with the full
// LABEL_CLASH box treated it as if it were a callsign, which suppressed
// anything within 93 px on EITHER side. With three numerals reserved instead
// of two that started costing real callsigns (JZA239 vanished behind an "83"
// it was nowhere near). Test the numeral's own rectangle.
static const int NUM_HALF_W    = 14;            // "250" is 24 px; +2 margin
// The jet bitmap is 26 px square and sits centred on the track's position, so
// a label overlaps it when it comes within half that plus a small margin.
static const int GLYPH_HALF    = 15;
static const int GLYPH_CLASH_Y = (LBL_H + 26) / 2 + 2;
static const int NUM_CLASH_Y   = (LBL_H + 16) / 2 + 2;
static const int LABEL_MAX        = 8;    // ink ceiling regardless of spacing

// 45deg-NE centre offsets for the range labels (from container centre).
// F30: there are three rings and only two of them ever carried a number, so
// the innermost was a line with no meaning -- the one ring a reader is most
// likely to be judging a close-in target against.
static const int RING_LBL_FULL_OFF =
    (int)((SCOPE_R - RING_LBL_INSET) * DIAG_45);
static const int RING_LBL_MID_OFF =
    (int)((RING_MID_D / 2 - RING_LBL_INSET) * DIAG_45);
static const int RING_LBL_INNER_OFF =
    (int)((RING_INNER_D / 2 - RING_LBL_INSET) * DIAG_45);

// The range numerals, in clip coordinates: 45 deg NE of centre. They are ink
// on the same field, so they are avoided both by the declutter pass and by the
// side chooser below.
static const int   kRsvN = 3;
static const float kRsvX[kRsvN] = { (float)(SCOPE_R + RING_LBL_FULL_OFF),
                                    (float)(SCOPE_R + RING_LBL_MID_OFF),
                                    (float)(SCOPE_R + RING_LBL_INNER_OFF) };
static const float kRsvY[kRsvN] = { (float)(SCOPE_R - RING_LBL_FULL_OFF),
                                    (float)(SCOPE_R - RING_LBL_MID_OFF),
                                    (float)(SCOPE_R - RING_LBL_INNER_OFF) };

// ---------- blip pool ----------
struct Blip {
  bool      used;
  char      hex[8];
  lv_obj_t* holder;     // animated container; nullptr until first use
  lv_obj_t* glow;
  lv_obj_t* jet;
  lv_obj_t* lbl;
  lv_obj_t* selRing;
  lv_obj_t* milBox;
  int16_t   tgtX, tgtY; // container-local blip centre we last animated toward
  // Change caches — lv_obj_set_style_*/lv_label_set_text invalidate even when
  // the value is identical; skipping no-op writes is what stops the constant
  // scope repaints (visible as screen wiggle against the RGB-panel DMA).
  bool      cInit;      // false until the first style pass fills the caches
  uint16_t  cCol;       // recolor .full
  lv_opa_t  cOpa;
  int16_t   cAngle;
  bool      cGlowHid, cSelHid, cMilHid, cLblHid;
  bool      cLblWatch;
  bool      cLblLeft;   // label mirrored to the inboard side of the disc
  char      cLbl[16];
};
static Blip s_blips[AR_MAX_TRACKS];

static lv_obj_t* s_clip         = nullptr;   // circular clip container
static lv_obj_t* s_mapImg       = nullptr;
static lv_obj_t* s_attrib       = nullptr;   // tile provider credit, map layer only
static MapCredit s_attribFor    = MAPCR_NONE;   // whose credit s_attrib holds
static bool      s_issRaisePending = false;  // z-order fix deferred out of blipBuild
// B10. Blips are created LAZILY, so every newly seen aircraft lands above the
// range numerals and can sit on one -- the selection ring bisecting "250" was
// the observed case, and the 250 km ring is where cloud-radius traffic first
// appears, so it is the most likely one to be sat on. The numerals are the
// scale; chrome that explains the picture has to stay on top of the picture.
// Raised on the same deferred one-shot the ISS already uses, never inside
// blipCreateObjects -- lv_obj_move_foreground() invalidates the WHOLE parent
// and the parent here is the 424 px disc (rule 19).
static bool      s_numRaisePending = true;
static lv_obj_t* s_rangeLblMid  = nullptr;
static lv_obj_t* s_rangeLblIn   = nullptr;
static lv_obj_t* s_rangeLblFull = nullptr;
static lv_obj_t* s_issImg       = nullptr;
static lv_obj_t* s_issLbl       = nullptr;
static uint32_t  s_lastMapGen   = 0;
static int       s_lastRangeShown = -1;
static uint32_t  s_lastGestureMs  = 0;

// ============================================================
//  Small helpers
// ============================================================
// Change-cached on purpose. lv_obj_add_flag/clear_flag INVALIDATE the object
// unconditionally in LVGL 8.3 — they do not check whether the flag already had
// that value. scopeApplyMapImage() and scopeUpdateIss() call this every tick,
// so the unguarded version repainted the whole 392x392 map image ~4x/second
// (614 kpx/s, ~2.5 MB/s of extra PSRAM traffic) against a panel DMA that needs
// 25 MB/s continuous. That is the "wiggle", and it explains why it only ever
// appeared once a map image existed.
static inline void setHidden(lv_obj_t* o, bool hide) {
  if (hide == lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return;   // no-op write
  if (hide) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
  else      lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
}

// The map credit, centred in the gutter below the disc for however many lines
// its text has. Only ever called when the text changes.
static void attribPlace(const char* text) {
  int lines = 1;
  for (const char* p = text; *p; p++) lines += *p == '\n';
  const int gutterTop = SCOPE_Y0 + SCOPE_D;
  const int h = lines * lv_font_get_line_height(F_MONO11);
  lv_obj_align(s_attrib, LV_ALIGN_TOP_MID, 0, gutterTop + (SCR_H - gutterTop - h) / 2);
}

// Plain lv_objs are clickable+scrollable by default; decorations must not
// steal taps from the clip container.
static void makeInert(lv_obj_t* o) {
  lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
}

static lv_obj_t* makeRing(lv_obj_t* parent, int d, lv_color_t col,
                          lv_opa_t opa) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_set_size(o, d, d);
  lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(o, 1, 0);
  lv_obj_set_style_border_color(o, col, 0);
  lv_obj_set_style_border_opa(o, opa, 0);
  makeInert(o);
  lv_obj_center(o);
  return o;
}

static lv_obj_t* makeBar(lv_obj_t* parent, int x, int y, int w, int h,
                         lv_color_t col, lv_opa_t opa) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_set_pos(o, x, y);
  lv_obj_set_size(o, w, h);
  lv_obj_set_style_bg_color(o, col, 0);
  lv_obj_set_style_bg_opa(o, opa, 0);
  makeInert(o);
  return o;
}

static lv_obj_t* makeMicroLabel(lv_obj_t* parent, const char* txt,
                                lv_color_t col) {
  lv_obj_t* l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, F_MONO11, 0);
  lv_obj_set_style_text_color(l, col, 0);
  lv_label_set_text(l, txt);
  return l;
}

// ============================================================
//  Blip pool: create / acquire / place / style / release
// ============================================================
static void blipCreateObjects(Blip& b) {
  b.holder = lv_obj_create(s_clip);
  lv_obj_remove_style_all(b.holder);
  lv_obj_set_size(b.holder, HOLDER_W, HOLDER_H);
  lv_obj_add_flag(b.holder, LV_OBJ_FLAG_IGNORE_LAYOUT);
  lv_obj_add_flag(b.holder, LV_OBJ_FLAG_HIDDEN);
  makeInert(b.holder);

  // Every child is placed from the holder's top-left so the 34x34 glyph
  // cluster keeps occupying 0..HOLDER_SZ regardless of the holder's real size
  // — blipPlace() centres the blip by offsetting HOLDER_CX.
  b.glow = lv_img_create(b.holder);
  lv_img_set_src(b.glow, &img_glow);
  lv_obj_set_pos(b.glow, HOLDER_CX - HOLDER_HALF, CLUSTER_PAD);
  lv_obj_set_style_img_recolor_opa(b.glow, LV_OPA_COVER, 0);

  b.selRing = makeRing(b.holder, HOLDER_SZ, C_IVORY, SEL_RING_OPA);
  lv_obj_align(b.selRing, LV_ALIGN_TOP_LEFT,           // makeRing centres by default
               HOLDER_CX - HOLDER_HALF, CLUSTER_PAD);
  lv_obj_add_flag(b.selRing, LV_OBJ_FLAG_HIDDEN);

  b.milBox = lv_obj_create(b.holder);
  lv_obj_remove_style_all(b.milBox);
  lv_obj_set_size(b.milBox, MIL_BOX_SZ, MIL_BOX_SZ);
  lv_obj_set_style_bg_opa(b.milBox, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(b.milBox, 1, 0);
  lv_obj_set_style_border_color(b.milBox, C_IVORY, 0);
  lv_obj_set_style_border_opa(b.milBox, MIL_BOX_OPA, 0);
  makeInert(b.milBox);
  lv_obj_align(b.milBox, LV_ALIGN_TOP_LEFT,
               HOLDER_CX - MIL_BOX_SZ / 2,
               CLUSTER_PAD + (HOLDER_SZ - MIL_BOX_SZ) / 2);
  lv_obj_add_flag(b.milBox, LV_OBJ_FLAG_HIDDEN);

  b.jet = lv_img_create(b.holder);
  lv_img_set_src(b.jet, &img_jet);
  lv_obj_set_pos(b.jet, HOLDER_CX - JET_SZ / 2,
                        CLUSTER_PAD + (HOLDER_SZ - JET_SZ) / 2);
  lv_img_set_pivot(b.jet, JET_SZ / 2, JET_SZ / 2);
  lv_obj_set_style_img_recolor_opa(b.jet, LV_OPA_COVER, 0);

  b.lbl = makeMicroLabel(b.holder, "", C_IVORY2);
  lv_obj_set_pos(b.lbl, HOLDER_CX + LBL_GAP, CLUSTER_PAD + LBL_OFF_Y);
  lv_obj_set_size(b.lbl, LBL_W, LBL_H);        // fixed box: no SIZE_CONTENT growth
  lv_label_set_long_mode(b.lbl, LV_LABEL_LONG_CLIP);

  // ISS must stay the topmost scope layer even after a late holder is created,
  // but DO NOT reorder here. lv_obj_move_foreground -> lv_obj_move_to_index
  // ends with lv_obj_invalidate(PARENT), and the parent is s_clip -- the whole
  // 424x424 disc. Doing it per blip meant every newly seen aircraft repainted
  // the entire scope plus, via the count/nearest change, the Overview card:
  // ~200,000 px, 52% of the screen, ~120 ms. That was the intermittent glitch.
  // Defer it instead; scopeUpdateIss performs one raise, and only when the ISS
  // is actually on screen, which is a few passes a day rather than every time
  // a new aircraft appears.
  s_issRaisePending = true;
  s_numRaisePending = true;
}

// Find the slot already bound to hex, else bind the first free one.
// Returns slot index or -1 when the pool is full. isNew = freshly bound.
static int blipAcquire(const char* hex, bool& isNew) {
  int freeSlot = -1;
  for (int i = 0; i < AR_MAX_TRACKS; i++) {
    if (s_blips[i].used) {
      if (!strcmp(s_blips[i].hex, hex)) { isNew = false; return i; }
    } else if (freeSlot < 0) {
      freeSlot = i;
    }
  }
  if (freeSlot < 0) return -1;
  Blip& b = s_blips[freeSlot];
  if (!b.holder) blipCreateObjects(b);
  b.used = true;
  snprintf(b.hex, sizeof(b.hex), "%s", hex);
  isNew = true;
  return freeSlot;
}

static void blipAnimX(void* var, int32_t v) { lv_obj_set_x((lv_obj_t*)var, v); }
static void blipAnimY(void* var, int32_t v) { lv_obj_set_y((lv_obj_t*)var, v); }

static void blipGlide(lv_obj_t* o, lv_anim_exec_xcb_t cb, int32_t from,
                      int32_t to) {
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, o);
  lv_anim_set_values(&a, from, to);
  lv_anim_set_time(&a, AR_BLIP_GLIDE_MS);
  lv_anim_set_exec_cb(&a, cb);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_start(&a);
}

// Put the label on whichever side keeps it inside the disc. Called from
// blipPlace because that is where the screen position is known.
// Left edge of a label hung on `left`/right of a blip at clip-x `cx`.
static inline float lblX0(float cx, bool left) {
  return left ? (cx - LBL_GAP - LBL_W) : (cx + LBL_GAP);
}

// Would that label overlap the numeral at (nx,ny)? All values CLIP coords.
static bool lblHitsNumeral(float cx, float cy, float nx, float ny, bool left) {
  if (fabsf(ny - cy) > (float)NUM_CLASH_Y) return false;
  const float x0 = lblX0(cx, left);
  return (nx + NUM_HALF_W) > x0 && (nx - NUM_HALF_W) < (x0 + LBL_W);
}

// The side is decided ONCE, by the declutter pass, and carried here. It used
// to be recomputed per blip from the disc edge and the numerals alone, which
// knew nothing about the labels already placed -- so relaxing the numeral test
// immediately produced a flip straight into a neighbouring callsign. Whoever
// decides WHETHER a label appears has to decide WHERE, because the two
// questions share one answer: is there a free side.
static void blipLabelSide(Blip& b, bool left) {
  if (b.cInit && b.cLblLeft == left) return;      // change-cached: a no-op
  b.cLblLeft = left;                              //  set_pos still invalidates
  lv_obj_set_x(b.lbl, left ? (HOLDER_CX - LBL_GAP - LBL_W)
                           : (HOLDER_CX + LBL_GAP));
  lv_obj_set_style_text_align(b.lbl, left ? LV_TEXT_ALIGN_RIGHT
                                          : LV_TEXT_ALIGN_LEFT, 0);
}

// cx/cy = desired blip centre in clip-container coordinates.
static void blipPlace(Blip& b, int cx, int cy, bool isNew, bool lblLeft) {
  blipLabelSide(b, lblLeft);
  if (isNew) {
    lv_anim_del(b.holder, blipAnimX);
    lv_anim_del(b.holder, blipAnimY);
    lv_obj_set_pos(b.holder, cx - HOLDER_CX, cy - HOLDER_CY);
    lv_obj_clear_flag(b.holder, LV_OBJ_FLAG_HIDDEN);
    b.tgtX = (int16_t)cx;
    b.tgtY = (int16_t)cy;
    return;
  }
  int dx = cx - b.tgtX, dy = cy - b.tgtY;
  if (dx < 0) dx = -dx;
  if (dy < 0) dy = -dy;
  if (dx <= MOVE_EPS_PX && dy <= MOVE_EPS_PX) return;
  b.tgtX = (int16_t)cx;
  b.tgtY = (int16_t)cy;
  lv_anim_del(b.holder, blipAnimX);
  lv_anim_del(b.holder, blipAnimY);
  blipGlide(b.holder, blipAnimX, lv_obj_get_x(b.holder), cx - HOLDER_CX);
  blipGlide(b.holder, blipAnimY, lv_obj_get_y(b.holder), cy - HOLDER_CY);
}

static void blipSetLabel(Blip& b, const Track& t, bool selected, bool ranked,
                         bool coasting) {
  bool show = selected || (g_set.showLabels &&
                           (ranked || trackOnWatchlist(t) || sqIsEmergency(t.squawk)));
  if (!b.cInit || b.cLblHid != !show) {
    setHidden(b.lbl, !show);
    b.cLblHid = !show;
  }
  if (!show) return;
  // One line, always. The selected target used to get a second line carrying
  // its flight level and distance -- both of which the Selected card already
  // shows in 22 px tabular type a few hundred pixels away. On the scope they
  // were 11 px mono over a map, and they were what pushed the label past the
  // clip edge. The white selection ring is the marker; the card is the readout.
  // F27: a watchlist hit used to be marked by painting the callsign gold
  // (#ffd77a) -- barely separable from the altitude amber (#ffc061) that every
  // aircraft below 10,000 ft already wears, 20 px away. Two warm yellows on
  // 13 px text over a map whose own colour varies underneath them is not a
  // channel that can carry a distinction, and hue was being asked to mean two
  // unrelated things at once. Mark it by FORM instead -- brackets -- and hand
  // hue back to altitude.
  //
  // A2: the same argument, applied to the coast fade I added in F8. Dimming
  // the label alongside the glyph took it to a MEASURED 2.04:1 against the
  // map, where theme.h's own comment calls 1.9:1 "DECORATION ONLY -- never
  // text". Coasting is the state where the panel is showing a dead-reckoned
  // guess -- up to 13.9 km of fiction at 450 kt -- so it is exactly when a
  // reader needs the callsign in order to decide whether to believe it, and
  // it was the one state where the callsign could not be read.
  //
  // Stop spending contrast to say "estimated". The GLYPH keeps its fade,
  // which reads as depth and works; the label holds full opacity and takes a
  // leading "~" instead. Form, not ink -- it survives whatever the text
  // survives, and it is inside micro13's subset.
  // LBL_W is 72 px and micro13 is 8 px per glyph, so the label holds exactly
  // NINE characters. The two markers stack, so the room left for the callsign
  // itself depends on which are present -- truncate against that, not against
  // a fixed number, or a watched coasting 7-character callsign runs past the
  // holder and leaves a ghost when the blip moves (rule 12).
  static const int LBL_MAX_CH = LBL_W / 8;
  const bool watched = trackOnWatchlist(t);
  const char* name = t.flight[0] ? t.flight : t.hex;
  const int room = LBL_MAX_CH - (coasting ? 1 : 0) - (watched ? 2 : 0);
  char txt[16];
  snprintf(txt, sizeof(txt), "%s%s%.*s%s",
           coasting ? "~" : "", watched ? "[" : "",
           room, name, watched ? "]" : "");
  if (!b.cInit || strcmp(txt, b.cLbl) != 0) {
    strlcpy(b.cLbl, txt, sizeof(b.cLbl));
    lv_label_set_text(b.lbl, txt);
  }
  if (!b.cInit || watched != b.cLblWatch) {
    b.cLblWatch = watched;
    lv_obj_set_style_text_color(b.lbl, watched ? C_IVORY : C_IVORY2, 0);
  }
}

static void blipStyle(Blip& b, const Track& t, uint32_t nowMs, bool ranked,
                      bool nearest) {
  bool selected  = g_selHex[0] && !strcmp(t.hex, g_selHex);
  bool emergency = sqIsEmergency(t.squawk);
  // Signed: applyPending can stamp lastApiMs a hair AFTER our caller's nowMs;
  // unsigned math would underflow into "coasting" for a frame.
  bool coasting  = (int32_t)(nowMs - t.lastApiMs) > (int32_t)AR_STALE_TRACK_MS;

  uint8_t r, g, bl;
  altColorRGB(t.altFt, r, g, bl);
  lv_color_t col = emergency ? C_RED : lv_color_make(r, g, bl);
  if (!b.cInit || col.full != b.cCol) {
    b.cCol = col.full;
    lv_obj_set_style_img_recolor(b.jet, col, 0);
    lv_obj_set_style_img_recolor(b.glow, col, 0);
  }

  int angle = ((int)(t.trackDeg * 10.0f)) % 3600;
  if (angle < 0) angle += 3600;
  if (!b.cInit || (int16_t)angle != b.cAngle) {
    b.cAngle = (int16_t)angle;
    lv_img_set_angle(b.jet, angle);
  }

  // The label fades WITH the glyph. Only the glyph used to dim, so a coasting
  // target's callsign rendered byte-identical to a live one's -- the legend
  // promises "faded = position estimated" and half the mark was not keeping it.
  lv_opa_t jetOpa = coasting ? COAST_OPA : LV_OPA_COVER;
  if (emergency) jetOpa = ((nowMs / BLINK_HALF_MS) & 1) ? BLINK_HI : BLINK_LO;
  if (!b.cInit || jetOpa != b.cOpa) {
    b.cOpa = jetOpa;
    lv_obj_set_style_img_opa(b.jet, jetOpa, 0);
  }

  // Emphasis only. A 34 px halo on every blip merges into a smear once a dozen
  // targets are up -- and when everything is emphasised nothing is. Above ~12
  // tracks this also SHRINKS per-tick invalidation, so it pays for itself.
  const bool glowOn = !coasting && (selected || trackOnWatchlist(t) ||
                                    sqIsEmergency(t.squawk) || nearest);
  if (!b.cInit || b.cGlowHid != !glowOn) {
    b.cGlowHid = !glowOn;
    setHidden(b.glow, !glowOn);
  }
  if (!b.cInit || b.cSelHid != !selected) {
    b.cSelHid = !selected;
    setHidden(b.selRing, !selected);
  }
  if (!b.cInit || b.cMilHid != !t.mil) {
    b.cMilHid = !t.mil;
    setHidden(b.milBox, !t.mil);
  }
  blipSetLabel(b, t, selected, ranked, coasting);
  b.cInit = true;
}

static void blipRelease(Blip& b) {
  lv_anim_del(b.holder, blipAnimX);
  lv_anim_del(b.holder, blipAnimY);
  lv_obj_add_flag(b.holder, LV_OBJ_FLAG_HIDDEN);
  b.used = false;
  b.hex[0] = '\0';
  b.cInit = false;      // caches are stale for the next occupant of this slot
}

static void warnPoolExhausted(uint32_t nowMs) {
  static uint32_t lastWarn = 0;
  if (lastWarn && nowMs - lastWarn < POOL_WARN_MIN_MS) return;
  lastWarn = nowMs;
  Serial.println("[scope] blip pool exhausted - some targets not drawn");
}

// ============================================================
//  Events: tap-select + swipe-cycle
// ============================================================
static void refreshAfterSelect() {
  scopeUpdate(millis());
  cardsUpdate(millis());
  Track* sel = tracksSelected();
  if (sel) enrichRequestRoute(sel->hex, sel->flight);
}

static void scopeEventCb(lv_event_t* e) {
  lv_event_code_t code = lv_event_get_code(e);
  lv_indev_t* indev = lv_indev_get_act();
  if (!indev) return;

  if (code == LV_EVENT_GESTURE) {
    lv_dir_t dir = lv_indev_get_gesture_dir(indev);
    if (dir == LV_DIR_LEFT)       tracksSelectByOrder(+1);
    else if (dir == LV_DIR_RIGHT) tracksSelectByOrder(-1);
    else return;
    s_lastGestureMs = millis();
    refreshAfterSelect();
    return;
  }

  if (code == LV_EVENT_CLICKED) {
    // A swipe releases as a click too — don't let it clobber the selection.
    if (s_lastGestureMs && millis() - s_lastGestureMs < GESTURE_CLICK_GUARD_MS)
      return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    if (tracksSelectAtPixel(p.x, p.y)) refreshAfterSelect();
  }
}

// ============================================================
//  Build
// ============================================================
static void scopeBuildRingsAndCross() {
  makeRing(s_clip, SCOPE_D, C_RING, RING_OPA_FULL);
  makeRing(s_clip, RING_MID_D, C_RING, RING_OPA_MID);
  makeRing(s_clip, RING_INNER_D, C_RING, RING_OPA_INNER);
  // crosshair
  makeBar(s_clip, 0, SCOPE_R, SCOPE_D, 1, C_RING_DIM, CROSS_OPA);
  makeBar(s_clip, SCOPE_R, 0, 1, SCOPE_D, C_RING_DIM, CROSS_OPA);
  // N/E/S/W inner-edge ticks
  makeBar(s_clip, SCOPE_R, 0, 1, TICK_LEN, C_RING, TICK_OPA);
  makeBar(s_clip, SCOPE_D - TICK_LEN, SCOPE_R, TICK_LEN, 1, C_RING, TICK_OPA);
  makeBar(s_clip, SCOPE_R, SCOPE_D - TICK_LEN, 1, TICK_LEN, C_RING, TICK_OPA);
  makeBar(s_clip, 0, SCOPE_R, TICK_LEN, 1, C_RING, TICK_OPA);
}

static void scopeBuildRangeLabels() {
  // C_DIM, not C_FAINT. theme.h annotates C_FAINT "DECORATION ONLY -- never
  // text (1.9:1)", and these two numerals are the ONLY thing telling you whether
  // a blip 100 px out is 40 km or 200 km away. Over the map they had effectively
  // vanished. 1.99:1 -> 5.65:1.
  s_rangeLblFull = makeMicroLabel(s_clip, "", C_DIM);
  lv_obj_align(s_rangeLblFull, LV_ALIGN_CENTER, RING_LBL_FULL_OFF,
               -RING_LBL_FULL_OFF);
  s_rangeLblMid = makeMicroLabel(s_clip, "", C_DIM);
  lv_obj_align(s_rangeLblMid, LV_ALIGN_CENTER, RING_LBL_MID_OFF,
               -RING_LBL_MID_OFF);
  s_rangeLblIn = makeMicroLabel(s_clip, "", C_DIM);
  lv_obj_align(s_rangeLblIn, LV_ALIGN_CENTER, RING_LBL_INNER_OFF,
               -RING_LBL_INNER_OFF);
}

static void scopeUpdateRangeLabels() {
  if (g_set.rangeKm == s_lastRangeShown) return;
  s_lastRangeShown = g_set.rangeKm;
  lv_label_set_text_fmt(s_rangeLblFull, "%d", unitsDistI((float)g_set.rangeKm));
  lv_label_set_text_fmt(s_rangeLblMid, "%d",
                        unitsDistI(g_set.rangeKm * 2.0f / 3.0f));
  lv_label_set_text_fmt(s_rangeLblIn, "%d",
                        unitsDistI(g_set.rangeKm / 3.0f));
}

// The numerals are change-cached against the RANGE, so flipping km -> mi
// leaves them stale: the range did not move, only the unit did. Drop the
// cache and re-run.
void scopeRelabelRings() { s_lastRangeShown = -1; scopeUpdateRangeLabels(); }

static void scopeBuildIss() {
  s_issImg = lv_img_create(s_clip);
  lv_img_set_src(s_issImg, &img_iss);
  lv_obj_add_flag(s_issImg, LV_OBJ_FLAG_HIDDEN);
  s_issLbl = makeMicroLabel(s_clip, "ISS", C_IVORY2);
  lv_obj_add_flag(s_issLbl, LV_OBJ_FLAG_HIDDEN);
}

void scopeBuild(lv_obj_t* parent) {
  memset(s_blips, 0, sizeof(s_blips));
  s_lastMapGen = 0;
  s_lastRangeShown = -1;

  // Full-bleed base map on the screen root, behind everything. It is dimmed to
  // MAP_DIM_PCT outside the range circle by the resampler, so the disc still
  // reads as the edge of receiver coverage and the cards can stay opaque.
  s_mapImg = lv_img_create(parent);
  lv_obj_set_pos(s_mapImg, 0, 0);
  lv_obj_add_flag(s_mapImg, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_background(s_mapImg);

  // B5. AR_TILE_ATTRIB has existed in config.h since the map landed and a
  // full-source grep found only its own definition -- it was never drawn.
  // The tile provider's terms ask for visible attribution (Esri's since
  // v7.3.0, CARTO's before) and this project ships a public one-click
  // installer, so that is a licence problem rather than a design one.
  //
  // It goes in the 28-row gutter below the disc (rows 452-479), between the
  // cards' boxes (x 12-179 and 620-787). Esri's whole copyrightText is two
  // lines there (C-M1): 37 and 40 characters at 8 px, so a 320 x 26 box at
  // x 240-559, rows 453-478 -- 60 px clear of each card. desktop's
  // `--screen credit` checks exactly those numbers, computed from config.h.
  // One static label, no per-frame cost, change-cached text and visibility,
  // and 7-bit ASCII ("(c)": font_micro13 has no copyright sign).
  s_attrib = makeMicroLabel(parent, AR_TILE_ATTRIB, C_MUTE);
  lv_obj_set_style_text_opa(s_attrib, ATTRIB_OPA, 0);
  lv_obj_set_style_text_align(s_attrib, LV_TEXT_ALIGN_CENTER, 0);
  attribPlace(AR_TILE_ATTRIB);
  lv_obj_add_flag(s_attrib, LV_OBJ_FLAG_HIDDEN);

  s_clip = lv_obj_create(parent);
  lv_obj_remove_style_all(s_clip);
  lv_obj_set_pos(s_clip, SCOPE_X0, SCOPE_Y0);
  lv_obj_set_size(s_clip, SCOPE_D, SCOPE_D);
  // Transparent, and NO clip_corner. Nothing needs clipping — scopeToScreen()
  // rejects anything beyond the range ring, so a blip can never leave the
  // circle — and clip_corner made LVGL answer COVER_CHECK with MASKED, which
  // forced every invalidation inside the scope to redraw from the screen root.
  lv_obj_set_style_bg_opa(s_clip, LV_OPA_TRANSP, 0);
  lv_obj_clear_flag(s_clip, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(s_clip, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(s_clip, scopeEventCb, LV_EVENT_CLICKED, nullptr);
  lv_obj_add_event_cb(s_clip, scopeEventCb, LV_EVENT_GESTURE, nullptr);

  scopeBuildRingsAndCross();
  scopeBuildRangeLabels();
  scopeUpdateRangeLabels();
  scopeBuildIss();

  // S1: the compass rose. "N" used to hang alone ABOVE the disc, an orphan
  // with no siblings and no scale -- the panel could show you that something
  // was north-east but never that it was on 038. It joins the three others
  // INSIDE the ring now, on the crosshair, at one radius: four marks reading
  // as one system with the engraved bearing scale (ui/bezel.cpp) rather than
  // one mark reading as a leftover. There is no room outside the disc anyway
  // -- the cards leave 4 px on each flank.
  static const char* kRose[4] = {"N", "E", "S", "W"};
  static const int   kRoseDX[4] = {0, 1, 0, -1};
  static const int   kRoseDY[4] = {-1, 0, 1, 0};
  for (int i = 0; i < 4; i++) {
    lv_obj_t* l = makeMicroLabel(s_clip, kRose[i], C_DIM);
    lv_obj_align(l, LV_ALIGN_CENTER, kRoseDX[i] * ROSE_R, kRoseDY[i] * ROSE_R);
  }
}

// ============================================================
//  Update
// ============================================================
static void scopeUpdateIss() {
  if (!s_issImg) return;
  // Snapshot under the mux: issTask rewrites these doubles on core 0 and a
  // torn 64-bit read here would place the glyph at a bogus position.
  IssState iss;
  portENTER_CRITICAL(&g_dataMux);
  iss = g_iss;
  portEXIT_CRITICAL(&g_dataMux);
  float sx = 0, sy = 0;
  bool show = g_set.issEn && iss.valid &&
              scopeToScreen(iss.lat, iss.lon, sx, sy);
  if (show) {
    int lx = (int)lroundf(sx) - SCOPE_X0;
    int ly = (int)lroundf(sy) - SCOPE_Y0;
    lv_obj_set_pos(s_issImg, lx - ISS_W / 2, ly - ISS_H / 2);
    lv_obj_set_pos(s_issLbl, lx + ISS_W / 2 + ISS_LBL_GAP, ly - ISS_H / 2);
  }
  setHidden(s_issImg, !show);
  setHidden(s_issLbl, !show);
  // Restore z-order at most once per update, and only while visible -- raising
  // a hidden object costs a full-disc invalidate and buys nothing.
  if (show && s_issRaisePending) {
    lv_obj_move_foreground(s_issImg);
    lv_obj_move_foreground(s_issLbl);
    s_issRaisePending = false;
  }
}

void scopeUpdate(uint32_t nowMs) {
  if (!s_clip) return;
  scopeUpdateRangeLabels();

  if (s_numRaisePending) {
    s_numRaisePending = false;
    lv_obj_move_foreground(s_rangeLblFull);
    lv_obj_move_foreground(s_rangeLblMid);
    lv_obj_move_foreground(s_rangeLblIn);
  }

  bool seen[AR_MAX_TRACKS] = {false};

  // ---- decide which targets get a callsign, and on which side ----
  bool  ranked[AR_MAX_TRACKS]  = {false};
  bool  lblLeft[AR_MAX_TRACKS] = {false};
  // Every drawable glyph's centre, in CLIP coordinates, so the label pass can
  // avoid other aircraft as well as chrome. Built once here rather than
  // recomputed inside the O(n^2) side test.
  float gx[AR_MAX_TRACKS], gy[AR_MAX_TRACKS];
  int   gIdx[AR_MAX_TRACKS], nGlyph = 0;
  for (int oi = 0; oi < g_orderN; oi++) {
    const int idx = g_orderIdx[oi];
    float sx = 0, sy = 0;
    if (!scopeToScreen(g_tracks[idx].lat, g_tracks[idx].lon, sx, sy)) continue;
    gx[nGlyph] = sx - SCOPE_X0; gy[nGlyph] = sy - SCOPE_Y0;
    gIdx[nGlyph] = idx; nGlyph++;
  }
  // Placed label rectangles, in CLIP coordinates: [rx0, rx0+LBL_W] x ry.
  float rx0[LABEL_MAX], ry[LABEL_MAX];
  int   nLbl = 0;
  // The range numerals are ink on the same field and were never in the clash
  // test, so a callsign could land straight on top of one -- which only became
  // obvious once they stopped being C_FAINT and could actually be seen. They
  // sit at 45 deg NE of centre, and they are RESERVED rather than counted:
  // LABEL_MAX is a budget for callsigns, not for chrome.
  // kRsv* are CLIP coordinates; this loop works in SCREEN coordinates, so the
  // comparison has to be made in one space. Getting this wrong produced a
  // spurious clash that silently cost a label.
  // A numeral only suppresses a callsign if BOTH sides are blocked --
  // blipLabelSide will flip to the free one, exactly as it does at the disc
  // edge. Testing one side made the numerals far more expensive than they are.
  for (int pass = 0; pass < 2; pass++) {
    for (int oi = 0; oi < g_orderN && nLbl < LABEL_MAX; oi++) {
      int idx = g_orderIdx[oi];
      const Track& t = g_tracks[idx];
      if (ranked[idx]) continue;
      bool must = (g_selHex[0] && !strcmp(t.hex, g_selHex)) ||
                  trackOnWatchlist(t) || sqIsEmergency(t.squawk);
      if (pass == 0 && !must) continue;        // pass 0 seeds the must-haves
      float sx = 0, sy = 0;
      if (!scopeToScreen(t.lat, t.lon, sx, sy)) continue;
      const float cxL = sx - SCOPE_X0, cyL = sy - SCOPE_Y0;

      // Try the right, then the left. A side is blocked by the disc edge, by
      // a range numeral, or by a label already placed on this pass.
      // B3 + B11. Two blockers, and they are NOT equivalent.
      //
      // edgeBad: the label would run past the clip container, which DELETES
      //   characters -- "SWR9999" rendered as "SWR99", cut mid-glyph, with no
      //   ellipsis. Unrecoverable.
      // inkBad:  the label would overlap a range numeral, another label, or
      //   another aircraft's glyph. Untidy, but everything stays readable.
      //
      // The old code merged them, so a must-have label with both sides
      // "blocked" fell through to `left = blocked[0] && !blocked[1]` -> false
      // -> the RIGHT, which in the failing case was the side blocked by the
      // edge. The one label the system promises to draw whatever happens was
      // the one it amputated. Ranked now: for a must-have, an ink collision
      // always beats losing characters.
      //
      // B11: the pass tested the disc edge, the numerals and labels already
      // placed -- never the 26 px glyph boxes of OTHER aircraft, whose screen
      // positions it is already computing in this very loop. Consequences were
      // visible in two renders: a label drawn straight through three jets, and
      // a label sitting 12 px from its own aircraft and 27 px from a different
      // unlabelled one, which reads as labelling the wrong plane. A callsign
      // whose ownership is ambiguous is worse than no callsign.
      bool edgeBad[2], inkBad[2];
      for (int si = 0; si < 2; si++) {
        const bool left = (si == 1);
        const float x0 = lblX0(cxL, left);
        edgeBad[si] = (x0 < 2.0f) || (x0 + LBL_W > (float)(SCOPE_D - 2));
        bool bad = false;
        for (int k = 0; k < kRsvN && !bad; k++)
          bad = lblHitsNumeral(cxL, cyL, kRsvX[k], kRsvY[k], left);
        for (int k = 0; k < nLbl && !bad; k++)
          bad = fabsf(ry[k] - cyL) < (float)LABEL_CLASH_Y &&
                (rx0[k] < x0 + LBL_W) && (x0 < rx0[k] + LBL_W);
        // Other aircraft. O(n) with n <= AR_MAX_TRACKS, once per scope tick,
        // not per frame.
        for (int k = 0; k < nGlyph && !bad; k++) {
          if (gIdx[k] == idx) continue;                  // its own glyph
          bad = fabsf(gy[k] - cyL) < (float)GLYPH_CLASH_Y &&
                (gx[k] + GLYPH_HALF > x0) && (gx[k] - GLYPH_HALF < x0 + LBL_W);
        }
        inkBad[si] = bad;
      }
      const bool blocked0 = edgeBad[0] || inkBad[0];
      const bool blocked1 = edgeBad[1] || inkBad[1];
      if (!must && blocked0 && blocked1) continue;
      bool left;
      if (!blocked0)                      left = false;  // right is clean
      else if (!blocked1)                 left = true;   // left is clean
      else if (edgeBad[0] && !edgeBad[1]) left = true;   // must-have: ink beats edge
      else                                left = false;

      ranked[idx]  = true;
      lblLeft[idx] = left;
      rx0[nLbl] = lblX0(cxL, left); ry[nLbl] = cyL; nLbl++;
    }
  }

  for (int i = 0; i < AR_MAX_TRACKS; i++) {
    const Track& t = g_tracks[i];
    if (!t.valid || !trackPassesFilters(t)) continue;
    float sx = 0, sy = 0;
    if (!scopeToScreen(t.lat, t.lon, sx, sy)) continue;

    bool isNew = false;
    int slot = blipAcquire(t.hex, isNew);
    if (slot < 0) { warnPoolExhausted(nowMs); continue; }
    seen[slot] = true;

    Blip& b = s_blips[slot];
    blipPlace(b, (int)lroundf(sx) - SCOPE_X0, (int)lroundf(sy) - SCOPE_Y0,
              isNew, lblLeft[i]);
    // This loop walks track SLOTS, so "nearest" is the slot g_orderIdx[0]
    // names -- g_orderIdx is the distance-sorted index, not this loop's cursor.
    const bool isNear = (g_orderN > 0 && g_orderIdx[0] == i);
    blipStyle(b, t, nowMs, ranked[i], isNear);
  }

  for (int i = 0; i < AR_MAX_TRACKS; i++)
    if (s_blips[i].used && !seen[i]) blipRelease(s_blips[i]);

  scopeUpdateIss();
}

// ============================================================
//  Map image swap-in
// ============================================================
void scopeApplyMapImage() {
  if (!s_mapImg) return;
  uint32_t gen = mapGeneration();
  const lv_img_dsc_t* img = mapImage();
  if (gen != s_lastMapGen && img != nullptr) {
    lv_img_set_src(s_mapImg, img);
    lv_obj_invalidate(s_mapImg);   // same dsc pointer may carry fresh pixels
    s_lastMapGen = gen;
    Serial.printf("[scope] map gen %lu applied\n", (unsigned long)gen);
  }
  bool haveImg = (lv_img_get_src(s_mapImg) != nullptr);
  const bool mapShown = g_set.mapEn && haveImg;
  setHidden(s_mapImg, !mapShown);
  if (!s_attrib) return;
  // Credit whoever made the pixels on screen (C-L1): a kept older-recipe
  // file is CARTO's until the first verified fetch replaces it. Text changes
  // only when the owner does -- change-cached, like every dynamic write.
  const MapCredit credit = mapShown ? mapImageCredit() : MAPCR_NONE;
  if (credit != MAPCR_NONE && credit != s_attribFor) {
    const char* text = credit == MAPCR_LEGACY ? AR_TILE_ATTRIB_LEGACY : AR_TILE_ATTRIB;
    lv_label_set_text_static(s_attrib, text);
    attribPlace(text);                 // one line or two: re-centre in the gutter
    s_attribFor = credit;
  }
  setHidden(s_attrib, credit == MAPCR_NONE);
}
