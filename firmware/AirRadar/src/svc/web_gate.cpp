// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// web_gate.cpp — see web_gate.h. Loop context only, like the WebServer it wraps.
#include "web_gate.h"
#include <lwip/sockets.h>
#include <esp_heap_caps.h>
#include "../config.h"
#include "../logic/auth_throttle.h"

static const ReqGateLimits kLimits = {
    AR_WEB_LINE_MAX, AR_WEB_HEAD_MAX, AR_WEB_HEADERS_MAX, AR_WEB_BODY_MAX,
    AR_WEB_UPLOAD_MAX, AR_WEB_REQ_DEADLINE_MS, "/update"};

static const char* reasonOf(int status) {
  switch (status) {
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 408: return "Request Timeout";
    case 409: return "Conflict";
    case 411: return "Length Required";
    case 413: return "Content Too Large";
    case 414: return "URI Too Long";
    case 415: return "Unsupported Media Type";
    case 429: return "Too Many Requests";
    case 431: return "Request Header Fields Too Large";
    case 500: return "Internal Server Error";
    case 501: return "Not Implemented";
    default:  return "Error";
  }
}

void GatedWebServer::handleClient() {
  // While the stock server is busy with a request (or lingering on one it
  // answered), it owns the pass; the slots wait their turn.
  if (_currentStatus != HC_NONE) {
    WebServer::handleClient();
    return;
  }
  const bool accepted = acceptInto();
  for (int i = 0; i < kSlots; i++) {
    if (_slots[i].used && inspect(_slots[i])) {
      WebServer::handleClient();               // parses from the buffer, never waits
      return;
    }
  }
  if (!accepted && _nullDelay) delay(1);       // the stock server's idle pacing
}

// One new connection per pass, into a free slot. A full house leaves the rest
// in the listen backlog until a slot's deadline frees it.
bool GatedWebServer::acceptInto() {
  for (int i = 0; i < kSlots; i++) {
    if (_slots[i].used) continue;
    NetworkClient c = _server.accept();
    if (!c) return false;
    _slots[i].c = c;
    _slots[i].t0 = millis();
    _slots[i].used = true;
    return true;
  }
  return false;
}

bool GatedWebServer::inspect(Slot& s) {
  if (!_peek) {
    // PSRAM: one lookup per pass over a buffer this size is noise against the
    // panel DMA, and internal SRAM is what mbedTLS needs (rule 9, rule 11).
    _peek = (char*)heap_caps_malloc(AR_WEB_HEAD_MAX, MALLOC_CAP_SPIRAM);
    if (!_peek) { drop(s); return false; }
  }
  const int fd = s.c.fd();
  if (fd < 0) { drop(s); return false; }
  // Count, then peek. The fix for the v7.3.0 414 is in reqGateInspect (an
  // empty peek is never judged truncated); this order is defence in depth.
  // lwIP's tcpip thread fills the socket on core 0 while loop() runs here on
  // core 1, so a segment can land between the two calls. Counted after the
  // peek, that segment looks like bytes queued behind the peeked one; counted
  // before, a late arrival can only make n exceed the count, so avail > n
  // keeps meaning a head genuinely split across segments. (That a counted
  // byte is always peekable -- lwIP queues a segment, then counts it -- is
  // read from lwIP's source, not verified against the liblwip.a the core
  // ships; nothing here depends on it.)
  int counted = 0;
  const bool countOk = lwip_ioctl(fd, FIONREAD, &counted) == 0;
  int n = lwip_recv(fd, _peek, AR_WEB_HEAD_MAX, MSG_PEEK | MSG_DONTWAIT);
  if (n == 0) { drop(s); return false; }      // closed before sending a request
  if (n < 0) {
    if (errno != EAGAIN && errno != EWOULDBLOCK) { drop(s); return false; }
    n = 0;
  }
  // avail is the count, only ever raised to n. A failed FIONREAD leaves
  // avail == n, so that pass cannot detect a split head; the next one counts
  // again (and the deadline bounds it either way).
  const size_t avail = reqGateAvail(countOk, counted, (size_t)n);
  ReqGateResult r = reqGateInspect(_peek, (size_t)n, avail,
                                   millis() - s.t0, kLimits);
  if (r.verdict == RG_WAIT) return false;
  if (r.verdict == RG_PASS && r.upload) {
    const int st = _upload.auth ? _upload.auth(clientKey(s.c.remoteIP()), _peek, r) : 404;
    if (st) { refuse(s, st); return false; }
    serveUpload(s, r);                         // never reaches the stock parser (R3-S7)
    return false;
  }
  if (r.verdict == RG_REJECT) { refuse(s, r.status); return false; }

  if (++_reqSerial == 0) _reqSerial = 1;
  _currentClient = s.c;
  s.c = NetworkClient();
  s.used = false;
  _currentStatus = HC_WAIT_READ;
  _statusChange = millis();
  return true;
}

