// Host tests for logic/ota_frame: the signed-OTA framing (review S7b). The
// crypto is OpenSSL here and the core's UpdaterRSAVerifier on the device;
// what is under test is that exactly the image bytes reach flash and the
// hash, at any chunking, and that only a well-formed signature block is
// handed to the verifier.
#include "minitest.h"
#include "logic/ota_frame.h"
#include <openssl/evp.h>
#include <openssl/rsa.h>
#include <random>
#include <vector>

typedef std::vector<uint8_t> Bytes;

static EVP_PKEY* keygen() {
  return EVP_PKEY_Q_keygen(nullptr, nullptr, "RSA", (size_t)3072);
}
static EVP_PKEY* keyA() { static EVP_PKEY* k = keygen(); return k; }
static EVP_PKEY* keyB() { static EVP_PKEY* k = keygen(); return k; }

static void pss(EVP_PKEY_CTX* pc) {
  EVP_PKEY_CTX_set_rsa_padding(pc, RSA_PKCS1_PSS_PADDING);
  EVP_PKEY_CTX_set_rsa_pss_saltlen(pc, RSA_PSS_SALTLEN_MAX);   // bin_signing.py
}

// What tools/ota-sign.sh writes: image || RSA-PSS-SHA256 || zeros to 512.
static Bytes sign(const Bytes& img, EVP_PKEY* k) {
  EVP_MD_CTX* md = EVP_MD_CTX_new();
  EVP_PKEY_CTX* pc = nullptr;
  EVP_DigestSignInit(md, &pc, EVP_sha256(), nullptr, k);
  pss(pc);
  size_t n = 0;
  EVP_DigestSign(md, nullptr, &n, img.data(), img.size());
  Bytes sig(n);
  EVP_DigestSign(md, sig.data(), &n, img.data(), img.size());
  EVP_MD_CTX_free(md);
  Bytes out = img;
  out.insert(out.end(), sig.begin(), sig.end());
  out.resize(img.size() + OTA_SIG_BLOCK, 0);
  return out;
}

// The device's check: SHA-256 over the emitted bytes, PSS verify, max salt.
static bool verify(const Bytes& emitted, const uint8_t* sig, EVP_PKEY* k) {
  unsigned char dg[32];
  unsigned dl = 0;
  EVP_Digest(emitted.data(), emitted.size(), dg, &dl, EVP_sha256(), nullptr);
  EVP_PKEY_CTX* pc = EVP_PKEY_CTX_new(k, nullptr);
  EVP_PKEY_verify_init(pc);
  pss(pc);
  EVP_PKEY_CTX_set_signature_md(pc, EVP_sha256());
  const int ok = EVP_PKEY_verify(pc, sig, 384, dg, dl);
  EVP_PKEY_CTX_free(pc);
  return ok == 1;
}

static Bytes image(size_t n, unsigned seed) {
  std::mt19937 r(seed);
  Bytes b(n);
  for (auto& x : b) x = (uint8_t)r();
  b[0] = 0xE9;
  return b;
}

static bool collect(void* ctx, const uint8_t* p, size_t n) {
  Bytes* b = (Bytes*)ctx;
  b->insert(b->end(), p, p + n);
  return true;
}

struct Run { OtaFrameResult res; Bytes emitted; bool sigOk; };

// Feed `upload` in `chunk`-sized pieces, then decide as svc/ota.cpp does.
static Run upload(const Bytes& up, size_t chunk, EVP_PKEY* trusted) {
  OtaFrame f;
  otaFrameInit(&f);
  Run r{OTA_FRAME_OK, {}, false};
  for (size_t i = 0; i < up.size(); i += chunk) {
    const size_t n = up.size() - i < chunk ? up.size() - i : chunk;
    otaFrameFeed(&f, up.data() + i, n, collect, &r.emitted);
  }
  const uint8_t* sig = nullptr;
  uint64_t len = 0;
  r.res = otaFrameFinish(&f, 384, &sig, &len);
  if (r.res == OTA_FRAME_OK) {
    CHECK_EQ(len, (uint64_t)r.emitted.size());
    r.sigOk = verify(r.emitted, sig, trusted);
  }
  return r;
}

TEST(valid_signature_accepted_at_any_chunking) {
  const Bytes img = image(70001, 1);
  const Bytes up = sign(img, keyA());
  for (size_t chunk : {(size_t)1436, (size_t)1, (size_t)7, (size_t)511, (size_t)512,
                       (size_t)513, (size_t)4096, up.size()}) {
    Run r = upload(up, chunk, keyA());
    CHECK_EQ(r.res, OTA_FRAME_OK);
    CHECK(r.emitted == img);          // exactly the image reaches flash and hash
    CHECK(r.sigOk);
  }
}

TEST(wrong_key_rejected) {
  const Bytes up = sign(image(50000, 2), keyB());
  Run r = upload(up, 1436, keyA());
  CHECK_EQ(r.res, OTA_FRAME_OK);      // well-formed, but by the wrong key
  CHECK(!r.sigOk);
}

TEST(unsigned_image_rejected) {
  // A plain build: its last 512 bytes are code and the SHA-256 digest esptool
  // appends, not a signature block.
  Run r = upload(image(60000, 3), 1436, keyA());
  CHECK(r.res != OTA_FRAME_OK || !r.sigOk);
  CHECK_EQ(r.res, OTA_FRAME_BAD_PADDING);
}

TEST(truncated_signature_rejected) {
  const Bytes up = sign(image(50000, 4), keyA());
  for (size_t cut : {(size_t)1, (size_t)100, (size_t)128, (size_t)129, (size_t)300}) {
    Bytes t(up.begin(), up.end() - (long)cut);
    Run r = upload(t, 1436, keyA());
    CHECK(r.res != OTA_FRAME_OK || !r.sigOk);
  }
}

TEST(tampered_image_rejected) {
  Bytes up = sign(image(50000, 5), keyA());
  up[1234] ^= 0x01;
  Run r = upload(up, 1436, keyA());
  CHECK_EQ(r.res, OTA_FRAME_OK);
  CHECK(!r.sigOk);
}

TEST(too_short_and_empty_uploads_rejected) {
  CHECK_EQ(upload(Bytes(), 1436, keyA()).res, OTA_FRAME_TOO_SHORT);
  CHECK_EQ(upload(Bytes(OTA_SIG_BLOCK, 0), 1436, keyA()).res, OTA_FRAME_TOO_SHORT);
  CHECK_EQ(upload(Bytes(OTA_MIN_IMAGE + OTA_SIG_BLOCK - 1, 0), 64, keyA()).res,
           OTA_FRAME_TOO_SHORT);
}

static bool refuse(void*, const uint8_t*, size_t) { return false; }

TEST(flash_write_failure_stops_the_frame) {
  OtaFrame f;
  otaFrameInit(&f);
  const Bytes up = sign(image(9000, 6), keyA());
  CHECK(!otaFrameFeed(&f, up.data(), up.size(), refuse, nullptr));
  const uint8_t* sig;
  uint64_t len;
  CHECK_EQ(otaFrameFinish(&f, 384, &sig, &len), OTA_FRAME_EMIT_FAILED);
}
