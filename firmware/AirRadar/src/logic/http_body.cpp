// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// http_body.cpp — see http_body.h.
#include "http_body.h"
#include <string.h>
#include "../config.h"

// ---------------------------------------------------------------- framing

namespace {

// [b, e) is s with leading and trailing SP/HT removed (null -> empty).
void trimOws(const char* s, const char** b, const char** e) {
  if (!s) s = "";
  const char* p = s;
  const char* q = s + strlen(s);
  while (p < q && (*p == ' ' || *p == '\t')) p++;
  while (q > p && (q[-1] == ' ' || q[-1] == '\t')) q--;
  *b = p;
  *e = q;
}

char lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }

// [b, e) equals the lower-case token tok, ignoring case.
bool tokenIs(const char* b, const char* e, const char* tok) {
  const size_t n = strlen(tok);
  if ((size_t)(e - b) != n) return false;
  for (size_t i = 0; i < n; i++)
    if (lower(b[i]) != tok[i]) return false;
  return true;
}

// Ten digits at most: 9,999,999,999 still fits the 64-bit sum, and anything
// a 32-bit limit can allow has at most ten.
const size_t kLengthDigitsMax = 10;

HttpFramingPlan refuse(HttpFramingWhy why) { return {HF_REFUSE, why, 0}; }

}  // namespace

HttpFramingPlan httpFramingPlan(const char* te, const char* ce, const char* clen,
                                uint32_t maxBody) {
  const char *b, *e;
  trimOws(ce, &b, &e);
  if (b != e && !tokenIs(b, e, "identity")) return refuse(HFW_CONTENT_CODING);

  trimOws(te, &b, &e);
  bool chunked = false;
  if (tokenIs(b, e, "chunked")) chunked = true;
  else if (b != e && !tokenIs(b, e, "identity")) return refuse(HFW_TRANSFER_CODING);

  trimOws(clen, &b, &e);
  if (b == e) return {chunked ? HF_CHUNKED : HF_CLOSE, HFW_OK, 0};
  if (chunked) return refuse(HFW_LENGTH_AND_CHUNKED);
  if ((size_t)(e - b) > kLengthDigitsMax) return refuse(HFW_BAD_LENGTH);
  uint64_t v = 0;
  for (const char* p = b; p < e; p++) {
    if (*p < '0' || *p > '9') return refuse(HFW_BAD_LENGTH);
    v = v * 10 + (uint64_t)(*p - '0');
  }
  if (v > maxBody) return refuse(HFW_TOO_BIG);
  return {HF_LENGTH, HFW_OK, (uint32_t)v};
}

const char* httpFramingWhyName(HttpFramingWhy w) {
  switch (w) {
    case HFW_OK:                 return "ok";
    case HFW_TRANSFER_CODING:    return "transfer_coding";
    case HFW_CONTENT_CODING:     return "content_coding";
    case HFW_BAD_LENGTH:         return "bad_length";
    case HFW_TOO_BIG:            return "too_big";
    case HFW_LENGTH_AND_CHUNKED: return "length_and_chunked";
    case HFW_EMBEDDED_NUL:       return "embedded_nul";
  }
  return "unknown";
}

// ---------------------------------------------------------------- decoder

