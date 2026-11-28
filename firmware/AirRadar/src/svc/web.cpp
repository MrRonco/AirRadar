// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// web.cpp — on-device web server: config UI, JSON API, screenshot, metrics, OTA.
//
// Ported from the proven v6 handlers (handleRoot/handleSave/handleWifi/
// handleNet/handleForget/startServer) with the v7 surface added:
// /integrations, /api/state, /api/config (GET+POST), /screen.bmp, /metrics,
// /update (OTA). All handlers run in loop context (webLoop -> handleClient),
// so touching g_tracks / g_set / NVS here is legal per the threading contract.
//
// Security: HTTP Basic auth ("admin"/<panelPass>) guards EVERY handler when a
// panel password is set; without one, guard() refuses the dangerous routes
// (logic/web_policy.cpp). Stored passwords are never echoed into HTML or JSON.
#include <WiFi.h>
#include <WiFiClient.h>
#include <HTTPClient.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <esp_random.h>
#include <ArduinoJson.h>
#include "web.h"
#include "web_gate.h"
#include "../core/units.h"
#include "../core/timezones.h"
#include "../ui/spark.h"
#include "heapwalk.h"
#include "heaptrap.h"
#include "../core/stall.h"
#include "mqtt.h"
#include "ota.h"
#include "../config.h"
#include "../core/state.h"
#include "../core/tracks.h"
#include "../net/feeder.h"
#include "../net/enrich.h"
#include "../net/maptiles.h"
#include "../net/fscache.h"
#include "../net/dns_lock.h"
#include "../net/wifi_link.h"
#include "../net/wifi_rxbound.h"
#include "../net/net_tasks.h"
#include "../ui/theme.h"
#include "../ui/ui.h"
#include "../hal/hal_display.h"
#include "../logic/auth_throttle.h"
#include "../logic/feed_credit.h"
#include "../logic/validate.h"
#include "../logic/web_headers.h"
#include "../logic/write_limit.h"
#include "../logic/web_policy.h"

// Requests are parsed only once they have fully arrived (web_gate.h, S4).
static GatedWebServer server(80);
static bool s_serverUp = false;

// ---------- file-local constants (no magic numbers) ----------
static const uint32_t kRebootDelayMs   = 400;    // let the response flush out
static const size_t   kRootPageReserve = 12288;  // root page String pre-alloc
// >4 KB so it lands in PSRAM (CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=4096), which
// keeps the console's markup off the internal heap mbedTLS needs.
static const size_t   kStateDocBytes   = 16384;  // /api/state JSON budget
static const size_t   kCfgDocBytes     = 3072;   // /api/config JSON budget
static const size_t   kStateOutReserve = 4096;   // serialize buffer pre-alloc
static const int      kBmpHeaderBytes  = 54;     // BMP file+DIB header
static const int      kBmpDibBytes     = 40;     // BITMAPINFOHEADER
static const int      kBmpBpp          = 24;     // 24-bit RGB
static const int      kBmpRowBytes     = SCR_W * 3;
static const int      kAltFilterMaxFt  = 60000;  // sanity cap for alt filters
static const size_t   kTzMaxLen        = 64;     // POSIX TZ string cap
static const char*    kNtpServer1      = "pool.ntp.org";
static const char*    kNtpServer2      = "time.nist.gov";

// ============================================================
//  Small helpers
// ============================================================
// The names this device actually answers to. STA mode only — there is no
// softAP — so the list is closed: the mDNS name, the bare label, and whatever
// address DHCP or the static-IP screen gave us.
//
// A Host outside that list means the request arrived under a name we do not
// own, which is precisely what DNS rebinding looks like from in here.
// IPv4 only: a bracketed IPv6 literal would mis-split on the first colon, and
// this stack never sees one.
static bool hostAllowed(const String& raw) {
  // Absent Host is allowed on purpose. Every browser sends one and so does
  // curl, so rejecting buys nothing — and a client that omits it cannot be
  // rebound, because there is no origin for a browser to be confused about.
  if (!raw.length()) return true;
  String h = raw;
  const int c = h.indexOf(':');            // strip :port
  if (c >= 0) h = h.substring(0, c);
  h.toLowerCase();
  return h.equals(AR_MDNS_NAME ".local") ||
         h.equals(AR_MDNS_NAME) ||
         h.equals(WiFi.localIP().toString());
}

// S12: failed-login back-off per client address. Without it a LAN client
// could guess the password as fast as the server answered -- and the
// password is what stands in front of /update.
static AuthThrottle s_authThrottle;
// Keys authCredHash, so a guesser cannot pick two guesses that hash alike and
// get the second one free (R2-S7). Fresh each boot.
static uint64_t s_credKey = 0;
static const AuthThrottleLimits kAuthLimits = {AR_AUTH_FREE_FAILS, AR_AUTH_LOCK_MS,
                                               AR_AUTH_LOCK_MAX_MS, AR_AUTH_FORGET_MS};
static const char kTooManyMsg[] =
    "Too many failed logins from this address. Wait and retry; the panel's own "
    "settings are never locked.";

static bool checkPassword() {
  const uint32_t ip = GatedWebServer::clientKey(server.client().remoteIP());
  const uint32_t now = millis();
  uint32_t retry = 0;
  // Checked BEFORE the credentials: a lockout that a correct guess could
  // pass through would only tell the guesser when they had won.
  if (authThrottleBlocked(&s_authThrottle, ip, now, kAuthLimits, &retry)) {
    server.sendHeader("Retry-After", String(retry));
    server.send(429, "text/plain", kTooManyMsg);
    return false;
  }
  if (server.authenticate("admin", g_set.panelPass.c_str())) {
    authThrottleSuccess(&s_authThrottle, ip);
    return true;
  }
  // A browser's first request carries no credentials; only a wrong guess counts.
  // A repeat of the same wrong value (a stale tab polling after a password
  // change) is one guess, not one per poll (R2-S7).
  if (server.hasHeader("Authorization")) {
    const String a = server.header("Authorization");
    authThrottleFail(&s_authThrottle, ip, now, kAuthLimits,
                     authCredHash(a.c_str(), a.length(), s_credKey));
    Serial.printf("[web] failed login from %s\n", server.client().remoteIP().toString().c_str());
  }
  server.requestAuthentication();
  return false;
}

// The checks every request passes before its password is looked at, from
// its head alone: authed() and the /update pre-auth (which runs before the
// body, with no WebServer parse to read headers from) share them.
// nullptr = pass; otherwise the reason, which is also the 403 text.
static const char* headRefusal(const String& host, const String& origin, const String& sfs,
                               const String& sfm, const String& sfd, bool isGet) {
  // Host FIRST, because the cross-origin test below cannot see the attack it
  // matters for. That test only ever proved Origin and Host AGREE — and both
  // are the requester's to choose. Under DNS rebinding a browser sends
  // Host: evil.com with Origin: http://evil.com, they agree, and the guard
  // waves through a page that can then read and write everything including
  // /update. Anchoring on a name we own is what makes the Origin check mean
  // something.
  if (!hostAllowed(host)) {
    Serial.printf("[web] rejected, unrecognised Host: %s\n", host.c_str());
    return "unrecognised Host";
  }
  // Fetch metadata next (review S5). The Origin test below only runs when an
  // Origin is sent, and a browser sends none on a GET -- so an <img> on any
  // page could drive GET /api/probe from the victim's browser, credentials
  // attached. Sec-Fetch-Site is browser-set and covers every method.
  if (!webFetchAllowed(sfs.c_str(), sfm.c_str(), sfd.c_str(), isGet)) {
    Serial.printf("[web] rejected, Sec-Fetch-Site: %s\n", sfs.c_str());
    return "cross-site request rejected";
  }
  // Cross-site guard: browsers auto-attach Basic credentials, so a malicious
  // page could POST here from another origin. A browser always sends Origin
  // on cross-site POSTs — reject any Origin that isn't this device.
  // Exact match only. indexOf() accepted any Origin merely CONTAINING the
  // host, so http://airradar.local.evil.com passed against airradar.local —
  // and with no panel password set this guard is the only thing protecting
  // /forget and /update.
  const bool sameOrigin = origin.equalsIgnoreCase("http://" + host) ||
                          origin.equalsIgnoreCase("https://" + host);
  if (origin.length() && host.length() && !sameOrigin) {
    Serial.printf("[web] cross-origin request blocked: %s\n", origin.c_str());
    return "cross-origin request rejected";
  }
  return nullptr;
}

static bool authed() {
  const String host = server.hasHeader("Host") ? server.header("Host") : "";
  const char* why = headRefusal(host, server.header("Origin"), server.header("Sec-Fetch-Site"),
                                server.header("Sec-Fetch-Mode"), server.header("Sec-Fetch-Dest"),
                                server.method() == HTTP_GET);
  if (why) {
    server.send(403, "text/plain", why);
    return false;
  }
  if (!g_set.panelPass.length()) return true;
  return checkPassword();
}

static bool passwordSet() { return g_set.panelPass.length() > 0; }

// S1: with no Web & API password, the routes that change what the device runs,
// where it connects or who can log in are refused outright -- before any side
// effect -- and the panel shows a banner until a password is set there. The
// policy itself is logic/web_policy.cpp so it can be tested on the host.
static const char kNoPassMsg[] =
    "Refused: no Web & API password is set, so this console cannot change "
    "firmware, Wi-Fi, network, MQTT or the password. Set a password on the "
    "panel (Settings > Network > Web password), then retry.";

// S13: every guarded response -- 401 and 403 included, since they are sent
// from in here -- carries the framing, sniffing and referrer headers.
static void sendSecurityHeaders() {
  for (size_t i = 0; i < kWebSecurityHeaderCount; i++)
    server.sendHeader(kWebSecurityHeaders[i].name, kWebSecurityHeaders[i].value);
}

static const char kNoPassScreenMsg[] =
    "Refused: the panel mirror shows the map around your home, so it needs a "
    "Web & API password. Set one on the panel (Settings > Network > Web password).";

// R3-S3: what /api/state and the console say in place of the traffic list.
static const char kTrafficHiddenMsg[] =
    "Traffic is hidden until a Web & API password is set: the list of aircraft "
    "in range shows where this radar is. Set one on the panel (Settings > "
    "Network > Web password).";

static bool guard(WebRoute r) {
  heapTrapWebRoute(r);                // rule 44: which route, by its id only
  sendSecurityHeaders();
  if (!authed()) return false;
  if (webRoutePolicy(r, passwordSet()) == WEB_ALLOW) return true;
  Serial.printf("[web] refused without a password: %s\n", server.uri().c_str());
  server.send(403, "text/plain", r == WR_SCREEN       ? kNoPassScreenMsg
                                 : r == WR_API_SELECT ? kTrafficHiddenMsg
                                                      : kNoPassMsg);
  return false;
}

// The feeder URL as any web page or API may show it: never its user:pass.
static String feedUrlShown() {
  char red[AR_URL_MAX + 1];
  httpUrlRedact(g_set.feedUrl.c_str(), red, sizeof(red));
  return String(red);
}

static void redirectHome() {
  server.sendHeader("Location", "/");
  server.send(303);
}

// Escape user-stored strings before placing them inside HTML attributes.
static String htmlEscape(const String& s) {
  String o;
  o.reserve(s.length() + 8);
  for (unsigned int i = 0; i < s.length(); i++) {
    char c = s[i];
    switch (c) {
      case '&':  o += F("&amp;");  break;
      case '<':  o += F("&lt;");   break;
      case '>':  o += F("&gt;");   break;
      case '"':  o += F("&quot;"); break;
      case '\'': o += F("&#39;");  break;
      default:   o += c;           break;
    }
  }
  return o;
}

// "mqtt://user:pass@host:port" -> "mqtt://host:port" (never leak credentials).
static String mqttUriRedacted(const String& uri) {
  char out[AR_URL_MAX + 1];
  mqttUriRedact(uri.c_str(), out, sizeof(out));
  return String(out);
}

static bool rangeStepValid(int km) {
  static const int steps[] = AR_RANGE_STEPS;
  for (int s : steps)
    if (km == s) return true;
  return false;
}

// Invalidate every track after home/feed changes (loop context only).
static void resetTracks() {
  for (int i = 0; i < AR_MAX_TRACKS; i++) g_tracks[i].valid = false;
  g_selHex[0] = 0;
  g_orderN = 0;
}

