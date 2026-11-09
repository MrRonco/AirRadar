// Host tests for logic/http_body: the framing decision for an HTTP/1.1 200,
// and the chunked decoder the cloud fallback reads through (rule 41).
// Synthetic bodies only.
#include <string>
#include <vector>
#include "minitest.h"
#include "config.h"
#include "logic/http_body.h"

namespace {

const uint32_t kBig = 1u << 20;

struct Dec {
  std::string out;
  bool done = false;
  bool failed = false;
  ChunkErr err = CHE_OK;
  size_t used = 0;          // input consumed
};

// Decode all of s with chunkDecode; then, if the body is still open, end it.
Dec decode(const std::string& s, uint32_t limit = kBig, bool endInput = true) {
  ChunkDecoder d;
  chunkInit(d, limit);
  Dec r;
  std::vector<uint8_t> out(s.size() + 1);
  const size_t n = chunkDecode(d, (const uint8_t*)s.data(), s.size(), &r.used, out.data(),
                               out.size());
  r.out.assign((const char*)out.data(), n);
  if (endInput && !chunkDone(d) && !chunkFailed(d)) chunkFeed(d, -1);
  r.done = chunkDone(d);
  r.failed = chunkFailed(d);
  r.err = chunkError(d);
  return r;
}

// The same body one byte at a time through chunkFeed alone.
Dec feedBytes(const std::string& s, uint32_t limit = kBig) {
  ChunkDecoder d;
  chunkInit(d, limit);
  Dec r;
  for (size_t i = 0; i < s.size(); i++) {
    const ChunkStep st = chunkFeed(d, (unsigned char)s[i]);
    r.used = i + 1;
    if (st == CHK_DATA) r.out += s[i];
    if (st == CHK_END || st == CHK_FAIL) break;
  }
  if (!chunkDone(d) && !chunkFailed(d)) chunkFeed(d, -1);
  r.done = chunkDone(d);
  r.failed = chunkFailed(d);
  r.err = chunkError(d);
  return r;
}

const char kHello[] = "5\r\nhello\r\n6\r\n world\r\n0\r\n\r\n";

}  // namespace

// ---------------------------------------------------------------- framing

TEST(http_framing_absent_headers_read_to_close) {
  const HttpFramingPlan p = httpFramingPlan("", "", "", kBig);
  CHECK_EQ(p.mode, HF_CLOSE);
  CHECK_EQ(p.why, HFW_OK);
  const HttpFramingPlan q = httpFramingPlan(nullptr, nullptr, nullptr, kBig);
  CHECK_EQ(q.mode, HF_CLOSE);
  CHECK_EQ(httpFramingPlan("  ", "\t", " ", kBig).mode, HF_CLOSE);   // blank = absent
}

TEST(http_framing_content_length) {
  HttpFramingPlan p = httpFramingPlan("", "", "42", kBig);
  CHECK_EQ(p.mode, HF_LENGTH);
  CHECK_EQ(p.length, 42u);
  CHECK_EQ(httpFramingPlan("", "", " 42\t", kBig).length, 42u);
  CHECK_EQ(httpFramingPlan("", "", "0042", kBig).length, 42u);
  p = httpFramingPlan("", "", "0", kBig);
  CHECK_EQ(p.mode, HF_LENGTH);
  CHECK_EQ(p.length, 0u);
  // At the limit, and one past it.
  p = httpFramingPlan("", "", "4194304", AR_FEED_BODY_MAX_BYTES);
  CHECK_EQ(p.mode, HF_LENGTH);
  CHECK_EQ(p.length, 4194304u);
  p = httpFramingPlan("", "", "4194305", AR_FEED_BODY_MAX_BYTES);
  CHECK_EQ(p.mode, HF_REFUSE);
  CHECK_EQ(p.why, HFW_TOO_BIG);
  // 2^32 and the largest ten digits: too big, not wrapped to something small.
  CHECK_EQ(httpFramingPlan("", "", "4294967296", 0xFFFFFFFFu).why, HFW_TOO_BIG);
  CHECK_EQ(httpFramingPlan("", "", "9999999999", 0xFFFFFFFFu).why, HFW_TOO_BIG);
  CHECK_EQ(httpFramingPlan("", "", "4294967295", 0xFFFFFFFFu).length, 4294967295u);
  CHECK_EQ(httpFramingPlan("", "", "0000000005", kBig).length, 5u);   // ten digits
}

