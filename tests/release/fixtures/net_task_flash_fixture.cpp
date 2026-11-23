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
NOINLINE void mapFetchTaskEntry(void*) { helper(4); }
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

NOINLINE bool netSpawn(int k, void* arg, unsigned long now) {
  void* h = nullptr;
  return xTaskCreatePinnedToCoreWithCaps(ar_net_task_entries[k], "t", 12288, arg, 1, &h, 0,
                                         (unsigned)now) == 1;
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
