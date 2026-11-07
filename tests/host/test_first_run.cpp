// Host tests for logic/first_run: the guided first run on an erased panel.
// The owner's findings: the keyboard's close key skipped Wi-Fi setup into the
// UI, and nothing ever asked for a location.
#include "minitest.h"
#include "logic/first_run.h"
#include "config.h"
#include <math.h>

static FirstRunFacts facts(bool wifi, bool loc, bool pass) { return {wifi, loc, pass}; }
static const FirstRunFacts kErased = {false, false, false};

TEST(fr_zero_zero_and_garbage_are_not_a_location) {
  CHECK(!firstRunLocationSet(AR_DEFAULT_LAT, AR_DEFAULT_LON));   // an erased panel
  CHECK(!firstRunLocationSet(0.0, 0.0));
  CHECK(!firstRunLocationSet(-0.0, 0.0));
  CHECK(!firstRunLocationSet(NAN, 12.0));
  CHECK(!firstRunLocationSet(12.0, NAN));
  CHECK(!firstRunLocationSet(INFINITY, 12.0));
  CHECK(!firstRunLocationSet(90.5, 12.0));
  CHECK(!firstRunLocationSet(12.0, -180.5));
  CHECK(firstRunLocationSet(12.5, 0.0));          // on the prime meridian
  CHECK(firstRunLocationSet(0.0, -45.25));        // on the equator
  CHECK(firstRunLocationSet(1e-7, 0.0));          // only exactly 0,0 is unset
  CHECK(firstRunLocationSet(-90.0, 180.0));
}

// Where a boot begins.
TEST(fr_start_by_what_is_stored) {
  CHECK_EQ(firstRunStart(kErased), FR_WIFI);
  CHECK_EQ(firstRunStart(facts(true, false, false)), FR_LOCATION);   // Wi-Fi, no coords
  CHECK_EQ(firstRunStart(facts(true, true, false)), FR_OFF);         // upgraded v7.2.6
  CHECK_EQ(firstRunStart(facts(true, true, true)), FR_OFF);
  CHECK_EQ(firstRunStart(facts(false, true, true)), FR_WIFI);        // Wi-Fi forgotten
}

// The whole sequence on an erased panel, with the facts changing as the
// steps succeed.
TEST(fr_erased_panel_walks_every_step) {
  FirstRunFacts f = kErased;
  FirstRunStep s = firstRunStart(f);
  CHECK_EQ(s, FR_WIFI);
  CHECK_EQ(firstRunNext(s, FRE_COMPLETED, f), FR_WIFI);   // not connected yet
  f.wifiStored = true;
  s = firstRunNext(s, FRE_COMPLETED, f);
  CHECK_EQ(s, FR_LOCATION);
  CHECK_EQ(firstRunNext(s, FRE_COMPLETED, f), FR_LOCATION); // nothing saved yet
  f.locationSet = true;
  s = firstRunNext(s, FRE_COMPLETED, f);
  CHECK_EQ(s, FR_PASSWORD);
  s = firstRunNext(s, FRE_SKIPPED, f);
  CHECK_EQ(s, FR_FEEDER);
  s = firstRunNext(s, FRE_SKIPPED, f);
  CHECK_EQ(s, FR_DONE);
  CHECK_EQ(firstRunNext(FR_PASSWORD, FRE_COMPLETED, f), FR_FEEDER);
  CHECK_EQ(firstRunNext(FR_FEEDER, FRE_COMPLETED, f), FR_DONE);
}

// Close goes back one step, and never out of the sequence.
TEST(fr_back_goes_back_one_step) {
  const FirstRunFacts f = facts(true, true, false);
  CHECK_EQ(firstRunNext(FR_WIFI, FRE_BACK, kErased), FR_WIFI);   // first step: stay
  CHECK_EQ(firstRunNext(FR_WIFI, FRE_BACK, f), FR_WIFI);
  CHECK_EQ(firstRunNext(FR_LOCATION, FRE_BACK, f), FR_WIFI);
  CHECK_EQ(firstRunNext(FR_PASSWORD, FRE_BACK, f), FR_LOCATION);
  CHECK_EQ(firstRunNext(FR_FEEDER, FRE_BACK, f), FR_PASSWORD);
  // with a password already set its step is not in the sequence
  CHECK_EQ(firstRunNext(FR_FEEDER, FRE_BACK, facts(true, true, true)), FR_LOCATION);
}

TEST(fr_required_steps_cannot_be_skipped) {
  CHECK_EQ(firstRunNext(FR_WIFI, FRE_SKIPPED, kErased), FR_WIFI);
  CHECK_EQ(firstRunNext(FR_WIFI, FRE_SKIPPED, facts(true, false, false)), FR_WIFI);
  CHECK_EQ(firstRunNext(FR_LOCATION, FRE_SKIPPED, facts(true, false, false)), FR_LOCATION);
  CHECK_EQ(firstRunNext(FR_LOCATION, FRE_SKIPPED, facts(true, true, false)), FR_LOCATION);
  CHECK_EQ(firstRunNext(FR_FEEDER, (FirstRunEvent)9, kErased), FR_FEEDER);  // unknown: stay
}