// Every page load asked for /favicon.ico, got a 404, and left an error in the
// console of anyone debugging their own network with this page open -- a false
// lead on a page whose entire job is diagnosis. Declaring an icon stops the
// request being made at all, which is cheaper than answering it: a route would
// cost a handler and a payload on every tab.
//
// Inlined as a data URI rather than served, so it costs no route, no flash and
// no second request. SVG because the panel's mark is three circles and a dot;
// `#` must be written %23 inside a URI, which is the one way this string
// silently breaks.
#define AR_FAVICON \
  "<link rel=icon href=\"data:image/svg+xml," \
  "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 32 32'>" \
  "<circle cx='16' cy='16' r='15' fill='%2305080d'/>" \
  "<circle cx='16' cy='16' r='11.5' fill='none' stroke='%2354dcee' stroke-width='2'/>" \
  "<circle cx='16' cy='16' r='5.5' fill='none' stroke='%2354dcee' stroke-width='1.5' opacity='.45'/>" \
  "<circle cx='21' cy='10.5' r='3' fill='%23ffc061'/></svg>\">"

// Send an HTML notice, then reboot (WiFi / network / DHCP switches).
static void webReboot(const String& msg) {
  // The doctype stays first: anything ahead of it puts the page in quirks mode.
  String h = F("<!doctype html>" AR_FAVICON
               "<meta name=viewport content='width=device-width,"
               // C9. This fires after every Wi-Fi save and every network
               // change -- the exact moment someone is waiting to be told it
               // worked -- and it used #0b0f15/#dfe8f2, an adjacent black and
               // an adjacent white to the page's own #05080d/#eef1f4. Same
               // tokens now, so the wait looks like the same product.
               "initial-scale=1'><body style='font-family:system-ui;background:#05080d;"
               "color:#eef1f4;padding:2em'>");
  h += msg;
  h += F("</body>");
  server.send(200, "text/html", h);
  delay(kRebootDelayMs);
  ESP.restart();
}

// ============================================================
//  Root page — v6 look (dark #0b0f15, cyan buttons) + v7 sections
// ============================================================
static void htmlAppendHead(String& h, const char* nonce) {
  // System font stacks only — the device may have no internet, so web fonts
  // are not an option. Palette mirrors the panel tokens (theme.h).
  h += F("<!doctype html><html lang=en><head><meta charset=utf-8>" AR_FAVICON
         // D5. The console declared itself desktop-only, yet webReboot() --
         // the throwaway interstitial -- already shipped a viewport tag. The
         // throwaway page was mobile-correct and the console was not, and the
         // likeliest moment anyone opens this is standing in front of the
         // panel with a phone, wondering why it says CLOUD.
         "<meta name=viewport content='width=device-width,initial-scale=1'>"
         "<title>AirRadar</title><style nonce=");
  h += nonce;
  h += F(">"
         ".hid{display:none!important}"
         "*{box-sizing:border-box}"
         "body{font:15px/1.5 system-ui,-apple-system,'Segoe UI',sans-serif;"
         "background:#05080d;color:#eef1f4;margin:0;padding:22px 20px 56px}"
         ".w{max-width:1240px;margin:0 auto}"
         ".hd{display:flex;align-items:center;gap:14px;margin-bottom:14px}"
         ".hd h1{font-size:19px;margin:0;font-weight:600;letter-spacing:-.01em}"
         ".hd .r{margin-left:auto;font:13px ui-monospace,SFMono-Regular,Menlo,monospace;"
         "color:#8e9baa}"
         ".g{display:grid;gap:12px;margin-bottom:12px;align-items:start}"
         // A grid item defaults to min-width:auto, so it refuses to shrink
         // below its content's intrinsic width -- which meant the card holding
         // the 7-column table stayed 493 px on a 420 px phone and the overflow
         // container inside it never got a constraint to scroll against. This
         // one declaration is what makes .tw actually work.
         ".g>*{min-width:0}"
         ".c8{grid-template-columns:repeat(5,1fr)}"
         ".c3{grid-template-columns:repeat(3,1fr)}"
         ".c21{grid-template-columns:2fr 1fr}"
         "@media(max-width:900px){.c8{grid-template-columns:repeat(3,1fr)}"
         ".c3,.c21{grid-template-columns:1fr}}"
         "@media(max-width:520px){.c8{grid-template-columns:repeat(2,1fr)}"
         "td.op{max-width:110px}}"
         ".b{background:#182231;border:1px solid rgba(180,205,230,.16);"
         "border-radius:12px;padding:14px}"
         ".t{font:500 11px/1 ui-monospace,SFMono-Regular,Menlo,monospace;letter-spacing:.09em;"
         "text-transform:uppercase;color:#8e9baa;margin:0 0 10px}"
         ".tile{background:#0d1420;border:1px solid rgba(180,205,230,.10);"
         "border-radius:12px;padding:9px 11px}"
         ".tk{font:500 10px/1 ui-monospace,SFMono-Regular,Menlo,monospace;letter-spacing:.08em;"
         "color:#75828f;text-transform:uppercase}"
         ".tv{font:500 22px/1.35 system-ui;font-variant-numeric:tabular-nums}"
         "label{display:block;font:500 11px/1.7 ui-monospace,SFMono-Regular,Menlo,monospace;"
         "color:#8e9baa;margin-top:9px}"
         "input,select{width:100%;padding:8px 9px;background:#0d1420;color:#eef1f4;"
         "border:1px solid #26313f;border-radius:6px;"
         "font:13px ui-monospace,SFMono-Regular,Menlo,monospace}"
         "input[type=checkbox]{width:auto;margin:0 7px 0 0}input[type=file]{padding:6px}"
         // A hint sits UNDER the control it qualifies and reads as commentary,
         // not as another field: no uppercase, no mono, one rank down.
         ".hint{margin:5px 0 0;font:12px/1.5 system-ui;color:#8e9baa}"
         "tr.em{background:rgba(255,100,114,.13)}tr.em b{color:#ff8a94}"
         "td.op{max-width:210px;overflow:hidden;text-overflow:ellipsis}"
         "tr.rw{cursor:pointer}tr.rw:hover{background:#182231}"
         // A button that reboots the device should not look like one that
         // saves a preference. Outlined, not filled -- the confirm() dialogs
         // were doing the whole job of warning and the buttons none of it.
         "button.w{background:transparent;color:#ffc061;border:1px solid #ffc061}"
         "details.dg{margin-bottom:12px}"
         // A seven-column table cannot fit a phone. It scrolls inside its own
         // box so the PAGE never scrolls sideways -- hiding columns would mean
         // deciding which aircraft facts a phone user does not deserve.
         ".tw{overflow-x:auto}"
         // ...and on a desktop it scrolls VERTICALLY too, inside the height its
         // neighbour already establishes. The traffic list is the one element
         // on this page whose size is set by the sky rather than by the design:
         // 40 aircraft made the card 1,055 px tall beside a 360 px panel mirror,
         // so the page ran on for 700 px of dead column and everything below the
         // fold moved depending on how busy the afternoon was.
         //
         // The row is stretched and the scroller absolutely positioned inside
         // the traffic card, which is what makes the match exact rather than
         // approximate: an absolutely positioned child contributes nothing to
         // its parent's intrinsic height, so the row is sized by the mirror
         // alone and the list takes whatever that turns out to be. No JS, no
         // measured constant, and it survives a window resize on its own.
         //
         // The floor matters for the unloaded state -- the mirror is ~140 px
         // until someone asks for it, and a four-row traffic list is worse than
         // a slightly tall one. Phones keep the old behaviour: there is no
         // second column there to match, and a nested vertical scroll inside a
         // page scroll is a trap.
         "@media(min-width:901px){"
         ".c21{align-items:stretch}"
         ".c21>.b:first-child{position:relative;min-height:340px}"
         ".c21>.b:first-child>.tw{position:absolute;top:35px;left:14px;right:14px;"
         "bottom:14px;overflow:auto}"
         // Scrolled far enough and the columns lose their names, which is the
         // whole reason a header exists. It sticks to the top of the scroller.
         ".c21>.b:first-child th{position:sticky;top:0;background:#182231;z-index:1}"
         "}"
         "details.dg>summary{cursor:pointer;font:500 11px/1.7 ui-monospace,"
         "SFMono-Regular,Menlo,monospace;color:#8e9baa;letter-spacing:.06em;"
         "text-transform:uppercase;padding:4px 0}"
         // C8. There was not one :focus rule on the page, so keyboard focus
         // showed as the browser's default blue against a cyan product -- or,
         // on some platforms, as nothing at all.
         ":focus-visible{outline:2px solid #54dcee;outline-offset:2px}"
         "button{padding:9px 15px;background:#54dcee;color:#05080d;border:0;border-radius:6px;"
         "font:600 13px system-ui;cursor:pointer;margin-top:11px}"
         "button.d{background:#ff6472;color:#05080d}"
         "table{width:100%;border-collapse:collapse;"
         "font:13px ui-monospace,SFMono-Regular,Menlo,monospace}"
         "th{text-align:left;font:500 10px/1 ui-monospace,monospace;letter-spacing:.07em;"
         "text-transform:uppercase;color:#8e9baa;padding-bottom:7px}"
         "td{padding:5px 0;color:#aab4c0;border-top:1px solid rgba(180,205,230,.08);"
         "white-space:nowrap}"
         ".dz{border-color:rgba(255,100,114,.45)}.dz .t{color:#ff8a94}"
         ".n{color:#8e9baa;font-size:12px}a{color:#8e9baa}"
         ".mir{width:100%;display:block;border-radius:6px;border:1px solid #1a222e;"
         "background:#05080d}"
         ".pill{display:inline-block;width:7px;height:7px;border-radius:50%;"
         "background:#54dcee;margin-right:6px;vertical-align:middle}"
         "</style></head><body><div class=w>");
}

// Header + the eight-tile status strip. Values are filled by JS from /metrics;
// the markup ships with em-dashes so the page never renders a misleading zero.
static void htmlAppendStatus(String& h) {
  h += F("<div class=hd><h1>&#9992; AirRadar</h1>"
         "<span class=n id=host></span>"
         "<span class=r><span class=pill></span><span id=src>&mdash;</span>"
         " &nbsp; up <span id=up>&mdash;</span> &nbsp; " AR_VERSION "</span></div>"
         "<div class='g c8'>"
         "<div class=tile><div class=tk>in range</div><div class=tv id=mR>&mdash;</div></div>"
         // "heard" beside "in range" implied heard is a superset of in range.
         // It is not: in_range is filtered, range-limited and spans a 60 s
         // coast window, while heard is one poll of the WHOLE SKY, unfiltered.
         // The two are not comparable in either direction and the panel had
         // already worked this out -- the gap between them IS the coasting
         // set, which is the number worth a headline tile.
         "<div class=tile><div class=tk>coasting</div><div class=tv id=mH>&mdash;</div></div>"
         "<div class=tile><div class=tk>msg rate</div><div class=tv id=mM>&mdash;</div></div>"
         "<div class=tile><div class=tk>source</div><div class=tv id=mS>&mdash;</div></div>"
         "<div class=tile><div class=tk>rssi</div><div class=tv id=mW>&mdash;</div></div>"
         // D3. Three of the eight headline tiles were firmware diagnostics --
         // 37% of the top strip, above the traffic. For an owner they are
         // noise 364 days a year; for debugging they are the first thing you
         // want. That is what a <details> is for.
         "</div><details class=dg><summary>Diagnostics</summary><div class='g c3'>"
         "<div class=tile><div class=tk>heap free</div><div class=tv id=mF>&mdash;</div></div>"
         "<div class=tile><div class=tk>heap min</div><div class=tv id=mN>&mdash;</div></div>"
         "<div class=tile><div class=tk>tls shed</div><div class=tv id=mT>&mdash;</div></div>"
         "</div></details>");
}

static void htmlAppendLive(String& h) {
  h += F("<div class='g c21'>"
         "<div class=b><p class=t>Traffic</p><div class=tw>"
         "<table><thead><tr><th>callsign</th><th>type</th><th>operator</th>"
         "<th>route</th><th>alt</th><th>dist</th><th>sqk</th></tr></thead>"
         "<tbody id=tb><tr><td colspan=7 class=n>loading&hellip;</td></tr></tbody></table></div></div>"
         "<div class=b><p class=t>Panel mirror</p>"
         "<img class='mir hid' id=mir alt='live panel'>"
         "<p class=n id=mirh>Not loaded. The panel is only mirrored on demand.</p>");
  // R2-S6: the mirror shows the map around home, so it needs a password.
  if (passwordSet())
    h += F("<button type=button id=mirb>Refresh</button>"
           "<p class=n>Manual only &mdash; 1.1&nbsp;MB and it blocks the panel for ~2&nbsp;s.</p>");
  else
    h += F("<p class=n>The mirror shows the map around your home, so it needs a Web &amp; "
           "API password. Set one on the panel.</p>");
  h += F("</div></div>");
}

