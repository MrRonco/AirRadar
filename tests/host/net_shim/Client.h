// Host stand-in for the esp32 core's Stream and Client (cores/esp32/Stream.h,
// Client.h, 3.3.10): only the virtual interface net/deadline_stream.h uses,
// with the core's signatures, so the PRODUCTION reader compiles unchanged
// (R3-C5). Print is folded in (write, flush). Not used by the logic suite.
//
// getTimeout() is the core's (Stream.h:68): a test can then run the core's
// timedRead()/readStringUntil() loop over a client, as HTTPClient does.
//
// Client also carries the core's connect/stop/bool members so a Client that
// wraps another (net/http_body_client.h) can override them as on the device.
// The core declares them pure; here they have inert defaults, so a test's
// scripted client need not stub what the readers never call.
#pragma once
#include <stddef.h>
#include <stdint.h>

// Only named, never used, by the readers: the core's is cores/esp32/IPAddress.h.
class IPAddress {};

class Stream {
 public:
  virtual ~Stream() {}
  virtual int available() = 0;
  virtual int read() = 0;
  virtual int peek() = 0;
  virtual size_t write(uint8_t) = 0;
  virtual void flush() {}
  void setTimeout(unsigned long ms) { timeout_ = ms; }
  unsigned long getTimeout() { return timeout_; }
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
  virtual int connect(IPAddress, uint16_t) { return 0; }
  virtual int connect(const char*, uint16_t) { return 0; }
  using Stream::write;
  virtual size_t write(const uint8_t*, size_t) { return 0; }
  virtual int read(uint8_t* buf, size_t size) = 0;
  using Stream::read;
  virtual void stop() {}
  virtual uint8_t connected() = 0;
  virtual operator bool() { return connected() != 0; }
};

// The core's ESPLwIPClient (libraries/Network/src/NetworkClient.h:28-34,
// 3.3.10), between Client and NetworkClient: the timed connect overloads
// that HTTPClient::connect() calls (HTTPClient.cpp:1109). Pure in the core;
// inert here. net/deadline_client.h overrides them.
class ESPLwIPClient : public Client {
 public:
  using Client::connect;
  virtual int connect(IPAddress, uint16_t, int32_t) { return 0; }
  virtual int connect(const char*, uint16_t, int32_t) { return 0; }
};