// A short, complete response straight onto the socket. Nothing has been sent
// on it yet, so this fits the empty send buffer and does not wait on the
// client. `body` is capped to keep it that way.
static void writeShort(NetworkClient& c, int status, const char* body) {
  char msg[640];
  snprintf(msg, sizeof(msg),
           "HTTP/1.1 %d %s\r\nContent-Type: text/plain\r\nConnection: close\r\n"
           "X-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\n"
           "Referrer-Policy: no-referrer\r\n%sContent-Length: %u\r\n\r\n%.320s\n",
           status, reasonOf(status),
           status == 401 ? "WWW-Authenticate: Basic realm=\"Login Required\"\r\n" : "",
           (unsigned)(strnlen(body, 320) + 1), body);
  c.write((const uint8_t*)msg, strlen(msg));
}

void GatedWebServer::refuse(Slot& s, int status) {
  // 409 is the one refusal a person acts on, so it says what to do (R3-S2).
  writeShort(s.c, status, status == 409
      ? "Conflict: the newly installed firmware is not confirmed yet. Retry in a minute."
      : reasonOf(status));
  Serial.printf("[web] gate refused %d after %lu ms\n", status,
                (unsigned long)(millis() - s.t0));
  drop(s);
}

// --- POST /update (review R3-S7) ----------------------------------------------

struct UpCtx {
  const GatedWebServer::UploadHooks* h;
  uint32_t serial;
};
static bool upStart(void* c, bool isFile) {
  const UpCtx* u = static_cast<const UpCtx*>(c);
  return u->h->partStart(u->serial, isFile);
}
static bool upData(void* c, const uint8_t* p, size_t n) {
  const UpCtx* u = static_cast<const UpCtx*>(c);
  u->h->data(u->serial, p, n);                 // failures latch; finish reports them
  return true;
}
static void upEnd(void* c) {
  const UpCtx* u = static_cast<const UpCtx*>(c);
  u->h->partEnd(u->serial);
}

static int sockRecv(void* ctx, uint8_t* p, size_t cap) {
  const int fd = *static_cast<const int*>(ctx);
  const ssize_t r = lwip_recv(fd, p, cap, MSG_DONTWAIT);
  if (r > 0) return (int)r;
  if (r == 0) return -1;                       // orderly close
  return (errno == EAGAIN || errno == EWOULDBLOCK) ? 0 : -1;
}

static void sockWaitRead(void* ctx, uint32_t ms) {
  const int fd = *static_cast<const int*>(ctx);
  fd_set set;
  FD_ZERO(&set);
  FD_SET(fd, &set);
  struct timeval tv = {(time_t)(ms / 1000), (suseconds_t)((ms % 1000) * 1000)};
  lwip_select(fd + 1, &set, nullptr, nullptr, &tv);
}

static uint32_t upNow(void*) { return millis(); }

