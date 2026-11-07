// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// crc32.h — the PNG / zlib CRC-32 (reflected 0xEDB88320), plain C++.
// Used to verify PNG chunks before the decoder sees them and to seal the
// on-flash cache records, so a torn or foreign file is rejected on load.
#pragma once
#include <stddef.h>
#include <stdint.h>

// Start with crc = 0. crc32Update(crc32Update(0, a), b) == crc32 of a||b.
uint32_t crc32Update(uint32_t crc, const uint8_t* data, size_t len);