static void htmlAppendSettings(String& h) {
  h += F("<div class='g c3'>"
         "<div class=b><p class=t>Radar &amp; feed</p><form method=post action=/save>"
         "<label>Latitude</label><input name=lat value='");
  // R2-S6: without a password the form does not reveal home either. Blank
  // fields are a "keep" in /save, so saving the rest of the form is safe.
  const bool showHome = webPrivacyFor(passwordSet()).homeCoords;
  if (showHome) h += String(g_set.homeLat, 6);
  h += F("' type=number step=any min=-90 max=90 inputmode=decimal");
  if (!showHome) h += F(" placeholder='hidden until a password is set'");
  h += F("><label>Longitude</label><input name=lon type=number step=any "
         "min=-180 max=180 inputmode=decimal value='");
  if (showHome) h += String(g_set.homeLon, 6);
  h += F("'");
  if (!showHome) h += F(" placeholder='hidden until a password is set'");
  // R2-S4: without a password the feeder URL is read-only here. A disabled
  // field is not submitted, so saving the rest of the form keeps it.
  h += F("><label>Feeder URL");
  if (!passwordSet()) h += F(" (set a password on the panel to change it)");
  h += F("</label><input name=feed");
  if (!passwordSet()) h += F(" disabled");
  h += F(" value='");
  h += htmlEscape(feedUrlShown());
  h += F("'>");
  // R3-S5: an edited copy of the redacted URL carries no credentials, so it
  // would drop the stored ones; the feeder then answers 401 and the device
  // falls back to the cloud. Say so where the edit happens.
  if (passwordSet() && httpUrlHasUserinfo(g_set.feedUrl.c_str()))
    h += F("<p class=hint>Its user:pass is stored but not shown. Saved as shown, it is "
           "kept; to change this URL, re-enter user:pass in it.</p>");
  h += F("<label>Target labels</label><select name=lbl><option value=1");
  if (g_set.showLabels) h += F(" selected");
  h += F(">On</option><option value=0");
  if (!g_set.showLabels) h += F(" selected");
  h += F(">Off</option></select>"
         "<label>Units</label><select name=units><option value=0");
  if (!unitsImperial()) h += F(" selected");
  h += F(">Metric &mdash; \xc2\xb0" "C, km/h, km</option><option value=1");
  if (unitsImperial()) h += F(" selected");
  h += F(">Imperial &mdash; \xc2\xb0" "F, mph, mi</option></select>"
         "<p class=hint>Altitude, ground speed and vertical rate stay in "
         "ft / kt / fpm either way &mdash; those are ICAO standard worldwide "
         "and arrive in those units on the ADS-B wire.</p>"
         "<label>Clock</label><select name=clk24><option value=0");
  if (!g_set.clock24) h += F(" selected");
  h += F(">12-hour</option><option value=1");
  if (g_set.clock24) h += F(" selected");
  h += F(">24-hour</option></select>"
         "<button type=submit>Save</button></form></div>");
}

static void htmlAppendNetwork(String& h, const String& pIp, const String& pGw,
                              const String& pMk, const String& pDn) {
  h += F("<div class=b><p class=t>Network</p>"
         "<form method=post action=/net data-confirm='Apply network settings? "
         "The device reboots if the DHCP/static mode changes.'>"
         "<label>Mode</label><select name=mode><option value=dhcp");
  if (!g_set.netStatic) h += F(" selected");
  h += F(">DHCP</option><option value=static");
  if (g_set.netStatic) h += F(" selected");
  h += F(">Static</option></select><label>IP address</label><input name=nip value='");
  h += htmlEscape(pIp);
  h += F("'><label>Gateway</label><input name=ngw value='");
  h += htmlEscape(pGw);
  h += F("'><label>Subnet mask</label><input name=nmask value='");
  h += htmlEscape(pMk);
  h += F("'><label>DNS (blank = gateway)</label><input name=ndns value='");
  h += htmlEscape(pDn);
  h += F("'><button type=submit>Save network</button></form>"
         "<form method=post action=/wifi data-confirm='Reboot and join this "
         "network? If the password is wrong you must re-enter it on the panel.'>"
         "<label>Wi-Fi SSID</label><input name=ssid value='");
  h += htmlEscape(g_set.wifiSsid);
  h += F("'><label>Wi-Fi password (blank = keep current)</label>"
         "<input type=password name=pass autocomplete=off>"
         "<button class=w type=submit>Save &amp; reboot</button></form></div>");
}

static void htmlAppendIntegrations(String& h) {
  h += F("<div class=b><p class=t>Integrations &amp; firmware</p>"
         "<form method=post action=/integrations>"
         "<label><input type=checkbox name=mqtten value=1");
  if (g_set.mqttEn) h += F(" checked");
  h += F(">MQTT enabled</label>"
         "<label>MQTT URI (blank = keep, - = clear)</label><input name=mqtturi placeholder='");
  if (g_set.mqttUri.length()) h += htmlEscape(mqttUriRedacted(g_set.mqttUri));
  else h += F("mqtt://user:pass@host:1883");
  h += F("'><label>Time zone</label><select name=tzsel id=tzsel>");
  const int tzi = tzIndexOf(g_set.tz.c_str());
  for (int i = 0; i < kTimezoneCount; i++) {
    h += F("<option value=");
    h += String(i);
    if (i == tzi) h += F(" selected");
    h += F(">");
    h += kTimezones[i].name;
    h += F("</option>");
  }
  h += F("<option value=custom");
  if (tzi < 0) h += F(" selected");
  h += F(">Custom POSIX TZ&hellip;</option></select>"
         "<div id=tzc");
  if (tzi >= 0) h += F(" class=hid");
  h += F("><label>Custom POSIX TZ</label><input name=tz value='");
  h += htmlEscape(g_set.tz);
  h += F("'></div>"
         "<label>Web &amp; API password &mdash; username \"admin\" "
         "(" AR_STR(AR_PPASS_MIN) "-" AR_STR(AR_PPASS_MAX) " characters; blank = keep, - = clear)</label>"
         "<input type=password name=ppass autocomplete=off>"
         "<button type=submit>Save</button></form>"
         "<form method=post action=/update enctype='multipart/form-data' "
         "data-confirm='Flash this firmware and reboot?'>"
         "<label>Firmware &mdash; running " AR_VERSION " (signed release .bin only)</label>"
         "<input type=file name=fw accept='.bin'>"
         "<button class=w type=submit>Upload &amp; flash</button></form></div></div>");
}

static void htmlAppendFooter(String& h, const char* nonce) {
  h += F("<div class='g'><div class='b dz'><p class=t>&#9888; Danger zone</p>"
         "<form method=post action=/forget data-confirm='Forget Wi-Fi? The device "
         "reboots and can then only be re-provisioned at the physical touchscreen.'>"
         "<span class=n>Clears the stored network. The device reboots and can only be "
         "re-provisioned at the panel.</span><br>"
         "<button class=d>Forget Wi-Fi</button></form></div></div>"
         "<p class=n>AirRadar " AR_VERSION " &middot; "
         "<a href='https://" AR_REPO_URL "'>" AR_REPO_URL "</a> &middot; " AR_AUTHOR_LINE
         "<br><a href='/api/state'>/api/state</a> &middot; "
         "<a href='/screen.bmp'>/screen.bmp</a> &middot; "
         "<a href='/metrics'>/metrics</a>"
         // The tile provider's credit (config.h): a compile-time literal,
         // never user data, so nothing to escape.
         "<br>Base map: " AR_TILE_ATTRIB_HTML);
  // adsb.lol's ODbL notice, owed only while the cloud is the source
  // (logic/feed_credit). Static config.h text like the map's -- no upstream
  // data, nothing to escape. Always in the page, hidden unless owed when it
  // was served, so M() below can follow the source without a reload.
  h += feedCreditOwed(g_feedIsLocal) ? F("<span id=odbl>") : F("<span id=odbl hidden>");
  h += F("<br>" AR_CLOUD_CREDIT_HTML "</span></p></div>");
  // Polling is deliberately gentle: the web server runs inside loop() next to
  // LVGL, and every request is a fresh TCP connection against a 16-slot PCB
  // pool. Hidden tabs stop polling entirely.
  // Constants the table needs, emitted from firmware truth rather than
  // restated in JS: the flight-level transition and the unit conversion.
  // S13: the script runs only because it carries this response's nonce, and
  // the markup has no inline handlers or style attributes left -- the CSP
  // blocks those along with anything injected. Wiring lives in here instead.
  h += F("<script nonce=");
  h += nonce;
  h += F(">var FLT=" AR_STR(AR_FL_TRANSITION_FT) ",DK=");
  h += unitsImperial() ? F("0.621371") : F("1");
  h += F(",DU='");
  h += unitsDistLabel();
  h += F("';");
  h += F("var $=function(i){return document.getElementById(i)};"
         "function E(s){return String(s==null?'':s).replace(/[&<>\"']/g,"
         "function(c){return '&#'+c.charCodeAt(0)+';'})}"
         "function P(t){var m={};t.split('\\n').forEach(function(l){"
         "if(l&&l[0]!='#'){var i=l.indexOf(' ');if(i>0)m[l.slice(0,i)]=+l.slice(i+1)}});return m}"
         "function U(s){var d=Math.floor(s/86400),h=Math.floor(s%86400/3600),"
         "n=Math.floor(s%3600/60);return (d?d+'d ':'')+('0'+h).slice(-2)+':'+('0'+n).slice(-2)}"
         "function K(b){return b>=1024?Math.round(b/1024)+'K':b}"
         "function M(){fetch('/metrics').then(function(r){return r.text()}).then(function(t){"
         "var m=P(t);"
         "$('mR').textContent=m.airradar_in_range;"
         "$('mH').textContent=m.airradar_coasting;"
         "$('mM').textContent=Math.round(m.airradar_msg_rate||0)+'/s';"
         "var lo=m.airradar_feed_local==1;"
         "$('mS').textContent=lo?'LOCAL':'CLOUD';"
         "$('mS').style.color=lo?'#54dcee':'#8e9baa';$('src').textContent=lo?'LOCAL':'CLOUD';"
         // Only on a reading: a refused /metrics must not flip the notice.
         "if(m.airradar_feed_local!=null)$('odbl').hidden=lo;"
         "$('mW').textContent=m.airradar_wifi_rssi;"
         "$('mF').textContent=K(m.airradar_heap_free);"
         "$('mN').textContent=K(m.airradar_heap_min);"
         "var sh=m.airradar_tls_shed;$('mT').textContent=sh;"
         "$('mT').style.color=sh>0?'#ffc061':'#eef1f4';"
         "$('up').textContent=U(m.airradar_uptime_seconds);"
         "}).catch(function(){})}"
         "function D(km){return (km*DK).toFixed(km*DK>=100?0:1)+' '+DU}"
         "function D(km){var v=km*DK;return v.toFixed(v>=100?0:1)+' '+DU}"
         "function T(){fetch('/api/state').then(function(r){return r.json()}).then(function(d){"
         "var b='',f=d.flights||[];"
         // R3-S3: no password, no list -- say so, never "no aircraft".
         "if(d.traffic_hidden){b='<tr><td colspan=7 class=n>'+E(d.traffic_note)+'</td></tr>'}"
         "else if(!f.length){b='<tr><td colspan=7 class=n>no aircraft in range</td></tr>'}"
         // B12, four faults in one template. No squawk column at all, so an
         // emergency was structurally invisible here. A blank callsign where
         // the panel falls back to hex. A JS slice(0,22) cutting operators
         // mid-word ("Porter Airlines (Canad") -- CSS ellipsis instead, which
         // needs no second copy of the panel's word-boundary logic. And two
         // conventions: 18000 ft for the flight level where the panel uses
         // FL_TRANSITION_FT, and a hard-coded ' km' regardless of the units
         // setting, so an imperial owner read miles on the panel and
         // kilometres in the browser.
         // A2 (review S3). Every value below came from the feeder, adsbdb or
         // the route cache, and the table is built as HTML -- so an operator
         // name of <svg onload=...> ran script in the owner's authenticated
         // console, one fetch from /update. E() escapes all five HTML
         // metacharacters for text AND for the quoted attributes, and is
         // applied to every field, numbers included: the JSON is the
         // device's, but its strings are not. (The class attribute was also
         // unquoted, so emergency rows lost their click handler.)
         "else for(var i=0;i<f.length;i++){var a=f[i];"
         "var em=/^(7500|7600|7700)$/.test(a.squawk||'');"
         "b+='<tr class=\"'+(em?'em rw':'rw')+'\" data-h=\"'+E(a.hex)+'\"><td>'+"
         "E((a.flight||'').trim()||a.hex)+"
         "'</td><td>'+E(a.type)+'</td><td class=op title=\"'+E(a.op)+'\">'+"
         "E(a.op)+'</td><td>'+((a.origin&&a.dest)?E(a.origin)+'&rarr;'+E(a.dest):"
         "'<span class=n>&mdash;</span>')+'</td><td>'+(a.alt_ft>=FLT?'FL'+E(Math.round(a.alt_ft/100)):"
         "(a.alt_ft>=0?E(a.alt_ft)+' ft':'&mdash;'))+'</td><td>'+E(D(a.dist_km))+"
         "'</td><td>'+(em?'<b>! '+E(a.squawk)+'</b>':(E(a.squawk)||'&mdash;'))+'</td></tr>'}"
         "$('tb').innerHTML=b;"
         "var rs=document.querySelectorAll('#tb tr.rw');"
         "for(var j=0;j<rs.length;j++){rs[j].onclick=function(){"
         "fetch('/api/select?hex='+encodeURIComponent(this.getAttribute('data-h')),"
         "{method:'POST'})}}"
         "}).catch(function(){})}"
         // Pair every label with the control it labels. Done in script rather
         // than by hand-writing for=/id= on nineteen pairs: it is fewer bytes
         // of flash, and it cannot drift when a field is added later. Clicking
         // a label now focuses its field.
         "var lb=document.querySelectorAll('label'),lk=0;"
         "for(var q=0;q<lb.length;q++){var nx=lb[q].nextElementSibling;"
         "if(nx&&(nx.tagName=='INPUT'||nx.tagName=='SELECT')){"
         "if(!nx.id)nx.id='f'+(++lk);lb[q].htmlFor=nx.id;}}"
         "$('host').textContent=location.host;"
         "var mb=$('mirb');if(mb)mb.onclick=function(){var m=$('mir');"
         "m.classList.remove('hid');$('mirh').classList.add('hid');"
         "m.src='/screen.bmp?t='+Date.now()};"
         "var cf=document.querySelectorAll('form[data-confirm]');"
         "for(var w=0;w<cf.length;w++)cf[w].addEventListener('submit',function(e){"
         "if(!confirm(this.getAttribute('data-confirm')))e.preventDefault()});"
         "var ts=$('tzsel');if(ts)ts.onchange=function(){"
         "$('tzc').classList.toggle('hid',this.value!='custom')};"
         "var t1,t2;function GO(){M();T();t1=setInterval(M,10000);t2=setInterval(T,15000)}"
         "function STOP(){clearInterval(t1);clearInterval(t2)}"
         "document.addEventListener('visibilitychange',function(){"
         "document.hidden?STOP():GO()});GO();"
         "</script></body></html>");
}

