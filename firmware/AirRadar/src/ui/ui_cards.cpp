// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ui_cards.cpp — SCR_MAIN cards: Overview, Selected, Time, Settings button,
// weather pill, range pill. Realizes the browser-verified 800x480 mock.
// Loop context only (state.h threading contract): reads g_tracks helpers,
// g_set, g_wx; writes g_timeSynced. All texts cached in static bufs so
// lv_label_set_text is skipped when unchanged (250 ms refresh cadence).
#include <time.h>
#include <math.h>
#include <string.h>
#include <ctype.h>
#include "ui.h"
#include "../core/units.h"
#include "spark.h"
#include "brandcolor.h"
#include "../core/tracks.h"
#include "../net/logos.h"
#include "../logic/feed_policy.h"

// ============================================================
//  Layout constants (content coords)
// ============================================================
// LVGL's content box subtracts the BORDER as well as the padding, and st_card
// has both: pad_all 16 and border_width 1. CONTENT_W counted only the padding,
// so it was 136 where the container actually clips at 134 -- every element
// positioned from CONTENT_W sat 2 px too far right and lost its last two
// columns. On text that shaved the final antialiased column off a "3" or a
// degree sign; on the operator tile it removed the box's right edge outright,
// which is what made it visible. The corner arcs survived because they curve
// inward from the edge being cut.
//
// Found on the panel, not in the harness: both render the same framebuffer, so
// the bug was in every screenshot all along -- what it needed was someone
// looking at the glass who knew the box was supposed to be closed.
static const int CARD_PAD     = 16;            // st_card pad_all
static const int CARD_BORDER  = 1;             // st_card border_width
static const int CONTENT_W    = CARD_W - 2 * CARD_PAD - 2 * CARD_BORDER;  // 134

// Overview card
static const int OV_HOME_Y    = 0;             // weather row
static const int OV_DATE_Y    = 34;
// The weather row is 136 px carrying six elements, so every one of them is
// measured rather than hoped at (rule 13). LVGL rounds each glyph advance to
// whole pixels ((adv_w + 8) >> 4, lv_font_fmt_txt.c:177), so the numbers below
// are exact. Two readings, each a VALUE in font_body18 and a QUALIFIER in
// font_micro13 — that pairing is the row's whole grammar:
//
//    0 ..  16   weather icon
//   18 ..  49   temperature, worst case "-40" = 31 px
//   51 ..  67   unit, "°C"/"°F" = 2 x 8 px (micro13 is monospace)
//                       ... right-aligned at 136, laid out right to left ...
//        16     wind icon
//        16     cardinal, worst case "NW"
//        29     speed, worst case "120"
//
// It only fits because the icons came down from 22 px and the temperature
// from font_val22 (which needed 42 px for "-40") — at the old sizes the worst
// case wanted 187 px and the degree sign sat on top of the wind glyph. Both
// icons are the same size on purpose; they are peers.
//
// The wind block's internal gaps are the one thing NOT fixed. Sized flat they
// are wrong at both ends: 2 px makes "W 8" read as one token on the ordinary
// day the row spends 99% of its life in, and 6 px does not fit -40°/120 km/h.
// So they take what the two readings leave behind, clamped — 6 px normally,
// squeezing to 2 in the blizzard, where the blocks still clear by 4 px.
static const int WX_ICON_PX   = 16;   // must match WX_PX in tools/genassets.py
static const int OV_TEMP_X    = 18;
static const int OV_UNIT_GAP  = 2;    // number -> "°C"
static const int OV_TOKEN_GAP    = 3;   // inside a group: icon-dir, dir-speed
// Between the two groups. 8 when F35 set it, because nothing then marked
// where the wind group began and the gutter was the only separator. The wind
// pictogram now does that job -- it is a distinct non-text shape with its own
// internal padding -- so 4 px of true gap reads as clearly as 8 did, and the
// difference is exactly what lets the icon stay in the ordinary metric case
// instead of being shed 99% of the time. Below this the ICON goes, not the
// unit: the direction beside it already says the reading is wind.
static const int OV_GUTTER_MIN   = 4;
static const int OV_HAIR1_Y   = 62;
// The hero group (numeral + IN RANGE) is CENTRED in whatever the alert rows
// leave, not pinned at a fixed y. Both alert slots are usually empty, so a
// fixed layout left a 49 px hole under IN RANGE in the state the card spends
// almost all its life in -- and the eye reads that as something missing, not
// as breathing room. No static y can fix it: the band has to hold 132 px of
// content in 158 px, and the slack has to go somewhere.
//
// Recentring moves two objects and only when the alert count actually changes,
// so it is not a per-tick cost.
static const int OV_BAND_TOP  = 70;            // just under the first hairline
static const int OV_GROUP_H   = 77;            // hero 56 + gap + IN RANGE 13
static const int OV_COUNT_Y   = 90;            // fallback / build-time position
static const int OV_INRANGE_Y = 154;           // stacked UNDER the numeral
static const int OV_COAST_Y   = 174;           // same face as IN RANGE
// The pill's bottom edge used to land exactly on OV_HAIR2_Y -- zero clearance,
// so it absorbed the divider and read as the third line of the count block,
// while the nearest thing below the rule was a DIFFERENT aircraft. 8 px of
// clear card above and below now.
static const int OV_EMERG_Y   = 188;
static const int OV_EMERG_H   = 26;
static const int OV_HAIR2_Y   = 222;
// D2. The sparkline shares the alert slot rather than taking new space: the
// hero band's apparent slack is centring room (proved when D1 tried to move
// OV_HAIR2_Y and collided the hero into the coast row). So it shows only when
// nothing is wrong, which is also when it is worth looking at -- and when
// something IS wrong the alert takes the space back.
static const int OV_SPARK_H   = 20;
static const int OV_SPARK_W   = 120;
static const int OV_SPARK_Y   = OV_HAIR2_Y - 8 - OV_SPARK_H;
static const int OV_NEAR_Y    = 228;           // "NEAREST" key
static const int OV_NEARNAME_Y= 246;           // callsign, larger
static const int OV_NEARD_Y   = 272;           // distance, left, lighter face
// D1: the approach line. OV_HAIR2_Y could not move up to make room -- COASTING
// and the emergency strip are bottom-anchored to it and the hero is centred
// above them, so anything below 213 collides the hero into the coast row.
// The 18 px came out of this block's own internal gaps instead.
static const int OV_NEARCPA_Y = 294;
// Below this ground speed a "time to closest approach" is noise -- a hovering
// helicopter or a taxiing aircraft produces minutes that swing wildly.
static const float CPA_MIN_GS_KT = 40.0f;
static const int   CPA_MAX_MIN   = 60;   // beyond an hour it is not an approach

static const int OV_HAIR3_Y   = 312;
static const int OV_FEED_Y    = 262;
static const int OV_SRC_Y     = 322;           // single status row
static const int OV_DOT_D     = 7;             // live dot
static const int RAMP_W       = 46;            // altitude ramp bars
static const int RAMP_H       = 5;
static const int RAMP_DY      = -16;           // bar offset above its label

// Selected card
static const int SEL_TILE_Y   = 2;
static const int SEL_TILE_S   = 36;
// The cached logo bitmap is rendered at exactly this size; if they drift the
// image overflows the tile and clip_corner shaves its edges.
static_assert(SEL_TILE_S == LOGO_PX, "logo bitmap must match the tile size");
// The card had FOUR elements on THREE left edges in its top 130 px: tile at 0,
// callsign and operator at 42, route centred, airframe back at 0. The left rag
// was visible in every state and the centred route made it worse, being the
// largest element and the only symmetrical one.
//
// The tile now sits top-RIGHT as a corner brand mark -- which is what a
// monogram is -- and every piece of text rags at 0.
//
// NOT promoting the callsign to font_id28 with the freed space, though the
// review proposed it: the tile still occupies this row, so the callsign gets
// 96 px, and "ACA184" measures 109 in id28 (SWR9999 is 136). The premise that
// it would gain the full 136 px was wrong. It stays font_val22.
static const int SEL_TEXT_X   = 0;
static const int SEL_TILE_X   = CONTENT_W - SEL_TILE_S;   // 100
static const int SEL_TEXT_W   = SEL_TILE_X - 6;           // clear of the tile
static const int SEL_OP_Y     = 26;
static const int SEL_ROUTE_Y  = 66;
static const int SEL_ROUTE_H  = 32;
static const int SEL_FRAME_Y  = 108;
static const int SEL_IDENT_Y  = 130;
static const int SEL_HAIR_Y   = 154;
static const int SEL_GRID_Y1  = 164;
static const int SEL_GRID_Y2  = 212;
static const int SEL_VAL_DY   = 14;            // key -> value offset in a grid cell
// Columns are RIGHT-aligned, not left-aligned at a shared x. The old
// SEL_COL2_X = 75 was solved as an arithmetic feasibility problem -- "3.8 px
// slack in col1" -- and 3.8 px between two 22 px tabular numerals is not a
// gutter, it is a kerning accident: "FL330 472" read as one number.
//
// Measured worst cases in font_val22 (rounded per glyph as LVGL does):
//   col1  ALT "45000" / V-S "-3072" 70 · DIST "119.9" 62 · key "V/S fpm" 56
//   col2  SQK "7700" 56 · HDG "359°" 52 · SPD "999" 42 · key "SPD kt" 48
// Right edges at 70 and 136 therefore clear every combination, and because the
// figures are tabular the units digits stack into a true column down all three
// rows. Gutter: 24 px typical, 10 px worst (DIST+SQK), against 3.8 px before.
// Column 2 is sized by its WIDEST reading, not by whatever is left over. A
// 4-digit squawk in F_M20 needs 56 px; deriving the column from a fixed left
// edge meant the CONTENT_W correction took 2 px off it and "7700" wrapped onto
// a second line. Size the column, then place it against the right edge.
static const int SEL_COL1_W   = 70;                            // 0..70
static const int SEL_COL2_W   = 56;                            // "7700" / "-999"
static const int SEL_COL2_X2  = CONTENT_W - SEL_COL2_W;        // 78
static_assert(SEL_COL2_X2 - SEL_COL1_W >= 6, "columns must keep a gutter");
// Solved, not guessed. font_val22 has tabular figures frozen in, so the MINUS
// SIGN is 14.25 px -- exactly a digit -- and "-3072" is 5x14.25 = 71.2 px. The
// two widest values in the grid are ALT "45000" and V/S "-3072", both 71.2 px.
// With V/S in column 2 the constraints were unsatisfiable: row 1 needs col2 to
// start at >=71.2 so ALT clears SPD, row 2 needed it at <=64.8 so V/S fits
// before the content edge. Hence the clipped digit. Swapping HDG and V/S puts
// both 71.2 px values in column 1, where they occupy DIFFERENT ROWS and never
// compete. 75 balances the leftover: 3.8 px slack in col1, 4.0 px in col2.
static const int SEL_GRID_Y3  = 260;           // DIST / SQK, same grid as above
static const int SEL_HAIR2_Y  = 308;           // separates the status line
static const int SEL_LIVE_Y   = 320;
static const int SEL_DOT_D    = 7;             // LIVE dot diameter

// Semantics
static const int      FL_TRANSITION_FT = AR_FL_TRANSITION_FT;
static const int      CLIMB_STRONG_FPM = 300;    // colored climb/descent
static const uint32_t EMERG_BLINK_MS   = 500;

// Recolor hex strings for the range pill (mirror C_DIM / C_CY in theme.h)
// The chevrons are the range pill's whole affordance -- the vessel now matches
// the clock card beside it, so nothing else says "this one is a control".
static const int RNG_CHEV_INSET = 16;

// ============================================================
//  Widgets + caches
// ============================================================
static bool s_built = false;

