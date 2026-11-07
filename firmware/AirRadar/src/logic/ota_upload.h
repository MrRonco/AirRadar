// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ota_upload.h — the /update request as one transaction (review R2-S1).
//
// WebServer's multipart parser calls the upload handler START, WRITE*, END
// for EVERY file part of a request, and nothing limited how many there were.
// The handler used to commit at each part's END. So part 1 = the public
// signed release committed and selected the inactive slot for boot; part 2
// then began a new update INTO THAT SAME SLOT (the next-update partition is
// always "the one not running"), wrote its bytes, failed its signature and
// was aborted -- but the boot selection stood, and the next reset ran the
// unsigned image.
//
// Two rules close it:
//   1. Exactly one file part per request. A second START in the same request
//      refuses the whole update.
//   2. Nothing is committed at a part's END. The part is framed and its
//      signature verified there; the commit (which is what selects the boot
//      partition) happens only in the request's done handler, after the parse
//      completed, and only for a single verified part. Any failure aborts,
//      so otadata is never touched.
//   3. (R3-S2) No update starts while the running image is still on rollback
//      probation (PENDING_VERIFY): Update.begin() writes the slot it came
//      from, which is what a reset in the window boots. The signature gates
//      the commit, not the writes, so an unsigned image placed there would
//      run. OtaUploadOps::allowed says no, and begin() is never called.
//
// The flash, hash and verifier are reached through OtaUploadOps so the
// state machine can be driven on the host with a model of the core's Update.
// Plain C++17, no Arduino types.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "ota_frame.h"

struct OtaUploadOps {
  void* ctx;
  bool (*begin)(void* ctx);                                   // Update.begin(); hash reset
  bool (*write)(void* ctx, const uint8_t* p, size_t n);       // image bytes -> flash + hash
  bool (*verify)(void* ctx, const uint8_t* sigBlock, size_t n);  // finalise hash, check signature
  bool (*commit)(void* ctx);                                  // Update.end(true): selects boot slot
  void (*abort)(void* ctx);                                   // Update.abort()
  bool (*allowed)(void* ctx);  // may an update start now? null = always (R3-S2)
};

enum OtaReqState {
  OTA_REQ_IDLE,
  OTA_REQ_RECEIVING,   // one part begun, bytes flowing
  OTA_REQ_VERIFIED,    // part ended, signature good, NOT committed
  OTA_REQ_FAILED,      // aborted; the reason is in err
};

enum OtaReqResult {
  OTA_REQ_NONE,        // no file part began in this request
  OTA_REQ_COMMITTED,   // the one part verified and is now the boot image
  OTA_REQ_REJECTED,    // something failed; the running image and otadata are untouched
};

struct OtaReq {
  uint32_t    serial;     // which HTTP request this belongs to (0 = none)
  unsigned    parts;
  OtaReqState st;
  const char* err;
  bool        probation;  // refused because the running image is not confirmed
  OtaFrame    frame;
};

void otaReqInit(OtaReq* r);
// A file part starts in request `serial`. False = the part is refused (a
// second part, or r->probation): the caller must close the connection.
bool otaReqPartStart(OtaReq* r, uint32_t serial, const OtaUploadOps& ops);
void otaReqPartWrite(OtaReq* r, uint32_t serial, const uint8_t* p, size_t n,
                     const OtaUploadOps& ops);
// Frames and verifies; never commits.
void otaReqPartEnd(OtaReq* r, uint32_t serial, size_t sigBytes, const OtaUploadOps& ops);
void otaReqPartAborted(OtaReq* r, uint32_t serial, const OtaUploadOps& ops);
// The request's done handler: commit only a single verified part.
OtaReqResult otaReqFinish(OtaReq* r, uint32_t serial, const OtaUploadOps& ops);
