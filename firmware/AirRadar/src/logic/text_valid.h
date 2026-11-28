// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// text_valid.h — the alphabets that strings from the network are held to.
//
// Why (security review S9): every string the panel shows or serves -- the
// feeder's callsign, registration, type, operator; adsbdb's airline and
// airports -- arrives from a host we do not control, and some of it straight
// off the ADS-B wire, where anyone with an SDR can transmit. v7.2.6 copied
// them verbatim into g_tracks, /rt/tbl, MQTT and the web console. The web
// console escapes on output (WP-A, C9); this is the other half: nothing
// outside the field's own alphabet gets in at all, so a cached record or an
// MQTT payload cannot carry markup either.
//
// Every function writes a NUL-terminated result of at most cap-1 bytes and
// never reads past the input's terminator.
#pragma once
#include <stddef.h>

// ICAO address as readsb writes it: an optional '~' (a non-ICAO, TIS-B or
// anonymised address) and exactly six hex digits. Lower-cased into out[8].
// Returns false, and writes "", for anything else -- the hex is the track's
// identity key, so a plane without a valid one is dropped, not repaired.
bool textHexClean(const char* in, char out[8]);

// Exactly four octal digits, or "" (a squawk is an octal code; 8 and 9 do not
// exist). out must hold 5.
void textSquawkClean(const char* in, char* out, size_t cap);

// Identifiers: callsign, registration, type code, emitter category.
// Keeps [A-Za-z0-9 -], drops everything else, and trims surrounding spaces
// (readsb pads callsigns to eight characters). Inner spaces are kept.
void textIdentClean(const char* in, char* out, size_t cap);

// Free text: airframe description, operator, airline name. Keeps printable
// ASCII (0x20-0x7E, which is also what every panel font can draw) minus the
// five HTML-significant characters < > " ' &. Non-ASCII bytes are dropped
// rather than shown as tofu boxes.
void textFreeClean(const char* in, char* out, size_t cap);

// Digits only (the airframe year).
void textDigitsClean(const char* in, char* out, size_t cap);

// IATA airport code as adsbdb returns it: "" (unknown) or 3-4 of [A-Z0-9].
bool textAirportValid(const char* s);

// True if s is unchanged by the cleaner, i.e. already in the alphabet. Used to
// refuse to replay a cached record that today's validation would not write.
bool textIsFree(const char* s, size_t cap);
