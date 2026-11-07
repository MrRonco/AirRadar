// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// tls_policy.cpp — see tls_policy.h.
#include "tls_policy.h"

TlsDecision tlsDecide(bool busy, bool yieldWanted, bool essential, bool heapOk) {
  if (busy) return TLS_DENY_BUSY;
  if (essential) return TLS_GRANT;          // the feed is exempt from the floor
  if (yieldWanted) return TLS_DENY_YIELD;   // promised to the waiting feed
  return heapOk ? TLS_GRANT : TLS_DENY_HEAP;
}