static void handleRoot() {
  if (!guard(WR_ROOT)) return;
  String pIp = g_set.netIp, pGw = g_set.netGw, pMk = g_set.netMask, pDn = g_set.netDns;
  if (!g_set.netStatic && WiFi.status() == WL_CONNECTED) {
    pIp = WiFi.localIP().toString();
    pGw = WiFi.gatewayIP().toString();
    pMk = WiFi.subnetMask().toString();
    pDn = WiFi.dnsIP().toString();
  }
  // S13: a fresh nonce per response, from the hardware RNG.
  uint8_t rnd[WEB_NONCE_BYTES];
  esp_fill_random(rnd, sizeof(rnd));
  char nonce[WEB_NONCE_LEN + 1], csp[320];
  if (!webNonceHex(rnd, sizeof(rnd), nonce, sizeof(nonce)) ||
      !webConsoleCsp(nonce, csp, sizeof(csp))) {
    server.send(500, "text/plain", "could not build the page's security policy");
    return;
  }
  server.sendHeader("Content-Security-Policy", csp);
  String h;
  h.reserve(kRootPageReserve);
  htmlAppendHead(h, nonce);
  htmlAppendStatus(h);
  htmlAppendLive(h);
  htmlAppendSettings(h);
  htmlAppendNetwork(h, pIp, pGw, pMk, pDn);
  htmlAppendIntegrations(h);
  htmlAppendFooter(h, nonce);
  server.send(200, "text/html", h);
}

// ============================================================
//  Form handlers (v6 semantics)
// ============================================================
// B9. A coordinate field is not a number field just because it holds numbers.
// Arduino's String::toDouble() returns 0.0 for anything it cannot parse, and
// 0.0 passes a -90..90 range check -- so "12,34" with a comma silently moved
// home to 0N 0E in the Gulf of Guinea, wiped the tracks, refetched the map and
// redirected with no error and no confirmation. Reject rather than ignore, and
// check the STRING before trusting the conversion. The check itself lives in
// logic/validate.cpp so /api/config cannot drift from it again (review C5).
// R2-S3: unauthenticated settings writes are spaced out, and home moves (a
// map and weather refetch plus a 750 KB flash write) a minute apart. Returns
// false after answering 429.
static WriteLimiter s_writeLimit;
static const WriteLimitCfg kWriteLimit = {AR_WEB_WRITE_GAP_MS, AR_WEB_HOME_MOVE_GAP_MS};

static bool writeAllowed(bool movesHome) {
  uint32_t retry = 0;
  if (writeLimitAllow(&s_writeLimit, millis(), passwordSet(), movesHome, kWriteLimit, &retry))
    return true;
  server.sendHeader("Retry-After", String(retry));
  server.send(429, "text/plain",
              movesHome ? "Home was moved less than a minute ago - wait and retry, or set "
                          "a Web & API password on the panel."
                        : "Settings were changed seconds ago - wait and retry.");
  return false;
}

static void noteWrite(bool movesHome) {
  writeLimitNote(&s_writeLimit, millis(), passwordSet(), movesHome);
}

static void handleSave() {
  if (!guard(WR_SAVE)) return;
  double lat = g_set.homeLat, lon = g_set.homeLon;
  bool locCh = false, feedSet = false;

  // A blank coordinate is a keep: the console leaves both blank while no
  // password is set (R2-S6), and rejecting them would block every save.
  const auto blank = [](const String& v) { String t = v; t.trim(); return t.length() == 0; };
  if (server.hasArg("lat") && !blank(server.arg("lat"))) {
    if (!parseLat(server.arg("lat").c_str(), &lat)) {
      server.send(400, "text/plain", "Latitude must be a number between -90 and 90");
      return;
    }
    locCh |= (lat != g_set.homeLat);
  }
  if (server.hasArg("lon") && !blank(server.arg("lon"))) {
    if (!parseLon(server.arg("lon").c_str(), &lon)) {
      server.send(400, "text/plain", "Longitude must be a number between -180 and 180");
      return;
    }
    locCh |= (lon != g_set.homeLon);
  }
  // Review S-L1: 0,0 is "no location" and sends the next boot to setup.
  if (!homeMoveAllowed(g_set.homeLat, g_set.homeLon, lat, lon)) {
    server.send(400, "text/plain", "0, 0 is not a location");
    return;
  }
  if (server.hasArg("feed")) {
    String v = server.arg("feed");
    v.trim();
    // The form shows the URL without its user:pass, so that echo coming back
    // is not a change (rule 14, R2-S5).
    const FeedUrlAction act = feedUrlDecide(g_set.feedUrl.c_str(), v.c_str());
    if (act == FEED_URL_INVALID) {
      // Silently discarding this was worse than rejecting it: the field
      // reverted on reload and the owner concluded Save was broken.
      server.send(400, "text/plain",
                  "Feeder URL must start with http:// or https:// (max " AR_STR(AR_URL_MAX) " chars)");
      return;
    }
    // R2-S4: a CHANGE needs a password; the unchanged echo does not. Refused
    // before anything in this request is applied.
    if (act == FEED_URL_SET && webFieldPolicy("feed", passwordSet()) != WEB_ALLOW) {
      server.send(403, "text/plain", kNoPassMsg);
      return;
    }
    feedSet = (act == FEED_URL_SET);
  }
  // Everything is validated; nothing has been applied yet.
  if (!writeAllowed(locCh)) return;
  noteWrite(locCh);
  if (feedSet) {
    g_set.feedUrl = server.arg("feed");
    g_set.feedUrl.trim();
    g_prefs.putString("feed", g_set.feedUrl);
    locCh = true;
  }
  g_set.homeLat = lat;
  g_set.homeLon = lon;

  if (server.hasArg("lbl")) g_set.showLabels = (server.arg("lbl") == "1");
  if (server.hasArg("units"))
    g_set.units = (server.arg("units") == "1") ? AR_UNITS_IMPERIAL
                                               : AR_UNITS_METRIC;
  if (server.hasArg("clk24")) g_set.clock24 = (server.arg("clk24") == "1");
  settingsSaveLocation();
  settingsSaveDisplay();
  feederUpdateSrcName();
  // Only the expensive half is conditional. Changing the clock to 24-hour used
  // to reset every track and refetch fifteen map tiles into a 750 KB cache.
  if (locCh) {
    resetTracks();
    feederKick();
    mapRequestRefresh();
    enrichKickWeather();
  }
  redirectHome();
}

static void handleWifi() {
  if (!guard(WR_WIFI)) return;
  String s = server.arg("ssid");
  s.trim();
  const String pw = server.arg("pass");
  // C13: both checked before either is stored (an SSID is 1-32 bytes, a WPA
  // passphrase at most 63), so a bad submission changes nothing.
  if (!wifiSsidValid(s.c_str()) || !wifiPassValid(pw.c_str())) {
    server.send(400, "text/plain",
                "SSID must be 1-" AR_STR(AR_SSID_MAX) " characters and the password at most "
                AR_STR(AR_WIFI_PASS_MAX) " - nothing was changed.");
    return;
  }
  g_set.wifiSsid = s;
  g_prefs.putString("ssid", g_set.wifiSsid);
  // Blank = keep, matching the convention this page already uses for the MQTT
  // URI and the panel password. The field renders empty on every load (a stored
  // secret must never be echoed into HTML), so writing it unconditionally meant
  // "fix a typo in the SSID and save" erased the password and rebooted into a
  // device that could only be re-provisioned at the physical touchscreen.
  if (pw.length()) {
    g_set.wifiPass = pw;
    g_prefs.putString("pass", g_set.wifiPass);
  }
  webReboot("Joining " + htmlEscape(s) +
            " - rebooting. Reconnect at the IP shown on the display.");
}

static void handleNet() {
  if (!guard(WR_NET)) return;
  if (server.arg("mode") != "static") {
    bool was = g_set.netStatic;
    g_set.netStatic = false;
    g_prefs.putBool("nstat", false);
    if (was) {
      webReboot("Switching to DHCP - rebooting. Reconnect at the IP shown on the display.");
      return;
    }
    redirectHome();
    return;
  }
  String vip = server.arg("nip"), vgw = server.arg("ngw");
  String vmk = server.arg("nmask"), vdn = server.arg("ndns");
  vip.trim(); vgw.trim(); vmk.trim(); vdn.trim();
  // C13: the whole policy, not just "it parses" -- 0.0.0.0 parsed, was
  // stored, and rebooted the panel off the network.
  const StaticIpResult ipr =
      staticIpFormCheck(vip.c_str(), vgw.c_str(), vmk.c_str(), vdn.c_str());
  if (ipr != STATIC_IP_OK) {
    server.send(400, "text/plain",
                String(F("Invalid network settings - nothing was changed: ")) +
                    staticIpResultText(ipr));
    return;
  }
  g_set.netStatic = true;
  g_set.netIp = vip; g_set.netGw = vgw; g_set.netMask = vmk; g_set.netDns = vdn;
  g_prefs.putBool("nstat", true);
  g_prefs.putString("nip", g_set.netIp);
  g_prefs.putString("ngw", g_set.netGw);
  g_prefs.putString("nmask", g_set.netMask);
  g_prefs.putString("ndns", g_set.netDns);
  webReboot("Applying network settings - reconnect at http://" + htmlEscape(vip) + "/");
}

static void handleForget() {
  if (!guard(WR_FORGET)) return;
  server.send(200, "text/plain", "Forgetting WiFi, rebooting...");
  g_prefs.remove("ssid");
  g_prefs.remove("pass");
  delay(kRebootDelayMs);
  ESP.restart();
}

