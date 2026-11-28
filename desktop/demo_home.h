// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// demo_home.h — the ONE location every published image is rendered at.
//
// London Heathrow's aerodrome reference point: public, instantly recognisable
// and busy enough that the synthetic traffic in scenarios.cpp is plausible.
// It exists as a named constant because the previous harness home was a
// "round, obviously synthetic" pair that turned out to sit a few km from a
// real installation -- round numbers are not neutral, they are just round.
//
// firmware/tools/tintpreview.py's usage examples use the same pair, and
// tools/policy-check.sh fails if either drifts from this file.
#pragma once
#define AR_DEMO_LAT  51.4700
#define AR_DEMO_LON  -0.4543
