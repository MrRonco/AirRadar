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

// ---- R2-C1: an upgrade writes nothing to flash at boot ----
// /mp/key says only WHERE the cache was built; the trailer is the authority
// on WHAT a file holds. So a recipe change never wipes: each older file is
// simply not drawn, and the next fetch of its range overwrites it in place.
// (R2-C1 also kept a v7.2.x or older-recipe map ON SCREEN until replaced; that
// half went in v7.3.0, with the previous provider's credit, because no
// pre-7.3.0 build is in use.)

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

enum MapCacheUse : uint8_t {
  MAPC_REJECT,      // not drawn, not deleted (a delete is a flash write):
                    // absent trailer (v7.2.x), another recipe, range or
                    // place, damage, or the wrong size
  MAPC_USE,         // trailer proves recipe, range and place
};
// fileSize: the file's size. trailer: its last kMapTrailerBytes, or null when
// the file is too short to have them. lat must already be mapClampLat()ed.
MapCacheUse mapCacheClassify(size_t fileSize, size_t pixelBytes, const uint8_t* trailer,
                             uint32_t recipe, int rangeKm, double lat, double lon);