static void handleIntegrations() {
  if (!guard(WR_INTEGRATIONS)) return;
  String uri = server.arg("mqtturi");
  uri.trim();
  const MqttUriAction mqAct = mqttUriDecide(g_set.mqttUri.c_str(), uri.c_str());
  if (mqAct == MQTT_URI_INVALID) {
    server.send(400, "text/plain", "MQTT URI must start with mqtt:// (max " AR_STR(AR_URL_MAX) " chars)");
    return;
  }
  // S12: validated with everything else, before anything is applied.
  const String pp = server.arg("ppass");
  const PanelPassAction ppAct = panelPassDecideWeb(pp.c_str());
  if (ppAct == PPASS_INVALID) {
    server.send(400, "text/plain",
                "Password must be " AR_STR(AR_PPASS_MIN) "-" AR_STR(AR_PPASS_MAX)
                " printable characters - nothing was changed.");
    return;
  }
  String tz = server.arg("tz");
  tz.trim();
  if (tz.length() >= kTzMaxLen) {
    server.send(400, "text/plain", "Timezone string too long");
    return;
  }
  g_set.mqttEn = server.hasArg("mqtten");
  // Blank and the redacted echo keep, "-" clears (never echoed back).
  if (mqAct == MQTT_URI_CLEAR) g_set.mqttUri = "";
  else if (mqAct == MQTT_URI_SET) g_set.mqttUri = uri;
  // The dropdown wins unless it says "custom", in which case the free-text
  // field does. Neither may clear the zone: an empty submission keeps what is
  // stored, the same guard the Wi-Fi password field needs (rule 14).
  if (server.hasArg("tzsel") && server.arg("tzsel") != "custom") {
    long i = -1;
    if (parseStrictInt(server.arg("tzsel").c_str(), &i) && i >= 0 && i < kTimezoneCount)
      g_set.tz = kTimezones[i].posix;
  } else if (tz.length()) {
    g_set.tz = tz;
  }
  if (ppAct == PPASS_CLEAR) g_set.panelPass = "";        // "-" clears
  else if (ppAct == PPASS_SET) g_set.panelPass = pp;     // blank keeps
  settingsSaveNetworkExtras();
  mqttRestart();
  configTzTime(g_set.tz.c_str(), kNtpServer1, kNtpServer2);
  redirectHome();
}

// ============================================================
//  JSON API
// ============================================================
static void jsonFillFlight(JsonObject o, const Track& t, const WebPrivacy& pv) {
  o["hex"] = t.hex;
  o["flight"] = t.flight;
  o["reg"] = t.reg;
  o["type"] = t.typeCode;
  o["op"] = t.ownOp;
  o["lat"] = t.lat;
  o["lon"] = t.lon;
  o["alt_ft"] = t.altFt;
  o["gs_kt"] = t.gsKt;
  o["track_deg"] = t.trackDeg;
  o["vs_fpm"] = t.vRateFpm;
  o["squawk"] = t.squawk;
  o["mil"] = t.mil;
  o["origin"] = t.origin;
  o["dest"] = t.dest;
  o["dist_km"] = webDistanceShown(haversineKm(g_set.homeLat, g_set.homeLon, t.lat, t.lon), pv);
}

static void jsonFillTraffic(JsonDocument& doc, const WebPrivacy& pv);

static void handleApiState() {
  if (!guard(WR_API_STATE)) return;
  DynamicJsonDocument doc(kStateDocBytes);
  doc["version"] = AR_VERSION;
  doc["uptime_s"] = (uint32_t)(millis() / 1000UL);
  doc["source"] = !g_wifiUp ? "offline" : (g_feedIsLocal ? "local" : "cloud");
  doc["src_name"] = g_localSrcName;
  doc["in_range"] = g_orderN;
  doc["heard"] = g_heardCount;
  doc["coasting"] = tracksCoastingCount(millis());
  doc["in_range_total"] = g_inRangeTotal;   // before the AR_MAX_TRACKS cap
  doc["msg_rate"] = g_feedMsgRate;
  // R2-S6: no home position to an unauthenticated client (webPrivacyFor).
  const WebPrivacy pv = webPrivacyFor(passwordSet());
  if (pv.homeCoords) {
    doc["lat"] = g_set.homeLat;
    doc["lon"] = g_set.homeLon;
  }
  doc["range_km"] = g_set.rangeKm;
  WeatherState wx; IssState iss;                 // copy under the data mutex
  portENTER_CRITICAL(&g_dataMux);
  wx = g_wx; iss = g_iss;
  portEXIT_CRITICAL(&g_dataMux);
  JsonObject jwx = doc.createNestedObject("wx");
  jwx["valid"] = wx.valid;
  jwx["temp_c"] = wx.tempC;
  jwx["wind_kmh"] = wx.windKmh;
  jwx["wind_dir"] = wx.windDirDeg;
  jwx["code"] = wx.wmoCode;
  jwx["word"] = wxWordFor(wx.wmoCode);
  JsonObject jiss = doc.createNestedObject("iss");
  jiss["valid"] = iss.valid;
  jiss["lat"] = iss.lat;
  jiss["lon"] = iss.lon;
  // R3-S3: counts above, and no per-aircraft field below, without a password.
  if (!pv.traffic) {
    doc["traffic_hidden"] = true;
    doc["traffic_note"] = kTrafficHiddenMsg;
  } else {
    jsonFillTraffic(doc, pv);
  }
  String out;
  out.reserve(kStateOutReserve);
  serializeJson(doc, out);
  server.send(200, "application/json", out);
}

// The per-aircraft half of /api/state: only ever with a password (R3-S3).
static void jsonFillTraffic(JsonDocument& doc, const WebPrivacy& pv) {
  Track* near = tracksNearest();
  if (near) {
    JsonObject jn = doc.createNestedObject("nearest");
    jn["hex"] = near->hex;
    jn["flight"] = near->flight;
    jn["dist_km"] =
        webDistanceShown(haversineKm(g_set.homeLat, g_set.homeLon, near->lat, near->lon), pv);
    if (pv.bearing)
      jn["bearing_deg"] = bearingTo(g_set.homeLat, g_set.homeLon, near->lat, near->lon);
  }
  Track* sel = tracksSelected();
  if (sel) jsonFillFlight(doc.createNestedObject("selected"), *sel, pv);
  JsonArray fl = doc.createNestedArray("flights");
  for (int i = 0; i < g_orderN; i++)
    jsonFillFlight(fl.createNestedObject(), g_tracks[g_orderIdx[i]], pv);
}

static void handleApiConfigGet() {
  if (!guard(WR_API_CONFIG_GET)) return;
  DynamicJsonDocument doc(kCfgDocBytes);
  doc["version"] = AR_VERSION;
  doc["ssid"] = g_set.wifiSsid;                  // pass intentionally omitted
  if (webPrivacyFor(passwordSet()).homeCoords) { // R2-S6
    doc["lat"] = g_set.homeLat;
    doc["lon"] = g_set.homeLon;
  }
  doc["rng"] = g_set.rangeKm;
  doc["lbl"] = g_set.showLabels;
  doc["feed"] = feedUrlShown();                  // user:pass stripped (R2-S5)
  doc["tz"] = g_set.tz;
  doc["tz_name"] = tzNameOf(g_set.tz.c_str());
  doc["nstat"] = g_set.netStatic;
  doc["nip"] = g_set.netIp;
  doc["ngw"] = g_set.netGw;
  doc["nmask"] = g_set.netMask;
  doc["ndns"] = g_set.netDns;
  doc["mqtten"] = g_set.mqttEn;
  doc["mqtturi"] = mqttUriRedacted(g_set.mqttUri); // credentials stripped
  doc["nighten"] = g_set.nightEn;
  doc["nightfr"] = g_set.nightFromMin;
  doc["nightto"] = g_set.nightToMin;
  doc["wxen"] = g_set.wxEn;
  doc["units"] = g_set.units;
  doc["units_name"] = unitsName();
  doc["clk24"] = g_set.clock24;
  doc["issen"] = g_set.issEn;
  doc["logoen"] = g_set.logoEn;
  doc["mapen"] = g_set.mapEn;
  doc["fcls"] = g_set.filtCls;
  doc["faltlo"] = g_set.filtAltLo;
  doc["falthi"] = g_set.filtAltHi;
  doc["watch"] = g_set.watchlist;
  String out;
  serializeJson(doc, out);
  server.send(200, "application/json", out);
}

// Validate every present arg BEFORE applying anything (no partial updates).
// Every field goes through logic/validate.cpp, the same whole-string checks
// /save uses: toDouble() and toInt() accepted "12,34" as 12 and "abc" as 0,
// which moved the radar to 0,0 or silently switched a filter off (review C5).
static const char* const kCfgBoolArgs[] = {"lbl", "wxen", "units", "clk24", "issen",
                                           "logoen", "mapen", "mqtten"};

static bool argInt(const char* name, long* out) {
  return parseStrictInt(server.arg(name).c_str(), out);
}

static bool apiCfgValidate(String& err) {
  double homeLa = g_set.homeLat, homeLo = g_set.homeLon;   // where it would leave home
  long n;
  if (server.hasArg("lat") && !parseLat(server.arg("lat").c_str(), &homeLa)) {
    err = "lat must be a number between -90 and 90"; return false;
  }
  if (server.hasArg("lon") && !parseLon(server.arg("lon").c_str(), &homeLo)) {
    err = "lon must be a number between -180 and 180"; return false;
  }
  if (!homeMoveAllowed(g_set.homeLat, g_set.homeLon, homeLa, homeLo)) {   // review S-L1
    err = "0,0 is not a location"; return false;
  }
  if (server.hasArg("feed")) {
    if (feedUrlDecide(g_set.feedUrl.c_str(), server.arg("feed").c_str()) == FEED_URL_INVALID) {
      err = "feed must be an http(s):// URL of at most " AR_STR(AR_URL_MAX) " chars"; return false;
    }
  }
  if (server.hasArg("rng") && (!argInt("rng", &n) || !rangeStepValid((int)n))) {
    err = "rng not a valid step"; return false;
  }
  if (server.hasArg("tz")) {
    String v = server.arg("tz"); v.trim();
    if (!v.length() || v.length() >= kTzMaxLen) { err = "tz invalid"; return false; }
  }
  if (server.hasArg("mqtturi") &&
      mqttUriDecide(g_set.mqttUri.c_str(), server.arg("mqtturi").c_str()) == MQTT_URI_INVALID) {
    err = "mqtturi must be mqtt://... of at most " AR_STR(AR_URL_MAX) " chars"; return false;
  }
  for (const char* k : kCfgBoolArgs) {
    if (server.hasArg(k) && parseStrictBool(server.arg(k).c_str()) < 0) {
      err = String(k) + " must be 1/0, true/false or on/off"; return false;
    }
  }
  if (server.hasArg("fcls") && (!argInt("fcls", &n) || n < 1 || n > AR_FILT_CLS_ALL)) {
    err = "fcls out of range"; return false;
  }
  long lo = g_set.filtAltLo, hi = g_set.filtAltHi;
  if (server.hasArg("faltlo") && !argInt("faltlo", &lo)) { err = "faltlo not a number"; return false; }
  if (server.hasArg("falthi") && !argInt("falthi", &hi)) { err = "falthi not a number"; return false; }
  if (lo < 0 || lo > kAltFilterMaxFt || hi < 0 || hi > kAltFilterMaxFt) {
    err = "alt filter out of range"; return false;
  }
  if (lo > 0 && hi > 0 && lo > hi) { err = "faltlo above falthi"; return false; }
  if (server.hasArg("watch") && server.arg("watch").length() > AR_WATCHLIST_LEN) {
    err = "watch too long"; return false;
  }
  return true;
}

// Only ever called after apiCfgValidate() passed, so every parse succeeds.
static bool argBoolV(const char* name) { return parseStrictBool(server.arg(name).c_str()) == 1; }
static long argIntV(const char* name) { long v = 0; argInt(name, &v); return v; }

