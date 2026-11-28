// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// A stand-in for net/net_tasks.cpp and its six task entries, linked at the
// ESP32-S3's real addresses (net_task_flash_fixture.ld), so
// tests/release/test_net_task_flash.sh can show net-task-flash.sh failing on
// each fault it claims to catch. Each MUT_* define plants one fault; none
// defined is the good image. Built with -mlongcalls, as the firmware is, so
// most calls are an l32r of the callee's address and a callx8.
#define NOINLINE __attribute__((noinline, used))
typedef void (*TaskFunction_t)(void*);
volatile unsigned sink;

// What the walk must never reach, and what it may.
extern "C" NOINLINE void spi_flash_write(unsigned a) { sink = a; }
extern "C" NOINLINE void nvs_set_u8(unsigned a) { sink = a + 1; }
extern "C" NOINLINE void esp_partition_read(unsigned a) { sink = a + 2; }
extern "C" NOINLINE void f_write(unsigned a) { sink = a + 3; }
extern "C" NOINLINE void abort(void) { spi_flash_write(0); for (;;) {} }   // a panic path
extern "C" NOINLINE void lwip_send(unsigned a) { sink = a + 4; }
#ifdef MUT_FOPEN
extern "C" NOINLINE void* fopen(const char* p, const char*) { sink = (unsigned)p; return nullptr; }
#endif
#ifdef MUT_VFS
extern "C" NOINLINE int esp_vfs_open(void*, const char* p, int, int) { sink = (unsigned)p; return -1; }
#endif
#if defined(MUT_ROM) || defined(MUT_ROM_TABLE)
// A ROM function: the real image gets it from esp32s3.rom.ld as an absolute,
// sizeless symbol; the fixture build passes the same --defsym.
extern "C" void Cache_Disable_ICache(void);
#endif
// Review round 2 (R2-1): path-based calls that read the FATFS directory.
#ifdef MUT_ACCESS
extern "C" NOINLINE int access(const char* p, int) { sink = (unsigned)p; return -1; }
#endif
#ifdef MUT_VFS_UTIME
extern "C" NOINLINE int esp_vfs_utime(const char* p, const void*) { sink = (unsigned)p; return -1; }
#endif
// Review round 2 (R2-2): ROM flash calls outside round 1's prefixes, a ROM
// function pointer in a callback table, and a ROM address with two names
// where the forbidden one is not the first nm prints.
#ifdef MUT_OPIFLASH
extern "C" void esp_rom_opiflash_erase_sector(unsigned);
#endif
#ifdef MUT_ROM_TABLE
NOINLINE void romNop() { sink = 1; }
typedef void (*VoidFn)();
static const VoidFn romtbl[2] = {romNop, Cache_Disable_ICache};
#endif
#ifdef MUT_ROM_ALIAS
extern "C" void A_spi_write_enable(void*);
#endif
// Review round 3 (R3-1): the ROM's USB DFU flash writer, which no prefix and
// no pattern word named.
#ifdef MUT_DFU
extern "C" int dfu_updater_feed(const void*, unsigned);
#endif
// Review round 3 (R3-2): stdio's flush-all walks every open FILE, a FATFS one
// that loop() holds included, and writes through the allowed esp_vfs_write.
#ifdef MUT_FFLUSH
extern "C" NOINLINE int fflush(void* f) { sink = (unsigned)f; return 0; }
#endif
#ifdef MUT_FWALK
extern "C" NOINLINE int _fwalk_sglue(void* r, int (*fn)(void*, void*), void* g) {
  sink = (unsigned)r + (unsigned)fn + (unsigned)g; return 0;
}
#endif
#ifdef MUT_SYNC
extern "C" NOINLINE void sync(void) { sink = 2; }
#endif
// A ROM name no prefix lists: the ROM's own entry for Cache_Suspend_DCache.
#ifdef MUT_ROM_PATTERN
extern "C" unsigned rom_Cache_Suspend_DCache(void);
#endif