// The head is authorised. Consume it (it is already queued: the peek saw it
// whole), then read the body under deadlines. This holds loop() for the
// upload, as the stock parser did, but now for at most AR_WEB_UPLOAD_TOTAL_MS.
void GatedWebServer::serveUpload(Slot& s, const ReqGateResult& r) {
  if (!_up) _up = (UploadMem*)heap_caps_malloc(sizeof(UploadMem), MALLOC_CAP_SPIRAM);
  if (!_up || !_upload.partStart || !_upload.data || !_upload.partEnd || !_upload.finish) {
    refuse(s, 500);
    return;
  }
  // mpInit copies the boundary out of _peek before the recv below reuses it.
  int fd = s.c.fd();
  if (fd < 0 || !mpInit(&_up->scan, _peek + r.boundary.off, r.boundary.len) ||
      lwip_recv(fd, _peek, r.headLen, MSG_DONTWAIT) != (ssize_t)r.headLen) {
    refuse(s, 400);
    return;
  }
  if (++_reqSerial == 0) _reqSerial = 1;
  const uint32_t t0 = millis();
  UpCtx ctx = {&_upload, _reqSerial};
  const MpSink sink = {&ctx, upStart, upData, upEnd};
  const MpRecvOps io = {&fd, sockRecv, sockWaitRead, upNow};
  const MpDriveLimits lim = {AR_WEB_UPLOAD_TOTAL_MS, AR_WEB_UPLOAD_IDLE_MS,
                             AR_WEB_UPLOAD_SLICE_MS};
  const MpDriveResult res =
      mpDrive(&_up->scan, sink, io, r.contentLength, lim, _up->buf, sizeof(_up->buf));
  const char* detail = res == MPD_MALFORMED && _up->scan.err ? _up->scan.err
                                                             : mpDriveResultName(res);
  Serial.printf("[web] upload %s after %lu ms (%s)\n", mpDriveResultName(res),
                (unsigned long)(millis() - t0), detail);
  String body;
  bool reboot = false;
  const int status = _upload.finish(_reqSerial, res, detail, &body, &reboot);
  if (res != MPD_CLOSED) writeShort(s.c, status, body.c_str());
  drop(s);
  if (reboot && _upload.reboot) _upload.reboot();
}

uint32_t GatedWebServer::clientKey(const IPAddress& a) {
  uint8_t b[16];
  const size_t n = a.type() == IPv6 ? 16 : 4;
  for (size_t i = 0; i < n; i++) b[i] = a[(int)i];
  return authAddrKey(b, n);
}

// --- response side (review R2-S2) -------------------------------------------

static int sockSend(void* ctx, const uint8_t* p, size_t n) {
  const int fd = *static_cast<const int*>(ctx);
  const ssize_t r = lwip_send(fd, p, n, MSG_DONTWAIT);
  if (r >= 0) return (int)r;
  return (errno == EAGAIN || errno == EWOULDBLOCK) ? 0 : -1;
}

static void sockWait(void* ctx, uint32_t ms) {
  const int fd = *static_cast<const int*>(ctx);
  fd_set set;
  FD_ZERO(&set);
  FD_SET(fd, &set);
  struct timeval tv = {(time_t)(ms / 1000), (suseconds_t)((ms % 1000) * 1000)};
  lwip_select(fd + 1, nullptr, &set, nullptr, &tv);
}

static uint32_t sockNow(void*) { return millis(); }

void GatedWebServer::setResponseBudget(uint32_t ms) {
  _sendSerial = _reqSerial;
  sendBudgetStart(_send, millis(), ms, AR_WEB_SEND_SLICE_MS);
}

size_t GatedWebServer::writeBudgeted(const uint8_t* p, size_t n) {
  if (_sendSerial != _reqSerial) setResponseBudget(AR_WEB_SEND_BUDGET_MS);
  if (_send.spent) return 0;
  int fd = _currentClient.fd();
  if (fd < 0) return 0;
  const SendOps ops = {&fd, sockSend, sockWait, sockNow};
  const size_t done = sendBudgetWrite(_send, ops, p, n);
  if (_send.spent) {
    Serial.printf("[web] response %s after %u bytes - closing\n",
                  _send.failed ? "failed" : "budget spent", (unsigned)_send.sent);
    _currentClient.stop();
  }
  return done;
}

size_t GatedWebServer::_currentClientWrite(const char* b, size_t l) {
  return writeBudgeted(reinterpret_cast<const uint8_t*>(b), l);
}

// PGM_P is an ordinary pointer on the ESP32: flash is memory-mapped.
size_t GatedWebServer::_currentClientWrite_P(PGM_P b, size_t l) {
  return writeBudgeted(reinterpret_cast<const uint8_t*>(b), l);
}

void GatedWebServer::drop(Slot& s) {
  s.c.stop();
  s.c = NetworkClient();
  s.used = false;
}
