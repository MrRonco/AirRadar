// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ota_upload.cpp — see ota_upload.h.
#include "ota_upload.h"
#include <string.h>

void otaReqInit(OtaReq* r) { memset(r, 0, sizeof(*r)); }

static bool emitThunk(void* ctx, const uint8_t* p, size_t n) {
  const OtaUploadOps* o = (const OtaUploadOps*)ctx;
  return o->write(o->ctx, p, n);
}

static void fail(OtaReq* r, const char* why, const OtaUploadOps& ops) {
  ops.abort(ops.ctx);
  r->st = OTA_REQ_FAILED;
  if (!r->err) r->err = why;       // keep the first reason
}

static bool mine(const OtaReq* r, uint32_t serial) { return serial && r->serial == serial; }

bool otaReqPartStart(OtaReq* r, uint32_t serial, const OtaUploadOps& ops) {
  if (mine(r, serial)) {
    // A second file part in the same request: whatever the first one was,
    // the request is no longer "one image" and nothing in it is installed.
    r->parts++;
    r->err = nullptr;
    fail(r, "only one file per upload: request refused", ops);
    return false;
  }
  // A different request. If an earlier one never reached its done handler
  // (its parse failed), its update is still open: abandon it, never commit it.
  ops.abort(ops.ctx);
  otaReqInit(r);
  r->serial = serial;
  r->parts = 1;
  // R3-S2: while the running image is on rollback probation, the slot
  // Update.begin() would write is the one a reset boots. Touch nothing.
  if (ops.allowed && !ops.allowed(ops.ctx)) {
    r->probation = true;
    r->st = OTA_REQ_FAILED;
    r->err = "the newly installed image is not confirmed yet; retry in a minute";
    return false;
  }
  otaFrameInit(&r->frame);
  if (!ops.begin(ops.ctx)) {
    fail(r, "could not start the update", ops);
    return true;                   // not a refusal: the done handler reports it
  }
  r->st = OTA_REQ_RECEIVING;
  return true;
}

void otaReqPartWrite(OtaReq* r, uint32_t serial, const uint8_t* p, size_t n,
                     const OtaUploadOps& ops) {
  if (!mine(r, serial) || r->st != OTA_REQ_RECEIVING) return;
  if (!otaFrameFeed(&r->frame, p, n, emitThunk, (void*)&ops)) fail(r, "flash write failed", ops);
}

void otaReqPartEnd(OtaReq* r, uint32_t serial, size_t sigBytes, const OtaUploadOps& ops) {
  if (!mine(r, serial) || r->st != OTA_REQ_RECEIVING) return;
  const uint8_t* sig = nullptr;
  uint64_t len = 0;
  switch (otaFrameFinish(&r->frame, sigBytes, &sig, &len)) {
    case OTA_FRAME_OK:          break;
    case OTA_FRAME_TOO_SHORT:   fail(r, "file too small to be a signed image", ops); return;
    case OTA_FRAME_BAD_PADDING: fail(r, "image is not signed (sign it with tools/ota-sign.sh)", ops); return;
    default:                    fail(r, "flash write failed", ops); return;
  }
  if (!ops.verify(ops.ctx, sig, OTA_SIG_BLOCK)) {
    fail(r, "signature does not match the release key", ops);
    return;
  }
  r->st = OTA_REQ_VERIFIED;        // verified, deliberately NOT committed
}

void otaReqPartAborted(OtaReq* r, uint32_t serial, const OtaUploadOps& ops) {
  if (mine(r, serial)) fail(r, "upload aborted by the client", ops);
}

OtaReqResult otaReqFinish(OtaReq* r, uint32_t serial, const OtaUploadOps& ops) {
  if (!mine(r, serial) || !r->parts) return OTA_REQ_NONE;
  OtaReqResult res = OTA_REQ_REJECTED;
  if (r->st == OTA_REQ_VERIFIED && r->parts == 1) {
    if (ops.commit(ops.ctx)) res = OTA_REQ_COMMITTED;
    else fail(r, "could not make the new image bootable", ops);
  } else {
    fail(r, r->st == OTA_REQ_RECEIVING ? "upload incomplete" : "rejected", ops);
  }
  r->serial = 0;                   // the transaction is over either way
  return res;
}