// A dense switch compiles to a jump table (l32r, addx4, l32i, jx): its case
// bodies are reached only through the table.
NOINLINE unsigned dispatch(unsigned k) {
  switch (k) {
    case 0: sink = 10; break;
    case 1: sink = 11; break;
    case 2: sink = 12; lwip_send(2); break;
    case 3: sink = 13; break;
    case 4: sink = 14; lwip_send(4); break;
#ifdef MUT_SWITCH
    case 5: nvs_set_u8(5); break;
#else
    case 5: lwip_send(5); break;
#endif
    case 6: sink = 16; break;
    case 7: sink = 17; lwip_send(7); break;
    case 8: sink = 18; break;
    default: sink = 0; break;
  }
  return sink;
}
extern "C" NOINLINE int xTaskCreatePinnedToCoreWithCaps(TaskFunction_t f, const char*, unsigned,
                                                         void*, unsigned, void**, int, unsigned) {
  sink = (unsigned)f;
  return 1;
}

NOINLINE void helperDeep(unsigned a) {
#ifdef MUT_DEEP
  if (a == 77) f_write(a);              // three calls below an entry
#endif
  lwip_send(a);
}
NOINLINE void helper(unsigned a) { helperDeep(a + 1); }

typedef void (*cb_t)(unsigned);
NOINLINE void registerCb(cb_t cb) { sink = (unsigned)cb; }

struct Ops { cb_t read; cb_t write; };
#ifdef MUT_TABLE_FN
extern "C" const Ops ar_fixture_ops = { lwip_send, esp_partition_read };
#else
extern "C" const Ops ar_fixture_ops = { lwip_send, lwip_send };
#endif
NOINLINE void useOps(const Ops* o) { o->write(5); }

struct Sink { virtual void put(unsigned a); };
NOINLINE void Sink::put(unsigned a) { lwip_send(a); }
struct FlashSink : Sink { void put(unsigned a) override; };
NOINLINE void FlashSink::put(unsigned a) {
#ifdef MUT_VIRTUAL
  nvs_set_u8(a);
#else
  lwip_send(a);
#endif
}
NOINLINE void putVia(Sink* s, unsigned a) { s->put(a); }

extern "C" {
NOINLINE void feederTaskEntry(void*) { helper(1); if (sink == 99) abort(); }
NOINLINE void routeTaskEntry(void*) {
#ifdef MUT_POINTER
  registerCb(nvs_set_u8);               // only its address is taken
#else
  registerCb(lwip_send);
#endif
}
NOINLINE void wxTaskEntry(void*) { useOps(&ar_fixture_ops); }
NOINLINE void issTaskEntry(void*) { FlashSink s; putVia(&s, 3); }
NOINLINE void logoTaskEntry(void*) {
#ifdef MUT_DIRECT
  spi_flash_write(9);
#endif
  helper(9);
}
#ifdef MUT_COMPUTED_JX
// A jump to an address computed at run time: the check cannot know where it
// lands, so it must fail rather than pass what it did not read. Never run.
NOINLINE void computedJump(unsigned k) {
  asm volatile("movi a8, 0x100\n\tadd a8, a8, %0\n\tjx a8" :: "r"(k) : "a8");
}
#endif
NOINLINE void mapFetchTaskEntry(void*) {
#ifdef MUT_COMPUTED_JX
  if (sink == 77) computedJump(sink);
#endif
  helper(4);
  dispatch(sink);
#ifdef MUT_FOPEN
  fopen("/ffat/x", "w");
#endif
#ifdef MUT_VFS
  esp_vfs_open(nullptr, "/ffat/x", 0, 0);
#endif
#ifdef MUT_ROM
  Cache_Disable_ICache();
#endif
#ifdef MUT_ACCESS
  access("/ffat/x", 0);
#endif
#ifdef MUT_VFS_UTIME
  esp_vfs_utime("/ffat/x", nullptr);
#endif
#ifdef MUT_OPIFLASH
  esp_rom_opiflash_erase_sector(sink);
#endif
#ifdef MUT_ROM_TABLE
  romtbl[sink & 1u]();
#endif
#ifdef MUT_ROM_ALIAS
  A_spi_write_enable(nullptr);
#endif
#ifdef MUT_ROM_PATTERN
  sink = rom_Cache_Suspend_DCache();
#endif
#ifdef MUT_DFU
  sink = dfu_updater_feed(nullptr, sink);
#endif
#ifdef MUT_FFLUSH
  fflush(nullptr);
#endif
#ifdef MUT_FWALK
  _fwalk_sglue(nullptr, nullptr, nullptr);
#endif
#ifdef MUT_SYNC
  sync();
#endif
}
#ifdef MUT_TABLE_ORDER
extern const TaskFunction_t ar_net_task_entries[6] = {
  feederTaskEntry, wxTaskEntry, routeTaskEntry, issTaskEntry, logoTaskEntry, mapFetchTaskEntry,
};
#else
extern const TaskFunction_t ar_net_task_entries[6] = {
  feederTaskEntry, routeTaskEntry, wxTaskEntry, issTaskEntry, logoTaskEntry, mapFetchTaskEntry,
};
#endif
}

