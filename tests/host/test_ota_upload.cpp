// Host tests for logic/ota_upload (review R2-S1). The flash is the reviewer's
// model (scratch/sec-r2/ota/sim.cpp: private working notes, not published),
// built from the 3.3.10 core source:
// Update.begin() always targets the slot the running image is NOT in and
// clears it, write() appends to it, and end(true) -- commit -- is what calls
// esp_ota_set_boot_partition. The verifier is modelled as a magic prefix:
// the real RSA path is test_ota_frame.cpp's business.
#include "minitest.h"
#include "logic/ota_upload.h"
#include <string.h>
#include <vector>

typedef std::vector<uint8_t> Bytes;

struct Flash {
  Bytes slot[2];
  int running = 0, boot = 0;
  bool updating = false;
  int begins = 0, commits = 0, aborts = 0;
  bool failCommit = false;
  // Rollback probation (review R3-S2): after a commit and a reboot the new
  // image runs PENDING_VERIFY; a reset before it is marked valid boots the
  // slot it came from. That slot is exactly the one Update.begin() targets.
  bool pendingVerify = false;
  int  prevSlot = 0;
  void reboot() {                           // reset after a commit
    if (boot != running) { prevSlot = running; running = boot; pendingVerify = true; }
  }
  void resetInProbation() {                 // the bootloader's rollback
    if (pendingVerify) { running = boot = prevSlot; pendingVerify = false; }
  }
};

static bool fBegin(void* c) {
  Flash* f = (Flash*)c;
  if (f->updating) return false;
  f->updating = true;
  f->begins++;
  f->slot[1 - f->running].clear();
  return true;
}
static bool fWrite(void* c, const uint8_t* p, size_t n) {
  Flash* f = (Flash*)c;
  if (!f->updating) return false;
  Bytes& s = f->slot[1 - f->running];
  s.insert(s.end(), p, p + n);
  return true;
}
static bool fVerify(void*, const uint8_t* sig, size_t) { return !memcmp(sig, "RELEASE-SIGNED", 14); }
static bool fCommit(void* c) {
  Flash* f = (Flash*)c;
  if (!f->updating || f->failCommit) return false;
  f->boot = 1 - f->running;                 // esp_ota_set_boot_partition
  f->updating = false;
  f->commits++;
  return true;
}
static bool fAllowed(void* c) { return !((Flash*)c)->pendingVerify; }
static void fAbort(void* c) {
  Flash* f = (Flash*)c;
  if (f->updating) f->aborts++;
  f->updating = false;
}

static Bytes image(uint8_t tag, size_t n) { Bytes v(n, tag); v[0] = 0xE9; return v; }
static Bytes withSig(Bytes img, const char* sig) {
  Bytes b(OTA_SIG_BLOCK, 0);
  memcpy(b.data(), sig, strlen(sig));
  img.insert(img.end(), b.begin(), b.end());
  return img;
}

struct Rig {
  Flash f;
  OtaUploadOps ops;
  OtaReq r;
  Rig() {
    ops = {&f, fBegin, fWrite, fVerify, fCommit, fAbort, fAllowed};
    otaReqInit(&r);
    f.slot[0] = image('A', 100000);
  }
  // One multipart file part, the way WebServer::_parseForm drives it.
  bool part(uint32_t serial, const Bytes& body) {
    if (!otaReqPartStart(&r, serial, ops)) return false;
    for (size_t i = 0; i < body.size(); i += 1436)
      otaReqPartWrite(&r, serial, body.data() + i, body.size() - i < 1436 ? body.size() - i : 1436, ops);
    otaReqPartEnd(&r, serial, 384, ops);
    return true;
  }
};

TEST(single_signed_part_commits_only_at_finish) {
  Rig g;
  CHECK(g.part(7, withSig(image('R', 50000), "RELEASE-SIGNED")));
  CHECK_EQ(g.f.commits, 0);                 // nothing selected at part END
  CHECK_EQ(g.f.boot, 0);
  CHECK_EQ(otaReqFinish(&g.r, 7, g.ops), OTA_REQ_COMMITTED);
  CHECK_EQ(g.f.commits, 1);
  CHECK_EQ(g.f.boot, 1);
  CHECK_EQ(g.f.slot[1][1], 'R');
  CHECK_EQ(g.f.slot[1].size(), (size_t)50000);   // the signature block never reached flash
}