TEST(http_framing_bad_content_length) {
  const char* bad[] = {"-1", "+5", "1e3", "12,12", "12, 12", "0x10", "4 2", "42a", "a42",
                       "00000000005" /* eleven digits */, "4.2", ("\x01" "5")};
  for (const char* v : bad) {
    const HttpFramingPlan p = httpFramingPlan("", "", v, kBig);
    CHECK_EQ(p.mode, HF_REFUSE);
    CHECK_EQ(p.why, HFW_BAD_LENGTH);
  }
}

TEST(http_framing_transfer_coding) {
  CHECK_EQ(httpFramingPlan("chunked", "", "", kBig).mode, HF_CHUNKED);
  CHECK_EQ(httpFramingPlan("Chunked", "", "", kBig).mode, HF_CHUNKED);
  CHECK_EQ(httpFramingPlan(" CHUNKED\t", "", "", kBig).mode, HF_CHUNKED);
  CHECK_EQ(httpFramingPlan("identity", "", "", kBig).mode, HF_CLOSE);
  CHECK_EQ(httpFramingPlan("Identity", "", "7", kBig).mode, HF_LENGTH);
  const char* bad[] = {"gzip", "gzip, chunked", "chunked, chunked", "chunkedx", "xchunked",
                       "chunked;q=1", "chunked,", "deflate", "chun ked"};
  for (const char* v : bad) {
    const HttpFramingPlan p = httpFramingPlan(v, "", "", kBig);
    CHECK_EQ(p.mode, HF_REFUSE);
    CHECK_EQ(p.why, HFW_TRANSFER_CODING);
  }
}

TEST(http_framing_length_and_chunked_is_an_error) {
  const HttpFramingPlan p = httpFramingPlan("chunked", "", "10", kBig);
  CHECK_EQ(p.mode, HF_REFUSE);
  CHECK_EQ(p.why, HFW_LENGTH_AND_CHUNKED);
  // Even a malformed length beside chunked is refused, not ignored.
  CHECK_EQ(httpFramingPlan("chunked", "", "x", kBig).mode, HF_REFUSE);
}

TEST(http_framing_content_coding) {
  CHECK_EQ(httpFramingPlan("", "identity", "", kBig).mode, HF_CLOSE);
  CHECK_EQ(httpFramingPlan("chunked", "IDENTITY", "", kBig).mode, HF_CHUNKED);
  const char* bad[] = {"gzip", "br", "deflate", "identity, gzip", "x-gzip"};
  for (const char* v : bad) {
    const HttpFramingPlan p = httpFramingPlan("chunked", v, "", kBig);
    CHECK_EQ(p.mode, HF_REFUSE);
    CHECK_EQ(p.why, HFW_CONTENT_CODING);
  }
}

TEST(http_framing_why_names_are_distinct) {
  const HttpFramingWhy all[] = {HFW_OK, HFW_TRANSFER_CODING, HFW_CONTENT_CODING,
                                HFW_BAD_LENGTH, HFW_TOO_BIG, HFW_LENGTH_AND_CHUNKED,
                                HFW_EMBEDDED_NUL};
  for (HttpFramingWhy a : all) {
    CHECK(httpFramingWhyName(a)[0] != '\0');
    for (HttpFramingWhy b : all)
      if (a != b) CHECK(strcmp(httpFramingWhyName(a), httpFramingWhyName(b)) != 0);
  }
  CHECK(httpFramingWhyName((HttpFramingWhy)200)[0] != '\0');
}

