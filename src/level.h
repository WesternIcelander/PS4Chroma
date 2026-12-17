#pragma once
// Level start: finds the beatmap file of a custom level the game starts loading, decides whether Chroma is active for
// that difficulty (as PC Chroma 2.9.20, docs/recon/pc-chroma.md 1.2) and reads its Chroma data on a plugin thread
// (chroma_read.c), so it is ready by the time the game has built its BeatmapData.

#include <stdint.h>

#include "chroma_read.h"

// Installs the level-start hook. Main thread, before managed code runs. Returns the number of hooks that failed.
int level_install_hooks(void);

// The Chroma data of the level that is loading (main thread): waits up to timeout_ms for the reading thread. NULL if
// the level isn't the one being read, Chroma isn't active for it, or reading failed. Valid until the next level loads.
const ChMap *level_wait_map(const char *level_id, uint32_t timeout_ms);
