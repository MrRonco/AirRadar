// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// WiFi.h — desktop shim. Reports a plausible connected station so the settings
// screen and the status rows render their normal state. The scan returns a
// fixed list, which is far more useful than a real scan: the same networks
// appear every run, so the Wi-Fi screen's layout is reproducible.
//
// The station is a small model of the esp32 core 3.3.10, for the harness's
// Wi-Fi checks (checks.cpp). begin() with anything but `goodPass` never
// connects, and keeps "connecting" while auto-reconnect is on (STA.cpp
// retries a 4-way handshake timeout forever); a scan is refused while it is
// connecting (esp_wifi.h: ESP_ERR_WIFI_STATE) and scanComplete() then answers
// WIFI_SCAN_FAILED. Pessimistic on one point: disconnect() alone does not
// stop a retrying connect unless auto-reconnect is off, because on the device
// a failure event already queued re-arms it.
#pragma once
#include <string.h>
#include "Arduino.h"

#define WL_CONNECTED 3
#define WL_DISCONNECTED 6
#define WL_IDLE_STATUS 0
#define WIFI_STA 1
#define WIFI_OFF 0
#define WIFI_SCAN_FAILED -2
#define WIFI_SCAN_RUNNING -1

// RFC 5737 documentation range (192.0.2.0/24). These values reach screenshots
// -- the settings footer prints the device address -- and desktop/README.md
// promises harness captures carry no real device IP. They previously carried
// the author's actual one, which is precisely the leak that promise exists to
// prevent. 192.0.2.x can never route anywhere.
struct IPAddress {
  uint8_t o[4] = {192, 0, 2, 47};
  IPAddress() {}
  IPAddress(uint8_t a, uint8_t b, uint8_t c, uint8_t d) { o[0]=a; o[1]=b; o[2]=c; o[3]=d; }
  String toString() const {
    char s[16]; snprintf(s, sizeof(s), "%u.%u.%u.%u", o[0], o[1], o[2], o[3]);
    return String(s);
  }
  // Same acceptance rule as the real one: four decimal octets, nothing else.
  bool fromString(const char* s) {
    int a, b, c, d, n = 0;
    if (sscanf(s, "%d.%d.%d.%d%n", &a, &b, &c, &d, &n) != 4 || s[n] != 0) return false;
    if (a < 0 || a > 255 || b < 0 || b > 255 || c < 0 || c > 255 || d < 0 || d > 255) return false;
    o[0] = (uint8_t)a; o[1] = (uint8_t)b; o[2] = (uint8_t)c; o[3] = (uint8_t)d;
    return true;
  }
  bool fromString(const String& s) { return fromString(s.c_str()); }
  operator uint32_t() const { return (uint32_t)o[0] | (o[1]<<8) | (o[2]<<16) | ((uint32_t)o[3]<<24); }
};

struct WiFiShim {
  int  st = WL_CONNECTED;
  bool connecting = false, autoRe = true, scanned = false;
  const char* goodPass = nullptr;     // null: every begin() connects at once
  int  scansRefused = 0, begins = 0;
  String ap = "harness-net";          // the AP associated with (SSID())
  // Review S-L3: on the device, status() can still read WL_CONNECTED for the
  // OLD link right after begin() -- the bit is cleared by an async event.
  // With this set, a begin() that does not connect leaves it reading so.
  bool staleLink = false;
  int  aps = 5;                       // networks a finished scan reports
  int  status()                 { return st; }
  int  md = WIFI_STA;
  void mode(int m)              { md = m; }
  int  getMode()                { return md; }
  void setSleep(bool)           {}
  void begin(const char* ssid, const char* pass) {
    begins++;
    const bool wasUp = (st == WL_CONNECTED);
    st = WL_DISCONNECTED;
    connecting = !(goodPass == nullptr || (pass && !strcmp(pass, goodPass)));
    if (!connecting) { st = WL_CONNECTED; ap = ssid ? ssid : ""; }
    else if (staleLink && wasUp) st = WL_CONNECTED;     // ap still the old one
  }
  bool disconnect(bool = false, bool = false, unsigned long = 100) {
    if (st == WL_CONNECTED && !staleLink) st = WL_DISCONNECTED;
    if (!autoRe) connecting = false;
    return true;
  }
  bool setAutoReconnect(bool on) { autoRe = on; return true; }
  IPAddress localIP()           { return IPAddress(192, 0, 2, 47); }
  IPAddress gatewayIP()         { return IPAddress(192, 0, 2, 1); }
  IPAddress subnetMask()        { return IPAddress(255, 255, 255, 0); }
  IPAddress dnsIP()             { return IPAddress(192, 0, 2, 8); }
  int  scanNetworks(bool async = false) {
    scanned = !connecting;
    if (!scanned) { scansRefused++; return WIFI_SCAN_FAILED; }
    return async ? WIFI_SCAN_RUNNING : aps;
  }
  int  scanComplete()           { return scanned ? aps : WIFI_SCAN_FAILED; }
  void scanDelete()             { scanned = false; }
  String SSID()                 { return st == WL_CONNECTED ? ap : String(); }
  String SSID(int i)            {
    static const char* n[5] = {"harness-net", "guest", "iot-vlan", "neighbour-2G", "printer"};
    return String(n[i % 5]);
  }
  int RSSI()                    { return -58; }
  int RSSI(int i)               { static const int r[5] = {-42, -58, -63, -77, -88}; return r[i % 5]; }
  int encryptionType(int)       { return 3; }
};
extern WiFiShim WiFi;
