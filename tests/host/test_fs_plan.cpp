// Host tests for logic/fs_plan (B11: security review C13, fs side).
#include <string.h>
#include "minitest.h"
#include "logic/fs_plan.h"

TEST(fs_erased_bytes) {
  uint8_t b[4096];
  memset(b, 0xFF, sizeof(b));
  CHECK(fsBytesErased(b, sizeof(b)));
  b[4095] = 0xFE;                               // one programmed bit
  CHECK(!fsBytesErased(b, sizeof(b)));
  memset(b, 0, sizeof(b));
  CHECK(!fsBytesErased(b, sizeof(b)));
  CHECK(!fsBytesErased(b, 0));                  // nothing read proves nothing
  CHECK(!fsBytesErased(nullptr, 16));
}

TEST(fs_formats_only_an_erased_partition) {
  CHECK_EQ((int)fsMountPlan(true, true, true), (int)FS_PLAN_FORMAT);
  // Anything written at either end -- a FAT boot sector at the head, wear
  // levelling state at the tail -- means a filesystem was there: never wipe it.
  CHECK_EQ((int)fsMountPlan(true, false, true), (int)FS_PLAN_MOUNT);
  CHECK_EQ((int)fsMountPlan(true, true, false), (int)FS_PLAN_MOUNT);
  CHECK_EQ((int)fsMountPlan(true, false, false), (int)FS_PLAN_MOUNT);
  CHECK_EQ((int)fsMountPlan(false, true, true), (int)FS_PLAN_NONE);
}