// Apply pre-validated args, persist via settingsSave* and fire side-effect kicks.
static void apiCfgApply() {
  bool loc = false, disp = false, filt = false, extras = false;
  bool feedCh = false, mqttCh = false, tzCh = false;
  if (server.hasArg("lat")) { parseLat(server.arg("lat").c_str(), &g_set.homeLat); loc = true; }
  if (server.hasArg("lon")) { parseLon(server.arg("lon").c_str(), &g_set.homeLon); loc = true; }
  if (server.hasArg("rng")) { g_set.rangeKm = (int)argIntV("rng"); loc = true; }
  if (server.hasArg("feed") &&
      feedUrlDecide(g_set.feedUrl.c_str(), server.arg("feed").c_str()) == FEED_URL_SET) {
    String v = server.arg("feed"); v.trim();   // redacted echo = KEEP (rule 14)
    g_set.feedUrl = v;
    g_prefs.putString("feed", g_set.feedUrl);
    feedCh = true;
  }
  if (server.hasArg("lbl"))    { g_set.showLabels = argBoolV("lbl");  disp = true; }
  if (server.hasArg("wxen"))   { g_set.wxEn   = argBoolV("wxen");   disp = true; }
  // Display unit only — wx.temp_c in /api/state stays Celsius regardless.
  if (server.hasArg("units"))  { g_set.units  = argBoolV("units") ? AR_UNITS_IMPERIAL
                                                                  : AR_UNITS_METRIC; disp = true; }
  if (server.hasArg("clk24"))  { g_set.clock24 = argBoolV("clk24"); disp = true; }
  if (server.hasArg("issen"))  { g_set.issEn  = argBoolV("issen");  disp = true; }
  if (server.hasArg("logoen")) { g_set.logoEn = argBoolV("logoen"); disp = true; }
  if (server.hasArg("mapen"))  { g_set.mapEn  = argBoolV("mapen");  disp = true; }
  if (server.hasArg("tz")) {
    String v = server.arg("tz"); v.trim();
    g_set.tz = v; extras = true; tzCh = true;
  }
  if (server.hasArg("mqtten")) { g_set.mqttEn = argBoolV("mqtten"); extras = true; mqttCh = true; }
  if (server.hasArg("mqtturi")) {
    // Rule 14 through the API door: blank and the redacted echo GET served
    // both KEEP the stored URI, so a read-modify-write client no longer
    // erases the broker credentials. "-" clears, as on the form.
    String v = server.arg("mqtturi"); v.trim();
    const MqttUriAction act = mqttUriDecide(g_set.mqttUri.c_str(), v.c_str());
    if (act == MQTT_URI_CLEAR) { g_set.mqttUri = ""; extras = true; mqttCh = true; }
    else if (act == MQTT_URI_SET) { g_set.mqttUri = v; extras = true; mqttCh = true; }
  }
  if (server.hasArg("fcls"))   { g_set.filtCls = (uint8_t)argIntV("fcls"); filt = true; }
  if (server.hasArg("faltlo")) { g_set.filtAltLo = (int)argIntV("faltlo"); filt = true; }
  if (server.hasArg("falthi")) { g_set.filtAltHi = (int)argIntV("falthi"); filt = true; }
  if (server.hasArg("watch"))  { g_set.watchlist = server.arg("watch"); filt = true; }
  if (loc)    settingsSaveLocation();
  if (disp)   settingsSaveDisplay();
  if (filt)   settingsSaveFilters();
  if (extras) settingsSaveNetworkExtras();
  if (feedCh) feederUpdateSrcName();
  if (loc || feedCh) { resetTracks(); feederKick(); }
  if (loc)    { mapRequestRefresh(); enrichKickWeather(); }
  if (mqttCh) mqttRestart();
  if (tzCh)   configTzTime(g_set.tz.c_str(), kNtpServer1, kNtpServer2);
}

static void handleApiConfigPost() {
  if (!guard(WR_API_CONFIG_POST)) return;
  // Field by field: the route stays open for the settings /save already
  // exposes, but nothing that moves the device or its login (S1).
  bool applies = false;
  for (int i = 0; i < server.args(); i++) {
    const String k = server.argName(i);
    // The redacted feed GET served, posted back unchanged, is not a change
    // (rule 14): a read-modify-write client must still work without a password.
    if (k.equalsIgnoreCase("feed") &&
        feedUrlDecide(g_set.feedUrl.c_str(), server.arg(i).c_str()) == FEED_URL_KEEP)
      continue;
    if (webConfigKeyApplies(k.c_str())) applies = true;
    if (webFieldPolicy(k.c_str(), passwordSet()) != WEB_ALLOW) {
      server.send(403, "application/json",
                  String(F("{\"ok\":false,\"err\":\"")) + k +
                  F(" needs a Web & API password; set one on the panel\"}"));
      return;
    }
  }
  String err;
  if (!apiCfgValidate(err)) {
    Serial.printf("[web] /api/config rejected: %s\n", err.c_str());
    server.send(400, "application/json",
                String(F("{\"ok\":false,\"err\":\"")) + err + F("\"}"));
    return;
  }
  // R3-S6: a request that names no setting changes nothing, so it neither
  // waits on the write limiter nor holds it shut for the owner.
  if (!applies) {
    server.send(200, "application/json", F("{\"ok\":true}"));
    return;
  }
  // R2-S3. lat, lon and rng are what make apiCfgApply() refetch the map.
  const bool moves = server.hasArg("lat") || server.hasArg("lon") || server.hasArg("rng");
  if (!writeAllowed(moves)) return;
  noteWrite(moves);
  apiCfgApply();
  server.send(200, "application/json", F("{\"ok\":true}"));
}

// ============================================================
//  /screen.bmp — live framebuffer as a 24-bit BMP stream
// ============================================================
static void wrLE32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static void wrLE16(uint8_t* p, uint16_t v) {
  p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
}

static void buildBmpHeader(uint8_t* h, uint32_t imgBytes) {
  memset(h, 0, kBmpHeaderBytes);
  h[0] = 'B'; h[1] = 'M';
  wrLE32(h + 2, kBmpHeaderBytes + imgBytes);   // file size
  wrLE32(h + 10, kBmpHeaderBytes);             // pixel data offset
  wrLE32(h + 14, kBmpDibBytes);                // BITMAPINFOHEADER size
  wrLE32(h + 18, SCR_W);
  wrLE32(h + 22, SCR_H);                       // positive height = bottom-up
  wrLE16(h + 26, 1);                           // planes
  wrLE16(h + 28, kBmpBpp);
  wrLE32(h + 34, imgBytes);                    // raw image size
}

static void handleScreenBmp() {
  if (!guard(WR_SCREEN)) return;
  const uint32_t imgBytes = (uint32_t)kBmpRowBytes * SCR_H;
  uint8_t hdr[kBmpHeaderBytes];
  buildBmpHeader(hdr, imgBytes);
  server.setContentLength(kBmpHeaderBytes + imgBytes);
  // 1.15 MB does not fit the ordinary response budget, so it gets its own --
  // still a bound: a client that stops reading is cut off at it (R2-S2).
  server.setResponseBudget(AR_WEB_BMP_BUDGET_MS);
  server.send(200, "image/bmp", "");
  if (server.writeBudgeted(hdr, kBmpHeaderBytes) != (size_t)kBmpHeaderBytes) return;
  uint16_t row[SCR_W];
  uint8_t rowbuf[kBmpRowBytes];
  for (int y = SCR_H - 1; y >= 0; y--) {       // BMP rows run bottom-up
    halReadRect(0, y, SCR_W, 1, row);
    for (int x = 0; x < SCR_W; x++) {
      uint16_t px = row[x];
      uint8_t r5 = (px >> 11) & 0x1F;
      uint8_t g6 = (px >> 5) & 0x3F;
      uint8_t b5 = px & 0x1F;
      rowbuf[x * 3 + 0] = (uint8_t)((b5 << 3) | (b5 >> 2));
      rowbuf[x * 3 + 1] = (uint8_t)((g6 << 2) | (g6 >> 4));
      rowbuf[x * 3 + 2] = (uint8_t)((r5 << 3) | (r5 >> 2));
    }
    // A short write means the budget is spent or the client went away; the
    // socket is already closed (review C14, R2-S2).
    if (server.writeBudgeted(rowbuf, kBmpRowBytes) != (size_t)kBmpRowBytes) {
      Serial.println("[web] screen.bmp cut off");
      return;
    }
  }
}

// ============================================================
//  /metrics — Prometheus text exposition
// ============================================================
// POST /api/probe with url=http://x/y — the device fetches the URL itself and
// reports what IT saw. Settles "is it my firewall or the firmware?" forever.
// Plain-HTTP only (LAN diagnostics); blocking (~4s max) is fine for a manual
// support call. Auth-guarded like everything else.
//
// POST only (review S5): as a GET it could be fired by an <img> tag on any
// page, with no Origin for authed() to check, turning the panel into a blind
// SSRF and port-scan oracle for networks the attacker cannot reach. With
// curl (it prompts for the password):
//   curl -u admin --data-urlencode url=http://feeder:8080/data/aircraft.json
//        http://airradar.local/api/probe
// D3 (part). The console showed a live traffic table and clicking a row did
// nothing, while the device already tracks g_selHex. This is the one thing a
// mouse can do that tapping a 26 px glyph never will, and it is ten lines.
// Runs in loop context (WebServer::handleClient is called from webLoop), so
// touching g_selHex and the UI directly is within the threading contract.
static void handleApiSelect() {
  if (!guard(WR_API_SELECT)) return;
  String hex = server.arg("hex");
  hex.trim();
  hex.toLowerCase();
  if (!hex.length()) {                       // no hex = clear the selection
    g_selHex[0] = 0;
  } else {
    if (hex.length() >= sizeof(g_selHex)) { server.send(400, "text/plain", "bad hex"); return; }
    for (size_t i = 0; i < hex.length(); i++) {
      const char c = hex[i];
      if (!isxdigit((unsigned char)c)) { server.send(400, "text/plain", "bad hex"); return; }
    }
    if (!tracksFindByHex(hex.c_str())) { server.send(404, "text/plain", "not tracked"); return; }
    strlcpy(g_selHex, hex.c_str(), sizeof(g_selHex));
  }
  // No UI calls from here. web.cpp does not include the LVGL layer and should
  // not: the handler mutates state and uiTick renders it on the next 250 ms
  // pass, which is the same separation every other setting already uses.
  server.send(200, "application/json", "{\"ok\":true}");
}

static void handleApiProbeGet() {
  if (!guard(WR_API_PROBE)) return;
  server.sendHeader("Allow", "POST");
  server.send(405, "text/plain", "POST url=http://... to /api/probe");
}

static void handleApiProbe() {
  if (!guard(WR_API_PROBE)) return;
  String url = server.arg("url");
  url.trim();
  if (!url.startsWith("http://")) {
    server.send(400, "application/json",
                "{\"ok\":false,\"err\":\"http:// urls only\"}");
    return;
  }
  WiFiClient net;
  HTTPClient http;
  http.setConnectTimeout(2000);
  http.setTimeout(4000);
  http.useHTTP10(true);
  uint32_t t0 = millis();
  int code = -100;                     // begin() refused the URL
  int len = -1;
  if (http.begin(net, url)) {
    code = http.GET();                 // negative = HTTPClient error code
    if (code > 0) len = http.getSize();
    http.end();
  }
  char out[128];
  snprintf(out, sizeof(out), "{\"ok\":true,\"code\":%d,\"ms\":%lu,\"len\":%d}",
           code, (unsigned long)(millis() - t0), len);
  server.send(200, "application/json", out);
}

