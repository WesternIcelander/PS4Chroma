#pragma once
// Memory for large tables. The game's libc heap has only a few megabytes, and a large map's tables take tens, so each
// block is its own anonymous mapping (16 KiB pages) with its length in a header. Same contract as realloc and free.

#include <stddef.h>

void *pages_realloc(void *p, size_t size);
void pages_free(void *p);

// Bytes mapped now, and the most since the last reset (reset = 1 starts a new peak from now).
size_t pages_in_use(void);
size_t pages_peak(int reset);
