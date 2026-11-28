// jpeg_builder.h — a tiny baseline JPEG ENCODER for the host tests, so the
// tile validator and decoder are tested on synthetic images instead of real
// map tiles (no third-party imagery in the repo, and every byte is chosen).
//
// It writes flat-colour images, optionally with one AC coefficient per block
// (texture), using the standard Annex K Huffman tables that the real tile
// provider also uses, and all-ones quantisers, so the decoded pixel value is
// arithmetic: a DC of 8 * (Y - 128) decodes to exactly Y. Every knob a test
// needs to build a hostile file is a field of JpegSpec; anything finer is done
// by editing the bytes it returns (jpegSegment() finds a marker).
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <utility>
#include <vector>

namespace jpegb {

typedef std::vector<uint8_t> Bytes;

// ITU T.81 Annex K.3, tables K.3-K.6.
static const uint8_t kDcLumBits[16] = {0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0};
static const uint8_t kDcChrBits[16] = {0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0};
static const uint8_t kDcVals[12] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
static const uint8_t kAcLumBits[16] = {0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7d};
static const uint8_t kAcLumVals[162] = {
    0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61,
    0x07, 0x22, 0x71, 0x14, 0x32, 0x81, 0x91, 0xa1, 0x08, 0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52,
    0xd1, 0xf0, 0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0a, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x25,
    0x26, 0x27, 0x28, 0x29, 0x2a, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45,
    0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64,
    0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x83,
    0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99,
    0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6,
    0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3,
    0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe1, 0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8,
    0xe9, 0xea, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa};
static const uint8_t kAcChrBits[16] = {0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 0x77};
static const uint8_t kAcChrVals[162] = {
    0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61,
    0x71, 0x13, 0x22, 0x32, 0x81, 0x08, 0x14, 0x42, 0x91, 0xa1, 0xb1, 0xc1, 0x09, 0x23, 0x33,
    0x52, 0xf0, 0x15, 0x62, 0x72, 0xd1, 0x0a, 0x16, 0x24, 0x34, 0xe1, 0x25, 0xf1, 0x17, 0x18,
    0x19, 0x1a, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44,
    0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63,
    0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a,
    0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97,
    0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4,
    0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca,
    0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7,
    0xe8, 0xe9, 0xea, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa};

struct JpegSpec {
  int     w = 256, h = 256;
  int     comps = 3;           // 1 (grey) or 3 (YCbCr)
  uint8_t ySamp = 0x11;        // 0x11 4:4:4, 0x21 4:2:2, 0x22 4:2:0
  uint8_t sof = 0xC0;          // the frame marker written (0xC2 = progressive)
  int     dri = 0;             // restart interval in MCUs, 0 = none
  uint8_t y = 128, cb = 128, cr = 128;
  bool    texture = false;     // one AC coefficient on every other Y block
  // The first Y block carries a zero run that drives the decoder's AC index
  // past 63 before a coefficient is stored: structurally a valid file, which
  // no marker walk can tell from a real one.
  bool    acOverflow = false;
  bool    app0 = true;
  uint8_t qval = 1;            // every quantiser entry (1 keeps pixels arithmetic)
  // (zig-zag index, value) AC coefficients on the first yAcBlocks Y blocks
  // (-1 = every one); overrides texture on those blocks.
  std::vector<std::pair<int, int>> yAc;
  int     yAcBlocks = -1;
};

struct HuffTab { uint16_t code[256]; uint8_t len[256]; };

inline HuffTab huffBuild(const uint8_t bits[16], const uint8_t* vals) {
  HuffTab t = {};
  uint16_t code = 0;
  int k = 0;
  for (int l = 1; l <= 16; l++) {
    for (int i = 0; i < bits[l - 1]; i++, k++) {
      t.code[vals[k]] = code++;
      t.len[vals[k]] = (uint8_t)l;
    }
    code = (uint16_t)(code << 1);
  }
  return t;
}

struct BitWriter {
  Bytes& out;
  uint32_t acc = 0;
  int n = 0;
  explicit BitWriter(Bytes& o) : out(o) {}
  void put(uint32_t v, int bits) {
    for (int i = bits - 1; i >= 0; i--) {
      acc = (acc << 1) | ((v >> i) & 1u);
      if (++n == 8) {
        out.push_back((uint8_t)acc);
        if ((uint8_t)acc == 0xFF) out.push_back(0x00);   // byte stuffing
        acc = 0;
        n = 0;
      }
    }
  }
  void flush() { while (n) put(1, 1); }                 // pad with 1-bits
};

inline int category(int v) {
  int a = v < 0 ? -v : v, c = 0;
  while (a) { c++; a >>= 1; }
  return c;
}
inline uint32_t magnitude(int v, int c) {
  return (uint32_t)(v >= 0 ? v : v + (1 << c) - 1);
}

inline void putSym(BitWriter& w, const HuffTab& t, uint8_t sym) { w.put(t.code[sym], t.len[sym]); }

// One block: DC difference, then the AC list as (zig-zag index, value) pairs.
inline void block(BitWriter& w, const HuffTab& dc, const HuffTab& ac, int& pred, int dcVal,
                  const std::vector<std::pair<int, int>>& acList) {
  const int diff = dcVal - pred;
  pred = dcVal;
  const int c = category(diff);
  putSym(w, dc, (uint8_t)c);
  if (c) w.put(magnitude(diff, c), c);
  int last = 0;
  for (const auto& p : acList) {
    int run = p.first - last - 1;
    while (run > 15) { putSym(w, ac, 0xF0); run -= 16; }
    const int s = category(p.second);
    putSym(w, ac, (uint8_t)((run << 4) | s));
    w.put(magnitude(p.second, s), s);
    last = p.first;
  }
  if (last < 63) putSym(w, ac, 0x00);                   // EOB
}

inline void seg(Bytes& b, uint8_t marker, const Bytes& body) {
  b.push_back(0xFF);
  b.push_back(marker);
  const size_t len = body.size() + 2;
  b.push_back((uint8_t)(len >> 8));
  b.push_back((uint8_t)len);
  b.insert(b.end(), body.begin(), body.end());
}

inline Bytes dht(uint8_t tcth, const uint8_t bits[16], const uint8_t* vals) {
  Bytes d;
  d.push_back(tcth);
  int n = 0;
  for (int i = 0; i < 16; i++) { d.push_back(bits[i]); n += bits[i]; }
  d.insert(d.end(), vals, vals + n);
  return d;
}

inline Bytes jpegBuild(const JpegSpec& s) {
  Bytes b = {0xFF, 0xD8};
  if (s.app0) seg(b, 0xE0, Bytes{'J', 'F', 'I', 'F', 0, 1, 1, 0, 0, 1, 0, 1, 0, 0});
  for (uint8_t id = 0; id < (s.comps == 3 ? 2 : 1); id++) {
    Bytes q(65, s.qval);
    q[0] = id;                                          // 8-bit table `id`
    seg(b, 0xDB, q);
  }
  Bytes sof = {8, (uint8_t)(s.h >> 8), (uint8_t)s.h, (uint8_t)(s.w >> 8), (uint8_t)s.w,
               (uint8_t)s.comps};
  for (int c = 0; c < s.comps; c++) {
    sof.push_back((uint8_t)(c + 1));
    sof.push_back(c == 0 ? s.ySamp : 0x11);
    sof.push_back(c == 0 ? 0 : 1);
  }
  seg(b, s.sof, sof);
  seg(b, 0xC4, dht(0x00, kDcLumBits, kDcVals));
  seg(b, 0xC4, dht(0x10, kAcLumBits, kAcLumVals));
  if (s.comps == 3) {
    seg(b, 0xC4, dht(0x01, kDcChrBits, kDcVals));
    seg(b, 0xC4, dht(0x11, kAcChrBits, kAcChrVals));
  }
  if (s.dri) seg(b, 0xDD, Bytes{(uint8_t)(s.dri >> 8), (uint8_t)s.dri});
  Bytes sos = {(uint8_t)s.comps};
  for (int c = 0; c < s.comps; c++) {
    sos.push_back((uint8_t)(c + 1));
    sos.push_back(c == 0 ? 0x00 : 0x11);
  }
  sos.push_back(0);
  sos.push_back(63);
  sos.push_back(0);
  seg(b, 0xDA, sos);

  const HuffTab dcL = huffBuild(kDcLumBits, kDcVals), acL = huffBuild(kAcLumBits, kAcLumVals);
  const HuffTab dcC = huffBuild(kDcChrBits, kDcVals), acC = huffBuild(kAcChrBits, kAcChrVals);
  const int hy = s.comps == 3 ? (s.ySamp >> 4) : 1, vy = s.comps == 3 ? (s.ySamp & 15) : 1;
  const int mcuW = 8 * hy, mcuH = 8 * vy;
  const int cols = (s.w + mcuW - 1) / mcuW, rows = (s.h + mcuH - 1) / mcuH;
  BitWriter w(b);
  int pY = 0, pCb = 0, pCr = 0, nBlock = 0, rst = 0;
  const std::vector<std::pair<int, int>> none;
  for (int m = 0; m < cols * rows; m++) {
    if (s.dri && m && m % s.dri == 0) {
      w.flush();
      b.push_back(0xFF);
      b.push_back((uint8_t)(0xD0 + (rst++ & 7)));
      pY = pCb = pCr = 0;
    }
    for (int k = 0; k < hy * vy; k++, nBlock++) {
      if (s.acOverflow && nBlock == 0) {
        // DC, then ZRL x3 (AC index 1 -> 49), (13,1) stores at 62, then
        // (15,1) moves the index to 78 and stores there. EOB ends it.
        const int dc = 8 * (s.y - 128), c = category(dc);
        putSym(w, dcL, (uint8_t)c);
        if (c) w.put(magnitude(dc, c), c);
        pY = dc;
        for (int z = 0; z < 3; z++) putSym(w, acL, 0xF0);
        putSym(w, acL, 0xD1); w.put(1, 1);
        putSym(w, acL, 0xF1); w.put(1, 1);
        putSym(w, acL, 0x00);
        continue;
      }
      const bool tex = s.texture && (nBlock & 1);
      block(w, dcL, acL, pY, 8 * (s.y - 128),
            !s.yAc.empty() && (s.yAcBlocks < 0 || nBlock < s.yAcBlocks) ? s.yAc
                           : tex ? std::vector<std::pair<int, int>>{{1, 96}, {2, -64}} : none);
    }
    if (s.comps == 3) {
      block(w, dcC, acC, pCb, 8 * (s.cb - 128), none);
      block(w, dcC, acC, pCr, 8 * (s.cr - 128), none);
    }
  }
  w.flush();
  b.push_back(0xFF);
  b.push_back(0xD9);
  return b;
}

// Offset of the 0xFF of the nth (0-based) segment with this marker, walking
// segment lengths from SOI so entropy data is never mistaken for a marker.
// Returns 0 when it is not there.
inline size_t jpegSegment(const Bytes& b, uint8_t marker, int nth = 0) {
  size_t p = 2;
  while (p + 4 <= b.size() && b[p] == 0xFF) {
    if (b[p + 1] == marker && nth-- == 0) return p;
    if (b[p + 1] == 0xDA || b[p + 1] == 0xD9) return 0;
    p += 2 + (((size_t)b[p + 2] << 8) | b[p + 3]);
  }
  return 0;
}

inline void setLen(Bytes& b, size_t segOff, uint16_t len) {
  b[segOff + 2] = (uint8_t)(len >> 8);
  b[segOff + 3] = (uint8_t)len;
}

}  // namespace jpegb