// Overview
static lv_obj_t *s_ovCount, *s_ovInRange, *s_ovHeard, *s_ovFiltered;
// font_hero56: ofs_x is 6 for '1' and 3-4 for every other digit.
static const int HERO_ONE_KERN = 2;
static int s_heroX = 0;
static lv_obj_t *s_ovEmergBox, *s_ovEmergLbl, *s_ovEmergSqk;
static lv_obj_t *s_ovSpark, *s_ovSparkKey, *s_ovNear, *s_ovNearD, *s_ovNearCpa, *s_ovFeed, *s_ovSrc, *s_ovDot;
static char s_bufCount[8], s_bufHeard[24], s_bufEmerg[24], s_bufEmergSqk[8];
static char s_bufFiltered[16], s_bufWunit[6], s_bufCpa[20];
static const lv_opa_t LOGO_DIM_OPA = 64;   // 25%: white 255 -> ~193
static bool s_sqkBoxed = false;
static lv_color_t s_colChL = {0}, s_colChR = {0};
// Whether the wind pictogram fits alongside the wind UNIT. Owned by the layout
// block in updateWeatherPill(), read by the visibility block above it -- the
// two used to set the same flag independently, so the visibility pass re-showed
// an icon the layout pass had hidden and it landed back at its build position,
// on top of "KMH" (CLAUDE.md rule 25, same shape, different property).
static bool s_windIconFits = true;
static char s_bufNear[12], s_bufNearD[24], s_bufFeed[12], s_bufSrc[24];
static lv_color_t s_colSrc = {};
static lv_color_t s_colCount = {};
static int        s_heroY = -1;
static lv_opa_t   s_emergOpa = 0;

// Selected
static lv_obj_t *s_selCont, *s_selEmpty;
static lv_obj_t *s_selTile, *s_selIni, *s_selLogoImg, *s_selCallsign, *s_selOp;
static lv_obj_t *s_selDistKey = nullptr;   // "DIST km" / "DIST mi"
static const lv_img_dsc_t* s_selLogoShown = nullptr;   // change cache for the tile
static lv_obj_t *s_selRoute, *s_selOrigin, *s_selDest;
static lv_obj_t *s_selFrame, *s_selIdent, *s_selMil;
static lv_obj_t *s_selAlt, *s_selSpd, *s_selHdg, *s_selClimb;
static lv_obj_t *s_selDist, *s_selSqk, *s_selDot, *s_selLive;
static char s_bufCall[12], s_bufOwnOp[24] = "\x01";   // sentinel forces 1st pass
static char s_bufOrigin[8], s_bufDest[8], s_bufFrame[36], s_bufIdent[28];
static char s_bufAlt[16], s_bufSpd[16], s_bufHdg[16], s_bufClimb[16];
static char s_bufDist[24], s_bufSqk[8], s_bufLive[20];
static lv_color_t s_colAlt = {}, s_colClimb = {}, s_colSqk = {};
static lv_color_t s_colSpd = {}, s_colHdg = {};
static lv_color_t s_colLive = {}, s_colLiveDot = {};
static lv_color_t s_colOrigin = {}, s_colDest = {};   // dimmed while unresolved

// Time card
static lv_obj_t *s_tmTime, *s_tmPm, *s_tmSync, *s_tmDate;
static char s_bufTime[8], s_bufPm[4], s_bufDate[20];
static const int TM_PM_GAP = 5;   // clock -> "PM"
static int s_pmDy = 0;            // meridiem baseline offset, computed at build
static const int PM_RISE = 6;     // F31: lift off the shared baseline

// Weather pill
static lv_obj_t *s_wxIcon, *s_wxTemp, *s_wxUnit;
static lv_obj_t *s_wxNone, *s_wxWindIcon, *s_wxDir, *s_wxSpd, *s_wxSpdUnit;
static const lv_img_dsc_t* s_wxIconSrc = nullptr;
static char s_bufTemp[8], s_bufUnit[4], s_bufWdir[4], s_bufWspd[8];

// Range pill
static lv_obj_t *s_rngLbl, *s_rngChL, *s_rngChR;
static char s_bufRange[48];

// ============================================================
//  Small helpers
// ============================================================
static lv_obj_t* mkLbl(lv_obj_t* p, const lv_font_t* f, lv_color_t c) {
  lv_obj_t* l = lv_label_create(p);
  lv_obj_set_style_text_font(l, f, 0);
  lv_obj_set_style_text_color(l, c, 0);
  lv_label_set_text(l, "");
  return l;
}

// ---------- the micro13 rank system (one face, two free axes) ----------
// font_micro13 was carrying thirteen unrelated jobs on this screen -- grid
// keys, operator name, airframe, registration, date, feed source, feed rate,
// scope callsigns, range value, IN RANGE, NEAREST, the emergency string and
// the PM marker. Below 18 px every one of them has the same rank, so the eye
// cannot tell a key from a value. Rather than add a font, spend the two axes
// already free:
//
//   LETTER-SPACING says what kind of thing it is
//     +1 tracked, uppercase  -> a LABEL: it names something
//      0 untracked           -> DATA: it is the thing
//
//   COLOUR says how much it matters
//     C_IVORY2  heading   -- NEAREST / SELECTED, and data proper
//     C_DIM     key       -- ALT ft, SPD kt, IN RANGE
//     C_MUTE    meta      -- units, timers, feed rate, registration, PM
//
// C_MUTE has been defined and documented in theme.h since v7 and was never
// used; it is the missing third rank.
static lv_obj_t* mkMicro(lv_obj_t* p, const char* txt, int x, int y) {
  lv_obj_t* l = lv_label_create(p);
  lv_obj_add_style(l, &st_microlbl, 0);
  lv_label_set_text(l, txt);
  lv_obj_set_pos(l, x, y);
  return l;
}

static lv_obj_t* mkBox(lv_obj_t* p) {                 // bare container
  lv_obj_t* o = lv_obj_create(p);
  lv_obj_remove_style_all(o);
  lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  return o;
}

// Inset, not full-bleed. A rule that runs the whole content width reads as a
// boundary BETWEEN panels; pulled in from the edges it reads as a division
// WITHIN one card. Paired with OPA_HAIR, this is what stops the Overview card
// looking like four stacked panels.
static lv_obj_t* mkHair(lv_obj_t* p, int y, int w) {
  lv_obj_t* h = lv_obj_create(p);
  lv_obj_remove_style_all(h);
  lv_obj_add_style(h, &st_hair, 0);
  lv_obj_set_size(h, w - 2 * HAIR_INSET, 1);
  lv_obj_set_pos(h, HAIR_INSET, y);
  return h;
}

// Set label text only when it differs from the cached copy. Returns true if set.
static bool setTextCached(lv_obj_t* lbl, char* cache, size_t cap, const char* txt) {
  if (strcmp(cache, txt) == 0) return false;
  snprintf(cache, cap, "%s", txt);
  lv_label_set_text(lbl, cache);
  return true;
}

// Exactly the measurement lv_label does for itself, so a position derived from
// it cannot drift from what gets drawn.
static int txtW(const char* s, const lv_font_t* f) {
  return (int)lv_txt_get_width(s, strlen(s), f, 0, LV_TEXT_FLAG_NONE);
}

static void setColorCached(lv_obj_t* lbl, lv_color_t* cache, lv_color_t c) {
  if (cache->full == c.full) return;
  *cache = c;
  lv_obj_set_style_text_color(lbl, c, 0);
}

static void setHiddenCached(lv_obj_t* o, bool hide) {
  bool cur = lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN);
  if (cur == hide) return;
  if (hide) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
  else      lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
}

// Trimmed callsign, hex fallback (Overview / emergency strip — full ASCII font).
static void trackDisplayName(const Track* t, char* out, size_t cap) {
  size_t n = 0;
  for (const char* p = t->flight; *p && n + 1 < cap; p++)
    if (*p != ' ') out[n++] = *p;
  if (!n)
    for (const char* p = t->hex; *p && n + 1 < cap; p++)
      out[n++] = (char)toupper((unsigned char)*p);
  out[n] = 0;
}

// F_L28 carries only A-Z 0-9 '-' '.' — sanitize hard, hex fallback.
static void sanitizeCallsign(const Track* t, char* out, size_t cap) {
  size_t n = 0;
  for (const char* p = t->flight; *p && n + 1 < cap; p++) {
    char c = (char)toupper((unsigned char)*p);
    if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.')
      out[n++] = c;
  }
  if (!n)
    for (const char* p = t->hex; *p && n + 1 < cap; p++)
      out[n++] = (char)toupper((unsigned char)*p);
  out[n] = 0;
}

static void upCopy(char* dst, size_t cap, const char* src) {
  size_t n = 0;
  for (const char* p = src; *p && n + 1 < cap; p++)
    dst[n++] = (char)toupper((unsigned char)*p);
  dst[n] = 0;
}

// ============================================================
//  Event callbacks
// ============================================================
static void onSettingsClicked(lv_event_t* e) { (void)e; uiShow(SCR_SETTINGS); }
static void onHelpClicked(lv_event_t* e)     { (void)e; helpToggle(); }
// The pill draws a chevron at each end but is ONE click target, and this used
// to pass +1 whatever you hit — so the left arrow stepped up like the right one
// and the only way down was all the way round. Split on the midpoint: the half
// you tapped is the direction you get.
// The panel names an emergency and a nearest aircraft and then made you hunt a
// 26 px glyph on the disc to see either one. Both blocks now select their
// aircraft. The hex is captured at update time because the Track* is only
// valid in loop context.
static char s_emergHex[8] = "", s_nearHex[8] = "";
static void selectHex(const char* hex) {
  if (!hex || !hex[0]) return;
  strlcpy(g_selHex, hex, sizeof(g_selHex));
  scopeUpdate(millis());
  cardsUpdate(millis());
}
static void onEmergClicked(lv_event_t*) { selectHex(s_emergHex); }
static void onNearClicked(lv_event_t*)  { selectHex(s_nearHex); }

static void onRangeClicked(lv_event_t* e) {
  lv_obj_t* pill = lv_event_get_target(e);
  lv_indev_t* indev = lv_indev_get_act();
  int dir = +1;
  if (indev && pill) {
    lv_point_t p;
    lv_area_t  a;
    lv_indev_get_point(indev, &p);
    lv_obj_get_coords(pill, &a);
    if (p.x < (a.x1 + a.x2) / 2) dir = -1;
  }
  uiCycleRange(dir);
}

