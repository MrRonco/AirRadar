// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// tile_slot.cpp — see tile_slot.h.
#include "tile_slot.h"
#include <string.h>
#include "../logic/png_check.h"
#include "../logic/tile_decode.h"
#include "../logic/tile_provider.h"

// The PNG path: png_check, then LovyanGFX's decoder into the sprite, then a
// row copy into the slot.
static bool pngToSlot(LGFX_Sprite& spr, const TileSlotJob& j) {
  // Before drawPng, always: lgfx_pngle's 32-bit stride wraps on a crafted
  // IHDR and reads far past its scanline buffer (security review S2). The
  // tile is an edge x edge square; anything else is not a tile.
  const PngCheck pc = pngCheck(j.body, j.len, j.edge, j.edge, nullptr);
  if (pc != PNG_OK) {
    Serial.printf("[map] PNG tile (grid %d,%d) rejected: %s (%u B)\n", j.gx, j.gy,
                  pngCheckName(pc), (unsigned)j.len);
    return false;
  }
  if (!spr.getBuffer() && !spr.createSprite(j.edge, j.edge)) {
    Serial.println("[map] tile sprite alloc failed");
    return false;
  }
  spr.fillScreen(0);
  if (!spr.drawPng(j.body, (uint32_t)j.len, 0, 0)) {
    Serial.printf("[map] PNG decode failed (grid %d,%d)\n", j.gx, j.gy);
    return false;
  }
  const uint16_t* src = (const uint16_t*)spr.getBuffer();
  if (!src) return false;
  for (int row = 0; row < j.edge; row++)
    memcpy(&j.slot[(size_t)row * j.stride], &src[(size_t)row * j.edge], (size_t)j.edge * 2);
  return true;
}

bool tileSlotDecode(LGFX_Sprite& spr, const TileSlotJob& j, TileStats& stats) {
  const TileBody kind = tileBodySniff(j.body, j.len);
  if (kind == TILEB_JPEG) {
    // Straight into the slot: no sprite, and every output rectangle is
    // bounds-checked against the tile (logic/tile_decode).
    JpegCheck chk = JPG_OK;
    int jdr = 0;
    const TileDecodeResult r = tileDecodeJpeg(j.body, j.len, j.maxLen, j.edge, j.slot,
                                              j.stride, j.pool, j.poolLen, &chk, &jdr);
    if (r != TDEC_OK) {
      Serial.printf("[map] JPEG tile (grid %d,%d) %s: %s / jdr %d (%u B)\n", j.gx, j.gy,
                    tileDecodeName(r), jpegCheckName(chk), jdr, (unsigned)j.len);
      return false;
    }
  } else if (kind == TILEB_PNG) {
    if (!pngToSlot(spr, j)) return false;
  } else {
    const uint8_t* b = j.body;
    Serial.printf("[map] tile (grid %d,%d) is neither JPEG nor PNG: %02x %02x %02x %02x (%u B)\n",
                  j.gx, j.gy, j.len > 0 ? b[0] : 0, j.len > 1 ? b[1] : 0, j.len > 2 ? b[2] : 0,
                  j.len > 3 ? b[3] : 0, (unsigned)j.len);
    return false;
  }
  stats = tileSlotStats(j.slot, j.stride, j.edge);
  return true;
}
