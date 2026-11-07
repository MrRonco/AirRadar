// Host tests for logic/web_headers: security headers and the console CSP
// (review S13). The exact policy string is pinned here AND in
// tests/web/console_csp.test.cjs, which loads the real page under it.
#include "minitest.h"
#include "logic/web_headers.h"
#include <string>

static const char* header(const char* name) {
  for (size_t i = 0; i < kWebSecurityHeaderCount; i++)
    if (!strcmp(kWebSecurityHeaders[i].name, name)) return kWebSecurityHeaders[i].value;
  return nullptr;
}

TEST(every_response_header_set) {
  CHECK(header("X-Frame-Options") && !strcmp(header("X-Frame-Options"), "DENY"));
  CHECK(header("X-Content-Type-Options") &&
        !strcmp(header("X-Content-Type-Options"), "nosniff"));
  CHECK(header("Referrer-Policy") && !strcmp(header("Referrer-Policy"), "no-referrer"));
}

TEST(nonce_hex) {
  const uint8_t r[WEB_NONCE_BYTES] = {0x00, 0x01, 0xab, 0xff, 0x10, 0x20, 0x30, 0x40,
                                      0x50, 0x60, 0x70, 0x80, 0x90, 0xa0, 0xb0, 0xc0};
  char out[WEB_NONCE_LEN + 1];
  CHECK(webNonceHex(r, sizeof(r), out, sizeof(out)));
  CHECK_EQ(std::string(out), std::string("0001abff102030405060708090a0b0c0"));
  char small[WEB_NONCE_LEN];
  CHECK(!webNonceHex(r, sizeof(r), small, sizeof(small)));
}

TEST(console_csp_exact) {
  const char* nonce = "0001abff102030405060708090a0b0c0";
  char csp[400];
  CHECK(webConsoleCsp(nonce, csp, sizeof(csp)));
  CHECK_EQ(std::string(csp),
           std::string("default-src 'none'; script-src 'nonce-0001abff102030405060708090a0b0c0'; "
                       "style-src 'nonce-0001abff102030405060708090a0b0c0'; "
                       "img-src 'self' data:; connect-src 'self'; form-action 'self'; "
                       "frame-ancestors 'none'; base-uri 'none'"));
  CHECK(!strstr(csp, "unsafe"));
}

TEST(console_csp_refuses_bad_nonce_and_small_buffer) {
  char csp[400];
  CHECK(!webConsoleCsp(nullptr, csp, sizeof(csp)));
  CHECK(!webConsoleCsp("", csp, sizeof(csp)));
  CHECK(!webConsoleCsp("0001abff102030405060708090a0b0c", csp, sizeof(csp)));   // 31
  CHECK(!webConsoleCsp("0001abff102030405060708090a0b0c0\r\nX: y", csp, sizeof(csp)));
  CHECK(!webConsoleCsp("0001ABFF102030405060708090A0B0C0", csp, sizeof(csp)));  // upper
  CHECK(!webConsoleCsp("0001abff1020304050607080'0a0b0c0", csp, sizeof(csp)));
  CHECK_EQ(csp[0], '\0');
  CHECK(!webConsoleCsp("0001abff102030405060708090a0b0c0", csp, 40));
  CHECK_EQ(csp[0], '\0');
  CHECK(!webConsoleCsp("0001abff102030405060708090a0b0c0", csp, 0));
}