// The reviewer's attack: signed release first, then an unsigned image.
TEST(second_file_part_refuses_the_whole_update) {
  Rig g;
  CHECK(g.part(9, withSig(image('R', 50000), "RELEASE-SIGNED")));
  CHECK(!g.part(9, withSig(image('X', 60000), "not-a-signature")));   // refused at START
  CHECK_EQ(otaReqFinish(&g.r, 9, g.ops), OTA_REQ_REJECTED);
  CHECK_EQ(g.f.commits, 0);
  CHECK_EQ(g.f.boot, 0);                    // otadata untouched: still boots the running image
  CHECK_EQ(g.f.begins, 1);                  // the second part never began a write
  CHECK(g.r.err && strstr(g.r.err, "one file"));
}

TEST(second_part_refused_in_either_order) {
  Rig g;
  CHECK(g.part(3, withSig(image('X', 60000), "junk")));
  CHECK(!g.part(3, withSig(image('R', 50000), "RELEASE-SIGNED")));
  CHECK_EQ(otaReqFinish(&g.r, 3, g.ops), OTA_REQ_REJECTED);
  CHECK_EQ(g.f.commits, 0);
  CHECK_EQ(g.f.boot, 0);
}

TEST(unsigned_and_short_parts_rejected) {
  Rig g;
  CHECK(g.part(1, withSig(image('X', 60000), "junk")));
  CHECK_EQ(otaReqFinish(&g.r, 1, g.ops), OTA_REQ_REJECTED);
  CHECK(g.part(2, image('X', 60000)));                         // no signature block at all
  CHECK_EQ(otaReqFinish(&g.r, 2, g.ops), OTA_REQ_REJECTED);
  CHECK(g.part(3, Bytes(100, 0xE9)));                          // too short
  CHECK_EQ(otaReqFinish(&g.r, 3, g.ops), OTA_REQ_REJECTED);
  CHECK_EQ(g.f.commits, 0);
  CHECK_EQ(g.f.boot, 0);
}

TEST(no_part_in_this_request_is_none) {
  Rig g;
  CHECK_EQ(otaReqFinish(&g.r, 5, g.ops), OTA_REQ_NONE);
  CHECK(g.part(5, withSig(image('R', 50000), "RELEASE-SIGNED")));
  CHECK_EQ(otaReqFinish(&g.r, 6, g.ops), OTA_REQ_NONE);        // another request's done handler
  CHECK_EQ(g.f.commits, 0);
}

// A request whose multipart parse failed never reaches its done handler. The
// next request must start clean, and the stale verified part must never be
// committed by anyone.
TEST(abandoned_request_is_never_committed_later) {
  Rig g;
  CHECK(g.part(11, withSig(image('R', 50000), "RELEASE-SIGNED")));
  // ...parse of request 11 fails, no finish...
  CHECK(g.part(12, withSig(image('X', 60000), "junk")));
  CHECK_EQ(otaReqFinish(&g.r, 12, g.ops), OTA_REQ_REJECTED);
  CHECK_EQ(otaReqFinish(&g.r, 11, g.ops), OTA_REQ_NONE);
  CHECK_EQ(g.f.commits, 0);
  CHECK_EQ(g.f.boot, 0);
  CHECK(g.part(13, withSig(image('R', 50000), "RELEASE-SIGNED")));
  CHECK_EQ(otaReqFinish(&g.r, 13, g.ops), OTA_REQ_COMMITTED);
  CHECK_EQ(g.f.boot, 1);
}

TEST(writes_from_another_request_are_ignored) {
  Rig g;
  CHECK(otaReqPartStart(&g.r, 20, g.ops));
  const Bytes junk(4096, 'Z');
  otaReqPartWrite(&g.r, 21, junk.data(), junk.size(), g.ops);
  otaReqPartEnd(&g.r, 21, 384, g.ops);
  CHECK(g.f.slot[1].empty());
  CHECK_EQ(g.r.st, OTA_REQ_RECEIVING);
}