// Code re-check 3. HTTPClient's Strings keep an embedded NUL, and c_str()
// stops at it: "42\0x" read as 42, "identity\0gzip" as no coding. With the
// lengths, any value that is not one C string is refused.
TEST(http_framing_refuses_an_embedded_nul) {
  const uint32_t kMax = 1000;
  CHECK_EQ(httpFramingPlanN("", 0, "", 0, "42\0x", 4, kMax).why, HFW_EMBEDDED_NUL);
  CHECK_EQ(httpFramingPlanN("", 0, "", 0, "42\0", 3, kMax).why, HFW_EMBEDDED_NUL);
  CHECK_EQ(httpFramingPlanN("chunked\0", 8, "", 0, "", 0, kMax).why, HFW_EMBEDDED_NUL);
  CHECK_EQ(httpFramingPlanN("\0gzip", 5, "", 0, "", 0, kMax).why, HFW_EMBEDDED_NUL);
  CHECK_EQ(httpFramingPlanN("", 0, "identity\0gzip", 13, "", 0, kMax).why, HFW_EMBEDDED_NUL);
  CHECK_EQ(httpFramingPlanN("", 0, "", 0, "42\0x", 4, kMax).mode, HF_REFUSE);
  CHECK_EQ(std::string(httpFramingWhyName(HFW_EMBEDDED_NUL)), std::string("embedded_nul"));
}

// Without a NUL it is exactly httpFramingPlan, null-or-empty meaning absent.
TEST(http_framing_with_lengths_matches_the_c_string_plan) {
  const char* te[] = {"", "chunked", " Chunked ", "gzip", "chunked, gzip"};
  const char* ce[] = {"", "identity", "gzip"};
  const char* cl[] = {"", "0", "42", "1001", "4x", " 7 "};
  for (const char* t : te)
    for (const char* c : ce)
      for (const char* l : cl) {
        const HttpFramingPlan a = httpFramingPlan(t, c, l, 1000);
        const HttpFramingPlan b = httpFramingPlanN(t, strlen(t), c, strlen(c), l, strlen(l), 1000);
        CHECK_EQ(a.mode, b.mode);
        CHECK_EQ(a.why, b.why);
        CHECK_EQ(a.length, b.length);
      }
  const HttpFramingPlan n = httpFramingPlanN(nullptr, 0, nullptr, 0, nullptr, 0, 1000);
  CHECK_EQ(n.mode, HF_CLOSE);
  CHECK_EQ(n.why, HFW_OK);
  // A null value that claims a length is not a value we can read: refused.
  CHECK_EQ(httpFramingPlanN(nullptr, 3, nullptr, 0, nullptr, 0, 1000).mode, HF_REFUSE);
}

// ---------------------------------------------------------------- decoder

TEST(chunk_decodes_a_plain_body) {
  const Dec r = decode(kHello);
  CHECK(r.done);
  CHECK(!r.failed);
  CHECK_EQ(r.err, CHE_OK);
  CHECK_EQ(r.out, std::string("hello world"));
  CHECK_EQ(r.used, strlen(kHello));
  const Dec b = feedBytes(kHello);
  CHECK(b.done);
  CHECK_EQ(b.out, std::string("hello world"));
}

TEST(chunk_hex_case_and_leading_zeros) {
  CHECK_EQ(decode("A\r\n0123456789\r\na\r\nabcdefghij\r\n0\r\n\r\n").out,
           std::string("0123456789abcdefghij"));
  CHECK_EQ(decode("0005\r\nhello\r\n000\r\n\r\n").out, std::string("hello"));
  CHECK(decode("1f\r\n" + std::string(31, 'x') + "\r\n0\r\n\r\n").done);
  CHECK(decode("1F\r\n" + std::string(31, 'x') + "\r\n0\r\n\r\n").done);
}

TEST(chunk_empty_body_and_no_input) {
  const Dec r = decode("0\r\n\r\n");
  CHECK(r.done);
  CHECK_EQ(r.out, std::string(""));
  const Dec e = decode("");
  CHECK(!e.done);
  CHECK(e.failed);
  CHECK_EQ(e.err, CHE_TRUNCATED);
}

