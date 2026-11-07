// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// crc32.cpp — bitwise CRC-32. No table: 1 KB of flash is not worth it for
// the few kilobytes a PNG header walk or a cache record checks per fetch.
#include "crc32.h"

static const uint32_t kCrcPoly = 0xEDB88320u;

uint32_t crc32Update(uint32_t crc, const uint8_t* data, size_t len) {
  crc = ~crc;
  for (size_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (int b = 0; b < 8; b++) crc = (crc >> 1) ^ (kCrcPoly & (0u - (crc & 1u)));
  }
  return ~crc;
}