TEST(client_abort_and_unended_part_rejected) {
  Rig g;
  CHECK(otaReqPartStart(&g.r, 30, g.ops));
  otaReqPartAborted(&g.r, 30, g.ops);
  CHECK_EQ(otaReqFinish(&g.r, 30, g.ops), OTA_REQ_REJECTED);
  CHECK(otaReqPartStart(&g.r, 31, g.ops));                     // began, never ended
  const Bytes b = withSig(image('R', 50000), "RELEASE-SIGNED");
  otaReqPartWrite(&g.r, 31, b.data(), b.size(), g.ops);
  CHECK_EQ(otaReqFinish(&g.r, 31, g.ops), OTA_REQ_REJECTED);
  CHECK_EQ(g.f.commits, 0);
  CHECK(!g.f.updating);
}

static bool fBeginFail(void*) { return false; }   // e.g. no OTA partition

TEST(begin_or_commit_failure_rejected) {
  Rig g;
  g.ops.begin = fBeginFail;
  CHECK(otaReqPartStart(&g.r, 40, g.ops));
  CHECK_EQ(g.r.st, OTA_REQ_FAILED);
  CHECK_EQ(otaReqFinish(&g.r, 40, g.ops), OTA_REQ_REJECTED);
  Rig h;
  h.f.failCommit = true;
  CHECK(h.part(41, withSig(image('R', 50000), "RELEASE-SIGNED")));
  CHECK_EQ(otaReqFinish(&h.r, 41, h.ops), OTA_REQ_REJECTED);
  CHECK_EQ(h.f.boot, 0);
}

static bool fWriteFail(void*, const uint8_t*, size_t) { return false; }

TEST(flash_write_failure_rejected) {
  Rig g;
  g.ops.write = fWriteFail;
  CHECK(g.part(50, withSig(image('R', 50000), "RELEASE-SIGNED")));
  CHECK_EQ(otaReqFinish(&g.r, 50, g.ops), OTA_REQ_REJECTED);
  CHECK_EQ(g.f.commits, 0);
}

// --- review R3-S2 -------------------------------------------------------------
// The reviewer's model, section 8: install the public signed release, then,
// while it is still on probation, upload an unsigned image. Its bytes went
// into the slot a reset rolls back to -- the signature check gates the
// commit, not the writes -- and the reset then booted it.
TEST(no_upload_while_the_running_image_is_on_probation) {
  Rig g;
  CHECK(g.part(1, withSig(image('R', 60000), "RELEASE-SIGNED")));
  CHECK_EQ(otaReqFinish(&g.r, 1, g.ops), OTA_REQ_COMMITTED);
  g.f.reboot();                                   // now running 'R' on probation, slot 0 = 'A'
  CHECK(g.f.pendingVerify);
  const Bytes before = g.f.slot[0];
  const int beginsBefore = g.f.begins;

  CHECK(!g.part(2, withSig(image('X', 60000), "attacker")));   // refused at START
  CHECK(g.r.probation);
  CHECK(g.r.err != nullptr);
  CHECK_EQ(g.f.begins, beginsBefore);             // Update.begin never ran
  CHECK(g.f.slot[0] == before);                   // rollback target byte-identical
  CHECK_EQ(otaReqFinish(&g.r, 2, g.ops), OTA_REQ_REJECTED);

  g.f.resetInProbation();                         // hostile reset inside the window
  CHECK_EQ(g.f.running, 0);
  CHECK_EQ(g.f.slot[g.f.running][1], 'A');        // the trusted build, never 'X'
}

// Even a correctly signed image waits: probation must end before the slot
// it would roll back to may be touched.
TEST(a_signed_upload_also_waits_for_confirmation) {
  Rig g;
  g.f.pendingVerify = true;
  const Bytes before = g.f.slot[1];
  CHECK(!g.part(5, withSig(image('S', 50000), "RELEASE-SIGNED")));
  CHECK(g.r.probation);
  CHECK(g.f.slot[1] == before);
  g.f.pendingVerify = false;                      // confirmed
  CHECK(g.part(6, withSig(image('S', 50000), "RELEASE-SIGNED")));
  CHECK(!g.r.probation);
  CHECK_EQ(otaReqFinish(&g.r, 6, g.ops), OTA_REQ_COMMITTED);
}

// A null precondition means "always allowed", for callers with no probation.
TEST(no_precondition_means_allowed) {
  Rig g;
  g.ops.allowed = nullptr;
  g.f.pendingVerify = true;
  CHECK(g.part(9, withSig(image('S', 50000), "RELEASE-SIGNED")));
}
