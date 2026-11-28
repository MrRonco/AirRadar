// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// geo.h — position and range predicates that NaN cannot pass.
//
// ArduinoJson parses "lat": 1e999 as +inf and reports is<float>() true, the
// haversine of that is NaN, and `if (d > range) continue;` is false for NaN --
// so a hostile feed could put a NaN-position aircraft "in range", pin the
// nearest-40 selection and reach (int)NaN in the UI (security review C3/S11).
// Every range test is written as !(d <= range) through geoWithinRange().
#pragma once

// Finite and on the globe: |lat| <= 90, |lon| <= 180.
bool geoLatLonValid(double lat, double lon);
// 0 <= distKm <= rangeKm, false for any NaN or infinity.
bool geoWithinRange(float distKm, float rangeKm);
// Great-circle distance in km (haversine, mean Earth radius). Moved here from
// core/state.cpp (R3-C5) so the feed's range filter is host-testable;
// haversineKm() there now calls this, so there is one formula.
float geoDistanceKm(double la1, double lo1, double la2, double lo2);
