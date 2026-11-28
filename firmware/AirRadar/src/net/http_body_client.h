// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// http_body_client.h — a Client that yields only an HTTP/1.1 body's DATA
// (rule 41; the framing rules are logic/http_body).
//
// HTTPClient::getStream() is the raw socket (HTTPClient.cpp:836): after GET()
// it is positioned at the first body byte, and nothing de-chunks it. Put this
// between that socket and DeadlineStream:
//
//   socket -> HttpBodyClient -> DeadlineStream -> StreamByteReader -> parser
//
// so the overall deadline, the idle deadline and the byte cap all apply to
// DECODED bytes, and the waiting -- for data and for framing alike -- happens
// in DeadlineStream's budgeted loop. Nothing here blocks: available() reads
// only framing bytes the socket already holds, and a chunk-size line or a
// trailer section can make it read at most AR_HTTP_CHUNK_LINE_MAX or
// AR_HTTP_TRAILER_MAX bytes before it fails. At the end of the body, and on
// any framing fault, it reports end of input (available() 0, connected()
// false): the parser then sees a complete document or an IncompleteInput,
// never a framing byte as data. failed() says whether the body ended badly.
//
// Header-only and Arduino-typed (Client), so it lives in net/ beside
// deadline_stream.h; tests/host/test_http_body_client.cpp runs it on the host.
#pragma once
#include <Client.h>
#include "../logic/http_body.h"

class HttpBodyClient : public Client {
 public:
  // limit: the most data bytes the chunk sizes may declare (the body cap).
  HttpBodyClient(Client& raw, const HttpFramingPlan& plan, uint32_t limit)
      : raw_(raw), mode_(plan.mode), left_(plan.length) {
    chunkInit(dec_, limit);
  }

  int available() override { return (int)pump(); }
  int read() override {
    if (pump() == 0) return -1;
    const int c = raw_.read();
    if (c >= 0) took(1);
    return c;
  }
  int read(uint8_t* buf, size_t size) override {
    const size_t n = pump();
    if (n == 0 || size == 0) return 0;
    const int r = raw_.read(buf, size < n ? size : n);
    if (r > 0) took((size_t)r);
    return r;
  }
  int peek() override { return pump() ? raw_.peek() : -1; }
  // False at the end of the body (even if the socket stays open), after a
  // fault, or once the socket is closed with nothing left in it.
  uint8_t connected() override { return (ended() || rawClosed()) ? 0 : 1; }
  operator bool() override { return connected() != 0; }
  void stop() override { raw_.stop(); }
  void flush() override {}
  size_t write(uint8_t) override { return 0; }
  size_t write(const uint8_t*, size_t) override { return 0; }
  int connect(IPAddress, uint16_t) override { return 0; }
  int connect(const char*, uint16_t) override { return 0; }

  // The body ended badly: a framing fault, or the socket closed before the
  // Content-Length or the last chunk. False while it is still going.
  bool failed() const { return short_ || (mode_ == HF_CHUNKED && chunkFailed(dec_)); }
  const char* why() const {
    if (mode_ == HF_REFUSE) return "refused";
    if (short_) return "short";
    return chunkErrName(chunkError(dec_));
  }

 private:
  bool ended() const {
    switch (mode_) {
      case HF_LENGTH:  return left_ == 0 || short_;
      case HF_CHUNKED: return chunkDone(dec_) || chunkFailed(dec_);
      case HF_CLOSE:   return false;
      default:         return true;          // HF_REFUSE: there is no body to read
    }
  }

  // Closed, and nothing buffered. connected() first: a socket can take in
  // its last bytes and report the close in the same call (the core's TLS
  // client does on close-notify), so "not connected" alone does not mean
  // there is nothing left to read -- HTTPClient::connected() asks both too.
  bool rawClosed() { return !raw_.connected() && raw_.available() <= 0; }

  // Data bytes readable now without waiting. Consumes framing bytes the
  // socket already holds; notes a socket that closed mid-body.
  size_t pump() {
    if (ended()) return 0;
    if (mode_ == HF_CHUNKED) {
      while (chunkDataLeft(dec_) == 0) {
        if (raw_.available() <= 0) {
          if (rawClosed()) chunkFeed(dec_, -1);   // closed inside the framing
          return 0;
        }
        const int c = raw_.read();
        if (c < 0) return 0;
        if (chunkFeed(dec_, c) != CHK_FRAMING) return 0;   // the end, or a fault
      }
    }
    const int a = raw_.available();
    if (a <= 0) {
      if (rawClosed()) {
        if (mode_ == HF_LENGTH) short_ = true;
        if (mode_ == HF_CHUNKED) chunkFeed(dec_, -1);   // closed inside a chunk
      }
      return 0;
    }
    size_t n = (size_t)a;
    if (mode_ == HF_LENGTH && n > left_) n = left_;
    if (mode_ == HF_CHUNKED && n > chunkDataLeft(dec_)) n = chunkDataLeft(dec_);
    return n;
  }

  void took(size_t n) {
    if (mode_ == HF_LENGTH) left_ -= (uint32_t)(n < left_ ? n : left_);
    else if (mode_ == HF_CHUNKED) chunkTake(dec_, (uint32_t)n);
  }

  Client&      raw_;
  HttpFraming  mode_;
  uint32_t     left_;           // HF_LENGTH: body bytes still to come
  bool         short_ = false;  // HF_LENGTH: the socket closed before them
  ChunkDecoder dec_;
};