TEST(chunk_extensions_are_skipped) {
  CHECK_EQ(decode("5;name=val\r\nhello\r\n0;last\r\n\r\n").out, std::string("hello"));
  CHECK_EQ(decode("5 ;a\r\nhello\r\n0\r\n\r\n").out, std::string("hello"));     // BWS
  CHECK_EQ(decode("5\t \t;a\r\nhello\r\n0\r\n\r\n").out, std::string("hello"));
  CHECK_EQ(decode("5;a=\"q s\"\r\nhello\r\n0\r\n\r\n").out, std::string("hello"));
  CHECK_EQ(decode("5;\x80\xff\r\nhello\r\n0\r\n\r\n").out, std::string("hello"));  // obs-text
  CHECK_EQ(decode("5;a\tb\r\nhello\r\n0\r\n\r\n").out, std::string("hello"));
}

TEST(chunk_bad_extensions) {
  const std::string nul("5;a\0b\r\nhello\r\n0\r\n\r\n", 19);
  const std::string bad[] = {"5 \r\nhello\r\n0\r\n\r\n",       // whitespace not before ';'
                             "5 x\r\nhello\r\n0\r\n\r\n",
                             "5;a\x01\r\nhello\r\n0\r\n\r\n",  // a control byte
                             "5;a\x7f\r\nhello\r\n0\r\n\r\n",  // DEL
                             nul};
  for (const std::string& s : bad) {
    const Dec r = decode(s);
    CHECK(r.failed);
    CHECK_EQ(r.err, CHE_BAD_EXT);
    CHECK_EQ(r.out, std::string(""));       // nothing of the chunk was let through
  }
}

TEST(chunk_bad_size_lines) {
  const char* bad[] = {"g\r\nx\r\n0\r\n\r\n", "\r\n", ";x\r\n", " 5\r\nhello\r\n",
                       "-5\r\n", "0x5\r\nhello\r\n", "5h\r\n", "+5\r\n", "\x00"};
  for (const char* v : bad) {
    const Dec r = decode(std::string(v, v[0] ? strlen(v) : 1));
    CHECK(r.failed);
    CHECK_EQ(r.err, CHE_BAD_SIZE);
    CHECK_EQ(r.out, std::string(""));
  }
}

// A bare LF anywhere -- after the size, in an extension, after the data,
// in or after the trailers -- is CHE_NO_CRLF, and so is a CR without its LF.
TEST(chunk_requires_crlf_everywhere) {
  const char* bad[] = {
      "5\rhello\r\n0\r\n\r\n",          // CR not followed by LF after the size
      "5\nhello\r\n0\r\n\r\n",          // bare LF after the size
      "5;a\nhello\r\n0\r\n\r\n",        // bare LF ending an extension
      "5\r\nhelloX\r\n0\r\n\r\n",       // data not followed by CR
      "5\r\nhello\n0\r\n\r\n",          // data followed by a bare LF
      "5\r\nhello\r0\r\n\r\n",          // data CR not followed by LF
      "0\r\n\rX",                       // the final CR not followed by LF
      "0\r\n\n",                        // a bare LF ends the trailer section
      "0\r\nT: 1\rX\r\n\r\n",           // a trailer line's CR without LF
      "0\r\nT: 1\n\r\n",                // a trailer line ended by a bare LF
  };
  for (const char* v : bad) {
    const Dec r = decode(v);
    CHECK(r.failed);
    if (r.err != CHE_NO_CRLF)
      minitest::fail(__FILE__, __LINE__, std::string("not NO_CRLF: ") + chunkErrName(r.err));
    CHECK(r.out == "" || r.out == "hello");
  }
}

