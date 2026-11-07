// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// cache_rec.h — self-describing records for the on-flash caches.
//
// Rule 24: a derived-artefact cache key must cover the recipe, not just the
// inputs. The map cache was keyed by ONE file (/mp/key) for all four ranges,
// so nothing tied /mp/r50 to "range 50" -- and when a stale global wrote
// range-150 pixels into it (security review C2) that was invisible and
// permanent. Each map blob now ends with a trailer naming exactly what it
// depicts; a load that asks for anything else is a miss, and the next fetch
// overwrites the file. The trailer travels inside the SAME chunked write, so
// it costs no extra flash operation (rule 22).
#pragma once
#include <stddef.h>
#include <stdint.h>

static const size_t kMapTrailerBytes = 24;

// Map lat/lon to integer microdegrees -- the same precision /mp/key uses.
void mapTrailerEncode(uint8_t out[kMapTrailerBytes], uint32_t recipe, int rangeKm,
                      double lat, double lon);
// True only for an intact trailer describing exactly this recipe/range/place.
bool mapTrailerMatches(const uint8_t in[kMapTrailerBytes], uint32_t recipe, int rangeKm,
                       double lat, double lon);

// ---- R2-C1: keep the maps a v7.2.x device already has ----
// The owner's decision: an upgrade must not wipe a working map, least of all
// while the tile provider serves a placeholder and no replacement could be
// fetched. The trailer is now the authority on WHAT a file holds; /mp/key
// says only WHERE the cache was built, so the recipe no longer takes part in
// the wipe decision.

// The first recipe whose files end in a trailer. Anything a lower recipe wrote
// is a "legacy" file: pixels only, nothing to prove which range they show.
static const uint32_t kMapFirstTrailerRecipe = 4;

// /mp/key as text: "lat,lon" (before v7.2.4) or "lat,lon,r<recipe>".
struct MapKey {
  double lat, lon;
  uint32_t recipe;      // 0: no suffix (written before v7.2.4)
};
bool mapKeyParse(const char* text, MapKey* out);
void mapKeyFormat(char* out, size_t cap, double lat, double lon, uint32_t recipe);

// Boot: KEEP touches nothing on flash; REKEY wipes every range and writes the
// key. Only the PLACE decides -- a recipe bump is handled file by file.
enum MapKeyPlan : uint8_t { MAPKEY_KEEP, MAPKEY_REKEY };
MapKeyPlan mapKeyBootPlan(const char* keyText, double homeLat, double homeLon);

// May a trailer-less file be shown? Only when the key that came with it names
// this home and was written by firmware that wrote no trailers.
bool mapKeyAllowsLegacy(const char* keyText, double homeLat, double homeLon);

enum MapCacheUse : uint8_t {
  MAPC_REJECT,      // not shown, not deleted (a delete is a flash write)
  MAPC_USE,         // trailer proves recipe, range and place
  MAPC_USE_LEGACY,  // v7.2.x pixels, or a trailer from an OLDER recipe that
                    // proves this range and place: shown for their own
                    // range only, and replaced in place by the first
                    // verified fetch
};
// fileSize: the file's size. trailer: its last kMapTrailerBytes, or null when
// the file is too short to have them. lat must already be mapClampLat()ed.
MapCacheUse mapCacheClassify(size_t fileSize, size_t pixelBytes, const uint8_t* trailer,
                             uint32_t recipe, int rangeKm, double lat, double lon,
                             bool legacyAllowed);
