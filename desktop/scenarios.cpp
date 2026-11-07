// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// scenarios.cpp — the fake world.
//
// This is the reason the harness exists. On the device, seeing a squawk 7600 or
// a -40 degree reading means waiting for one to happen or flashing firmware
// that hardcodes it — and it was exactly that kind of probe build that
// boot-looped the panel. Here a scenario is a keypress.
//
// Every scenario is a WORST CASE or an EDGE, not a pretty picture. Layout bugs
// live at the extremes: "-3072" fpm is 5 tabular digits, "-40" plus a unit is
// the widest the weather row ever gets, and an empty sky is the state most
// screens are never tested in.
//
// The traffic is invented around desktop/demo_home.h (London Heathrow) so it
// is plausible there -- transatlantic heavies, European short-haul, a light
// aircraft -- and it is placed by bearing and distance, never copied off a
// feeder. A real capture's callsigns, distances and time are enough to find
// the receiver; these are not anyone's receiver.
#include <cstring>
#include <cmath>
#include "Arduino.h"
#include "scenarios.h"
#include "../firmware/AirRadar/src/core/state.h"
#include "../firmware/AirRadar/src/core/tracks.h"
#include "../firmware/AirRadar/src/ui/spark.h"

static void clearTracks() {
  for (int i = 0; i < AR_MAX_TRACKS; i++) g_tracks[i].valid = false;
  g_selHex[0] = 0;
  g_orderN = 0;
  g_heardCount = 0;
  g_inRangeTotal = 0;
}

// Place a track at a bearing/distance from home so it lands where you expect.
static Track* put(int slot, const char* hex, const char* flight, const char* op,
                  const char* type, const char* reg, int altFt, float gs,
                  float trk, int vs, float bearingDeg, float km,
                  const char* squawk = "1200",
                  const char* origin = "", const char* dest = "") {
  Track& t = g_tracks[slot];
  memset(&t, 0, sizeof(t));
  t.valid = true;
  strlcpy(t.hex, hex, sizeof(t.hex));
  strlcpy(t.flight, flight, sizeof(t.flight));
  strlcpy(t.ownOp, op, sizeof(t.ownOp));
  strlcpy(t.typeCode, type, sizeof(t.typeCode));
  strlcpy(t.reg, reg, sizeof(t.reg));
  strlcpy(t.squawk, squawk, sizeof(t.squawk));
  strlcpy(t.year, "2019", sizeof(t.year));
  strlcpy(t.origin, origin, sizeof(t.origin));
  strlcpy(t.dest,   dest,   sizeof(t.dest));
  t.routeTried = true;
  t.altFt = altFt; t.gsKt = gs; t.trackDeg = trk; t.vRateFpm = vs;
  t.navAltFt = -1;
  t.lastApiMs = millis();
  const double R = 6371.0, br = bearingDeg * M_PI / 180.0, d = km / R;
  const double la1 = g_set.homeLat * M_PI / 180.0, lo1 = g_set.homeLon * M_PI / 180.0;
  const double la2 = asin(sin(la1) * cos(d) + cos(la1) * sin(d) * cos(br));
  const double lo2 = lo1 + atan2(sin(br) * sin(d) * cos(la1), cos(d) - sin(la1) * sin(la2));
  t.lat = la2 * 180.0 / M_PI;
  t.lon = lo2 * 180.0 / M_PI;
  return &t;
}

const char* scenarioName(int n) {
  switch (n) {
    case SCN_TYPICAL:   return "typical traffic";
    case SCN_EMPTY:     return "empty sky";
    case SCN_EMERGENCY: return "squawk 7600 emergency";
    case SCN_EXTREMES:  return "layout extremes (-40 C, NW 120, -3072 fpm, FL450)";
    case SCN_CROWDED:   return "crowded (30 aircraft)";
    case SCN_COASTING:  return "all coasting / stale feed";
    case SCN_NOTIME:    return "no NTP yet";
    case SCN_LEFTRING:  return "pinned target has left the range ring";
    case SCN_SHOWCASE:  return "showcase (busy sky, for published images)";
    case SCN_CLOUD:     return "cloud fallback (adsb.lol, healthy)";
    default:            return "?";
  }
}

