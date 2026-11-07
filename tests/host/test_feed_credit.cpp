// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// Host tests for logic/feed_credit: which aircraft-data credit applies for
// the current source. adsb.lol's data is ODbL 1.0, which asks for a notice
// wherever it is shown; the owner's decision is that it appears only while
// the cloud fallback is the source. Expected values are worked out by hand
// beside each check (rule 27), never read back from the code.
#include <string.h>
#include <string>
#include "minitest.h"
#include "config.h"
#include "logic/feed_credit.h"

namespace {
// The HTML notice with its tags removed: what a reader of the footer sees.
std::string visibleText(const char* html) {
  std::string out;
  bool inTag = false;
  for (const char* p = html; *p; p++) {
    if (*p == '<') inTag = true;
    else if (*p == '>') inTag = false;
    else if (!inTag) out += *p;
  }
  return out;
}

int count(const char* hay, const char* needle) {
  int n = 0;
  for (const char* p = strstr(hay, needle); p; p = strstr(p + 1, needle)) n++;
  return n;
}
}  // namespace

// Nothing changes while the local feeder is in use: no credit, no footer.
TEST(feed_credit_local_owes_nothing) {
  CHECK(feedCreditPanel(true) == nullptr);
  CHECK(!feedCreditOwed(true));
}

// The cloud fallback is adsb.lol: the panel names it and the licence.
TEST(feed_credit_cloud_owes_the_adsb_lol_notice) {
  CHECK(feedCreditOwed(false));
  const char* p = feedCreditPanel(false);
  CHECK(p != nullptr);
  if (!p) return;
  CHECK_EQ(p, (const char*)AR_CLOUD_CREDIT);
  CHECK_EQ(std::string(p), std::string("ADS-B: adsb.lol, ODbL"));
  CHECK(strstr(p, "adsb.lol") != nullptr);
  CHECK(strstr(p, "ODbL") != nullptr);
}

// The panel copy sits in the band above the Overview card, one font_micro13
// line at a fixed 8 px advance, and must not run past the card column:
// CARD_W 168 / 8 = 21 characters at most. "ADS-B: adsb.lol, ODbL" is 21.
// 7-bit printable ASCII only (font_micro13's subset includes 0x20-0x7E).
TEST(feed_credit_panel_text_fits_the_card_column) {
  const int kAdvancePx = 8;
  const char* p = AR_CLOUD_CREDIT;
  CHECK_EQ((int)strlen(p), 21);
  CHECK((int)strlen(p) * kAdvancePx <= CARD_W);
  for (const char* c = p; *c; c++) CHECK(*c >= 0x20 && *c <= 0x7E);
}

// The footer's notice is README's and THIRD-PARTY-NOTICES' sentence, whole,
// with the two links. A static literal: one line, ASCII, no quote that could
// close an attribute, no script, and exactly the two https anchors.
TEST(feed_credit_html_is_the_documented_notice) {
  const char* h = AR_CLOUD_CREDIT_HTML;
  CHECK_EQ(visibleText(h),
           std::string("Aircraft: Contains information from adsb.lol, which is made "
                       "available under the Open Database License (ODbL) 1.0"));
  CHECK(strstr(h, "<a href='https://www.adsb.lol'>adsb.lol</a>") != nullptr);
  CHECK(strstr(h, "<a href='https://opendatacommons.org/licenses/odbl/1-0/'>"
                  "Open Database License (ODbL) 1.0</a>") != nullptr);
  CHECK_EQ(count(h, "<a "), 2);
  CHECK_EQ(count(h, "</a>"), 2);
  CHECK_EQ(count(h, "href="), 2);
  CHECK(strstr(h, "<script") == nullptr);
  CHECK(strstr(h, "\"") == nullptr);
  CHECK(strstr(h, "\n") == nullptr);
  for (const char* c = h; *c; c++) CHECK(*c >= 0x20 && *c <= 0x7E);
}
