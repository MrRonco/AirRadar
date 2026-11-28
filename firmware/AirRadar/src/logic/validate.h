// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// validate.h — whole-string input checks shared by every web entry point.
//
// Rule 30 was fixed once, in /save, and the same partial-validation bug lived
// on in /api/config: toDouble() parses "12,34" as 12, "abc" as 0, and both
// pass a range test. One implementation now serves /save, /api/config, the
// network forms and the touch UI, so the next entry point cannot drift.
//
// Plain C++17, no Arduino types: const char* in, plain values out.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "../config.h"

// Optional sign, digits, at most one '.', at least one digit. Surrounding
// ASCII whitespace is trimmed (the form handlers always trimmed). Anything
// else anywhere in the string -- a comma, a letter, an exponent, "inf" --
// rejects the whole value. Returns false and leaves *out alone on rejection.
bool parseStrictDouble(const char* s, double* out);
bool parseLat(const char* s, double* out);     // strict and -90..90
bool parseLon(const char* s, double* out);     // strict and -180..180
// The home location (review S-L1). 0,0 is what an erased device has
// (AR_DEFAULT_LAT/LON, open sea), so it means "never set": the first run
// asks for a location while it is stored. homeLocationSet() is that test,
// and logic/first_run uses it. A MOVE to 0,0 is refused on every entry point
// -- the panel's editor, /save and /api/config -- or a LAN client could park
// the panel on the location step at the next boot. Leaving an unset location
// unset is not a move, so a form that echoes it back is not refused.
bool homeLocationSet(double lat, double lon);    // on the globe, and not 0,0
bool homeMoveAllowed(double curLat, double curLon, double newLat, double newLon);
// Optional sign and digits only, within int32.
bool parseStrictInt(const char* s, long* out);
// "1"/"true"/"on" -> 1, "0"/"false"/"off" -> 0, anything else -> -1. The old
// argBool() turned a typo ("yes") into "off" and silently disabled a layer.
int parseStrictBool(const char* s);

// http:// or https://, a non-empty remainder, at most AR_URL_MAX bytes, and
// no whitespace or control characters.
bool httpUrlValid(const char* s);
bool wifiSsidValid(const char* s);    // 1..AR_SSID_MAX bytes
bool wifiPassValid(const char* s);    // 0..AR_WIFI_PASS_MAX bytes (0 = keep)
bool panelPassValid(const char* s);   // AR_PPASS_MIN..AR_PPASS_MAX printable ASCII

// "mqtt://user:pass@host:port" -> "mqtt://host:port". Always terminates.
void mqttUriRedact(const char* uri, char* out, size_t cap);

// What a submitted MQTT URI means against the stored one. Blank keeps (rule
// 14), "-" clears, and the redacted echo of the stored URI keeps too: GET
// /api/config serves the redacted form, so a client that reads, edits another
// field and writes the document back would otherwise erase the credentials.
enum MqttUriAction { MQTT_URI_KEEP, MQTT_URI_CLEAR, MQTT_URI_SET, MQTT_URI_INVALID };
MqttUriAction mqttUriDecide(const char* stored, const char* submitted);

// Dotted quad, four decimal octets 0..255, no leading zeros, surrounding
// whitespace trimmed. Host byte order (192.0.2.10 -> 0xC000020A).
bool parseIpv4(const char* s, uint32_t* out);
// Contiguous, prefix length 1..30 (a /31 or /32 leaves no usable host here).
bool netmaskValid(uint32_t mask);

enum StaticIpResult {
  STATIC_IP_OK,
  STATIC_IP_BAD_ADDR,   // 0.0.0.0, loopback, multicast, network or broadcast
  STATIC_IP_BAD_MASK,
  STATIC_IP_BAD_GW,     // outside the subnet, or equal to the address
  STATIC_IP_BAD_DNS,
  STATIC_IP_BAD_FORMAT, // a field is not a dotted quad
};
StaticIpResult staticIpCheck(uint32_t ip, uint32_t gw, uint32_t mask,
                             uint32_t dns, bool hasDns);
// The /net form as submitted: parse all four (a blank DNS means "use the
// gateway"), then the policy above. Review C13: the form used to accept
// anything IPAddress::fromString() parsed, 0.0.0.0 included, and reboot the
// panel off the network.
StaticIpResult staticIpFormCheck(const char* ip, const char* gw, const char* mask,
                                 const char* dns);
const char* staticIpResultText(StaticIpResult r);

// Web & API password (review S12). The touchscreen and the web console used
// to store any non-empty string, so "1" was a password guarding /update.
// 8..64 printable ASCII: what the panel keyboard can type, and nothing that
// could split an Authorization header.
enum PanelPassAction { PPASS_KEEP, PPASS_CLEAR, PPASS_SET, PPASS_INVALID };
// Console form: blank keeps (the field never echoes the secret, rule 14),
// "-" clears, otherwise it must be valid.
PanelPassAction panelPassDecideWeb(const char* submitted);
// Touchscreen: an empty entry turns the password off, otherwise it must be valid.
PanelPassAction panelPassDecidePanel(const char* entered);

// Feeder URL credentials (review R2-S5). HTTPClient honours
// http://user:pass@host/..., so an auth-fronted tar1090 works -- and the URL
// was then echoed verbatim by GET /api/config, the console form, Serial and
// (as the source name) the panel. Redact the userinfo wherever it is shown;
// rule 14 for the way back: a submitted URL equal to the redacted form of the
// stored one means KEEP, or saving any unrelated field of the form would
// overwrite the stored credentials with the redacted copy. Only that echo
// keeps: the exact stored URL, credentials included, is a SET (R3-S4), so a
// guess at the credentials gets the same answer whether right or wrong.
void httpUrlRedact(const char* url, char* out, size_t cap);   // userinfo removed
// True when httpUrlRedact would remove something (R3-S5): the console then
// says that changing the URL means typing the credentials again.
bool httpUrlHasUserinfo(const char* url);
enum FeedUrlAction { FEED_URL_KEEP, FEED_URL_SET, FEED_URL_INVALID };
FeedUrlAction feedUrlDecide(const char* stored, const char* submitted);

// The touchscreen's entries (review R2-S11). They skipped every check above:
// a 200-character feeder URL was stored and then silently cut to 160 by the
// feeder job. The panel is trusted -- physical access -- so these are about
// mistakes, not attacks, and keep the panel's own conventions.
// Feeder: trimmed, a bare host gets "http://", then httpUrlValid. False for
// an empty or invalid entry; `out` then holds "".
bool feedUrlFromPanel(const char* entered, char* out, size_t cap);
// The panel's feeder editors open on httpUrlRedact(stored) (review S-L4:
// /screen.bmp is open while no password is set). The entry is normalised as
// above, and when the stored URL has credentials, that redacted form coming
// back is FEED_URL_KEEP (rule 14, the console's echo rule): saving it
// unchanged never drops them. Otherwise SET with `out` filled, or INVALID.
FeedUrlAction feedUrlDecidePanel(const char* stored, const char* entered, char* out,
                                 size_t cap);
// MQTT: the editor opens on the stored URI, so an emptied field (or "-")
// clears; anything else must be a valid mqtt:// URI.
MqttUriAction mqttUriDecidePanel(const char* entered);
