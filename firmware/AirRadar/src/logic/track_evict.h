// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// track_evict.h — which g_tracks slot a newly reported aircraft takes
// (security review C10).
//
// The feeder hands over the nearest AR_MAX_TRACKS aircraft in range, and the
// table holds exactly AR_MAX_TRACKS. v7.2.6 placed new aircraft only in a
// free slot, so with the table full of tracks that were still coasting (up to
// 60 s after their last report), a nearer aircraft that had just appeared was
// refused -- "table full - dropped" -- and NEAREST could name the wrong one
// for up to a minute. A track the current batch does not contain is by
// definition no longer among the nearest; it is the one to give up.
#pragma once
#include <stdint.h>

struct EvictCand {
  bool     valid;      // slot holds a track
  bool     inBatch;    // that track was reported in the batch being applied
  bool     selected;   // it is g_selHex
  uint32_t ageMs;      // since its last report
  float    distKm;     // from home; non-finite counts as farthest
};

// A free slot if there is one; else the stalest track not in the batch and
// not selected (ties: the farthest); else the selected track if it is not in
// the batch (the caller clears the selection); else -1.
int trackEvictPick(const EvictCand* c, int n);