// A password that already exists (Wi-Fi forgotten from the console, which
// needs one) is not asked for again: no step can quietly replace or clear it.
TEST(fr_existing_password_step_is_left_out) {
  const FirstRunFacts f = facts(true, true, true);
  CHECK_EQ(firstRunNext(FR_LOCATION, FRE_COMPLETED, f), FR_FEEDER);
  int i = 0, n = 0;
  CHECK(firstRunProgress(FR_FEEDER, f, &i, &n));
  CHECK_EQ(i, 3);
  CHECK_EQ(n, 3);
}

// Review C-L1. The facts are re-read at every decision, and a password set
// at step 3 removed its own step from the sequence: the feeder step read
// "SETUP 3 OF 3" after "3 OF 4", and Back skipped the step just completed.
// The run keeps the shape it started with; Wi-Fi and the location stay live.
TEST(fr_the_sequence_keeps_its_shape_for_the_run) {
  const FirstRunFacts start = facts(true, true, false);
  const FirstRunFacts live = firstRunLive(start, facts(true, true, true));
  int i = 0, n = 0;
  CHECK(firstRunProgress(FR_FEEDER, live, &i, &n));
  CHECK_EQ(i, 4);
  CHECK_EQ(n, 4);
  CHECK_EQ(firstRunNext(FR_FEEDER, FRE_BACK, live), FR_PASSWORD);
  // and a run that started with a password stays three steps
  const FirstRunFacts had = firstRunLive(facts(false, true, true), facts(true, true, true));
  CHECK(firstRunProgress(FR_FEEDER, had, &i, &n));
  CHECK_EQ(n, 3);
  // Wi-Fi and the location are read live
  const FirstRunFacts l2 = firstRunLive(kErased, facts(true, false, false));
  CHECK(l2.wifiStored);
  CHECK(!l2.locationSet);
  CHECK(firstRunLive(kErased, facts(true, true, true)).locationSet);
  CHECK(!firstRunLive(kErased, facts(true, true, true)).passwordSet);
}

// Review C-L4. Rule 14 on the optional steps, in the logic layer: a blank
// entry is a Skip, never a write. On the settings screen the same password
// editor turns the password OFF for a blank, so here a blank must never
// reach the apply function. Required steps never skip.
TEST(fr_a_blank_optional_entry_is_a_skip) {
  for (FirstRunStep st : {FR_PASSWORD, FR_FEEDER}) {
    CHECK(firstRunFieldSkips(st, ""));
    CHECK(firstRunFieldSkips(st, " "));
    CHECK(firstRunFieldSkips(st, " \t  "));
    CHECK(firstRunFieldSkips(st, nullptr));
    CHECK(!firstRunFieldSkips(st, "a"));
    CHECK(!firstRunFieldSkips(st, "  a "));
    CHECK(!firstRunFieldSkips(st, "-"));
  }
  for (FirstRunStep st : {FR_OFF, FR_WIFI, FR_LOCATION, FR_DONE}) {
    CHECK(!firstRunFieldSkips(st, ""));
    CHECK(!firstRunFieldSkips(st, nullptr));
  }
}

// Belt and braces: even an optional step's success cannot end the run while
// a required fact is missing; it goes to the step that supplies it.
TEST(fr_done_needs_wifi_and_a_location) {
  CHECK_EQ(firstRunNext(FR_FEEDER, FRE_SKIPPED, facts(true, false, false)), FR_LOCATION);
  CHECK_EQ(firstRunNext(FR_FEEDER, FRE_COMPLETED, facts(false, true, false)), FR_WIFI);
  CHECK_EQ(firstRunNext(FR_PASSWORD, FRE_SKIPPED, facts(false, false, false)), FR_WIFI);
  CHECK_EQ(firstRunNext(FR_LOCATION, FRE_COMPLETED, facts(false, true, false)), FR_WIFI);
}

TEST(fr_off_and_done_ignore_events) {
  for (FirstRunEvent e : {FRE_COMPLETED, FRE_SKIPPED, FRE_BACK}) {
    CHECK_EQ(firstRunNext(FR_OFF, e, kErased), FR_OFF);
    CHECK_EQ(firstRunNext(FR_DONE, e, kErased), FR_DONE);
    CHECK_EQ(firstRunNext((FirstRunStep)42, e, kErased), FR_OFF);
  }
}

TEST(fr_active_and_optional) {
  CHECK(!firstRunActive(FR_OFF));
  CHECK(firstRunActive(FR_WIFI));
  CHECK(firstRunActive(FR_LOCATION));
  CHECK(firstRunActive(FR_PASSWORD));
  CHECK(firstRunActive(FR_FEEDER));
  CHECK(!firstRunActive(FR_DONE));
  CHECK(!firstRunOptional(FR_WIFI));
  CHECK(!firstRunOptional(FR_LOCATION));
  CHECK(firstRunOptional(FR_PASSWORD));
  CHECK(firstRunOptional(FR_FEEDER));
  CHECK(!firstRunOptional(FR_DONE));
}

