// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// feed_credit.h — which aircraft-data credit the current source owes.
//
// The cloud fallback is adsb.lol (AR_CLOUD_API), whose data is ODbL 1.0: it
// asks for a notice wherever the data is shown. The owner's decision is that
// the notice appears ONLY while the cloud is the source; a local feeder is
// the owner's own receiver and owes nobody anything, so nothing changes
// while it is in use. The texts are config.h constants (AR_CLOUD_CREDIT for
// the panel, AR_CLOUD_CREDIT_HTML for the web console's footer); this layer
// is the one place that decides which applies.
//
// feedIsLocal is g_feedIsLocal: set only on a successful apply, true at boot.
#pragma once

// The panel's credit for the aircraft on screen, or nullptr when none is
// owed. Always the same pointer for the same answer, so a caller can
// change-cache on it (CLAUDE.md rule 8).
const char* feedCreditPanel(bool feedIsLocal);

// Whether the web console's footer shows AR_CLOUD_CREDIT_HTML.
bool feedCreditOwed(bool feedIsLocal);
