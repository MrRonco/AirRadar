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

// R2-C7: the boot's decision as a /metrics state. The case C13 deliberately
// leaves alone -- data on the partition, mount fails -- must be visible as
// its own state, not as "no caches" in general.
TEST(fs_state_names_every_boot_outcome) {
  CHECK_EQ((int)fsStateAfter(FS_PLAN_MOUNT, true), (int)FS_STATE_OK);
  CHECK_EQ((int)fsStateAfter(FS_PLAN_MOUNT, false), (int)FS_STATE_UNMOUNTABLE);
  CHECK_EQ((int)fsStateAfter(FS_PLAN_FORMAT, true), (int)FS_STATE_FORMATTED);
  CHECK_EQ((int)fsStateAfter(FS_PLAN_FORMAT, false), (int)FS_STATE_FORMAT_FAILED);
  CHECK_EQ((int)fsStateAfter(FS_PLAN_NONE, false), (int)FS_STATE_NO_PARTITION);
  CHECK_EQ((int)fsStateAfter(FS_PLAN_NONE, true), (int)FS_STATE_NO_PARTITION);
  CHECK(fsStateUsable(FS_STATE_OK));
  CHECK(fsStateUsable(FS_STATE_FORMATTED));
  CHECK(!fsStateUsable(FS_STATE_UNMOUNTABLE));
  CHECK(!fsStateUsable(FS_STATE_FORMAT_FAILED));
  CHECK(!fsStateUsable(FS_STATE_NO_PARTITION));
  CHECK(!fsStateUsable(FS_STATE_UNDECIDED));
  CHECK_EQ(fsStateName(FS_STATE_OK), "ok");
  CHECK_EQ(fsStateName(FS_STATE_UNMOUNTABLE), "unmountable");
  CHECK_EQ(fsStateName(FS_STATE_FORMATTED), "formatted");
  CHECK_EQ(fsStateName(FS_STATE_FORMAT_FAILED), "format_failed");
  CHECK_EQ(fsStateName(FS_STATE_NO_PARTITION), "no_partition");
  CHECK_EQ(fsStateName(FS_STATE_UNDECIDED), "undecided");
  CHECK_EQ(fsStateName((FsState)77), "?");
}