TEST(fr_progress_counts_the_sequence) {
  const FirstRunStep steps[] = {FR_WIFI, FR_LOCATION, FR_PASSWORD, FR_FEEDER};
  for (int k = 0; k < 4; k++) {
    int i = 0, n = 0;
    CHECK(firstRunProgress(steps[k], kErased, &i, &n));
    CHECK_EQ(i, k + 1);
    CHECK_EQ(n, 4);
  }
  int i = 7, n = 7;
  CHECK(!firstRunProgress(FR_OFF, kErased, &i, &n));
  CHECK(!firstRunProgress(FR_DONE, kErased, &i, &n));
  CHECK(!firstRunProgress(FR_PASSWORD, facts(true, true, true), &i, &n));  // not in it
  CHECK_EQ(i, 7);
}

// Review C-M1 / S-L2. An event belongs to the step that raised it. A Wi-Fi
// connect that completed after the user had moved on (NEXT pressed while
// "Connecting..." was up) pushed whatever step was showing: the location step
// to the password editor without a SAVE, the feeder step to the main screen,
// and what had been typed was lost.
TEST(fr_an_event_from_another_step_is_ignored) {
  const FirstRunFacts f = facts(true, true, false);
  for (FirstRunEvent e : {FRE_COMPLETED, FRE_SKIPPED, FRE_BACK}) {
    CHECK_EQ(firstRunNextFrom(FR_LOCATION, FR_WIFI, e, f), FR_LOCATION);
    CHECK_EQ(firstRunNextFrom(FR_PASSWORD, FR_WIFI, e, f), FR_PASSWORD);
    CHECK_EQ(firstRunNextFrom(FR_FEEDER, FR_WIFI, e, f), FR_FEEDER);
    CHECK_EQ(firstRunNextFrom(FR_FEEDER, FR_LOCATION, e, f), FR_FEEDER);
    CHECK_EQ(firstRunNextFrom(FR_WIFI, FR_PASSWORD, e, f), FR_WIFI);
  }
  // From the step that is showing, it is the ordinary transition.
  CHECK_EQ(firstRunNextFrom(FR_WIFI, FR_WIFI, FRE_COMPLETED, f), FR_LOCATION);
  CHECK_EQ(firstRunNextFrom(FR_LOCATION, FR_LOCATION, FRE_BACK, f), FR_WIFI);
  CHECK_EQ(firstRunNextFrom(FR_FEEDER, FR_FEEDER, FRE_SKIPPED, f), FR_DONE);
  // And a late event outside a run starts nothing.
  CHECK_EQ(firstRunNextFrom(FR_OFF, FR_WIFI, FRE_COMPLETED, f), FR_OFF);
  CHECK_EQ(firstRunNextFrom(FR_DONE, FR_FEEDER, FRE_COMPLETED, f), FR_DONE);
}

// Every sequence of up to seven moves, from every start and every set of
// facts. A move is one of the three events, or a success: the current step's
// fact becomes true (the network connected, the location was saved) and then
// COMPLETED, as the UI does -- or a late COMPLETED from the Wi-Fi step, which
// must change nothing unless Wi-Fi is the step showing. The run never ends
// without Wi-Fi and a location, Back never leaves it, and it never falls out
// to FR_OFF.
TEST(fr_no_event_sequence_reaches_main_early) {
  int walks = 0, done = 0;
  for (int fb = 0; fb < 8; fb++) {
    const FirstRunFacts f0 = facts(fb & 1, fb & 2, fb & 4);
    const FirstRunStep start = firstRunStart(f0);
    if (!firstRunActive(start)) continue;
    int seq = 1;
    for (int len = 0; len < 7; len++) seq *= 5;
    for (int code = 0; code < seq; code++) {
      FirstRunFacts f = f0;
      FirstRunStep s = start;
      int c = code;
      for (int k = 0; k < 7 && firstRunActive(s); k++, c /= 5) {
        const int m = c % 5;
        FirstRunEvent e = (FirstRunEvent)(m >= 3 ? FRE_COMPLETED : m);
        if (m == 3) {
          if (s == FR_WIFI) f.wifiStored = true;
          if (s == FR_LOCATION) f.locationSet = true;
        }
        if (m == 4) {                    // the late connect: stores Wi-Fi
          f.wifiStored = true;
          const FirstRunStep n = firstRunNextFrom(s, FR_WIFI, e, f);
          if (s != FR_WIFI && n != s)
            minitest::fail(__FILE__, __LINE__, "a late Wi-Fi event moved another step");
          s = n;
          continue;
        }
        const FirstRunStep n = firstRunNextFrom(s, s, e, f);
        if (n == FR_OFF) minitest::fail(__FILE__, __LINE__, "fell out of the run");
        if (e == FRE_BACK && !firstRunActive(n))
          minitest::fail(__FILE__, __LINE__, "Back left the run");
        s = n;
      }
      walks++;
      if (s == FR_DONE) {
        done++;
        if (!f.wifiStored || !f.locationSet)
          minitest::fail(__FILE__, __LINE__, "main screen without Wi-Fi and a location");
      }
    }
  }
  CHECK(walks > 0);
  CHECK(done > 0);   // and the run does end, once the facts allow it
}