static void handleMetrics() {
  if (!guard(WR_METRICS)) return;
  String s;
  s.reserve(896);
  char l[96];
  s += F("# TYPE airradar_in_range gauge\n");
  snprintf(l, sizeof(l), "airradar_in_range %d\n", g_orderN); s += l;
  s += F("# TYPE airradar_heard gauge\n");
  snprintf(l, sizeof(l), "airradar_heard %d\n", g_heardCount); s += l;
  s += F("# TYPE airradar_spark_count gauge\n");
  snprintf(l, sizeof(l), "airradar_spark_count %d\n", (int)sparkCount()); s += l;
  s += F("# TYPE airradar_spark_newest gauge\n");
  snprintf(l, sizeof(l), "airradar_spark_newest %d\n", (int)sparkNewest()); s += l;
  s += F("# TYPE airradar_coasting gauge\n");
  snprintf(l, sizeof(l), "airradar_coasting %d\n", tracksCoastingCount(millis())); s += l;
  s += F("# TYPE airradar_in_range_total gauge\n");
  snprintf(l, sizeof(l), "airradar_in_range_total %d\n", g_inRangeTotal); s += l;
  s += F("# TYPE airradar_msg_rate gauge\n");
  snprintf(l, sizeof(l), "airradar_msg_rate %.2f\n", (double)g_feedMsgRate); s += l;
  s += F("# TYPE airradar_feed_local gauge\n");
  snprintf(l, sizeof(l), "airradar_feed_local %d\n", g_feedIsLocal ? 1 : 0); s += l;
  // Why things are missing, so a blank map or a quiet scope can be told apart
  // from a fault without a serial cable. The reason labels are fixed tokens
  // from the firmware, never upstream text, so they are safe to print as-is.
  // A body that arrived but could not be used is not retried on the cloud
  // (the cloud query carries the home position), so parse failures rising
  // while feed_local stays 1 means "feed too large", not "feeder down".
  s += F("# TYPE airradar_feed_parse_failures counter\n");
  snprintf(l, sizeof(l), "airradar_feed_parse_failures %lu\n",
           (unsigned long)feederParseFailures()); s += l;
  s += F("# TYPE airradar_feed_last_parse_error gauge\n");
  snprintf(l, sizeof(l), "airradar_feed_last_parse_error{reason=\"%s\"} 1\n",
           feederLastParseError()); s += l;
  // The cloud fallback's failed attempts (rule 41): the 426 that HIL 15
  // found reached only the serial log. Counted once per failed attempt in
  // logic/cloud_gate; a cloud body that does not parse counts here, never
  // in feed_parse_failures above, which stays the local feeder's.
  s += F("# TYPE airradar_cloud_failures_total counter\n");
  snprintf(l, sizeof(l), "airradar_cloud_failures_total %lu\n",
           (unsigned long)feederCloudFailures()); s += l;
  s += F("# TYPE airradar_cloud_last_failure gauge\n");
  snprintf(l, sizeof(l), "airradar_cloud_last_failure{reason=\"%s\"} 1\n",
           feederCloudLastFailure()); s += l;
  s += F("# TYPE airradar_map_status gauge\n");
  snprintf(l, sizeof(l), "airradar_map_status{reason=\"%s\"} 1\n",
           mapStatusReason()); s += l;
  // The cache partition (/mp; logos and routes are RAM only since v7.3.0).
  // fs_ok 0 means no map cache this boot; the label says why ("unmountable"
  // needs a manual erase, see firmware/BUILD.md). A fixed firmware token, like
  // the reasons above.
  s += F("# TYPE airradar_fs_ok gauge\n");
  snprintf(l, sizeof(l), "airradar_fs_ok{state=\"%s\"} %d\n",
           fsCacheState(), fsCacheOk() ? 1 : 0); s += l;
  s += F("# TYPE airradar_tracks_evicted counter\n");
  snprintf(l, sizeof(l), "airradar_tracks_evicted %lu\n",
           (unsigned long)tracksEvictedCount()); s += l;
  s += F("# TYPE airradar_tracks_dropped counter\n");
  snprintf(l, sizeof(l), "airradar_tracks_dropped %lu\n",
           (unsigned long)tracksDroppedCount()); s += l;
  // Rule-2 telemetry. wifi_sleep must read 0; if it is ever 1 the modem-sleep
  // wake bursts are contending with the panel DMA and the screen will wiggle.
  // reconnects counts how often the link dropped and setSleep(false) had to be
  // re-asserted -- a rising count with a visible glitch is the correlation.
  s += F("# TYPE airradar_wifi_sleep gauge\n");
  snprintf(l, sizeof(l), "airradar_wifi_sleep %d\n",
           g_wifiUp ? (WiFi.getSleep() ? 1 : 0) : 0); s += l;
  s += F("# TYPE airradar_wifi_reconnects counter\n");
  snprintf(l, sizeof(l), "airradar_wifi_reconnects %lu\n",
           (unsigned long)g_wifiReconnects); s += l;
  // Rule 43 / HIL item 30: every station disconnect, the last one's reason
  // (the core's wifi_err_reason_t, 0 = none since boot) and the app's own
  // rejoin attempts.
  s += F("# TYPE airradar_wifi_disconnects_total counter\n");
  snprintf(l, sizeof(l), "airradar_wifi_disconnects_total %lu\n",
           (unsigned long)wifiDisconnects()); s += l;
  s += F("# TYPE airradar_wifi_last_disconnect_reason gauge\n");
  snprintf(l, sizeof(l), "airradar_wifi_last_disconnect_reason %u\n",
           (unsigned)wifiLastDisconnectReason()); s += l;
  s += F("# TYPE airradar_wifi_rejoin_attempts_total counter\n");
  snprintf(l, sizeof(l), "airradar_wifi_rejoin_attempts_total %lu\n",
           (unsigned long)wifiRejoinAttempts()); s += l;
  // Rule 46: the Wi-Fi RX pool bound, read from the driver now (so a later
  // re-init by the core with 32 buffers turns it 0) and why, the boot init's result,
  // and the pool's statistics from the heap trap's 1 ms sampler: the most
  // buffers in use since boot, the milliseconds spent with all of them in
  // use, and the frames the driver refused for want of one (dropped).
  {
    const WifiRxStatus rx = wifiRxBoundStatus();
    s += F("# TYPE airradar_wifi_rx_bound gauge\n");
    snprintf(l, sizeof(l), "airradar_wifi_rx_bound %d\n",
             wifiRxStateValue(rx.verdict, WRX_HOLDS)); s += l;
    // Every state, always, 1 on the current one: a fixed set of series
    // (code review L2), so {state="bound"} reads 0 rather than vanishing.
    s += F("# TYPE airradar_wifi_rx_state gauge\n");
    for (int i = 0; i < WRX_STATES; i++) {
      snprintf(l, sizeof(l), "airradar_wifi_rx_state{state=\"%s\"} %d\n",
               wifiRxVerdictName((WifiRxVerdict)i),
               wifiRxStateValue(rx.verdict, (WifiRxVerdict)i)); s += l;
    }
    s += F("# TYPE airradar_wifi_rx_init_error gauge\n");
    snprintf(l, sizeof(l), "airradar_wifi_rx_init_error %ld\n", (long)rx.initErr); s += l;
    s += F("# TYPE airradar_wifi_rx_buffers_limit gauge\n");
    snprintf(l, sizeof(l), "airradar_wifi_rx_buffers_limit %lu\n",
             (unsigned long)rx.limit); s += l;
    s += F("# TYPE airradar_wifi_rx_buffers_peak gauge\n");
    snprintf(l, sizeof(l), "airradar_wifi_rx_buffers_peak %lu\n",
             (unsigned long)rx.stats.peak); s += l;
    s += F("# TYPE airradar_wifi_rx_at_limit_ms_total counter\n");
    snprintf(l, sizeof(l), "airradar_wifi_rx_at_limit_ms_total %lu\n",
             (unsigned long)rx.stats.atLimitTicks * AR_HEAPTRAP_PERIOD_MS); s += l;
    s += F("# TYPE airradar_wifi_rx_full_total counter\n");
    snprintf(l, sizeof(l), "airradar_wifi_rx_full_total %lu\n",
             (unsigned long)rx.stats.fullTotal); s += l;
    s += F("# TYPE airradar_wifi_rx_nomem_total counter\n");
    snprintf(l, sizeof(l), "airradar_wifi_rx_nomem_total %lu\n",
             (unsigned long)rx.stats.noMemTotal); s += l;
  }
  // Rule 42 / HIL item 28: clears of the DNS cache by the core's hostByName(),
  // all under the TCPIP core lock, and those that met a lookup in flight.
  s += F("# TYPE airradar_dns_cache_clears_total counter\n");
  snprintf(l, sizeof(l), "airradar_dns_cache_clears_total %lu\n",
           (unsigned long)dnsCacheClears()); s += l;
  s += F("# TYPE airradar_dns_cache_clears_pending_total counter\n");
  snprintf(l, sizeof(l), "airradar_dns_cache_clears_pending_total %lu\n",
           (unsigned long)dnsCacheClearsPending()); s += l;
  s += F("# TYPE airradar_dns_redirect_missing gauge\n");
  snprintf(l, sizeof(l), "airradar_dns_redirect_missing %d\n", dnsRedirectMissing() ? 1 : 0); s += l;
  s += F("# TYPE airradar_wifi_rssi gauge\n");
  snprintf(l, sizeof(l), "airradar_wifi_rssi %d\n", g_wifiUp ? (int)WiFi.RSSI() : 0); s += l;
  s += F("# TYPE airradar_heap_free gauge\n");
  snprintf(l, sizeof(l), "airradar_heap_free %u\n", (unsigned)ESP.getFreeHeap()); s += l;
  s += F("# TYPE airradar_psram_free gauge\n");
  snprintf(l, sizeof(l), "airradar_psram_free %u\n", (unsigned)ESP.getFreePsram()); s += l;
  // Leak-vs-fragmentation forensics: min-ever free + largest single block.
  s += F("# TYPE airradar_heap_min gauge\n");
  snprintf(l, sizeof(l), "airradar_heap_min %u\n",
           (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)); s += l;
  s += F("# TYPE airradar_heap_largest gauge\n");
  snprintf(l, sizeof(l), "airradar_heap_largest %u\n",
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)); s += l;
  // Rule 44 / HIL 32: the heap trap. Each value is written at one site in
  // logic/heap_trap* (heapDipStep, heapFailPush, heapTrapSlotOffer,
  // heapPrintAsk, heapMinUnseen, heapTlsWatchStep).
  s += F("# TYPE airradar_heap_dips_total counter\n");
  snprintf(l, sizeof(l), "airradar_heap_dips_total %lu\n",
           (unsigned long)heapTrapDips()); s += l;
  s += F("# TYPE airradar_heap_dip_low_bytes gauge\n");
  snprintf(l, sizeof(l), "airradar_heap_dip_low_bytes %lu\n",
           (unsigned long)heapTrapDipLow()); s += l;
  s += F("# TYPE airradar_alloc_failed_total counter\n");
  snprintf(l, sizeof(l), "airradar_alloc_failed_total %lu\n",
           (unsigned long)heapTrapAllocFailed()); s += l;
  s += F("# TYPE airradar_alloc_failed_last_size gauge\n");
  snprintf(l, sizeof(l), "airradar_alloc_failed_last_size %lu\n",
           (unsigned long)heapTrapAllocFailedLastSize()); s += l;
  s += F("# TYPE airradar_heaptrap_overflow_total counter\n");
  snprintf(l, sizeof(l), "airradar_heaptrap_overflow_total %lu\n",
           (unsigned long)heapTrapOverflow()); s += l;
  s += F("# TYPE airradar_heaptrap_deeper_skipped_total counter\n");
  snprintf(l, sizeof(l), "airradar_heaptrap_deeper_skipped_total %lu\n",
           (unsigned long)heapTrapDeeperSkipped()); s += l;
  s += F("# TYPE airradar_heap_sampler_min_bytes gauge\n");
  snprintf(l, sizeof(l), "airradar_heap_sampler_min_bytes %lu\n",
           (unsigned long)heapTrapSamplerMin()); s += l;
  s += F("# TYPE airradar_heap_unseen_lows_total counter\n");
  snprintf(l, sizeof(l), "airradar_heap_unseen_lows_total %lu\n",
           (unsigned long)heapTrapUnseenLows()); s += l;
  s += F("# TYPE airradar_tls_session_low_bytes gauge\n");
  snprintf(l, sizeof(l), "airradar_tls_session_low_bytes %lu\n",
           (unsigned long)heapTrapTlsSessionLow()); s += l;
  s += F("# TYPE airradar_tls_low_sessions_total counter\n");
  snprintf(l, sizeof(l), "airradar_tls_low_sessions_total %lu\n",
           (unsigned long)heapTrapTlsLowSessions()); s += l;
  // Rule 45 / HIL 33: the network tasks, the reaper and the two-task cap.
  // Each value is written at one site in logic/net_reap and logic/net_cap
  // (rule 18). started = reaped + alive at any read, exactly: all three are
  // read here, in loop(), which is the only context that changes them.
  s += F("# TYPE airradar_net_tasks_started_total counter\n");
  snprintf(l, sizeof(l), "airradar_net_tasks_started_total %lu\n",
           (unsigned long)netTasksStartedTotal()); s += l;
  s += F("# TYPE airradar_net_spawn_deferred_total counter\n");
  snprintf(l, sizeof(l), "airradar_net_spawn_deferred_total %lu\n",
           (unsigned long)netSpawnDeferredTotal()); s += l;
  s += F("# TYPE airradar_net_task_stuck_total counter\n");
  snprintf(l, sizeof(l), "airradar_net_task_stuck_total %lu\n",
           (unsigned long)netTaskStuckTotal()); s += l;
  s += F("# TYPE airradar_net_tasks_reaped_total counter\n");
  snprintf(l, sizeof(l), "airradar_net_tasks_reaped_total %lu\n",
           (unsigned long)netTasksReapedTotal()); s += l;
  // Review round 1, security L1: the counter above cannot say "stuck now".
  s += F("# TYPE airradar_net_tasks_stuck gauge\n");
  snprintf(l, sizeof(l), "airradar_net_tasks_stuck %lu\n",
           (unsigned long)netTasksStuckNow()); s += l;
  // RC10 review round 1: code L2 (alive closes started = reaped + alive on
  // the device) and security L-4 (a refused create is no longer console-only).
  s += F("# TYPE airradar_net_tasks_alive gauge\n");
  snprintf(l, sizeof(l), "airradar_net_tasks_alive %lu\n",
           (unsigned long)netTasksAliveNow()); s += l;
  s += F("# TYPE airradar_net_spawn_failed_total counter\n");
  snprintf(l, sizeof(l), "airradar_net_spawn_failed_total %lu\n",
           (unsigned long)netSpawnFailedTotal()); s += l;
  // Round 2, R2-L2: loop-side heap refusals, one per episode, so tls_shed 0
  // still means what HIL 33(c) reads it as.
  s += F("# TYPE airradar_net_spawn_heap_shut_total counter\n");
  snprintf(l, sizeof(l), "airradar_net_spawn_heap_shut_total %lu\n",
           (unsigned long)netSpawnHeapShutTotal()); s += l;
  // Round 3, R3-L1: whether the latest heap check refused, so a lasting
  // shortage is not read off a small total.
  s += F("# TYPE airradar_net_spawn_heap_shut gauge\n");
  snprintf(l, sizeof(l), "airradar_net_spawn_heap_shut %lu\n",
           netSpawnHeapShutNow() ? 1UL : 0UL); s += l;
  // Block-level accounting for the heap-drain hunt. heap_free tells us bytes
  // are going missing; allocated_blocks tells us HOW MANY allocations are
  // outstanding. Dividing the per-poll byte loss by the per-poll block growth
  // gives the SIZE of the leaked allocation, which narrows the candidate list
  // far faster than any amount of byte-level staring.
  {
    multi_heap_info_t hi;
    heap_caps_get_info(&hi, MALLOC_CAP_INTERNAL);
    s += F("# TYPE airradar_heap_alloc_blocks gauge\n");
    snprintf(l, sizeof(l), "airradar_heap_alloc_blocks %u\n",
             (unsigned)hi.allocated_blocks); s += l;
    s += F("# TYPE airradar_heap_free_blocks gauge\n");
    snprintf(l, sizeof(l), "airradar_heap_free_blocks %u\n",
             (unsigned)hi.free_blocks); s += l;
    s += F("# TYPE airradar_heap_alloc_bytes gauge\n");
    snprintf(l, sizeof(l), "airradar_heap_alloc_bytes %u\n",
             (unsigned)hi.total_allocated_bytes); s += l;
  }
  // Rising tls_shed = optional fetches refused for want of internal RAM, i.e.
  // blank routes/weather are a memory problem, not a data problem.
  s += F("# TYPE airradar_tls_shed counter\n");
  snprintf(l, sizeof(l), "airradar_tls_shed %lu\n",
           (unsigned long)g_tlsShedCount); s += l;
  s += F("# TYPE airradar_tls_conn counter\n");
  snprintf(l, sizeof(l), "airradar_tls_conn %lu\n",
           (unsigned long)g_tlsConnCount); s += l;
  s += F("# TYPE airradar_heap_delta_feeder counter\n");
  snprintf(l, sizeof(l), "airradar_heap_delta_feeder %ld\n",
           (long)g_heapDeltaFeeder); s += l;
  // Net loss across COMPLETE poll cycles, sampled in loop context, so unlike
  // heap_delta_feeder it includes task teardown.
  s += F("# TYPE airradar_heap_net_feeder counter\n");
  snprintf(l, sizeof(l), "airradar_heap_net_feeder %ld\n",
           (long)g_heapNetFeeder); s += l;
  s += F("# TYPE airradar_heap_net_samples counter\n");
  snprintf(l, sizeof(l), "airradar_heap_net_samples %lu\n",
           (unsigned long)g_heapNetSamples); s += l;
  snprintf(l, sizeof(l), "airradar_feeder_runs %lu\n",
           (unsigned long)g_feederRuns); s += l;
  s += F("# TYPE airradar_heap_delta_iss counter\n");
  snprintf(l, sizeof(l), "airradar_heap_delta_iss %ld\n",
           (long)g_heapDeltaIss); s += l;
  snprintf(l, sizeof(l), "airradar_iss_runs %lu\n",
           (unsigned long)g_issRuns); s += l;
  s += F("# TYPE airradar_uptime_seconds gauge\n");
  snprintf(l, sizeof(l), "airradar_uptime_seconds %lu\n",
           (unsigned long)(millis() / 1000UL)); s += l;
  server.send(200, "text/plain", s);
}