// The stack caps netSpawn() must pass (v7.3.0 RC10): MALLOC_CAP_INTERNAL |
// MALLOC_CAP_8BIT. The MUT_CAPS_* faults plant each way to get PSRAM.
#if defined(MUT_CAPS_SPIRAM)
#define FX_CAPS 0x404u                    // MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT (RC9)
#elif defined(MUT_CAPS_ANY)
#define FX_CAPS 0x4u                      // MALLOC_CAP_8BIT alone: PSRAM allowed
#elif defined(MUT_CAPS_COMPUTED)
#define FX_CAPS ((unsigned)now)           // not a constant: unprovable
#else
#define FX_CAPS 0x804u                    // MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT
#endif
#ifdef MUT_CREATE_VIA_POINTER
typedef int (*CreateFn)(TaskFunction_t, const char*, unsigned, void*, unsigned, void**, int, unsigned);
CreateFn volatile s_create = xTaskCreatePinnedToCoreWithCaps;
#endif
NOINLINE bool netSpawn(int k, void* arg, unsigned long now) {
  void* h = nullptr;
  (void)now;
  bool ok = xTaskCreatePinnedToCoreWithCaps(ar_net_task_entries[k], "t", 12288, arg, 1, &h, 0,
                                            FX_CAPS) == 1;
#ifdef MUT_CREATE_VIA_POINTER
  // Security review round 1, L-1: a second create whose address is not an
  // l32r near the call (here a pointer read from data), so 1b cannot resolve
  // the callx. It must fail, not be skipped.
  if (!ok)
    ok = s_create(ar_net_task_entries[k], "t", 12288, arg, 1, &h, 0, 0x404u) == 1;
#endif
#ifdef MUT_CAPS_FALLBACK
  // RC9's shape with the order reversed: internal first, PSRAM on failure.
  if (!ok)
    ok = xTaskCreatePinnedToCoreWithCaps(ar_net_task_entries[k], "t", 12288, arg, 1, &h, 0,
                                         0x404u) == 1;
#endif
  return ok;
}
#ifdef MUT_SECOND_CREATOR
NOINLINE void sneaky(void* arg) {
  void* h = nullptr;
  xTaskCreatePinnedToCoreWithCaps(feederTaskEntry, "x", 4096, arg, 1, &h, 0, 0);
}
#endif
extern "C" NOINLINE void netReapLoop() {
  for (int k = 0; k < 6; k++) netSpawn(k, nullptr, 0);
#ifdef MUT_SECOND_CREATOR
  sneaky(nullptr);
#endif
}
