// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// deadline_client.h — a client whose reads fail past an absolute deadline
// (security review of rule 41, M2; the timing is logic/req_deadline).
//
// HTTPClient reads the status line and headers in handleHeaderResponse()
// (HTTPClient.cpp:1181-1294): `while (connected())`, available(), then
// readStringUntil('\n'), which is Stream::timedRead() over read()
// (Stream.cpp:31-40, :239). Nothing there bounds the total: the idle clock
// restarts on every line, and a line grows until it sees '\n'. HTTPClient
// reads through a NetworkClient*, and available(), read(), peek() and
// connected() are virtual all the way down (Client.h), so this subclass sees
// every one of those reads without patching the core:
//
//   past the deadline, or past the byte cap: available() 0, read() -1,
//   peek() -1, connected() 0, and the stream timeout 0 so a readStringUntil
//   already waiting returns at its next poll (timedRead re-reads _timeout
//   on every iteration). The header loop then exits with
//   HTTPC_ERROR_CONNECTION_LOST.
//
// armDeadlineOnConnect() before GET(); disarmDeadline() when GET() returns.
// The deadline starts when connect() succeeds, not at the GET (code
// re-check 1): HTTPClient::connect() calls the virtual
// connect(host, port, timeout) (HTTPClient.cpp:1109, declared virtual in
// ESPLwIPClient, NetworkClient.h:33-34), which is overridden here, so DNS,
// the TCP connect (HTTPClient's 5 s _connectTimeout) and the TLS handshake
// (setHandshakeTimeout) keep their own bounds and the whole budget goes to
// the request and the response. From the disarm the body has its own
// budget (DeadlineStream), which reads through this same object.
// Applied to the cloud request first, and since v7.3.0 RC9 (heap-dip review
// round 1, security M3) to routes, weather, logos, map tiles and the ISS
// too; only the local feeder's LAN fetch goes without. Header-only so
// tests/host can instantiate it over a scripted client.
#pragma once
#include <Arduino.h>
#include <Client.h>
#include "../logic/req_deadline.h"

template <class Base>
class DeadlineClient : public Base {
 public:
  DeadlineClient() { reqDeadlineInit(dl_); }

  void armDeadline(uint32_t limitMs, uint32_t maxBytes) {
    reqDeadlineArm(dl_, millis(), limitMs, maxBytes);
  }
  void armDeadlineOnConnect(uint32_t limitMs, uint32_t maxBytes) {
    reqDeadlinePend(dl_, limitMs, maxBytes);
  }
  void disarmDeadline() { reqDeadlineDisarm(dl_); }
  bool deadlinePassed() const { return dl_.armed && dl_.passed; }

  // The two overloads HTTPClient can reach. NetworkClientSecure's own
  // connect(host, port, timeout) goes on to the 2-argument form, which is
  // not overridden, so a connection arms the deadline once.
  using Base::connect;
  int connect(const char* host, uint16_t port, int32_t timeoutMs) override {
    return onConnect(Base::connect(host, port, timeoutMs));
  }
  int connect(IPAddress ip, uint16_t port, int32_t timeoutMs) override {
    return onConnect(Base::connect(ip, port, timeoutMs));
  }

  int available() override { return expired() ? 0 : Base::available(); }
  // Through read(buf, n), so each byte is counted once (the core's own
  // NetworkClientSecure::read() calls read(&data, 1) the same way).
  int read() override {
    uint8_t c = 0;
    return read(&c, 1) == 1 ? (int)c : -1;
  }
  int read(uint8_t* buf, size_t n) override {
    if (expired()) return -1;
    n = reqDeadlineAllow(dl_, n);
    const int r = Base::read(buf, n);
    if (r > 0) reqDeadlineCount(dl_, (size_t)r);
    return r;
  }
  int peek() override { return expired() ? -1 : Base::peek(); }
  uint8_t connected() override { return expired() ? 0 : Base::connected(); }

 private:
  int onConnect(int r) {
    if (r) reqDeadlineConnected(dl_, millis());
    return r;
  }
  bool expired() {
    if (!reqDeadlineCheck(dl_, millis())) return false;
    Base::setTimeout(0);       // HTTPClient::connect() sets it back: set it every time
    return true;
  }
  ReqDeadline dl_;
};
