// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// mqtt_text.h — what svc/mqtt.cpp may print and publish (security review
// C12, and B11's MQTT alphabet).
#pragma once
#include <stddef.h>

// The broker URI as it may appear in a log: "scheme://host:port" and nothing
// else -- no user, no password, no path. v7.2.6 printed the whole configured
// URI, credentials included, on a bad scheme or port. Anything that does not
// parse becomes "(unparseable uri)"; a host or port containing characters
// outside [A-Za-z0-9.-:[]] is replaced by "?".
void mqttUriForLog(const char* uri, char* out, size_t cap);

// A value that goes into an MQTT payload Home Assistant will display:
// [A-Za-z0-9 ._-] only, leading/trailing spaces trimmed. The nearest
// aircraft's callsign comes off the ADS-B wire, and the source name off the
// configured feeder URL; neither may carry markup, quotes or control bytes
// into a dashboard. Returns false (and writes "") if nothing is left.
bool mqttSafeText(const char* in, char* out, size_t cap);
