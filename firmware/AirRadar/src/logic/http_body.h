// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// http_body.h — how an HTTP/1.1 response body is delimited, and a chunked
// transfer-coding decoder (RFC 9112 §6.3, §7.1).
//
// The cloud fallback asked adsb.lol in HTTP/1.0 so that a body could never be
// chunked, and adsb.lol answers HTTP/1.0 with 426 Upgrade Required: the
// fallback never worked (HIL 15/22). In HTTP/1.1 the body may be chunked,
// and the core's HTTPClient::getStream() hands back the RAW socket -- only
// writeToStream()/getString() de-chunk (HTTPClient.cpp:885) -- so the parser
// would read chunk-size lines as JSON. net/http_body_client.h puts this
// decoder between the socket and DeadlineStream, so the deadlines and the
// body byte cap count DECODED bytes and framing is never handed on as data.
//
// Strict on purpose: the far end is untrusted and a decoder that guesses is
// a smuggling primitive. CRLF exactly (no bare LF), at least one hex digit,
// a size line (extensions included) and the trailer section each bounded,
// and the declared sizes may not add up past the caller's limit, so no
// chunk-size value can overflow, over-read or make the reader wait for a
// body it would refuse anyway. Anything else stops the body with a reason.
#pragma once
#include <stddef.h>
#include <stdint.h>

// ---------- framing: which delimiting a 200's headers ask for ----------
enum HttpFraming : uint8_t {
  HF_LENGTH,    // exactly Content-Length bytes
  HF_CLOSE,     // no length, not chunked: the body ends when the server closes
  HF_CHUNKED,   // Transfer-Encoding: chunked, decoded by ChunkDecoder
  HF_REFUSE,    // not something we read: fail the fetch, read nothing
};
enum HttpFramingWhy : uint8_t {
  HFW_OK,
  HFW_TRANSFER_CODING,    // a transfer coding other than chunked (gzip, a list)
  HFW_CONTENT_CODING,     // a content coding other than identity (gzip, br)
  HFW_BAD_LENGTH,         // a Content-Length that is not 1-10 decimal digits
  HFW_TOO_BIG,            // a Content-Length above the caller's limit
  HFW_LENGTH_AND_CHUNKED, // both: RFC 9112 §6.3 says treat it as an error
  HFW_EMBEDDED_NUL,       // a value with a NUL inside: its C string is only a prefix
};
struct HttpFramingPlan {
  HttpFraming    mode;
  HttpFramingWhy why;       // HFW_OK unless mode == HF_REFUSE
  uint32_t       length;    // HF_LENGTH only
};

// te, ce, clen: the Transfer-Encoding, Content-Encoding and Content-Length
// values as HTTPClient collected them ("" or null when absent). Leading and
// trailing SP/HT are ignored; tokens compare without regard to case.
// "identity" as a transfer coding is read as absent, as HTTPClient does.
HttpFramingPlan httpFramingPlan(const char* te, const char* ce, const char* clen,
                                uint32_t maxBody);
// The same, from the values with their lengths as HTTPClient's Strings
// hold them. A String keeps an embedded NUL; its c_str() then stops there,
// so "42\0x" would read as a length of 42 and "identity\0gzip" as no
// coding at all. Any such value is refused (HFW_EMBEDDED_NUL) before it is
// read as a C string. A null value with length 0 is absent.
HttpFramingPlan httpFramingPlanN(const char* te, size_t teLen, const char* ce, size_t ceLen,
                                 const char* clen, size_t clenLen, uint32_t maxBody);
const char* httpFramingWhyName(HttpFramingWhy w);

// ---------- chunked decoder ----------
enum ChunkErr : uint8_t {
  CHE_OK,
  CHE_BAD_SIZE,         // no hex digit, or a byte that is not one, on a size line
  CHE_TOO_BIG,          // the declared sizes add up past the limit
  CHE_LINE_TOO_LONG,    // a size line over AR_HTTP_CHUNK_LINE_MAX bytes
  CHE_BAD_EXT,          // a control byte in an extension, or whitespace not before ';'
  CHE_NO_CRLF,          // CR not followed by LF, or chunk data not followed by CRLF
  CHE_TRAILER_TOO_BIG,  // the trailer section over AR_HTTP_TRAILER_MAX bytes
  CHE_BAD_TRAILER,      // a control byte in a trailer field line
  CHE_TRUNCATED,        // the input ended before the last chunk's final CRLF
};
enum ChunkStep : uint8_t {
  CHK_FRAMING,   // the byte was framing, consumed: feed the next one
  CHK_DATA,      // the byte is body data (only when chunkDataLeft() was > 0)
  CHK_END,       // the body is complete (this byte was the final LF)
  CHK_FAIL,      // the body is unusable; chunkError() says why
};
struct ChunkDecoder {
  uint32_t limit;       // most data bytes the chunk sizes may declare in all
  uint32_t total;       // declared so far, completed chunks and the current one
  uint32_t size;        // the size being read, then the data bytes left
  uint16_t lineLen;     // bytes on the current size line
  uint16_t trailerLen;  // bytes of trailer section so far
  uint8_t  digits;      // hex digits on the current size line
  uint8_t  state;       // private
  uint8_t  err;         // ChunkErr
};

void chunkInit(ChunkDecoder& d, uint32_t limit);
// One input byte, or c < 0 when the input has ended. Safe in every state: a
// byte fed while chunkDataLeft() > 0 is taken as data (CHK_DATA); after the
// end or a failure the answer stays CHK_END / CHK_FAIL and nothing changes.
ChunkStep chunkFeed(ChunkDecoder& d, int c);
// Data bytes that may be passed through as they are before the next framing
// byte; 0 outside chunk data. Lets a reader copy a chunk in bulk.
uint32_t chunkDataLeft(const ChunkDecoder& d);
// n of those bytes were passed through (n is clamped to chunkDataLeft()).
void chunkTake(ChunkDecoder& d, uint32_t n);
bool chunkDone(const ChunkDecoder& d);
bool chunkFailed(const ChunkDecoder& d);
ChunkErr chunkError(const ChunkDecoder& d);
const char* chunkErrName(ChunkErr e);

// Buffer to buffer, for tests and the fuzzer: decode in[0, n) into out (at
// most cap bytes). Stops at the end, a failure, a full out, or the end of in
// (which is NOT the end of the body: call chunkFeed(d, -1) for that).
// Returns bytes written; *used (if given) is the input consumed.
size_t chunkDecode(ChunkDecoder& d, const uint8_t* in, size_t n, size_t* used,
                   uint8_t* out, size_t cap);