// ============================================================
//  Build — Overview card
// ============================================================
static void buildOverview(lv_obj_t* parent) {
  lv_obj_t* card = mkBox(parent);
  lv_obj_add_style(card, &st_card, 0);
  lv_obj_set_pos(card, CARD_L_X, CARD_TOP_Y);
  lv_obj_set_size(card, CARD_W, CARD_TALL_H);

  // Weather heads the card. It used to float in a pill on the vertical axis,
  // directly over the map and on top of the compass N. "Home" is gone: it once
  // meant "local feed vs cloud", and that lives in the SOURCE row below.
  // Three vertical anchors, all derived rather than nudged by eye. A label's
  // baseline sits (line_height - base_line) below its top edge, so giving the
  // micro13 qualifiers that difference as an offset puts them on the body18
  // values' baseline exactly. The icons centre on the body18 line box, which
  // lands them on the middle of the digits' cap band.
  const int microY = OV_HOME_Y + (F_UI15->line_height - F_UI15->base_line)
                               - (F_UI12->line_height - F_UI12->base_line);
  const int iconY  = OV_HOME_Y + (F_UI15->line_height - WX_ICON_PX) / 2;

  s_wxIcon = lv_img_create(card);
  lv_img_set_src(s_wxIcon, wxIconFor(0));
  lv_obj_set_pos(s_wxIcon, 0, iconY);
  s_wxTemp = mkLbl(card, F_UI15, C_IVORY);
  lv_label_set_text(s_wxTemp, "--");
  lv_obj_set_pos(s_wxTemp, OV_TEMP_X, OV_HOME_Y);
  s_wxUnit = mkLbl(card, F_UI12, C_MUTE);      // a unit is meta, not data
  lv_obj_set_pos(s_wxUnit, OV_TEMP_X, microY);

  // The wind block is right-aligned by measurement in updateWeatherPill — x is
  // laid out right to left from CONTENT_W as the reading changes width. Fixed
  // widths with TEXT_ALIGN_RIGHT would work too, but they cost the row 3 px it
  // does not have in the worst case.
  s_wxWindIcon = lv_img_create(card);
  lv_img_set_src(s_wxWindIcon, &img_wx_wind);
  lv_obj_set_style_img_recolor(s_wxWindIcon, C_IVORY2, 0);
  lv_obj_set_style_img_recolor_opa(s_wxWindIcon, LV_OPA_COVER, 0);
  lv_obj_set_pos(s_wxWindIcon, CONTENT_W - WX_ICON_PX, iconY);
  s_wxDir = mkLbl(card, F_UI12, C_IVORY2);
  lv_obj_set_pos(s_wxDir, CONTENT_W, microY);
  s_wxSpd = mkLbl(card, F_UI15, C_IVORY2);
  lv_obj_set_pos(s_wxSpd, CONTENT_W, OV_HOME_Y);
  s_wxSpdUnit = mkLbl(card, F_UI12, C_MUTE);   // KMH / MPH -- see updateWeatherPill
  lv_obj_set_pos(s_wxSpdUnit, CONTENT_W, microY);
  s_wxNone = mkLbl(card, F_UI15, C_MUTE);      // the row's own outage state
  lv_label_set_text(s_wxNone, "--\xC2\xB0    \xC2\xB7    --");
  lv_obj_set_pos(s_wxNone, 0, OV_HOME_Y);
  lv_obj_add_flag(s_wxNone, LV_OBJ_FLAG_HIDDEN);
  s_tmDate = mkLbl(card, F_MONO13, C_DIM);
  lv_obj_set_style_text_letter_space(s_tmDate, 1, 0);
  lv_obj_align(s_tmDate, LV_ALIGN_TOP_MID, 0, OV_DATE_Y);
  mkHair(card, OV_HAIR1_Y, CONTENT_W);

  s_ovCount = mkLbl(card, F_NUM56, C_IVORY);
  lv_obj_set_pos(s_ovCount, 0, OV_COUNT_Y);
  s_ovInRange = mkMicro(card, "IN RANGE", 0, OV_INRANGE_Y);
  // Same face as IN RANGE — they are two readings of one count, so they should
  // not look like different kinds of thing.
  s_ovHeard = mkMicro(card, "", 0, OV_COAST_Y);
  lv_obj_set_style_text_color(s_ovHeard, C_MUTE, 0);
  // tracksRebuildOrder() skips anything failing the filters, so the 56 px hero
  // is the FILTERED count -- turn off LIGHT and the panel reports "4 IN RANGE"
  // with total confidence while six aircraft are overhead. Nothing said so.
  s_ovFiltered = mkMicro(card, "", 0, OV_INRANGE_Y);
  lv_obj_set_style_text_color(s_ovFiltered, C_AMBER, 0);
  lv_obj_align(s_ovFiltered, LV_ALIGN_TOP_RIGHT, 0, OV_INRANGE_Y);
  lv_obj_add_flag(s_ovFiltered, LV_OBJ_FLAG_HIDDEN);

  s_ovEmergBox = mkBox(card);
  lv_obj_set_pos(s_ovEmergBox, 0, OV_EMERG_Y);
  lv_obj_set_size(s_ovEmergBox, CONTENT_W, OV_EMERG_H);
  lv_obj_set_style_bg_color(s_ovEmergBox, C_RED, 0);
  lv_obj_set_style_bg_opa(s_ovEmergBox, 38, 0);
  lv_obj_set_style_border_color(s_ovEmergBox, C_RED, 0);
  lv_obj_set_style_border_opa(s_ovEmergBox, 128, 0);
  lv_obj_set_style_border_width(s_ovEmergBox, 1, 0);
  lv_obj_set_style_radius(s_ovEmergBox, R_SM, 0);
  lv_obj_set_style_pad_ver(s_ovEmergBox, 4, 0);
  lv_obj_set_style_pad_hor(s_ovEmergBox, 8, 0);
  // Two labels, not one. The whole alarm used to be a single 11 px mono string
  // -- the same size as a grid key -- so the red bar did all the work and
  // "! 7600 ACA337" was decoration on it. An alarm should be the loudest thing
  // in the card, not the quietest; the squawk now uses font_val22, whose
  // tabular digits are already in the subset.
  s_ovEmergSqk = mkLbl(s_ovEmergBox, F_M20, C_ALERT);
  lv_obj_align(s_ovEmergSqk, LV_ALIGN_LEFT_MID, 0, 0);
  s_ovEmergLbl = mkLbl(s_ovEmergBox, F_MONO11, C_ALERT);
  lv_obj_align(s_ovEmergLbl, LV_ALIGN_RIGHT_MID, 0, 0);
  lv_obj_add_flag(s_ovEmergBox, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(s_ovEmergBox, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_ext_click_area(s_ovEmergBox, 11);      // 26 -> 48 px
  lv_obj_add_event_cb(s_ovEmergBox, onEmergClicked, LV_EVENT_CLICKED, NULL);

  s_ovSpark = sparkBuild(card, OV_SPARK_W, OV_SPARK_H);
  lv_obj_set_pos(s_ovSpark, 0, OV_SPARK_Y);
  lv_obj_add_flag(s_ovSpark, LV_OBJ_FLAG_HIDDEN);
  s_ovSparkKey = mkMicro(card, "LAST HOUR", 0, OV_SPARK_Y - 15);
  lv_obj_add_flag(s_ovSparkKey, LV_OBJ_FLAG_HIDDEN);

  mkHair(card, OV_HAIR2_Y, CONTENT_W);
  // C_IVORY2, not the style's C_DIM. This caption is the ONLY thing separating
  // "the nearest aircraft" from "the selected aircraft" in the card opposite --
  // two callsign-plus-distance blocks of near-identical weight -- so it is
  // doing a heading's job and had been given a key's rank. Its opposite number
  // (the operator line) was lifted for the same reason.
  //
  // A matching SELECTED caption on the right card was proposed and does not
  // fit: content already runs to y 333 of 344, and the tile occupies y 2..38,
  // so there is no row to put it in without pushing the instrument grid off
  // the card.
  lv_obj_set_style_text_color(mkMicro(card, "NEAREST", 0, OV_NEAR_Y), C_IVORY2, 0);
  // An invisible plate over the whole NEAREST block, behind the labels, so the
  // caption/callsign/distance act as one target instead of three inert texts.
  {
    lv_obj_t* hit = mkBox(card);
    lv_obj_set_pos(hit, 0, OV_NEAR_Y);
    lv_obj_set_size(hit, CONTENT_W, OV_HAIR3_Y - OV_NEAR_Y - 4);
    lv_obj_add_flag(hit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(hit, onNearClicked, LV_EVENT_CLICKED, NULL);
    lv_obj_move_background(hit);   // labels stay on top and stay readable
  }
  s_ovNear = mkLbl(card, F_M20, C_IVORY);          // identifier, larger
  lv_obj_set_pos(s_ovNear, 0, OV_NEARNAME_Y);
  s_ovNearD = mkLbl(card, F_UI15, C_IVORY2);       // distance, lighter face
  lv_obj_set_pos(s_ovNearD, 0, OV_NEARD_Y);
  s_ovNearCpa = mkLbl(card, F_MONO13, C_MUTE);     // approach, meta rank
  lv_obj_set_pos(s_ovNearCpa, 0, OV_NEARCPA_Y);
  mkHair(card, OV_HAIR3_Y, CONTENT_W);             // separates the status line
  // One status line: a live dot, the source and its age on the left, message
  // rate on the right. Two labelled rows for what is really one fact.
  s_ovDot = mkBox(card);
  lv_obj_set_size(s_ovDot, OV_DOT_D, OV_DOT_D);
  lv_obj_set_style_radius(s_ovDot, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(s_ovDot, C_CY, 0);
  lv_obj_set_style_bg_opa(s_ovDot, LV_OPA_COVER, 0);
  // Status footers stay UNTRACKED: "LOCAL - 0s 24/s" is a reading, not a
  // label, and the +1 tracking pushed the right-aligned rate into it.
  s_ovSrc = mkLbl(card, F_MONO13, C_MUTE);
  lv_obj_set_pos(s_ovSrc, OV_DOT_D + 6, OV_SRC_Y);
  lv_obj_align_to(s_ovDot, s_ovSrc, LV_ALIGN_OUT_LEFT_MID, -6, 0);
  s_ovFeed = mkLbl(card, F_MONO13, C_MUTE);
  lv_obj_align(s_ovFeed, LV_ALIGN_TOP_RIGHT, 0, OV_SRC_Y);

}

// ============================================================
//  Build — Selected card
// ============================================================
// x/w describe the column BOX; both key and value are flush to its right edge.
// Right-aligned numerics under a right-aligned key is the instrument idiom, and
// it is what makes tabular figures pay off.
// outKey is for the ONE cell whose unit is not fixed: DIST carries km or mi,
// and the review's own rule is that units live in the key, so the key is what
// has to change when the system does.
static lv_obj_t* mkGridCell(lv_obj_t* p, int x, int w, int y, const char* key,
                            lv_obj_t** outKey = nullptr) {
  lv_obj_t* k = mkMicro(p, key, x, y);
  if (outKey) *outKey = k;
  lv_obj_set_width(k, w);
  lv_obj_set_style_text_align(k, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_t* v = mkLbl(p, F_M20, C_IVORY);
  lv_obj_set_width(v, w);
  lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_set_pos(v, x, y + SEL_VAL_DY);
  return v;
}

static void buildSelectedTop(lv_obj_t* cont) {
  s_selTile = mkBox(cont);
  lv_obj_set_pos(s_selTile, SEL_TILE_X, SEL_TILE_Y);
  lv_obj_set_size(s_selTile, SEL_TILE_S, SEL_TILE_S);
  lv_obj_set_style_radius(s_selTile, R_MD, 0);
  lv_obj_set_style_bg_color(s_selTile, C_CARD_HI, 0);
  lv_obj_set_style_bg_opa(s_selTile, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(s_selTile, lv_color_white(), 0);
  lv_obj_set_style_border_opa(s_selTile, 46, 0);
  lv_obj_set_style_border_width(s_selTile, 1, 0);
  lv_obj_set_style_clip_corner(s_selTile, true, 0);   // logo respects radius 12
  // F_MONO13, not F_UI15. The old comment asserted "3 chars must fit 36 px" and
  // it was simply untrue: font_body18 is proportional, so of twelve common ICAO
  // codes NINE overflow the 34 px opening -- SWR 42, MMM 48, BAW 42, and ACA,
  // the most common carrier here, 37. clip_corner was shaving a slice off both
  // sides of nearly every monogram. micro13 is monospace at 8 px/glyph, so all
  // three characters land in 24 px with room to spare, for any code.
  s_selIni = mkLbl(s_selTile, F_MONO13, lv_color_white());
  lv_obj_align(s_selIni, LV_ALIGN_CENTER, 0, 0);
  s_selLogoImg = lv_img_create(s_selTile);            // real airline logo when cached
  lv_obj_align(s_selLogoImg, LV_ALIGN_CENTER, 0, 0);
  lv_obj_add_flag(s_selLogoImg, LV_OBJ_FLAG_HIDDEN);
  // C1. brandcolor.cpp goes to real trouble for the NO-logo case -- brand
  // colours lightened where the true colour is too dark to read, drawn as text
  // on a dark tile -- and none of that survives once a real logo is cached,
  // because airline logo packs ship on WHITE canvases. So the common case (a
  // recognised carrier, which is most of them) put an unshaded 255-white
  // square beside the card's brightest text, on a display whose entire premise
  // is a dim room. Bright by accident of what got cached rather than to mean
  // anything.
  //
  // A recolor toward C_INK, not a re-composite at cache time: it is 36x36 =
  // 1,296 px on a card that repaints only when its content changes, so the
  // cost is nothing, and it stays reversible in one line. LOGO_DIM_OPA takes
  // white to ~193, below C_IVORY's 238, so the tile stops outranking the
  // callsign next to it.
  lv_obj_set_style_img_recolor(s_selLogoImg, C_INK, 0);
  lv_obj_set_style_img_recolor_opa(s_selLogoImg, LOGO_DIM_OPA, 0);

  s_selCallsign = mkLbl(cont, F_M20, C_IVORY);
  lv_label_set_long_mode(s_selCallsign, LV_LABEL_LONG_CLIP);
  lv_obj_set_pos(s_selCallsign, SEL_TEXT_X, SEL_TILE_Y - 2);
  lv_obj_set_width(s_selCallsign, SEL_TEXT_W);
  s_selOp = mkLbl(cont, F_UI12, C_IVORY2);   // was C_DIM: the caption that
  lv_label_set_long_mode(s_selOp, LV_LABEL_LONG_DOT);   //  identifies the card
  lv_obj_set_pos(s_selOp, SEL_TEXT_X, SEL_OP_Y);
  lv_obj_set_width(s_selOp, SEL_TEXT_W);

  s_selRoute = mkBox(cont);
  lv_obj_set_pos(s_selRoute, 0, SEL_ROUTE_Y);
  lv_obj_set_size(s_selRoute, CONTENT_W, SEL_ROUTE_H);
  // Left-aligned, joining the single text edge. It was centred, which made it
  // the only symmetrical element in a left-ragged column -- the largest thing
  // in the card sitting off the axis everything else shares. Pinning origin
  // hard-left and destination hard-right is still wrong (the arrow floats), so
  // the row packs from the left with a fixed gap.
  lv_obj_set_flex_flow(s_selRoute, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(s_selRoute, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(s_selRoute, 7, 0);
  s_selOrigin = mkLbl(s_selRoute, F_M20, C_IVORY);
  lv_obj_t* arrow = mkLbl(s_selRoute, F_SYM12, C_DIM);   // smaller triangle
  lv_label_set_text(arrow, LV_SYMBOL_PLAY);
  s_selDest = mkLbl(s_selRoute, F_M20, C_IVORY);

  s_selFrame = mkLbl(cont, F_UI12, C_IVORY2);
  lv_label_set_long_mode(s_selFrame, LV_LABEL_LONG_DOT);
  lv_obj_set_pos(s_selFrame, 0, SEL_FRAME_Y);
  lv_obj_set_width(s_selFrame, CONTENT_W);
  s_selIdent = mkLbl(cont, F_MONO11, C_MUTE);   // reg + year: meta rank
  lv_obj_set_pos(s_selIdent, 0, SEL_IDENT_Y);
  s_selMil = mkLbl(cont, F_MONO11, C_CY);
  lv_label_set_text(s_selMil, "MIL");
  lv_obj_align(s_selMil, LV_ALIGN_TOP_RIGHT, 0, SEL_IDENT_Y);
  lv_obj_add_flag(s_selMil, LV_OBJ_FLAG_HIDDEN);
}

static void buildSelectedBottom(lv_obj_t* cont) {
  mkHair(cont, SEL_HAIR_Y, CONTENT_W);
  s_selAlt   = mkGridCell(cont, 0,            SEL_COL1_W, SEL_GRID_Y1, "ALT ft");
  s_selSpd   = mkGridCell(cont, SEL_COL2_X2,   SEL_COL2_W, SEL_GRID_Y1, "SPD kt");
  // V/S stays in column 1: it ties with ALT for the widest value in the card,
  // and column 1 is the wider of the two.
  s_selClimb = mkGridCell(cont, 0,            SEL_COL1_W, SEL_GRID_Y2, "V/S fpm");
  s_selHdg   = mkGridCell(cont, SEL_COL2_X2,   SEL_COL2_W, SEL_GRID_Y2, "HDG");

  // Same two-column grid as ALT/SPD and V-S/HDG, then a rule before the status
  // line — previously these were full-width label/value rows in a different
  // style and the status line ran straight on with nothing separating it.
  s_selDist = mkGridCell(cont, 0,            SEL_COL1_W, SEL_GRID_Y3,
                         "DIST km", &s_selDistKey);
  s_selSqk  = mkGridCell(cont, SEL_COL2_X2,   SEL_COL2_W, SEL_GRID_Y3, "SQK");
  mkHair(cont, SEL_HAIR2_Y, CONTENT_W);

  s_selDot = mkBox(cont);
  lv_obj_set_size(s_selDot, SEL_DOT_D, SEL_DOT_D);
  lv_obj_set_style_radius(s_selDot, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(s_selDot, C_CY, 0);
  lv_obj_set_style_bg_opa(s_selDot, LV_OPA_COVER, 0);
  s_selLive = mkLbl(cont, F_MONO13, C_MUTE);   // status footer: meta rank, untracked
  lv_obj_set_pos(s_selLive, 14, SEL_LIVE_Y);
  lv_obj_align_to(s_selDot, s_selLive, LV_ALIGN_OUT_LEFT_MID, -6, 0);
}

static void buildSelected(lv_obj_t* parent) {
  lv_obj_t* card = mkBox(parent);
  lv_obj_add_style(card, &st_card, 0);
  lv_obj_set_pos(card, CARD_R_X, CARD_TOP_Y);
  lv_obj_set_size(card, CARD_W, CARD_TALL_H);

  s_selCont = mkBox(card);
  lv_obj_set_pos(s_selCont, 0, 0);
  lv_obj_set_size(s_selCont, LV_PCT(100), LV_PCT(100));
  buildSelectedTop(s_selCont);
  buildSelectedBottom(s_selCont);
  lv_obj_add_flag(s_selCont, LV_OBJ_FLAG_HIDDEN);

  s_selEmpty = mkLbl(card, F_UI15, C_DIM);
  lv_label_set_text(s_selEmpty, "Tap a target or\nswipe to cycle");
  lv_obj_set_style_text_align(s_selEmpty, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(s_selEmpty, LV_ALIGN_CENTER, 0, 0);
}

// ============================================================
//  Build — bottom row cards + pills
// ============================================================
static void buildTimeCard(lv_obj_t* parent) {
  lv_obj_t* card = mkBox(parent);
  lv_obj_add_style(card, &st_card, 0);
  lv_obj_set_pos(card, CLOCK_X, CARD_BOT_Y);
  lv_obj_set_size(card, CARD_W, CARD_SHORT_H);
  // C_IVORY2, not C_IVORY. A 36 px numeral at full ivory outranked everything
  // except the hero count, so the reading order ran hero -> CLOCK -> callsign
  // -> the scope and the instrument came fourth, behind the time. One rank
  // quieter moves the scope up a place at zero layout cost.
  s_tmTime = mkLbl(card, F_NUM36, C_IVORY2);
  lv_obj_center(s_tmTime);      // the date moved into the Overview header
  // font_clock36 is digits and ':' only — deliberately, it is a tabular clock
  // face — so the meridiem cannot live in the same label. It rides the clock's
  // baseline in micro13 and is hidden entirely on the 24-hour face.
  // For a CENTER-aligned label of height H the baseline sits at
  // H - base_line - H/2 below the parent's centre; matching the two is the
  // difference of those, which is where this offset comes from.
  s_pmDy = (F_NUM36->line_height - F_NUM36->base_line - F_NUM36->line_height / 2) -
           (F_UI12->line_height  - F_UI12->base_line  - F_UI12->line_height / 2);
  // F31: on a shared baseline the meridiem's 9 px cap band sat inside the
  // BOTTOM THIRD of the digits' 26 px band (measured: digits 13..38, PM 30..38
  // in card coordinates), which reads as a subscript rather than a suffix.
  // Raise it so its band centres just below the digits' centre -- still
  // subordinate, no longer hanging off the bottom.
  s_pmDy -= PM_RISE;
  s_tmPm = mkLbl(card, F_UI12, C_MUTE);        // a suffix is meta, not data
  lv_obj_align(s_tmPm, LV_ALIGN_CENTER, 0, s_pmDy);
  lv_obj_add_flag(s_tmPm, LV_OBJ_FLAG_HIDDEN);
  s_tmSync = mkLbl(card, F_MONO13, C_MUTE);    // the clock's own null state
  lv_label_set_text(s_tmSync, "SYNCING");
  lv_obj_center(s_tmSync);
  lv_obj_add_flag(s_tmSync, LV_OBJ_FLAG_HIDDEN);
}

// A top-right corner control: an invisible touch plate with the glyph placed on
// it for looks alone. Separating the two is the whole point — the mark goes
// where it reads right, the plate goes where a thumb can find it, and neither
// drags the other around.
//
// No plate fill at all. The old 184x66 lit slab measured 7.26x denser and 14.7x
// brighter than the entire radar disc; even a 52 px boxed version still read as
// a panel.
// F25: the cog is a 26 px filled vector and the "?" was a 20 px text glyph, so
// the pair read as two different kinds of mark -- one solid, one thin. Ringing
// the "?" gives it the cog's enclosed footprint and its optical weight, at the
// cost of one circle. Only the "?" asks for it; the cog already has a body.
static const int RING_D = 18;   // bottom lands exactly on CARD_TOP_Y

static void buildCornerBtn(lv_obj_t* parent, int plateX, int plateW, int cellX,
                           const char* glyph, const lv_font_t* font,
                           lv_event_cb_t cb, bool ring = false) {
  lv_obj_t* btn = lv_btn_create(parent);
  lv_obj_remove_style_all(btn);
  lv_obj_set_pos(btn, plateX, 0);
  lv_obj_set_size(btn, plateW, CORNER_TOUCH_H);
  lv_obj_set_style_pad_all(btn, 0, 0);
  lv_obj_set_style_bg_opa(btn, LV_OPA_TRANSP, 0);
  lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, NULL);

  const int ringX = cellX - plateX + (GEAR_S - RING_D) / 2;
  const int ringY = GEAR_Y + (GEAR_S - RING_D) / 2;
  lv_obj_t* ringObj = nullptr;
  if (ring) {
    ringObj = mkBox(btn);
    lv_obj_set_size(ringObj, RING_D, RING_D);
    lv_obj_set_style_radius(ringObj, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_color(ringObj, C_DIM, 0);
    lv_obj_set_style_border_opa(ringObj, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(ringObj, 1, 0);
    lv_obj_set_pos(ringObj, ringX, ringY);
  }

  lv_obj_t* ico = mkLbl(btn, font, C_DIM);
  lv_label_set_text(ico, glyph);
  lv_obj_set_style_text_color(ico, C_CY, LV_STATE_PRESSED);
  if (ringObj) {
    // The ring is the mark now, so the glyph only has to fill it: centred in
    // the ring by measurement, not by lv_obj_center, because the ring is a
    // sibling on the plate rather than the glyph's parent.
    // Centre the label BOX, not the ink. micro13's descent is 4 px and the "?"
    // uses none of it, so nudging for the descender overshot and dropped the
    // glyph onto the ring; box-centring leaves it a hair high, which is where
    // a "?" wants to sit anyway.
    lv_obj_set_pos(ico, ringX + (RING_D - txtW(glyph, font)) / 2,
                        ringY + (RING_D - font->line_height) / 2);
    return;
  }
  // Centre the mark in its GEAR_S cell — measured, so a font change moves the
  // glyph instead of silently unbalancing the pair — then place that cell on
  // the plate. This reproduces exactly what lv_obj_center used to do when the
  // cell WAS the button, which is why the two marks still share a baseline.
  lv_obj_set_pos(ico,
                 cellX - plateX + (GEAR_S - txtW(glyph, font)) / 2,
                 GEAR_Y + (GEAR_S - font->line_height) / 2);
}

static void buildRangePill(lv_obj_t* parent) {
  lv_obj_t* pill = mkBox(parent);
  lv_obj_add_style(pill, &st_card, 0);
  // Same radius as the clock card beside it. These two are 168x52 on the same
  // baseline and were disagreeing on three properties at once -- radius 26 vs
  // 17, a different fill, a different border opacity. At 1-3 m that does not
  // read as "one of these is interactive", it reads as two things built by
  // different people, and the bottom edge is where the symmetry does
  // structural work closing the columns around the disc. The chevrons carry
  // the affordance; they are brightened instead.
  lv_obj_set_style_radius(pill, R_LG, 0);
  lv_obj_set_style_pad_all(pill, 0, 0);
  lv_obj_set_size(pill, CARD_W, CARD_SHORT_H);
  lv_obj_set_pos(pill, CARD_L_X, RNG_PILL_Y);
  lv_obj_add_flag(pill, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_bg_color(pill, C_SURF_HI, LV_STATE_PRESSED);
  lv_obj_add_event_cb(pill, onRangeClicked, LV_EVENT_CLICKED, NULL);
  // F33: the chevrons used to sit either side of the value in one recoloured
  // label, so the whole control was ~90 px of ink in the middle of a 168 px
  // pill and the left/right tap split had no visual expression at all. Pushing
  // them to the pill's inner edges makes each one stand IN the half it steps,
  // which is the only cue this control can afford.
  s_rngLbl = mkLbl(pill, F_MONO13, C_IVORY2);
  lv_obj_center(s_rngLbl);
  s_rngChL = mkLbl(pill, F_MONO13, C_CY_SOFT);
  lv_label_set_text(s_rngChL, "\xE2\x80\xB9");
  lv_obj_align(s_rngChL, LV_ALIGN_LEFT_MID, RNG_CHEV_INSET, 0);
  s_rngChR = mkLbl(pill, F_MONO13, C_CY_SOFT);
  lv_label_set_text(s_rngChR, "\xE2\x80\xBA");
  lv_obj_align(s_rngChR, LV_ALIGN_RIGHT_MID, -RNG_CHEV_INSET, 0);
}

// ============================================================
//  No-password banner (review S1)
// ============================================================
// While no Web & API password exists the console refuses firmware, Wi-Fi,
// network and MQTT changes -- which is invisible unless someone tries one.
// The banner says so where the owner looks, and says where the fix is. It
// sits above the disc, between the two card columns, so it covers nothing
// the scope or the cards draw. Built once, hidden by a change-cached flag
// (rule 8): the per-tick cost while nothing changes is one bool compare.
static lv_obj_t* s_pwBanner = nullptr;

static void buildPassBanner(lv_obj_t* parent) {
  s_pwBanner = mkBox(parent);
  lv_obj_set_style_bg_color(s_pwBanner, C_INK, 0);
  lv_obj_set_style_bg_opa(s_pwBanner, LV_OPA_80, 0);
  lv_obj_set_style_border_color(s_pwBanner, C_AMBER, 0);
  lv_obj_set_style_border_opa(s_pwBanner, LV_OPA_60, 0);
  lv_obj_set_style_border_width(s_pwBanner, 1, 0);
  lv_obj_set_style_radius(s_pwBanner, PW_BANNER_H / 2, 0);
  lv_obj_set_style_pad_hor(s_pwBanner, PW_BANNER_PAD, 0);
  lv_obj_set_size(s_pwBanner, LV_SIZE_CONTENT, PW_BANNER_H);
  lv_obj_t* l = mkLbl(s_pwBanner, F_MONO13, C_IVORY2);
  // The path to the fix, not just "in settings": since the tabs, the Web
  // password is one tap deeper. U+203A exists in font_micro13 only, which is
  // this label's face; --check banner tests every glyph against it.
  lv_label_set_text(l, "WEB CONSOLE OPEN \xC2\xB7 SETTINGS \xE2\x80\xBA NETWORK");
  lv_obj_center(l);
  lv_obj_align(s_pwBanner, LV_ALIGN_TOP_MID, 0, PW_BANNER_Y);
  lv_obj_clear_flag(s_pwBanner, LV_OBJ_FLAG_CLICKABLE);   // a notice, not a control
  lv_obj_add_flag(s_pwBanner, LV_OBJ_FLAG_HIDDEN);
}

static void updatePassBanner() {
  setHiddenCached(s_pwBanner, g_set.panelPass.length() > 0);
}

// ============================================================
//  Update — Overview
// ============================================================
static void updateEmergencyStrip(uint32_t nowMs) {
  Track* e = tracksFirstEmergency();
  setHiddenCached(s_ovEmergBox, e == nullptr);
  if (!e) return;
  // C5. The strip read "7600 ACA337" -- a code the owner has to translate, and
  // a callsign the Selected card already shows in 28 px the moment you tap the
  // strip (which is a 48 px target). At a glance the useful fact is WHICH KIND
  // of emergency, so the strip says that and the card answers "which
  // aircraft". Width is neutral: the callsign was ~53 px of micro13 and each
  // word is six characters or fewer, and font_val22 carries 0x20-0x7E so
  // letters need no font work.
  const char* what = !strcmp(e->squawk, "7500") ? "HIJACK"
                   : !strcmp(e->squawk, "7600") ? "RADIO"
                   : !strcmp(e->squawk, "7700") ? "MAYDAY" : "";
  setTextCached(s_ovEmergSqk, s_bufEmergSqk, sizeof(s_bufEmergSqk), e->squawk);
  setTextCached(s_ovEmergLbl, s_bufEmerg, sizeof(s_bufEmerg), what);
  strlcpy(s_emergHex, e->hex, sizeof(s_emergHex));
  // Blink the FILL, hold the text. Blinking the text colour meant the alarm
  // measured 2.18:1 in its dim phase -- half the time, the only warning on the
  // panel sat below the contrast of decorative chrome. The label now stays at
  // C_ALERT (never under ~5:1) and the box pulses instead, for the same
  // repaint cost.
  const bool on = (nowMs / EMERG_BLINK_MS) & 1;
  const lv_opa_t opa = on ? 96 : 34;
  if (s_emergOpa != opa) {
    s_emergOpa = opa;
    lv_obj_set_style_bg_opa(s_ovEmergBox, opa, 0);
  }
}

static void updateOverview(uint32_t nowMs) {
  char b[24];
  snprintf(b, sizeof(b), "%d", g_orderN);
  setTextCached(s_ovCount, s_bufCount, sizeof(s_bufCount), b);
  // F32: tabular figures give every digit the same 36.1 px advance, so a "1"
  // pays for its narrowness in side bearing -- measured in font_hero56.c, its
  // ofs_x is 6 where every other digit is 3 or 4. A hero starting with 1 puts
  // its ink 2 px right of where a 6 would, which at 56 px is visible against
  // the IN RANGE caption pinned at x=0. Shift the label, not the font.
  const int heroX = (b[0] == '1') ? -HERO_ONE_KERN : 0;
  if (heroX != s_heroX) { s_heroX = heroX; lv_obj_set_x(s_ovCount, heroX); }
  // "N IN RANGE / of M heard" compared a 60 s coast window against a single
  // poll, so the two numbers openly disagreed. Name the difference instead:
  // the gap IS the coasting set. Row collapses when nothing is coasting.
  const int coasting = tracksCoastingCount(nowMs);
  setHiddenCached(s_ovHeard, coasting == 0);
  if (coasting > 0) {
    snprintf(b, sizeof(b), "%d COASTING", coasting);
    setTextCached(s_ovHeard, s_bufHeard, sizeof(s_bufHeard), b);
  }
  // When EVERY track is coasting, the hero numeral was still rendered in
  // C_IVORY -- identical to a fully live count -- so a screen showing nothing
  // but dead-reckoned fiction looked exactly like a healthy one. The only cue
  // was a 7 px amber dot in the status footer -- the smallest mark on the card
  // carrying the largest caveat. Amber is already the stale semantic, is not
  // green, and is not the reserved red.
  const bool filtered = (g_set.filtCls != AR_FILT_CLS_ALL) ||
                        g_set.filtAltLo || g_set.filtAltHi ||
                        g_set.watchlist.length();
  // Two different reasons the hero can understate the sky, one slot. CAPPED
  // wins because it is the one the owner cannot see the cause of: FILTERED is
  // the consequence of a setting they chose, CAPPED is the table running out
  // of room, which nothing else on the panel would ever reveal. The feeder
  // now keeps the NEAREST AR_MAX_TRACKS rather than the first it parsed, so
  // the aircraft being dropped are genuinely the far ones -- but the count is
  // still not the whole sky and has to say so.
  // Against AR_MAX_TRACKS, NOT against g_orderN. The two counts measure
  // different things and comparing them produced a false positive: g_orderN is
  // the track table -- FILTERED, and spanning a 60 s coast window -- while
  // g_inRangeTotal is one unfiltered poll. With a class filter active and no
  // capping at all, 30 in range against 25 shown would have lit CAPPED.
  // Caught on the device, where /metrics reported in_range 9 beside
  // in_range_total 6 and the inequality ran the other way.
  //
  // The feeder discards only when the table is full, so that is the condition.
  const bool capped = (g_inRangeTotal > AR_MAX_TRACKS);
  if (capped) {
    // "OF 57", not "57 IN RANGE": the caption to its left already says IN
    // RANGE, and the long form is 88 px right-aligned into a 134 px row whose
    // left half is occupied -- it overprinted the caption. Reads as
    // "32 IN RANGE ... OF 57".
    char cb[12];
    snprintf(cb, sizeof(cb), "OF %d", g_inRangeTotal);
    setTextCached(s_ovFiltered, s_bufFiltered, sizeof(s_bufFiltered), cb);
  } else if (filtered) {
    setTextCached(s_ovFiltered, s_bufFiltered, sizeof(s_bufFiltered), "FILTERED");
  }
  setHiddenCached(s_ovFiltered, !(capped || filtered));
  const bool allCoasting = (g_orderN > 0 && coasting == g_orderN);
  setColorCached(s_ovCount, &s_colCount, allCoasting ? C_AMBER : C_IVORY);

  // Not before the feeder has ever answered. The first tick happens seconds
  // after boot, while g_orderN is still 0 -- that zero is an artefact of
  // startup, not an hour with no traffic, and it would sit in the history for
  // an hour claiming otherwise. The call site owns this policy; spark.cpp
  // knows nothing about feeds.
  if (g_lastGoodApply) sparkSample(nowMs, (uint8_t)(g_orderN > 255 ? 255 : g_orderN));
  // Only the EMERGENCY strip contends with the sparkline: it occupies content
  // y 188-214 and the sparkline sits at 194-214. The coast row is at 174-187
  // and does not overlap at all -- tying the sparkline to "alerting" hid it
  // whenever a single aircraft out of fifteen was coasting, which is an
  // ordinary state on a real feed, not an alert. Caught on the device with
  // airradar_coasting reading 1.
  //
  // The KEY does clash with the coast row, so that alone yields.
  const bool emerg    = (tracksFirstEmergency() != nullptr);
  const bool sparkOn  = !emerg;
  setHiddenCached(s_ovSpark, !sparkOn);
  setHiddenCached(s_ovSparkKey, !sparkOn || coasting > 0);
  if (sparkOn && sparkDirty()) sparkRedraw();

  // Recentre the hero group against whatever is below it -- alert rows, the
  // sparkline, or both.
  const int alertH = emerg ? ((coasting > 0 ? 22 : 0) + OV_EMERG_H + 10)
                   : (coasting > 0 ? (22 + OV_SPARK_H + 10)
                                   : (OV_SPARK_H + 15 + 10));
  const int avail  = (OV_HAIR2_Y - 8 - alertH) - OV_BAND_TOP;
  int heroY = OV_BAND_TOP + (avail - OV_GROUP_H) / 2;
  if (heroY < OV_BAND_TOP) heroY = OV_BAND_TOP;
  if (heroY != s_heroY) {
    s_heroY = heroY;
    lv_obj_set_y(s_ovCount, heroY);
    lv_obj_set_y(s_ovInRange, heroY + 64);
    lv_obj_set_y(s_ovFiltered, heroY + 64);
  }

  updateEmergencyStrip(nowMs);

  Track* n = tracksNearest();
  if (n) {
    char nm[12];
    trackDisplayName(n, nm, sizeof(nm));
    setTextCached(s_ovNear, s_bufNear, sizeof(s_bufNear), nm);
    strlcpy(s_nearHex, n->hex, sizeof(s_nearHex));
    float d = haversineKm(g_set.homeLat, g_set.homeLon, n->lat, n->lon);
    float brg = bearingTo(g_set.homeLat, g_set.homeLon, n->lat, n->lon);
    snprintf(b, sizeof(b), "%.1f %s %s", (double)unitsDist(d),
             unitsDistLabel(), cardinal8(brg));
    setTextCached(s_ovNearD, s_bufNearD, sizeof(s_bufNearD), b);

    // D1. "23.0 km SE" is a scalar: it cannot tell an aircraft that will be
    // overhead in four minutes from one that passed twenty minutes ago and is
    // leaving. Everything needed is already in the Track and already in loop
    // context. With phi = track - bearing(home -> aircraft):
    //
    //   range rate    = gs * cos(phi)        negative closes
    //   time to CPA   = (d / gs) * -cos(phi)
    //   miss distance = d * |sin(phi)|
    //
    // Three cosines, no network, no allocation. "Six in range" is never news;
    // "8 km in 7 minutes" is news every time, and it is the reading that gets
    // someone to look up.
    char cpa[20] = "";
    const float gsKmh = n->gsKt * AR_KM_PER_NM;
    if (n->gsKt >= CPA_MIN_GS_KT) {
      const float phi = (n->trackDeg - brg) * AR_DEG2RAD;
      const float cosP = cosf(phi);
      if (cosP < 0.0f) {                       // closing
        const int mins = (int)lroundf((d / gsKmh) * -cosP * 60.0f);
        const int miss = unitsDistI(d * fabsf(sinf(phi)));
        if (mins <= CPA_MAX_MIN)
          snprintf(cpa, sizeof(cpa), "%d %s IN %d MIN", miss,
                   unitsDistLabelUpper(), mins < 1 ? 1 : mins);
      } else {
        strlcpy(cpa, "OUTBOUND", sizeof(cpa));
      }
    }
    setTextCached(s_ovNearCpa, s_bufCpa, sizeof(s_bufCpa), cpa);
    setHiddenCached(s_ovNearCpa, cpa[0] == 0);
  } else {
    setTextCached(s_ovNear, s_bufNear, sizeof(s_bufNear), "--");
    setTextCached(s_ovNearD, s_bufNearD, sizeof(s_bufNearD), "");
    setHiddenCached(s_ovNearCpa, true);
  }

  // R2-C4: the feeder answers, but with nothing usable. Without this the
  // scope just went STALE, and the only diagnosis was /metrics.
  const FeedParseErr unusable = (FeedParseErr)g_feedUnusable;
  // The rate is the feeder's own stats endpoint, so it can read healthy while
  // its aircraft feed is unusable -- and the row needs the width.
  if (g_feedIsLocal && g_feedMsgRate >= 0.0f && unusable == FPE_OK)
    snprintf(b, sizeof(b), "%d/s", (int)(g_feedMsgRate + 0.5f));
  else
    snprintf(b, sizeof(b), "");
  setTextCached(s_ovFeed, s_bufFeed, sizeof(s_bufFeed), b);

  // SOURCE row: where the data is coming from + how fresh it is.
  lv_color_t sc;
  int32_t ageS = g_lastGoodApply
                     ? (int32_t)(nowMs - g_lastGoodApply) / 1000 : -1;
  if (ageS < 0) ageS = 0;
  if (!g_wifiUp) {
    snprintf(b, sizeof(b), "OFFLINE");
    sc = C_RED;
  } else if (unusable != FPE_OK) {
    // "FEED · NO ARRAY" is 15 characters, the row's whole width after the
    // dot (AR_FEED_PANEL_TOKEN_MAX). Amber like STALE: data is not arriving.
    snprintf(b, sizeof(b), "FEED · %s", feedPanelToken(unusable));
    sc = C_AMBER;
  } else if (!g_lastGoodApply ||
             (int32_t)(nowMs - g_lastGoodApply) > (int32_t)AR_STALE_FEED_MS) {
    snprintf(b, sizeof(b), "STALE");
    sc = C_AMBER;
  } else if (g_feedIsLocal) {
    snprintf(b, sizeof(b), "%s · %lds", g_localSrcName, (long)ageS);
    sc = C_DIM;      // quiet: the dot carries the state
  } else {
    snprintf(b, sizeof(b), "CLOUD · %lds", (long)ageS);
    sc = C_DIM;
  }
  setTextCached(s_ovSrc, s_bufSrc, sizeof(s_bufSrc), b);
  if (s_colSrc.full != sc.full) {
    s_colSrc = sc;
    lv_obj_set_style_text_color(s_ovSrc, sc, 0);
    // Dot keeps full state colour even when the text has gone quiet.
    lv_color_t dc = (sc.full == C_DIM.full)
                        ? (g_feedIsLocal ? C_CY : C_IVORY2) : sc;
    lv_obj_set_style_bg_color(s_ovDot, dc, 0);
  }
}

// ============================================================
//  Update — Selected
// ============================================================
// The operator tile is now the identity element in its own right -- the ICAO
// code in the airline's brand colour -- so it is ALWAYS shown and the text is
// always indented past it. g_set.logoEn no longer moves anything; it only
// decides whether a bitmap logo is overlaid on top of the code. Previously
// this hid the tile whenever logos were off, which with logos now defaulting
// off would have left the card with no operator identity at all.
static void selApplyLogoLayout() {
  static bool applied = false;
  if (applied) return;
  applied = true;
  lv_obj_clear_flag(s_selTile, LV_OBJ_FLAG_HIDDEN);
  lv_obj_set_pos(s_selCallsign, SEL_TEXT_X, SEL_TILE_Y - 2);
  lv_obj_set_width(s_selCallsign, CONTENT_W - SEL_TEXT_X);
  lv_obj_set_pos(s_selOp, SEL_TEXT_X, SEL_OP_Y);
  lv_obj_set_width(s_selOp, CONTENT_W - SEL_TEXT_X);
}

// F34: the operator caption is 94 px of monospace -- eleven characters -- and
// the ADS-B wire delivers a carrier's REGISTERED name, not its trading name.
// "UNITED AIRLINES INC" arrived and rendered as "UNITED AIRL...", a mid-word
// cut sitting directly under the callsign, which is the worst place on the
// card for one. The fix is to shorten deliberately instead of letting the
// clipper decide: drop the legal suffix, then drop whole trailing words until
// what remains fits. "UNITED AIRLINES INC" -> "UNITED", "Jazz Aviation LP" ->
// "JAZZ", "SWISS INTERNATIONAL AIR LINES LTD" -> "SWISS". LV_LABEL_LONG_DOT
// still backs it up for the single word that is genuinely too long.
static bool isLegalSuffix(const char* w) {
  static const char* kSuffix[] = {
      "INC", "INC.", "LTD", "LTD.", "LIMITED", "LLC", "LP", "PLC", "CORP",
      "CORP.", "CO", "CO.", "COMPANY", "GMBH", "AG", "SA", "S.A.", "AB", "AS",
      "A/S", "NV", "BV", "PTY", "PTE", "GROUP", "HOLDINGS", "DBA"};
  for (size_t i = 0; i < sizeof(kSuffix) / sizeof(kSuffix[0]); i++)
    if (!strcasecmp(w, kSuffix[i])) return true;
  return false;
}

static void operatorShort(const char* src, char* out, size_t n) {
  // Uppercase copy, single-spaced. The caption has always rendered uppercase
  // in effect because most feeds send it that way; making it explicit means
  // the width maths below is exact rather than nearly right.
  char buf[64];
  size_t k = 0;
  bool sp = true;
  for (const char* p = src; *p && k < sizeof(buf) - 1; p++) {
    if (*p == ' ' || *p == '\t') { if (!sp) { buf[k++] = ' '; sp = true; } continue; }
    buf[k++] = (char)toupper((unsigned char)*p);
    sp = false;
  }
  while (k && buf[k - 1] == ' ') k--;
  buf[k] = 0;

  // Split into words, then trim from the right: legal suffixes first (they
  // carry no information at all), then ordinary words until it fits.
  char* w[10];
  int nw = 0;
  for (char* p = buf; *p && nw < 10; ) {
    w[nw++] = p;
    char* sepp = strchr(p, ' ');
    if (!sepp) break;
    *sepp = 0;
    p = sepp + 1;
  }
  while (nw > 1 && isLegalSuffix(w[nw - 1])) nw--;

  for (;;) {
    out[0] = 0;
    for (int i = 0; i < nw; i++) {
      if (i) strlcat(out, " ", n);
      strlcat(out, w[i], n);
    }
    if (nw <= 1 || txtW(out, F_UI12) <= SEL_TEXT_W) return;
    nw--;
  }
}

static void updateSelectedIdentity(const Track* t) {
  char cs[12];
  sanitizeCallsign(t, cs, sizeof(cs));
  // Adaptive size: >=6 chars overflow the tile row at 28px ("HUSK28" showed
  // as "HUSK2"), so long callsigns drop to the 20px face and stay whole.
  static const lv_font_t* csFont = nullptr;
  const lv_font_t* want = (strlen(cs) >= 7) ? F_UI15 : F_M20;
  if (want != csFont) {
    csFont = want;
    lv_obj_set_style_text_font(s_selCallsign, want, 0);
  }
  setTextCached(s_selCallsign, s_bufCall, sizeof(s_bufCall), cs);

  // Cache key covers ownOp AND callsign — with no operator the initials come
  // from the callsign, which changes per selection.
  char opKey[24];
  snprintf(opKey, sizeof(opKey), "%.12s|%.8s", t->ownOp, t->flight);
  if (strncmp(s_bufOwnOp, opKey, sizeof(s_bufOwnOp)) != 0) {
    snprintf(s_bufOwnOp, sizeof(s_bufOwnOp), "%s", opKey);
    char opShort[24];
    operatorShort(t->ownOp, opShort, sizeof(opShort));
    lv_label_set_text(s_selOp, opShort);

    // Operator identity: the 3-letter ICAO code drawn in the airline's brand
    // colour. Two initials on a coloured chip were ambiguous (AC = Air Canada
    // or Air China?) and duplicated the operator name sitting right beside
    // them; the ICAO code is the identifier controllers actually use, and at
    // this size three sharp letters beat a downscaled logo for every carrier
    // rather than the ~6% with square symbol marks. See ui/brandcolor.cpp for
    // why a colour rather than the logo itself.
    char code[4] = {0, 0, 0, 0};
    if (!logosIcaoFromFlight(t->flight, code)) {
      // No callsign prefix to work with — fall back to the first three letters
      // of the callsign, then to the operator name.
      int n = 0;
      for (const char* p = t->flight; *p && n < 3; p++)
        if (isalpha((unsigned char)*p)) code[n++] = (char)toupper((unsigned char)*p);
      if (!n)
        for (const char* p = t->ownOp; *p && n < 3; p++)
          if (isalpha((unsigned char)*p)) code[n++] = (char)toupper((unsigned char)*p);
      code[n] = '\0';
    }
    lv_label_set_text(s_selIni, code[0] ? code : "--");
    lv_color_t brand = brandColorFor(code);
    lv_obj_set_style_text_color(s_selIni, brand, 0);
    // Tile stays the card surface with a brand-tinted hairline: colouring the
    // TEXT and not the background means legibility never depends on the
    // airline's colour, which a filled chip could not promise.
    lv_obj_set_style_bg_color(s_selTile, C_SURF, 0);
    lv_obj_set_style_border_color(s_selTile, brand, 0);
    lv_obj_set_style_border_opa(s_selTile, 90, 0);
  }

  // The row stays visible with "--" placeholders rather than vanishing: a row
  // that appears and disappears shifted everything below it, and a blank
  // reads as "no data" when the truth is usually "lookup still pending".
  char code[8];
  upCopy(code, sizeof(code), t->origin[0] ? t->origin : "--");
  setTextCached(s_selOrigin, s_bufOrigin, sizeof(s_bufOrigin), code);
  upCopy(code, sizeof(code), t->dest[0] ? t->dest : "--");
  setTextCached(s_selDest, s_bufDest, sizeof(s_bufDest), code);
  setColorCached(s_selOrigin, &s_colOrigin, t->origin[0] ? C_IVORY : C_DIM);
  setColorCached(s_selDest,   &s_colDest,   t->dest[0]   ? C_IVORY : C_DIM);

  setTextCached(s_selFrame, s_bufFrame, sizeof(s_bufFrame),
                t->desc[0] ? t->desc : t->typeCode);

  char b[28];
  if (t->reg[0] && t->year[0])
    snprintf(b, sizeof(b), "%s \xC2\xB7 %s", t->reg, t->year);
  else if (t->reg[0])
    snprintf(b, sizeof(b), "%s", t->reg);
  else if (t->year[0])
    snprintf(b, sizeof(b), "%s", t->year);
  else
    b[0] = 0;
  setTextCached(s_selIdent, s_bufIdent, sizeof(s_bufIdent), b);
  setHiddenCached(s_selMil, !t->mil);
}

// C3. During coast, tracksDeadReckon() INTEGRATES lat/lon forward, so DIST is
// a live estimate that keeps moving -- while ALT, SPD, HDG, V/S and SQK are
// frozen at the last report and do not. All six rendered identically, and the
// contradiction shows: "V/S +64" says climbing while "FL330" says it has not.
// The status line's 13 px amber COAST was the smallest text on the card
// qualifying the largest numbers on it.
//
// Drop the five frozen cells a rank and leave DIST bright: the one still being
// computed is the one still bright. A whole column dimming is a signature you
// can see from where this thing is read; a 13 px word is not.
static void updateSelectedGrid(const Track* t, bool coasting) {
  char b[16];
  const lv_color_t frozen = coasting ? C_IVORY2 : C_IVORY;
  // Units live in the key. "489 kt" was 82.6 px in a 64 px cell and clipped to
  // "489 k"; "216° SW" ran into the next column's "+64".
  if (t->altFt >= FL_TRANSITION_FT)
    snprintf(b, sizeof(b), "FL%03d", t->altFt / 100);
  else if (t->altFt >= 0)
    snprintf(b, sizeof(b), "%d", t->altFt);
  else
    snprintf(b, sizeof(b), "---");
  setTextCached(s_selAlt, s_bufAlt, sizeof(s_bufAlt), b);
  // ALT keeps its altitude hue -- that is a semantic, not a rank -- but it is
  // a frozen reading too, so it dims by blending toward the card rather than
  // by losing its colour.
  uint8_t r, g, bl;
  altColorRGB(t->altFt, r, g, bl);
  lv_color_t ac = lv_color_make(r, g, bl);
  if (coasting) ac = lv_color_mix(ac, C_SURF, 168);
  setColorCached(s_selAlt, &s_colAlt, ac);

  snprintf(b, sizeof(b), "%d", (int)t->gsKt);
  setColorCached(s_selSpd, &s_colSpd, frozen);
  setTextCached(s_selSpd, s_bufSpd, sizeof(s_bufSpd), b);

  int hd = (((int)t->trackDeg) % 360 + 360) % 360;
  snprintf(b, sizeof(b), "%03d\xC2\xB0", hd);   // cardinal dropped: it never fit
  setColorCached(s_selHdg, &s_colHdg, frozen);
  setTextCached(s_selHdg, s_bufHdg, sizeof(s_bufHdg), b);

  snprintf(b, sizeof(b), "%+d", t->vRateFpm);
  setTextCached(s_selClimb, s_bufClimb, sizeof(s_bufClimb), b);
  // No hue. This cell used to paint climb C_CY and descent C_AMBER, and both
  // collided inside the same card: amber simultaneously means "below 10,000 ft"
  // on the glyph 200 px away, and cyan means "live". The sign and the tabular
  // figures already carry direction and magnitude, so the colour was spending
  // two reserved meanings to say nothing new.
  setColorCached(s_selClimb, &s_colClimb, frozen);
}

static void updateSelectedStatus(const Track* t, uint32_t nowMs) {
  char b[24];
  float d = haversineKm(g_set.homeLat, g_set.homeLon, t->lat, t->lon);
  float brg = bearingTo(g_set.homeLat, g_set.homeLon, t->lat, t->lon);
  // 22 px tabular digits are 14.25 px, so five glyphs ("119.9") would fill the
  // 64 px cell exactly. Past 100 km a tenth of a kilometre is noise anyway.
  {
    char kb[12];
    snprintf(kb, sizeof(kb), "DIST %s", unitsDistLabel());
    static char sDistKey[12] = "";
    setTextCached(s_selDistKey, sDistKey, sizeof(sDistKey), kb);
  }
  const float dU = unitsDist(d);
  if (dU >= 100.0f) snprintf(b, sizeof(b), "%d", (int)(dU + 0.5f));
  else              snprintf(b, sizeof(b), "%.1f", (double)dU);
  setTextCached(s_selDist, s_bufDist, sizeof(s_bufDist), b);

  bool emerg = sqIsEmergency(t->squawk);
  setTextCached(s_selSqk, s_bufSqk, sizeof(s_bufSqk),
                t->squawk[0] ? t->squawk : "----");
  // B4. Under protanopia #ff6472 collapses to a near-neutral grey: simulated
  // (Machado, severity 1.0) the emergency squawk measured 4.14:1 against the
  // card while a ROUTINE squawk in C_IVORY2 held 8.93:1. The alarm rendered
  // 2.2x QUIETER than the normal state for roughly 8% of men. C_ALERT is the
  // token the emergency strip already uses and it survives the transform:
  // 6.49 -> 8.26 normal vision, 4.14 -> 6.44 protan.
  //
  // Hue alone was the whole marking here, which is why it could invert. The
  // strip and the scope glyph are rescued by form -- a box and a blink -- so
  // the cell gets the strip's tint treatment as well.
  setColorCached(s_selSqk, &s_colSqk, emerg ? C_ALERT : C_IVORY2);
  if (emerg != s_sqkBoxed) {
    s_sqkBoxed = emerg;
    lv_obj_set_style_bg_color(s_selSqk, C_RED, 0);
    lv_obj_set_style_bg_opa(s_selSqk, emerg ? 38 : LV_OPA_TRANSP, 0);
    lv_obj_set_style_radius(s_selSqk, R_SM, 0);
    // No horizontal padding. The cell is SEL_COL2_W (56 px) and a 4-digit
    // squawk in F_M20 is ~57 -- 4 px each side clipped "7600" to "760", which
    // is a worse failure than the one being fixed. The tint fills the cell
    // exactly instead, which also lines it up with the grid.
  }

  // Signed: applyPending may stamp lastApiMs a hair after our nowMs — the
  // unsigned difference would underflow into COAST + a 4-billion-second age.
  int32_t ageMs = (int32_t)(nowMs - t->lastApiMs);
  if (ageMs < 0) ageMs = 0;
  bool coasting = ageMs > (int32_t)AR_STALE_TRACK_MS;
  uint32_t age = (uint32_t)ageMs / 1000U;
  // A3. tracksFindByHex() has no range test but the scope loop does, so an
  // aircraft that crosses the ring while pinned kept a fully populated card --
  // callsign, route, flight level, a growing DIST and a cyan LIVE dot -- while
  // the disc showed no blip at all, for up to AR_DROP_TRACK_MS. The two halves
  // of one instrument disagreed, both at full confidence, and the only clue
  // was a DIST that had quietly passed the number on the range pill.
  //
  // The card stays -- you asked for that aircraft -- but it stops claiming to
  // be live. Selection is by ICAO hex precisely so it survives; this is the
  // honest way to keep it.
  // The status slot is CONTENT_W minus the dot's 14 px inset -- 120 px, so
  // fifteen glyphs of micro13. "OUT OF RANGE - 0s" is seventeen and clips to
  // "OUT OF RANGE - ", losing exactly the part that would have justified
  // keeping it. The age goes: DIST already shows how far past the ring the
  // aircraft is, and a target outside the ring drops within AR_DROP_TRACK_MS
  // anyway, so "how fresh" stops being the useful question.
  const bool outOfRange = d > (float)g_set.rangeKm;
  if (outOfRange)
    snprintf(b, sizeof(b), "OUT OF RANGE");
  else
    snprintf(b, sizeof(b), "%s \xC2\xB7 %lus", coasting ? "COAST" : "LIVE",
             (unsigned long)age);
  setTextCached(s_selLive, s_bufLive, sizeof(s_bufLive), b);
  lv_color_t lc = outOfRange ? C_MUTE : (coasting ? C_AMBER : C_DIM);
  lv_color_t ld = outOfRange ? C_MUTE : (coasting ? C_AMBER : C_CY);
  setColorCached(s_selLive, &s_colLive, lc);
  if (s_colLiveDot.full != ld.full) {
    s_colLiveDot = ld;
    lv_obj_set_style_bg_color(s_selDot, ld, 0);
  }
}

// Real airline logo: 3-letter ICAO callsign prefix (letters + digit pattern,
// e.g. JZA238) drives a lazy CDN fetch; the monogram stays until/unless it lands.
static void updateSelLogo(const Track* t) {
  const lv_img_dsc_t* want = nullptr;
  if (g_set.logoEn && t) {
    char icao[4];
    if (logosIcaoFromFlight(t->flight, icao)) {
      const lv_img_dsc_t* d = nullptr;
      LogoState st = logosGet(icao, &d);
      if (st == LOGO_UNKNOWN) logosRequest(icao);
      else if (st == LOGO_OK) want = d;
    }
  }
  if (want != s_selLogoShown) {
    s_selLogoShown = want;
    if (want) {
      lv_img_set_src(s_selLogoImg, want);
      lv_obj_clear_flag(s_selLogoImg, LV_OBJ_FLAG_HIDDEN);
      lv_obj_add_flag(s_selIni, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(s_selLogoImg, LV_OBJ_FLAG_HIDDEN);
      lv_obj_clear_flag(s_selIni, LV_OBJ_FLAG_HIDDEN);
    }
  }
}

static void updateSelected(uint32_t nowMs) {
  Track* t = tracksSelected();
  setHiddenCached(s_selCont, t == nullptr);
  setHiddenCached(s_selEmpty, t != nullptr);
  if (!t) return;
  selApplyLogoLayout();
  updateSelectedIdentity(t);
  updateSelLogo(t);
  int32_t ageMs = (int32_t)(nowMs - t->lastApiMs);
  if (ageMs < 0) ageMs = 0;
  const bool coasting = ageMs > (int32_t)AR_STALE_TRACK_MS;
  updateSelectedGrid(t, coasting);
  updateSelectedStatus(t, nowMs);
}

// ============================================================
//  Update — time card, weather pill, range pill
// ============================================================
static void updateTimeCard() {
  // Non-blocking clock: time(nullptr) is free, unlike getLocalTime()'s wait
  // loop which would burn its full timeout every 250 ms tick before NTP sync.
  time_t tt = time(nullptr);
  struct tm ti;
  localtime_r(&tt, &ti);
  if (ti.tm_year <= 120) {                     // not synced yet (or offline)
    // F_NUM36 carries only digits+':' — "0:00" stays inside the subset;
    // the sync hint lives on the mono date label instead.
    // "0:00" is a VALID time, which is exactly what makes it a bad null: it
    // sat in the second-loudest slot on the panel while the truth ("WAITING
    // FOR TIME") was 13 px of C_DIM six hundred pixels away. An empty clock
    // card reads as "no time" honestly.
    // C4. Removing the "0:00" lie was right; leaving a 168x52 EMPTY CARD in
    // its place was not, and putting the explanation in the Overview card's
    // date slot -- the opposite corner of the screen -- broke proximity: a
    // status message about a component belongs IN that component. This is
    // also the boot state, so it is the first thing anyone ever sees, and a
    // blank box plus a blank weather band reads as a rendering fault.
    //
    // font_clock36 is digits and ':' only, so the word cannot go in the clock
    // face; micro13 centred in the same card can.
    setTextCached(s_tmTime, s_bufTime, sizeof(s_bufTime), "");
    setHiddenCached(s_tmPm, true);
    setHiddenCached(s_tmSync, false);
    setTextCached(s_tmDate, s_bufDate, sizeof(s_bufDate), "--- \xC2\xB7 --- --");
    return;
  }
  setHiddenCached(s_tmSync, true);
  if (!g_timeSynced) g_timeSynced = true;      // loop context: allowed write

  char b[8];
  if (g_set.clock24) {
    snprintf(b, sizeof(b), "%d:%02d", ti.tm_hour, ti.tm_min);
  } else {
    int h = ti.tm_hour % 12;
    if (h == 0) h = 12;
    snprintf(b, sizeof(b), "%d:%02d", h, ti.tm_min);
  }
  bool timeCh = setTextCached(s_tmTime, s_bufTime, sizeof(s_bufTime), b);
  bool pmCh   = setTextCached(s_tmPm, s_bufPm, sizeof(s_bufPm),
                              ti.tm_hour < 12 ? "AM" : "PM");
  setHiddenCached(s_tmPm, g_set.clock24);
  // Re-centre the pair on any change. The clock is tabular, so its width only
  // moves when the hour crosses one digit to two ("9:05" 79 px, "12:05" 102),
  // and the whole group must stay centred in the card when it does.
  if (timeCh || pmCh) {
    if (g_set.clock24) {
      lv_obj_align(s_tmTime, LV_ALIGN_CENTER, 0, 0);
    } else {
      int tw = txtW(s_bufTime, F_NUM36), pw = txtW(s_bufPm, F_UI12);
      lv_obj_align(s_tmTime, LV_ALIGN_CENTER, -(TM_PM_GAP + pw) / 2, 0);
      lv_obj_align(s_tmPm,   LV_ALIGN_CENTER,  (tw + TM_PM_GAP) / 2, s_pmDy);
    }
  }

  char d[20];
  strftime(d, sizeof(d), "%a \xC2\xB7 %b %d", &ti);
  for (char* p = d; *p; p++)
    if ((unsigned char)*p < 0x80) *p = (char)toupper((unsigned char)*p);
  setTextCached(s_tmDate, s_bufDate, sizeof(s_bufDate), d);
}

static void updateWeatherPill() {
  // The pill is gone; these three widgets are rows in the Overview card now, so
  // hide them individually. (s_wxPill no longer exists — calling
  // setHiddenCached on it would dereference nullptr.)
  // C2. `wxEn && valid` hid icon, temperature and wind together, leaving ~37 px
  // of dead space at the top of the card the eye lands on first -- the same
  // symptom already fixed once for the clock, reached by a different trigger
  // (a cold boot, or any sustained Open-Meteo outage on a device that runs
  // 24/7). The row is turned OFF by the setting and EMPTY by a missing
  // reading, and those are different things: the toggle hides it, an outage
  // shows dashes.
  const bool wxOn = g_set.wxEn;
  const bool show = wxOn && g_wx.valid;
  setHiddenCached(s_wxIcon, !show);
  setHiddenCached(s_wxTemp, !show);
  setHiddenCached(s_wxUnit, !show);
  setHiddenCached(s_wxWindIcon, !show || !s_windIconFits);
  setHiddenCached(s_wxDir, !show);
  setHiddenCached(s_wxSpd, !show);
  setHiddenCached(s_wxSpdUnit, !show);
  setHiddenCached(s_wxNone, !(wxOn && !g_wx.valid));
  if (!show) return;

  const lv_img_dsc_t* ic = wxIconFor(g_wx.wmoCode);
  if (ic != s_wxIconSrc) {
    s_wxIconSrc = ic;
    lv_img_set_src(s_wxIcon, ic);
  }
  char b[32];
  // A DISPLAY preference. g_wx.tempC stays Celsius everywhere else —
  // /api/state's temp_c, MQTT and the weather cache are all canonical.
  snprintf(b, sizeof(b), "%d", (int)lroundf(unitsTemp(g_wx.tempC)));
  bool tempCh = setTextCached(s_wxTemp, s_bufTemp, sizeof(s_bufTemp), b);
  // The unit is written by the layout block below, which is the only code that
  // knows whether the letter fits. Writing it here too would put "\xC2\xB0" "C" back
  // every tick in tight mode -- an unconditional invalidation, rule 8.
  static int8_t sUnitWas = -1;
  const bool unitCh = (sUnitWas != (int8_t)g_set.units);
  sUnitWas = (int8_t)g_set.units;
  snprintf(b, sizeof(b), "%d", (int)lroundf(unitsSpeed(g_wx.windKmh)));
  bool spdCh = setTextCached(s_wxSpd, s_bufWspd, sizeof(s_bufWspd), b);
  bool dirCh = setTextCached(s_wxDir, s_bufWdir, sizeof(s_bufWdir),
                             cardinal8((float)g_wx.windDirDeg));

  // F35. The row is two groups -- [icon temp unit] and [icon dir speed] -- and
  // it only READS as two if the gutter between them is clearly larger than the
  // gaps inside them. The old code spent the slack evenly on both wind gaps
  // and left the gutter fixed at 6, so at -40 C / NW 120 every space on the
  // row was 2-6 px and the whole thing collapsed into one string.
  //
  // Now the inner gaps are fixed small and the gutter takes ALL the slack.
  //
  // B1. The wind had NO unit in either system -- unitsSpeedLabel() was written
  // and never called. On an aviation instrument an unlabelled speed means
  // KNOTS, and this one is km/h, so "NW 12" was not merely terse, it was
  // wrong to the audience most likely to read it.
  //
  // The row is full, so the unit had to come out of something. Measured: the
  // temperature group is 52 px and the wind group 54, leaving a 27 px gutter,
  // and "KMH" is 24 -- it eats the gutter whole. The trade is between the two
  // units, and only one of the two readings is actually ambiguous without its
  // label: 21 vs 70 can only be Celsius vs Fahrenheit in habitable weather,
  // while 12 could be km/h, mph or knots. So the temperature keeps its degree
  // RING and gives up its letter permanently, and the wind gets a unit.
  // Label the ambiguous reading, not the obvious one.
  //
  // If even that will not fit (-40 with a three-digit wind), shed the wind
  // ICON rather than the wind unit: the direction beside it already says the
  // reading is wind, so the pictogram is the most redundant thing in the row.
  //
  // The temperature moves the wind block too -- it is what the block has to
  // clear -- so a change to any of the three re-lays the whole row. unitCh is
  // in there for exactly one reading: -40 is the same number in C and F, so
  // toggling the unit at -40 changes nothing else that would trigger this.
  if (tempCh || spdCh || dirCh || unitCh) {
    const int tempW = txtW(s_bufTemp, F_UI15);
    const int dirW  = txtW(s_bufWdir, F_UI12);
    const int spdW  = txtW(s_bufWspd, F_UI15);
    const int windW = WX_ICON_PX + OV_TOKEN_GAP + dirW + OV_TOKEN_GAP + spdW;

    // Wind unit, abbreviated: unitsSpeedLabel() gives "km/h" (35 px) which the
    // row cannot afford, so the row uses the 3-character form.
    const char* sUnit = unitsImperial() ? "MPH" : "KMH";
    const int   sUnitW = txtW(sUnit, F_UI12);
    setTextCached(s_wxSpdUnit, s_bufWunit, sizeof(s_bufWunit), sUnit);

    const char* unit = "\xC2\xB0";       // ring only -- see the note above
    const int unitW = txtW(unit, F_UI12);
    setTextCached(s_wxUnit, s_bufUnit, sizeof(s_bufUnit), unit);
    lv_obj_set_x(s_wxUnit, OV_TEMP_X + tempW + OV_UNIT_GAP);

    const int tempEnd = OV_TEMP_X + tempW + OV_UNIT_GAP + unitW;
    int windW2 = windW + OV_UNIT_GAP + sUnitW;
    s_windIconFits = (CONTENT_W - tempEnd - windW2) >= OV_GUTTER_MIN;
    if (!s_windIconFits) windW2 -= WX_ICON_PX + OV_TOKEN_GAP;
    setHiddenCached(s_wxWindIcon, !s_windIconFits);

    int x = CONTENT_W - sUnitW;            // right to left from the edge
    lv_obj_set_x(s_wxSpdUnit, x);
    x -= OV_UNIT_GAP + spdW;
    lv_obj_set_x(s_wxSpd, x);
    x -= OV_TOKEN_GAP + dirW;
    lv_obj_set_x(s_wxDir, x);
    if (s_windIconFits) lv_obj_set_x(s_wxWindIcon, x - OV_TOKEN_GAP - WX_ICON_PX);
  }
}

static void updateRangePill() {
  // The stepper clamps rather than wrapping (B7), so a chevron at the end of
  // its travel does nothing. Say so: C_FAINT is legitimate here where it would
  // not be for text, because a chevron is decoration.
  setColorCached(s_rngChL, &s_colChL, uiRangeAtEnd(-1) ? C_FAINT : C_CY_SOFT);
  setColorCached(s_rngChR, &s_colChR, uiRangeAtEnd(+1) ? C_FAINT : C_CY_SOFT);

  char b[24];
  // g_set.rangeKm stays the canonical kilometre step -- it keys the map cache
  // (/mp/r<km>), the track filter and the API. Only the pill converts.
  snprintf(b, sizeof(b), "%d %s", unitsDistI((float)g_set.rangeKm),
           unitsDistLabelUpper());
  setTextCached(s_rngLbl, s_bufRange, sizeof(s_bufRange), b);
}

// ============================================================
//  Public API
// ============================================================
void cardsBuild(lv_obj_t* parent) {
  if (s_built) {
    Serial.println("[cards] cardsBuild called twice - ignored");
    return;
  }
  if (!parent) {
    Serial.println("[cards] cardsBuild: null parent");
    return;
  }
  buildOverview(parent);
  buildSelected(parent);
  buildTimeCard(parent);
  // Left plate reaches back to CORNER_LEFT; right plate runs to the screen edge.
  buildCornerBtn(parent, CORNER_LEFT, CORNER_SPLIT - CORNER_LEFT, HELP_X,
                 "?", F_UI12, onHelpClicked, true);
  buildCornerBtn(parent, CORNER_SPLIT, SCR_W - CORNER_SPLIT, GEAR_X,
                 LV_SYMBOL_SETTINGS, F_SYM16, onSettingsClicked);
  buildRangePill(parent);
  buildPassBanner(parent);
  s_built = true;
  Serial.println("[cards] built");
  cardsUpdate(millis());                       // populate initial texts
}

void cardsUpdate(uint32_t nowMs) {
  if (!s_built) return;
  updateOverview(nowMs);
  updateSelected(nowMs);
  updateTimeCard();
  updateWeatherPill();
  updateRangePill();
  updatePassBanner();
}
