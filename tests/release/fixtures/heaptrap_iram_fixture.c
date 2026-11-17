/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Franco Raso
 * A stand-in for the heap trap's hook, linked at the ESP32-S3's real
 * addresses (heaptrap_iram_fixture.ld), so tests/release/test_heaptrap_iram.sh
 * can show heaptrap-iram.sh failing on each fault it claims to catch. Each
 * MUT_* define plants one fault; none defined is the good image. */
#define IRAM __attribute__((section(".iram1.fixture"), noinline))
#define FLASH __attribute__((section(".text.fixture"), noinline))
#ifdef MUT_RING_ODD
#define RINGSEC __attribute__((section(".odd")))
#else
#define RINGSEC
#endif

typedef void (*cb_t)(unsigned, unsigned, const char*);
volatile unsigned ring[8] RINGSEC;
volatile unsigned sink;

FLASH unsigned heap_caps_get_free_size(unsigned caps) { return caps + 1; }
FLASH unsigned heap_caps_get_largest_free_block(unsigned caps) { return caps + 2; }
FLASH void heap_caps_register_failed_alloc_callback(cb_t cb) { sink = (unsigned)cb; }
FLASH void flash_helper(void) { sink = 7; }

IRAM void putPlaceholder(volatile char* d) { d[0] = 'i'; d[1] = 0; }
IRAM void heapTrapCopyName(volatile char* d, const char* s) {
#ifdef MUT_LITERAL
  if (!s) s = "?";                        /* a string literal: flash rodata */
#endif
  d[0] = s ? s[0] : '?';
}
IRAM int heapFailPush(unsigned v, const char* t) {
  ring[v & 7] = v;
  heapTrapCopyName((volatile char*)&ring[1], t);
  putPlaceholder((volatile char*)&ring[2]);
#ifdef MUT_FLASH_CALL_DEEP
  flash_helper();                          /* a callee of a callee in flash */
#endif
  return 1;
}

#ifdef MUT_HOOK_IN_FLASH
FLASH
#else
IRAM
#endif
void onAllocFailed(unsigned size, unsigned caps, const char* fn) {
  unsigned f = heap_caps_get_free_size(0x800);
#ifdef MUT_LARGEST
  f += heap_caps_get_largest_free_block(0x800);
#endif
#ifdef MUT_RAW_CONST
  f += *(volatile unsigned*)0x3D0A1234u;   /* an address with no symbol near it */
#endif
  heapFailPush(size + caps + f, fn);
}

IRAM void otherHook(unsigned a, unsigned b, const char* c) { sink = a + b + (unsigned)c; }
#ifdef MUT_TWO_HOOKS
IRAM void onAllocFailed2(unsigned a, unsigned b, const char* c) { onAllocFailed(a, b, c); }
#endif

FLASH void heapTrapBegin(void) {
#ifdef MUT_WRONG_HOOK
  heap_caps_register_failed_alloc_callback(otherHook);
#else
  heap_caps_register_failed_alloc_callback(onAllocFailed);
#endif
}
