// Host stand-in for the esp32 core's Stream and Client (cores/esp32/Stream.h,
// Client.h, 3.3.10): only the virtual interface net/deadline_stream.h uses,
// with the core's signatures, so the PRODUCTION reader compiles unchanged
// (R3-C5). Print is folded in (write, flush). Not used by the logic suite.
#pragma once
#include <stddef.h>
#include <stdint.h>

class Stream {
 public:
  virtual ~Stream() {}
  virtual int available() = 0;
  virtual int read() = 0;
  virtual int peek() = 0;
  virtual size_t write(uint8_t) = 0;
  virtual void flush() {}
  void setTimeout(unsigned long ms) { timeout_ = ms; }
  // The core's default is a timed loop over read(); every reader the firmware
  // hands the parser overrides it, so the default here just reads what is there.
  virtual size_t readBytes(char* buf, size_t len) {
    size_t n = 0;
    while (n < len) { const int c = read(); if (c < 0) break; buf[n++] = (char)c; }
    return n;
  }
  virtual size_t readBytes(uint8_t* buf, size_t len) { return readBytes((char*)buf, len); }
 protected:
  unsigned long timeout_ = 1000;
};

class Client : public Stream {
 public:
  virtual int read(uint8_t* buf, size_t size) = 0;
  using Stream::read;
  virtual uint8_t connected() = 0;
};