// The sparkline samples once a minute, so a headless shot would otherwise show
// a single bar. sparkSample() takes its timestamp as a parameter, so the fake
// world can hand it a synthetic hour without the firmware knowing.
static void seedSparkHistory() {
  static const uint8_t shape[SPARK_SLOTS] = {
    2,3,3,4,6,5,7,8,8,9,11,12,10,9,8,7,6,6,5,7,
    9,12,14,15,13,11,9,8,6,5,4,4,3,5,7,9,11,13,14,16,
    15,13,12,10,9,7,6,8,10,12,13,11,9,8,7,6,5,6,7,6 };
  for (int i = 0; i < SPARK_SLOTS; i++)
    sparkSample((uint32_t)(i + 1) * 60000U + 1U, shape[i]);
  sparkRedraw();
}

void scenarioApply(int n) {
  seedSparkHistory();
  clearTracks();
  // Sane baseline; individual scenarios override.
  g_wx.valid = true; g_wx.tempC = 21.0f; g_wx.windKmh = 12.0f;
  g_wx.windDirDeg = 315; g_wx.wmoCode = 0;
  g_iss.valid = false;
  g_feedIsLocal = true; g_feedMsgRate = 24.0f;
  g_lastGoodApply = millis();
  g_timeSynced = true;
  g_fakeNtpSynced = true;

  switch (n) {
    case SCN_EMPTY:
      g_heardCount = 0;
      break;

    case SCN_EMERGENCY:
      put(0, "c04a11", "ACA337", "AIR CANADA", "B77W", "C-FSYN", 34000, 431, 273, 64,  70, 109, "7600", "YYZ", "LHR");
      put(1, "a1b2c3", "UAL770", "UNITED AIRLINES INC", "B763", "N37502", 40000, 452, 190, 0, 200, 178);
      put(2, "4ca123", "EIN434", "Aer Lingus", "A320", "EI-SYN", 21000, 388, 95, -900, 320, 88);
      strlcpy(g_selHex, "c04a11", sizeof(g_selHex));
      g_heardCount = 3;
      break;

    case SCN_EXTREMES:
      // Every value at the width the layout has to survive.
      g_wx.tempC = -40.0f; g_wx.windKmh = 120.0f; g_wx.windDirDeg = 315; g_wx.wmoCode = 75;
      put(0, "abcdef", "SWR9999", "SWISS INTERNATIONAL AIR LINES LTD", "B77W",
          "HB-JNA", 45000, 999, 359, -3072, 45, 248, "7700", "ZRH", "YYZ");
      put(1, "000001", "", "", "", "", -1, 0, 0, 0, 180, 12);   // unknown everything
      strlcpy(g_selHex, "abcdef", sizeof(g_selHex));
      g_heardCount = 2;
      break;

    case SCN_CROWDED: {
      static const char* ops[6] = {"BRITISH AIRWAYS", "easyJet", "Ryanair",
                                   "UNITED AIRLINES INC", "Aer Lingus", ""};
      // AR_MAX_TRACKS aircraft, not 30 -- the interesting case is the table
      // exactly full, because that is when the feeder starts discarding and
      // the CAPPED disclosure has to appear.
      for (int i = 0; i < AR_MAX_TRACKS; i++) {
        char hex[8], fl[12];
        snprintf(hex, sizeof(hex), "40%04x", i);
        snprintf(fl, sizeof(fl), "%s%03d", (i % 3 == 0) ? "BAW" : (i % 3 == 1) ? "EZY" : "RYR", i);
        put(i, hex, fl, ops[i % 6], "A320", "G-SYNA",
            3000 + i * 1400, 260 + i * 6, (float)(i * 12 % 360),
            (i % 5 - 2) * 700, (float)(i * 12 % 360), 15.0f + i * 7.5f);
      }
      g_heardCount = 61;
      g_inRangeTotal = 57;      // 57 were in range; the table holds 40
      break;
    }

    case SCN_COASTING:
      put(0, "406a11", "BAW184", "BRITISH AIRWAYS", "A321", "G-SYNB", 33000, 472, 137, 0, 60, 147);
      put(1, "a1b2c3", "DAL298", "DELTA AIR LINES INC", "A332", "N3746H", 37000, 445, 250, 0, 240, 96);
      // Older than AR_STALE_TRACK_MS: both should render translucent and the
      // Overview should show a COASTING count.
      g_tracks[0].lastApiMs = millis() - 40000;
      g_tracks[1].lastApiMs = millis() - 52000;
      strlcpy(g_selHex, "a1b2c3", sizeof(g_selHex));  // pinned AND coasting: the
                                                     //  card mixes an estimate
                                                     //  with frozen readings
      g_lastGoodApply = millis() - 45000;      // drives the STALE feed state
      g_feedIsLocal = false;                   // and the CLOUD fallback dot
      g_heardCount = 2;
      break;

    case SCN_LEFTRING:
      // The pinned aircraft is OUTSIDE the ring. tracksFindByHex() has no
      // range test but the scope loop does, so the card stays populated while
      // the disc shows no blip -- the two halves of the instrument disagreeing.
      put(0, "406a11", "BAW184", "BRITISH AIRWAYS", "A321", "G-SYNB", 33000, 472, 137, 0,
          60, 268, "1200", "LHR", "CPH");                    // 268 km, ring is 250
      put(1, "a1b2c3", "DAL298", "DELTA AIR LINES INC", "A332",
          "N3746H", 37000, 445, 250, -640, 240, 96, "1200", "AMS", "ATL");
      strlcpy(g_selHex, "406a11", sizeof(g_selHex));         // pinned, out of range
      g_heardCount = 2;
      break;

    case SCN_NOTIME:
      g_fakeNtpSynced = false;      // reaches the real tm_year <= 120 branch
      g_timeSynced = false;
      g_wx.valid = false;
      g_heardCount = 0;
      break;

    case SCN_SHOWCASE: {
      // What the README leads with: a busy afternoon, declutter under load, a
      // few coasting marks and a long-haul arrival pinned so the right card is
      // full. Bearings follow the real geography loosely -- holding stacks
      // NE/SE/SW, departures west, transatlantic tracks NW, Gatwick south.
      struct S { const char *hex, *fl, *op, *ty, *reg; int alt; float gs, trk;
                 int vs; float brg, km; const char *o, *d; };
      static const S sky[] = {
        {"7c4a21", "QFA9",   "QANTAS AIRWAYS",      "B789", "VH-SYN", 14000, 318, 292, -1600, 118,  64, "PER", "LHR"},
        {"406a1b", "BAW12K", "BRITISH AIRWAYS",     "A388", "G-SYNC",  9000, 255, 268, 2400,  262,  31, "LHR", "LAX"},
        {"4007f3", "VIR3N",  "VIRGIN ATLANTIC",     "A35K", "G-SYND", 24000, 410, 300, 1800,  292,  88, "LHR", "JFK"},
        {"896180", "UAE1",   "EMIRATES",            "A388", "A6-SYN",  7000, 220,  95,  -700,  48,  27, "DXB", "LHR"},
        {"3c6a12", "DLH4TL", "Lufthansa",           "A20N", "D-ASYN", 11000, 280, 285, -1100, 102, 46, "FRA", "LHR"},
        {"484f2a", "KLM1001","KLM",                 "E190", "PH-SYN",  8000, 240, 250,  -800,  74, 33, "AMS", "LHR"},
        {"39a4d1", "AFR1680","AIR FRANCE",          "A320", "F-HSYN", 36000, 450, 340,     0, 160, 120, "CDG", "DUB"},
        {"4ca7b1", "EIN162", "Aer Lingus",          "A321", "EI-SYN",  6000, 210,  85,  -900, 236, 25, "DUB", "LHR"},
        {"c04a11", "ACA858", "AIR CANADA",          "B77W", "C-FSYN", 38000, 488, 110,  -200, 300, 190, "YVR", "LHR"},
        {"a1b2c3", "AAL106", "AMERICAN AIRLINES",   "B77W", "N7SYN",  35000, 470, 118,     0, 284, 228, "JFK", "LHR"},
        {"ab12cd", "UAL901", "UNITED AIRLINES INC", "B763", "N6SYN",  34000, 462, 112,  -400, 312, 176, "IAD", "LHR"},
        {"4b1803", "SWR3MV", "SWISS",               "A221", "HB-SYN", 26000, 390, 128,  1900,  132, 95, "LHR", "ZRH"},
        {"406b44", "EZY81RP","easyJet",             "A320", "G-SYNE",  4000, 220, 190,  2100, 178, 41, "LGW", "PMI"},
        {"4d2219", "RYR4KZ", "Ryanair",             "B38M", "EI-SYM", 31000, 444,  58,     0,  24, 70, "STN", "CPH"},
        {"471f8b", "QTR7",   "QATAR AIRWAYS",       "B77W", "A7-SYN", 17000, 330, 296, -1500,  98, 140, "DOH", "LHR"},
        {"43ea87", "GSYNA",  "",                    "C172", "G-SYNA",  2400, 104, 290,   300, 205, 14, "",    ""},
        {"4b1a91", "THY1ZA", "TURKISH AIRLINES",    "A333", "TC-SYN", 37000, 470, 120,     0,  60, 205, "LHR", "IST"},
        {"461f2e", "FIN7AX", "Finnair",             "A359", "OH-SYN", 39000, 495,  48,     0,  20, 236, "LHR", "HEL"},
        {"4ac9e1", "SAS1504","SAS",                 "A20N", "SE-SYN", 33000, 452, 232,  -900,  52, 170, "CPH", "LHR"},
        {"4951d2", "TAP1366","TAP AIR PORTUGAL",    "A21N", "CS-SYN", 30000, 438, 205,  -300, 196, 182, "LHR", "LIS"},
      };
      const int n = (int)(sizeof(sky) / sizeof(sky[0]));
      for (int i = 0; i < n; i++)
        put(i, sky[i].hex, sky[i].fl, sky[i].op, sky[i].ty, sky[i].reg, sky[i].alt,
            sky[i].gs, sky[i].trk, sky[i].vs, sky[i].brg, sky[i].km, "1200",
            sky[i].o, sky[i].d);
      strlcpy(g_tracks[0].squawk, "4721", sizeof(g_tracks[0].squawk));
      strlcpy(g_tracks[0].year, "2018", sizeof(g_tracks[0].year));
      strlcpy(g_tracks[0].desc, "BOEING 787-9", sizeof(g_tracks[0].desc));
      // Three out at the edge of coverage have not been heard for a while, so
      // they coast -- the tilde marks are part of what the image has to show.
      g_tracks[10].lastApiMs = millis() - 31000;
      g_tracks[17].lastApiMs = millis() - 26000;
      g_tracks[19].lastApiMs = millis() - 44000;
      strlcpy(g_selHex, "7c4a21", sizeof(g_selHex));
      g_heardCount = 23;
      g_feedMsgRate = 61.0f;
      g_wx.tempC = 14.0f; g_wx.windKmh = 19.0f; g_wx.windDirDeg = 240; g_wx.wmoCode = 2;
      break;
    }

    case SCN_CLOUD:
      // The feeder is unreachable and adsb.lol answers: fresh traffic, no
      // STALE, no feeder rate (that is the local feeder's own stats). The
      // state the ODbL credit exists for -- scenario 6 is cloud too, but
      // stale, so it shows the credit beside a STALE status line.
      put(0, "c04a11", "ACA184", "AIR CANADA", "B789", "C-FSYN", 33000, 472, 137, 0,   60, 147, "1200", "LHR", "YYZ");
      put(1, "a1b2c3", "DAL298", "DELTA AIR LINES INC", "A332", "N3746H", 37000, 445, 250, -640, 240, 96, "1200", "AMS", "ATL");
      put(2, "3c6a12", "DLH239", "Lufthansa", "A20N", "D-ASYN", 21000, 388, 95, 1200, 320, 52, "1200", "LHR", "FRA");
      put(3, "484f2a", "KLM264", "KLM", "E195", "PH-SYN", 39000, 484, 110, -64, 285, 168);
      strlcpy(g_selHex, "c04a11", sizeof(g_selHex));
      g_feedIsLocal = false;
      g_feedMsgRate = -1.0f;
      g_lastGoodApply = millis() - 3000;       // "CLOUD · 3s"
      g_heardCount = 4;
      break;

    case SCN_TYPICAL:
    default:
      put(0, "c04a11", "ACA184", "AIR CANADA", "B789", "C-FSYN", 33000, 472, 137, 0,   60, 147, "1200", "LHR", "YYZ");
      put(1, "a1b2c3", "DAL298", "DELTA AIR LINES INC", "A332", "N3746H", 37000, 445, 250, -640, 240, 96, "1200", "AMS", "ATL");
      put(2, "3c6a12", "DLH239", "Lufthansa", "A20N", "D-ASYN", 21000, 388, 95, 1200, 320, 52, "1200", "LHR", "FRA");
      put(3, "4ca7b1", "EIN122", "Aer Lingus", "A333", "EI-SYN", 37000, 505, 275, 0,  15, 205, "1200", "DUB", "JFK");
      put(4, "484f2a", "KLM264", "KLM", "E195", "PH-SYN", 39000, 484, 110, -64, 285, 168);
      // Inbound: track 290 against a bearing of 130 is closing at cos(160) of
      // its ground speed, so this exercises the approach readout.
      put(5, "43ea87", "GSYNA", "", "C172", "G-SYNA", 4200, 104, 290, 300, 130, 23);
      strlcpy(g_selHex, "c04a11", sizeof(g_selHex));
      g_heardCount = 8;
      break;
  }
  tracksRebuildOrder();
}