TEST(chunk_trailers_are_skipped_and_bounded) {
  const Dec r = decode("5\r\nhello\r\n0\r\nX-Sum: 1\r\nY: 2\r\n\r\n");
  CHECK(r.done);
  CHECK_EQ(r.out, std::string("hello"));
  CHECK_EQ(decode("0\r\nX: a\x01\r\n\r\n").err, CHE_BAD_TRAILER);
  CHECK_EQ(decode("0\r\nX: \x7f\r\n\r\n").err, CHE_BAD_TRAILER);
  CHECK(decode("0\r\nX: \x80\xfe\tok\r\n\r\n").done);
  // The trailer section counts every byte, CRLFs included, up to the cap.
  const size_t line = AR_HTTP_TRAILER_MAX - 2;   // "X...X" CRLF fills the cap
  const std::string atCap = "0\r\n" + std::string(line, 'X') + "\r\n\r\n";
  CHECK(decode(atCap).done);
  const std::string over = "0\r\n" + std::string(line + 1, 'X') + "\r\n\r\n";
  CHECK_EQ(decode(over).err, CHE_TRAILER_TOO_BIG);
  // Many short lines are bounded the same way: an endless trailer stops.
  std::string many = "0\r\n";
  while (many.size() < 4 * AR_HTTP_TRAILER_MAX) many += "A: b\r\n";
  const Dec m = decode(many);
  CHECK(m.failed);
  CHECK_EQ(m.err, CHE_TRAILER_TOO_BIG);
  CHECK(m.used <= 3 + AR_HTTP_TRAILER_MAX + 1);
}

TEST(chunk_size_line_is_bounded) {
  // AR_HTTP_CHUNK_LINE_MAX bytes before the CR are fine; one more is not.
  const std::string zeros(AR_HTTP_CHUNK_LINE_MAX, '0');
  CHECK(decode(zeros + "\r\n\r\n").done);
  const Dec z = decode(zeros + "0\r\n\r\n");
  CHECK_EQ(z.err, CHE_LINE_TOO_LONG);
  CHECK(z.used <= AR_HTTP_CHUNK_LINE_MAX + 1);
  const std::string ext = "5;" + std::string(AR_HTTP_CHUNK_LINE_MAX - 2, 'a');
  CHECK(decode(ext + "\r\nhello\r\n0\r\n\r\n").done);
  CHECK_EQ(decode(ext + "a\r\nhello\r\n0\r\n\r\n").err, CHE_LINE_TOO_LONG);
  // An endless extension stops at the bound, not at the end of the input.
  const Dec e = decode("5;" + std::string(100000, 'a'));
  CHECK_EQ(e.err, CHE_LINE_TOO_LONG);
  CHECK(e.used <= AR_HTTP_CHUNK_LINE_MAX + 1);
  // Bounded line by line: the next size line starts from zero.
  std::string two = "5;" + std::string(AR_HTTP_CHUNK_LINE_MAX - 2, 'a') + "\r\nhello\r\n";
  two += "0;" + std::string(AR_HTTP_CHUNK_LINE_MAX - 2, 'b') + "\r\n\r\n";
  CHECK(decode(two).done);
}

TEST(chunk_sizes_cannot_overflow_or_exceed_the_limit) {
  // Hex that would wrap a 32- or 64-bit accumulator to a small number.
  const char* huge[] = {"FFFFFFFFFFFFFFFFF\r\n", "100000000\r\n", "10000000000000005\r\nhello",
                        "100000005\r\nhello", "FFFFFFFF\r\n"};
  for (const char* v : huge) {
    const Dec r = decode(v, 0xFFFFFFF0u);
    CHECK(r.failed);
    CHECK_EQ(r.err, CHE_TOO_BIG);
    CHECK_EQ(r.out, std::string(""));
  }
  // The feed's own limit: exactly at it is a valid declaration, one past is not.
  ChunkDecoder d;
  chunkInit(d, AR_FEED_BODY_MAX_BYTES);
  const char at[] = "400000\r\n";
  for (const char* p = at; *p; p++) CHECK_EQ(chunkFeed(d, *p), CHK_FRAMING);
  CHECK_EQ(chunkDataLeft(d), (uint32_t)AR_FEED_BODY_MAX_BYTES);
  CHECK_EQ(decode("400001\r\n", AR_FEED_BODY_MAX_BYTES).err, CHE_TOO_BIG);
  // The limit is on the SUM: 6 + 4 = 10 fits a limit of 10, 6 + 5 does not.
  CHECK(decode("6\r\nabcdef\r\n4\r\nghij\r\n0\r\n\r\n", 10).done);
  const Dec s = decode("6\r\nabcdef\r\n5\r\nghijk\r\n0\r\n\r\n", 10);
  CHECK_EQ(s.err, CHE_TOO_BIG);
  CHECK_EQ(s.out, std::string("abcdef"));   // what came before was real data
  // Limit 0: only the last chunk is acceptable.
  CHECK(decode("0\r\n\r\n", 0).done);
  CHECK_EQ(decode("1\r\nx\r\n0\r\n\r\n", 0).err, CHE_TOO_BIG);
}

