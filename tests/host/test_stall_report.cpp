// R4-S2: /api/stalls without a password. Each recorded long pass lists the
// union bounding box of what it repainted, and a small enough box is a
// screen position relative to the scope's centre -- with the range, an
// aircraft's offset from home. Without a password the report keeps the
// per-stage counts and maxima, which say what is slow, and drops the list.
// Links the real core/stall.cpp (run_core).
#include "minitest.h"
#include "core/stall.h"
#include "core_shim.h"
#include <string>

TEST(stall_report_omits_the_boxes_on_request) {
  stallBegin();
  g_hostMs = 90000;
  stallNote(ST_LVGL, 120, BUSY_FEEDER, 5000, 3, 410, 220, 436, 238);
  const std::string full = stallReport(true).c_str();
  CHECK(full.find("bbox 410,220-436,238") != std::string::npos);
  CHECK(full.find("lvgl") != std::string::npos);
  const std::string open = stallReport(false).c_str();
  CHECK(open.find("bbox") == std::string::npos);
  CHECK(open.find("410,220") == std::string::npos);
  CHECK(open.find("per stage") != std::string::npos);   // the counts stay
  CHECK(open.find("lvgl") != std::string::npos);
  CHECK(open.find("password") != std::string::npos);    // and it says why
}
