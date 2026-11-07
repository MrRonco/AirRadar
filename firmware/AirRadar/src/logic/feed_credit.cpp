// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// feed_credit.cpp — see feed_credit.h.
#include "feed_credit.h"
#include "../config.h"

// One static literal, so the same answer is always the same pointer.
static const char kCloudCredit[] = AR_CLOUD_CREDIT;

const char* feedCreditPanel(bool feedIsLocal) {
  return feedCreditOwed(feedIsLocal) ? kCloudCredit : nullptr;
}

bool feedCreditOwed(bool feedIsLocal) { return !feedIsLocal; }
