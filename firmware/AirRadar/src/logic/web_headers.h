// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// web_headers.h — the security headers every web response carries, and the
// console's Content-Security-Policy (review S13).
//
// The console is the one page that runs script with the owner's credentials,
// one fetch away from /update. A2 escaped every value it renders; the CSP is
// the second wall: script and style run only if they carry this response's
// nonce, so markup that slips past escaping still cannot execute. That
// requires the page to have NO inline handlers or style attributes of its
// own -- tests/web/console_csp.test.cjs loads the shipped page under this
// exact policy and fails on any violation.
//
// Plain C++17, no Arduino types.
#pragma once
#include <stddef.h>
#include <stdint.h>

#define WEB_NONCE_BYTES 16                      // 128 bits from the hardware RNG
#define WEB_NONCE_LEN   (2 * WEB_NONCE_BYTES)   // as lowercase hex

struct WebHeader { const char* name; const char* value; };
extern const WebHeader kWebSecurityHeaders[];
extern const size_t kWebSecurityHeaderCount;

// Lowercase hex of rnd into out (cap >= 2n+1). False if it does not fit.
bool webNonceHex(const uint8_t* rnd, size_t n, char* out, size_t cap);
// The console's CSP for this nonce. False if nonce is not exactly
// WEB_NONCE_LEN lowercase hex characters (it lands in a header) or cap is
// too small.
bool webConsoleCsp(const char* nonce, char* out, size_t cap);
