// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// web_gate.h — WebServer that only parses requests which have already arrived.
//
// The stock WebServer accepts a client and parses its request synchronously in
// loop(), waiting up to 5 s per idle gap, the gap restarting on every byte, and
// with no cap on the request line, headers or body. One client dripping bytes
// therefore froze LVGL, touch and the feeder for as long as it liked -- and
// authed() could not help, because it runs after the parse (review S4/C14).
//
// GatedWebServer keeps the stock parser and handlers and changes only WHEN a
// request reaches them. Accepted sockets wait in a few slots; each pass PEEKS
// at them without consuming a byte (logic/req_gate.cpp decides) and hands one
// over only when its head -- and for a bounded body, the body -- is already in
// the receive buffer. The parse then never waits. Nothing here blocks: a slow
// or idle client costs one non-blocking recv() per pass until its deadline.
//
// The one body that is not buffered first is the OTA upload (megabytes), and
// it never reaches the stock parser at all (review R3-S1, R3-S7): _parseForm
// waits 5 s per read and, on a body that opens correctly and then says
// anything else, for ever. POST /update is served here instead. Its head is
// decided by the pre-auth hook -- Host, fetch metadata, Origin, password,
// probation -- before a byte of the body is read, and the body is then read
// by logic/multipart under an idle and a total deadline, so even an
// authenticated, malformed upload ends.
//
// The response side is bounded too (review R2-S2). Every byte the stock
// server writes goes through _currentClientWrite, which this class overrides
// with a non-blocking writer under one total budget per response
// (logic/send_budget.cpp, AR_WEB_SEND_BUDGET_MS from the first byte). A
// client that reads slowly or not at all gets a truncated response and a
// closed socket; it can no longer hold loop() for the core's 10 s of retries,
// nor indefinitely by reading a byte at a time.
#pragma once
#include <WebServer.h>
#include "../config.h"
#include "../logic/multipart.h"
#include "../logic/req_gate.h"
#include "../logic/send_budget.h"

class GatedWebServer : public WebServer {
 public:
  // POST /update, served without the stock parser. `serial` is the request's
  // requestSerial() throughout.
  struct UploadHooks {
    // The head, before any body: 0 to proceed or an HTTP status to refuse
    // with. `head` is the peek the spans in `r` index; `ip` is clientKey().
    int (*auth)(uint32_t ip, const char* head, const ReqGateResult& r);
    bool (*partStart)(uint32_t serial, bool isFile);     // false: refuse the upload
    void (*data)(uint32_t serial, const uint8_t* p, size_t n);
    void (*partEnd)(uint32_t serial);
    // The body is over (or was cut off): the status and text to answer with.
    // `detail` names the drive result or the parse error. *reboot: restart
    // once the answer has gone out.
    int (*finish)(uint32_t serial, MpDriveResult r, const char* detail, String* body,
                  bool* reboot);
    void (*reboot)();
  };

  explicit GatedWebServer(int port) : WebServer(port) {}
  void handleClient() override;
  void setUploadHooks(const UploadHooks& h) { _upload = h; }
  // Increments once per request handed to the parser; never 0. Identifies
  // "this request" exactly, where IP and port could in principle repeat.
  uint32_t requestSerial() const { return _reqSerial; }
  // The failed-login throttle's key for a client: its IPv4 address, or a
  // non-zero hash of its IPv6 one ((uint32_t)IPAddress is 0 for IPv6).
  static uint32_t clientKey(const IPAddress& a);
  // Restarts the current response's budget at `ms` from now. For a handler
  // that writes more than one budget's worth on purpose (/screen.bmp).
  void setResponseBudget(uint32_t ms);
  // Writes on the current response under its budget. A short count means the
  // budget is spent or the socket failed, and the socket is already closed.
  size_t writeBudgeted(const uint8_t* p, size_t n);

 protected:
  size_t _currentClientWrite(const char* b, size_t l) override;
  size_t _currentClientWrite_P(PGM_P b, size_t l) override;

 private:
  struct Slot {
    NetworkClient c;
    uint32_t      t0;
    bool          used;
  };
  static const int kSlots = 4;

  struct UploadMem {
    MpScan  scan;
    uint8_t buf[AR_WEB_UPLOAD_CHUNK];
  };

  bool acceptInto();
  bool inspect(Slot& s);        // true: handed to the stock parser
  void serveUpload(Slot& s, const ReqGateResult& r);
  void refuse(Slot& s, int status);
  void drop(Slot& s);

  Slot         _slots[kSlots] = {};
  char*        _peek = nullptr;
  UploadMem*   _up = nullptr;     // PSRAM, on the first upload
  UploadHooks  _upload = {};
  uint32_t     _reqSerial = 0;
  SendBudget   _send = {};
  uint32_t     _sendSerial = 0;   // the request _send belongs to
};