// ============================================================
//  /update — signed OTA firmware upload (svc/ota.cpp, app slot)
// ============================================================
// R2-S1. One request, one file part, one commit -- and the commit happens in
// uploadFinish, after the whole body parsed: never at a part's END.
// Committing at END let a second part rewrite the slot that the first part
// had just selected for boot. logic/ota_upload.cpp holds the state; the
// server's request serial ties every callback to its own request.
//
// R3-S7: none of this goes through WebServer any more. GatedWebServer reads
// the body with logic/multipart under deadlines and calls these hooks; the
// stock _parseForm could hold loop() for ever on a malformed body.
static const char* s_upRefusal = "";   // why uploadPartStart said no

// Decided on the peeked head of POST /update, before a byte of the body is
// read: the same head checks as authed(), then the password, then probation.
static int uploadPreAuth(uint32_t ip, const char* head, const ReqGateResult& r) {
  heapTrapWebRoute(WR_UPDATE);        // rule 44: served by the gate, not guard()
  auto span = [head](ReqSpan sp) { return String(head + sp.off, sp.len); };
  if (headRefusal(span(r.host), span(r.origin), span(r.fetchSite), span(r.fetchMode),
                  span(r.fetchDest), false))
    return 403;
  if (webRoutePolicy(WR_UPDATE, passwordSet()) != WEB_ALLOW) return 403;   // S1 policy
  const char* auth = r.authLen ? head + r.authOff : "";
  const uint32_t now = millis();
  if (authThrottleBlocked(&s_authThrottle, ip, now, kAuthLimits, nullptr)) return 429;
  if (basicAuthMatches(auth, r.authLen, "admin", g_set.panelPass.c_str())) {
    authThrottleSuccess(&s_authThrottle, ip);
    // R3-S2: decided from the head, before a byte of the body is written.
    if (!otaUploadAllowed()) {
      Serial.println("[ota] upload refused: previous image not yet confirmed");
      return 409;
    }
    return 0;
  }
  if (r.authLen)
    authThrottleFail(&s_authThrottle, ip, now, kAuthLimits,
                     authCredHash(auth, r.authLen, s_credKey));
  return 401;
}

static bool uploadPartStart(uint32_t serial, bool isFile) {
  if (!isFile) {
    s_upRefusal = "expected one firmware file, got a form field";
    return false;
  }
  Serial.println("[web] OTA part start");
  // R4-C2: from here the body is read inside loop() and the panel cannot
  // repaint, so say so first. Drawn once and flushed before this returns;
  // never refreshed during the upload (rules 22 and 23). uploadFinish hides it.
  uiUpdateNotice(true);
  if (otaUploadPartStart(serial)) return true;
  s_upRefusal = otaUploadError();
  return false;
}

static void uploadPartData(uint32_t serial, const uint8_t* p, size_t n) {
  otaUploadPartWrite(serial, p, n);
}

static void uploadPartEnd(uint32_t serial) { otaUploadPartEnd(serial); }  // never commits

// The body did not arrive whole: abort whatever part began, change nothing.
static int uploadCutShort(uint32_t serial, MpDriveResult res, const char* detail, String* body) {
  otaUploadPartAborted(serial);                 // a no-op if no part began
  *body = F("Update refused, nothing was changed: ");
  switch (res) {
    case MPD_STOPPED:
      *body += s_upRefusal;
      return otaUploadAllowed() ? 400 : 409;
    case MPD_IDLE:
      *body += F("the upload stalled");
      return 408;
    case MPD_TOTAL:
      *body += F("the upload took too long");
      return 408;
    default:
      *body += F("malformed upload (");
      *body += detail;
      *body += ')';
      return 400;
  }
}

static int uploadVerdict(uint32_t serial, MpDriveResult res, const char* detail, String* body,
                         bool* reboot) {
  if (res != MPD_OK) return uploadCutShort(serial, res, detail, body);
  const OtaReqResult r = otaUploadFinish(serial);
  if (!webUpdateShouldReboot(r != OTA_REQ_NONE, r == OTA_REQ_COMMITTED)) {
    if (r == OTA_REQ_NONE) {
      *body = F("No firmware received - nothing was changed.");
      return 400;
    }
    *body = String(F("Update failed, still running " AR_VERSION ": ")) + otaUploadError();
    return 500;
  }
  *body = F("OK, rebooting");
  *reboot = true;
  return 200;
}

// Every upload that does not reboot takes the notice down again; the next
// tick repaints what it covered. A no-op when no part began (change-cached).
static int uploadFinish(uint32_t serial, MpDriveResult res, const char* detail, String* body,
                        bool* reboot) {
  const int code = uploadVerdict(serial, res, detail, body, reboot);
  if (!*reboot) uiUpdateNotice(false);
  return code;
}

// Only after Update.end(true) has committed and the reply has gone.
static void uploadReboot() {
  delay(kRebootDelayMs);
  ESP.restart();
}

// ============================================================
//  Lifecycle
// ============================================================

#ifdef AR_DIAG
// Leak hunt: GET /api/heapwalk?a=1 takes the baseline, ?b=1 takes the second
// snapshot, and no argument returns the diff with block contents. Diagnostic
// builds only: the contents can include freshly saved secrets (review S6).
static void handleHeapWalk() {
  if (!guard(WR_HEAPWALK)) return;
  if (server.hasArg("a")) {
    bool ok = heapWalkSnapshotA();
    server.send(200, "text/plain", ok ? "snapshot A taken\n" : "alloc failed\n");
    return;
  }
  if (server.hasArg("b")) {
    bool ok = heapWalkSnapshotB();
    server.send(200, "text/plain", ok ? "snapshot B taken\n" : "alloc failed\n");
    return;
  }
  server.send(200, "text/plain", heapWalkDiff());
}
#endif  // AR_DIAG


// Glitch hunt: which loop stage runs long, and what was in flight at the time.
static void handleStalls() {
  if (!guard(WR_STALLS)) return;
  server.send(200, "text/plain", stallReport(webPrivacyFor(passwordSet()).stallEvents));
}

static void handleNotFound() {
  if (!guard(WR_NOT_FOUND)) return;
  server.send(404, "text/plain", "Not found");
}

void webBegin() {
  if (s_serverUp) return;
  authThrottleInit(&s_authThrottle);
  s_credKey = ((uint64_t)esp_random() << 32) | esp_random();
  writeLimitInit(&s_writeLimit);
  static const GatedWebServer::UploadHooks kUpload = {
      uploadPreAuth, uploadPartStart, uploadPartData, uploadPartEnd, uploadFinish, uploadReboot};
  server.setUploadHooks(kUpload);
  server.on("/", HTTP_GET, handleRoot);
  server.on("/save", HTTP_POST, handleSave);
  server.on("/wifi", HTTP_POST, handleWifi);
  server.on("/net", HTTP_POST, handleNet);
  server.on("/forget", HTTP_POST, handleForget);
  server.on("/integrations", HTTP_POST, handleIntegrations);
  server.on("/api/state", HTTP_GET, handleApiState);
  server.on("/api/config", HTTP_GET, handleApiConfigGet);
  server.on("/api/config", HTTP_POST, handleApiConfigPost);
  server.on("/screen.bmp", HTTP_GET, handleScreenBmp);
  server.on("/metrics", HTTP_GET, handleMetrics);
#ifdef AR_DIAG
  server.on("/api/heapwalk", HTTP_GET, handleHeapWalk);
#endif
  server.on("/api/stalls", HTTP_GET, handleStalls);
  server.on("/api/probe", HTTP_POST, handleApiProbe);
  server.on("/api/probe", HTTP_GET, handleApiProbeGet);
  server.on("/api/select", HTTP_POST, handleApiSelect);
  // POST /update is served by the gate itself (setUploadHooks above, R3-S7).
  server.onNotFound(handleNotFound);
  // WebServer only retains headers we explicitly collect (for the CSRF guard).
  static const char* kHdrs[] = {"Origin", "Host", "Sec-Fetch-Site", "Sec-Fetch-Mode",
                                "Sec-Fetch-Dest"};
  server.collectHeaders(kHdrs, sizeof(kHdrs) / sizeof(kHdrs[0]));
  if (MDNS.begin(AR_MDNS_NAME)) MDNS.addService("http", "tcp", 80);
  else Serial.println("[web] mDNS start failed");
  server.begin();
  s_serverUp = true;
  Serial.printf("[web] up at http://%s/ (http://%s.local/)\n",
                WiFi.localIP().toString().c_str(), AR_MDNS_NAME);
  if (!passwordSet())
    Serial.println("[web] no Web & API password: firmware, Wi-Fi, network and MQTT "
                   "changes are refused until one is set on the panel");
}

void webLoop() {
  if (!s_serverUp) return;
  heapTrapWebEnter();                 // rule 44: a new minimum set in here names the route
  server.handleClient();
  heapTrapWebExit();
}