// Every truncation point of a body with extensions and trailers: the output
// is a prefix of the real data (never a framing byte), and only the whole
// body is done.
TEST(chunk_truncated_at_every_byte) {
  const std::string body = "3;e=1\r\nabc\r\n10\r\n0123456789ABCDEF\r\n1\r\nZ\r\n"
                           "0;f\r\nT: v\r\n\r\n";
  const std::string data = "abc0123456789ABCDEFZ";
  for (size_t k = 0; k < body.size(); k++) {
    const Dec r = decode(body.substr(0, k));
    CHECK(r.failed);
    CHECK_EQ(r.err, CHE_TRUNCATED);
    CHECK(!r.done);
    CHECK(r.out.size() <= data.size());
    CHECK_EQ(r.out, data.substr(0, r.out.size()));
    const Dec b = feedBytes(body.substr(0, k));
    CHECK_EQ(b.err, CHE_TRUNCATED);
    CHECK_EQ(b.out, r.out);
  }
  const Dec all = decode(body);
  CHECK(all.done);
  CHECK_EQ(all.out, data);
}

// Split anywhere, in two calls: the same answer as one call.
TEST(chunk_split_at_every_byte) {
  const std::string body = "3;e=1\r\nabc\r\n10\r\n0123456789ABCDEF\r\n0\r\nT: v\r\n\r\n";
  for (size_t k = 0; k <= body.size(); k++) {
    ChunkDecoder d;
    chunkInit(d, kBig);
    uint8_t out[64];
    size_t u1 = 0, u2 = 0;
    const size_t n1 = chunkDecode(d, (const uint8_t*)body.data(), k, &u1, out, sizeof(out));
    CHECK_EQ(u1, k);
    const size_t n2 = chunkDecode(d, (const uint8_t*)body.data() + k, body.size() - k, &u2,
                                  out + n1, sizeof(out) - n1);
    CHECK_EQ(u1 + u2, body.size());
    CHECK(chunkDone(d));
    CHECK_EQ(std::string((const char*)out, n1 + n2), std::string("abc0123456789ABCDEF"));
  }
}

TEST(chunk_stops_at_the_end_and_reads_no_further) {
  const std::string body = std::string(kHello) + "6\r\nsmuggl\r\n0\r\n\r\n";
  const Dec r = decode(body, kBig, false);
  CHECK(r.done);
  CHECK_EQ(r.out, std::string("hello world"));
  CHECK_EQ(r.used, strlen(kHello));          // not a byte past the terminator
  ChunkDecoder d;
  chunkInit(d, kBig);
  uint8_t out[32];
  size_t used = 0;
  chunkDecode(d, (const uint8_t*)kHello, strlen(kHello), &used, out, sizeof(out));
  CHECK(chunkDone(d));
  CHECK_EQ(chunkFeed(d, 'x'), CHK_END);       // sticky, and nothing changes
  CHECK_EQ(chunkFeed(d, -1), CHK_END);
  CHECK_EQ(chunkDecode(d, (const uint8_t*)"5\r\nhello", 8, &used, out, sizeof(out)), (size_t)0);
  CHECK_EQ(used, (size_t)0);
  CHECK_EQ(chunkDataLeft(d), 0u);
}

