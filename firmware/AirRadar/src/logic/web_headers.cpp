// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// web_headers.cpp — see web_headers.h.
#include "web_headers.h"
#include <stdio.h>
#include <string.h>

const WebHeader kWebSecurityHeaders[] = {
    {"X-Frame-Options", "DENY"},                // no framing: no clickjacking of /update
    {"X-Content-Type-Options", "nosniff"},      // a text/plain reply is never run as script
    {"Referrer-Policy", "no-referrer"},         // the device's address stays on the LAN
};
const size_t kWebSecurityHeaderCount = sizeof(kWebSecurityHeaders) / sizeof(kWebSecurityHeaders[0]);

bool webNonceHex(const uint8_t* rnd, size_t n, char* out, size_t cap) {
  static const char kHex[] = "0123456789abcdef";
  if (!out || cap < 2 * n + 1) return false;
  for (size_t i = 0; i < n; i++) {
    out[2 * i] = kHex[rnd[i] >> 4];
    out[2 * i + 1] = kHex[rnd[i] & 15];
  }
  out[2 * n] = 0;
  return true;
}

static bool nonceOk(const char* s) {
  if (!s || strlen(s) != WEB_NONCE_LEN) return false;
  for (const char* p = s; *p; p++)
    if (!((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'f'))) return false;
  return true;
}

bool webConsoleCsp(const char* nonce, char* out, size_t cap) {
  if (!out || !cap) return false;
  out[0] = 0;
  if (!nonceOk(nonce)) return false;
  // img-src data: is the inline favicon; 'self' is /screen.bmp. Navigation
  // (the footer links) is not governed by CSP; form posts are, to here only.
  const int n = snprintf(out, cap,
                         "default-src 'none'; script-src 'nonce-%s'; style-src 'nonce-%s'; "
                         "img-src 'self' data:; connect-src 'self'; form-action 'self'; "
                         "frame-ancestors 'none'; base-uri 'none'",
                         nonce, nonce);
  if (n < 0 || (size_t)n >= cap) { out[0] = 0; return false; }
  return true;
}
