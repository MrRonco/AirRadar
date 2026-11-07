// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// deadline_stream.h — a Stream over a Client body that ends at a deadline
// (security review C8; the budget arithmetic is logic/fetch_budget).
//
// Hand this to deserializeJson() (or a reader) instead of http.getStream().
// read() waits for a byte, but only until the budget says stop -- total time,
// idle time or bytes -- and then reports end of input, so the parser returns
// IncompleteInput and the caller's normal failure path runs: flags cleared,
// TLS slot released. Its own Stream timeout is 0 because the budget is the
// timeout; leaving Stream's default 1 s in place would stack a second wait on
// every byte.
#pragma once
#include <Arduino.h>
#include <Client.h>
#include "../logic/fetch_budget.h"

class DeadlineStream : public Stream {
 public:
  DeadlineStream(Client& in, uint32_t totalMs, uint32_t idleMs, size_t maxBytes)
      : in_(in) {
    budgetStart(b_, millis(), totalMs, idleMs, maxBytes);
    setTimeout(0);
  }
  int available() override { return stop_ == BUDGET_OK ? in_.available() : 0; }
  int read() override {
    if (!waitForByte()) return -1;
    const int c = in_.read();
    if (c >= 0) budgetGot(b_, millis(), 1);
    return c;
  }
  int peek() override { return waitForByte() ? in_.peek() : -1; }
  using Stream::readBytes;                  // keep the uint8_t* overload visible
  size_t readBytes(char* buf, size_t len) override {
    size_t got = 0;
    while (got < len && waitForByte()) {
      int n = in_.available();
      if ((size_t)n > len - got) n = (int)(len - got);
      const int r = in_.read((uint8_t*)buf + got, (size_t)n);
      if (r <= 0) break;
      got += (size_t)r;
      budgetGot(b_, millis(), (size_t)r);
    }
    return got;
  }
  size_t write(uint8_t) override { return 0; }
  void flush() override {}
  // Why the body ended early: BUDGET_OK if it did not (EOF or still going).
  BudgetStop stopReason() const { return stop_; }
  size_t consumed() const { return b_.got; }

 private:
  // True once a byte is available; false at EOF or when the budget is spent.
  bool waitForByte() {
    for (;;) {
      if (stop_ != BUDGET_OK) return false;
      stop_ = budgetCheck(b_, millis());
      if (stop_ != BUDGET_OK) return false;
      if (in_.available() > 0) return true;
      if (!in_.connected()) return false;   // closed with nothing buffered: EOF
      delay(2);
    }
  }
  Client&     in_;
  FetchBudget b_;
  BudgetStop  stop_ = BUDGET_OK;
};

// ArduinoJson custom reader over a Stream (moved from feeder.cpp so the host
// suite runs it over a DeadlineStream, R3-C5): one byte, waiting up to the
// stream's timeout (Stream::read() alone returns -1 the moment the socket
// buffer is empty). Counts what it consumed so a reused socket can be drained
// to the exact end of the body.
class StreamByteReader {
 public:
  explicit StreamByteReader(Stream& s) : s_(s) {}
  int read() {
    char c;
    if (s_.readBytes(&c, 1) != 1) return -1;
    n_++;
    return (unsigned char)c;
  }
  size_t readBytes(char* buf, size_t len) {
    const size_t got = s_.readBytes(buf, len);
    n_ += got;
    return got;
  }
  size_t consumed() const { return n_; }
 private:
  Stream& s_;
  size_t  n_ = 0;
};
