#pragma once
// Saber colors on note cuts (see sabers.c).

#include "chroma_read.h"

int sabers_install_hooks(void);

// A note was cut (NoteCutInfo*), with its Chroma data or NULL. Main thread, only for levels with Chroma active.
void sabers_note_cut(void *note_data, const void *cut_info, const ChObjectData *d);
