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