namespace {

enum : uint8_t {
  S_SIZE,         // hex digits of a size line
  S_SIZE_BWS,     // whitespace after the digits: only ';' may follow
  S_EXT,          // after ';': extension bytes up to the CR
  S_SIZE_LF,      // the LF after the size line's CR
  S_DATA,         // chunk data, `size` bytes left
  S_DATA_CR,      // the CR after the data
  S_DATA_LF,      // and its LF
  S_TRAILER,      // the start of a trailer line, or the final CR
  S_TRAILER_LINE, // inside a trailer field line
  S_TRAILER_LF,   // the LF after a trailer line
  S_END_LF,       // the final LF
  S_DONE,
  S_FAILED,
};

int hexDigit(int c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

// What an extension or a field line may hold: HT, visible ASCII, SP and
// obs-text (RFC 9110 field-vchar). No other control byte, and no DEL.
bool fieldByte(int c) { return c == '\t' || (c >= 0x20 && c != 0x7f); }

ChunkStep fail(ChunkDecoder& d, ChunkErr e) {
  d.state = S_FAILED;
  d.err = e;
  return CHK_FAIL;
}

void newSizeLine(ChunkDecoder& d) {
  d.state = S_SIZE;
  d.size = 0;
  d.digits = 0;
  d.lineLen = 0;
}

// A byte of a size line (any of S_SIZE, S_SIZE_BWS, S_EXT).
ChunkStep sizeLineByte(ChunkDecoder& d, int c) {
  if (c == '\r') {
    if (d.state == S_SIZE && d.digits == 0) return fail(d, CHE_BAD_SIZE);
    if (d.state == S_SIZE_BWS) return fail(d, CHE_BAD_EXT);
    d.state = S_SIZE_LF;
    return CHK_FRAMING;
  }
  if (c == '\n') return fail(d, CHE_NO_CRLF);
  if (++d.lineLen > AR_HTTP_CHUNK_LINE_MAX) return fail(d, CHE_LINE_TOO_LONG);
  if (d.state == S_EXT) return fieldByte(c) ? CHK_FRAMING : fail(d, CHE_BAD_EXT);
  if (d.state == S_SIZE) {
    const int v = hexDigit(c);
    if (v >= 0) {
      // Never past what the limit still allows, so it cannot overflow: the
      // room is at most 2^32 - 1, and 16 times that fits in 64 bits.
      const uint64_t next = (uint64_t)d.size * 16u + (uint64_t)v;
      if (next > (uint64_t)(d.limit - d.total)) return fail(d, CHE_TOO_BIG);
      d.size = (uint32_t)next;
      if (d.digits < UINT8_MAX) d.digits++;
      return CHK_FRAMING;
    }
    if (d.digits == 0) return fail(d, CHE_BAD_SIZE);
    if (c == ';') { d.state = S_EXT; return CHK_FRAMING; }
    if (c == ' ' || c == '\t') { d.state = S_SIZE_BWS; return CHK_FRAMING; }
    return fail(d, CHE_BAD_SIZE);
  }
  // S_SIZE_BWS: more whitespace, then the ';' it must lead to.
  if (c == ' ' || c == '\t') return CHK_FRAMING;
  if (c == ';') { d.state = S_EXT; return CHK_FRAMING; }
  return fail(d, CHE_BAD_EXT);
}

// A byte of the trailer section (S_TRAILER, S_TRAILER_LINE, S_TRAILER_LF,
// S_END_LF). Field lines count against AR_HTTP_TRAILER_MAX, CRLF included.
ChunkStep trailerByte(ChunkDecoder& d, int c) {
  if (d.state == S_END_LF) {
    if (c != '\n') return fail(d, CHE_NO_CRLF);
    d.state = S_DONE;
    return CHK_END;
  }
  if (d.state == S_TRAILER && c == '\r') { d.state = S_END_LF; return CHK_FRAMING; }
  if (++d.trailerLen > AR_HTTP_TRAILER_MAX) return fail(d, CHE_TRAILER_TOO_BIG);
  if (d.state == S_TRAILER_LF) {
    if (c != '\n') return fail(d, CHE_NO_CRLF);
    d.state = S_TRAILER;
    return CHK_FRAMING;
  }
  if (c == '\r') { d.state = S_TRAILER_LF; return CHK_FRAMING; }
  if (c == '\n') return fail(d, CHE_NO_CRLF);
  if (!fieldByte(c)) return fail(d, CHE_BAD_TRAILER);
  d.state = S_TRAILER_LINE;
  return CHK_FRAMING;
}

}  // namespace

void chunkInit(ChunkDecoder& d, uint32_t limit) {
  d.limit = limit;
  d.total = 0;
  d.trailerLen = 0;
  d.err = CHE_OK;
  newSizeLine(d);
}

ChunkStep chunkFeed(ChunkDecoder& d, int c) {
  if (d.state == S_DONE) return CHK_END;
  if (d.state == S_FAILED) return CHK_FAIL;
  if (c < 0) return fail(d, CHE_TRUNCATED);
  switch (d.state) {
    case S_SIZE:
    case S_SIZE_BWS:
    case S_EXT:
      return sizeLineByte(d, c);
    case S_SIZE_LF:
      if (c != '\n') return fail(d, CHE_NO_CRLF);
      if (d.size == 0) {                  // the last chunk: trailers follow
        d.state = S_TRAILER;
        return CHK_FRAMING;
      }
      d.total += d.size;                  // <= limit: checked digit by digit
      d.state = S_DATA;
      return CHK_FRAMING;
    case S_DATA:
      chunkTake(d, 1);
      return CHK_DATA;
    case S_DATA_CR:
      if (c != '\r') return fail(d, CHE_NO_CRLF);
      d.state = S_DATA_LF;
      return CHK_FRAMING;
    case S_DATA_LF:
      if (c != '\n') return fail(d, CHE_NO_CRLF);
      newSizeLine(d);
      return CHK_FRAMING;
    default:
      return trailerByte(d, c);
  }
}

uint32_t chunkDataLeft(const ChunkDecoder& d) { return d.state == S_DATA ? d.size : 0; }

void chunkTake(ChunkDecoder& d, uint32_t n) {
  if (d.state != S_DATA) return;
  d.size -= n < d.size ? n : d.size;
  if (d.size == 0) d.state = S_DATA_CR;
}

bool chunkDone(const ChunkDecoder& d) { return d.state == S_DONE; }
bool chunkFailed(const ChunkDecoder& d) { return d.state == S_FAILED; }
ChunkErr chunkError(const ChunkDecoder& d) { return (ChunkErr)d.err; }

const char* chunkErrName(ChunkErr e) {
  switch (e) {
    case CHE_OK:              return "ok";
    case CHE_BAD_SIZE:        return "bad_size";
    case CHE_TOO_BIG:         return "too_big";
    case CHE_LINE_TOO_LONG:   return "line_too_long";
    case CHE_BAD_EXT:         return "bad_extension";
    case CHE_NO_CRLF:         return "no_crlf";
    case CHE_TRAILER_TOO_BIG: return "trailer_too_big";
    case CHE_BAD_TRAILER:     return "bad_trailer";
    case CHE_TRUNCATED:       return "truncated";
  }
  return "unknown";
}

size_t chunkDecode(ChunkDecoder& d, const uint8_t* in, size_t n, size_t* used,
                   uint8_t* out, size_t cap) {
  size_t i = 0, w = 0;
  while (i < n && d.state != S_DONE && d.state != S_FAILED) {
    const uint32_t left = chunkDataLeft(d);
    if (left == 0) {
      chunkFeed(d, in[i++]);
      continue;
    }
    if (w == cap) break;
    size_t k = n - i;
    if (k > cap - w) k = cap - w;
    if (k > left) k = left;
    memcpy(out + w, in + i, k);
    chunkTake(d, (uint32_t)k);
    i += k;
    w += k;
  }
  if (used) *used = i;
  return w;
}

// One C string exactly: no NUL before `len` (a null pointer is absent).
static bool wholeCString(const char* s, size_t len) {
  if (!s) return len == 0;
  return memchr(s, '\0', len) == nullptr;
}

HttpFramingPlan httpFramingPlanN(const char* te, size_t teLen, const char* ce, size_t ceLen,
                                 const char* clen, size_t clenLen, uint32_t maxBody) {
  if (!wholeCString(te, teLen) || !wholeCString(ce, ceLen) || !wholeCString(clen, clenLen))
    return refuse(HFW_EMBEDDED_NUL);
  return httpFramingPlan(te, ce, clen, maxBody);
}