TEST(chunk_failure_is_sticky) {
  ChunkDecoder d;
  chunkInit(d, kBig);
  CHECK_EQ(chunkFeed(d, 'g'), CHK_FAIL);
  CHECK_EQ(chunkError(d), CHE_BAD_SIZE);
  CHECK_EQ(chunkFeed(d, '5'), CHK_FAIL);
  CHECK_EQ(chunkFeed(d, -1), CHK_FAIL);
  CHECK_EQ(chunkError(d), CHE_BAD_SIZE);      // the first reason is kept
  uint8_t out[8];
  size_t used = 9;
  CHECK_EQ(chunkDecode(d, (const uint8_t*)"5\r\nhello", 8, &used, out, sizeof(out)), (size_t)0);
  CHECK_EQ(used, (size_t)0);
  CHECK(!chunkDone(d));
}

TEST(chunk_data_in_bulk_and_by_byte) {
  ChunkDecoder d;
  chunkInit(d, kBig);
  for (const char* p = "a\r\n"; *p; p++) CHECK_EQ(chunkFeed(d, *p), CHK_FRAMING);
  CHECK_EQ(chunkDataLeft(d), 10u);
  CHECK_EQ(chunkFeed(d, 'x'), CHK_DATA);      // a byte fed during data is data
  CHECK_EQ(chunkDataLeft(d), 9u);
  chunkTake(d, 4);
  CHECK_EQ(chunkDataLeft(d), 5u);
  chunkTake(d, 99);                           // clamped to what is left
  CHECK_EQ(chunkDataLeft(d), 0u);
  CHECK_EQ(chunkFeed(d, 'x'), CHK_FAIL);      // the CR the chunk owes
  CHECK_EQ(chunkError(d), CHE_NO_CRLF);
  ChunkDecoder e;
  chunkInit(e, kBig);
  chunkTake(e, 3);                            // outside data: nothing happens
  CHECK_EQ(chunkDataLeft(e), 0u);
  CHECK_EQ(chunkFeed(e, '0'), CHK_FRAMING);
}

TEST(chunk_decode_respects_the_output_cap) {
  ChunkDecoder d;
  chunkInit(d, kBig);
  uint8_t out[3];
  size_t used = 0;
  const uint8_t* in = (const uint8_t*)kHello;
  size_t n = strlen(kHello), off = 0;
  std::string got;
  for (int guard = 0; guard < 100 && !chunkDone(d); guard++) {
    const size_t w = chunkDecode(d, in + off, n - off, &used, out, sizeof(out));
    CHECK(w <= sizeof(out));
    got.append((const char*)out, w);
    off += used;
  }
  CHECK(chunkDone(d));
  CHECK_EQ(got, std::string("hello world"));
  CHECK_EQ(off, n);
  // A null used pointer and an empty output are allowed.
  ChunkDecoder e;
  chunkInit(e, kBig);
  CHECK_EQ(chunkDecode(e, in, n, nullptr, out, 0), (size_t)0);
  CHECK_EQ(chunkDataLeft(e), 5u);             // the size line was still read
}

TEST(chunk_large_chunk_passes_through) {
  std::string data(65536, 'q');
  for (size_t i = 0; i < data.size(); i += 97) data[i] = (char)('a' + i % 26);
  const std::string body = "10000\r\n" + data + "\r\n0\r\n\r\n";
  const Dec r = decode(body);
  CHECK(r.done);
  CHECK(r.out == data);
}

TEST(chunk_error_names_are_distinct) {
  const ChunkErr all[] = {CHE_OK, CHE_BAD_SIZE, CHE_TOO_BIG, CHE_LINE_TOO_LONG, CHE_BAD_EXT,
                          CHE_NO_CRLF, CHE_TRAILER_TOO_BIG, CHE_BAD_TRAILER, CHE_TRUNCATED};
  for (ChunkErr a : all) {
    CHECK(chunkErrName(a)[0] != '\0');
    for (ChunkErr b : all)
      if (a != b) CHECK(strcmp(chunkErrName(a), chunkErrName(b)) != 0);
  }
  CHECK(chunkErrName((ChunkErr)200)[0] != '\0');
}
