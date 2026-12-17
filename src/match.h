#pragma once
// Joins the Chroma data read from a beatmap file (chroma_read.h) with the game's own objects (docs/recon/data-path.md
// 2.4): in BeatmapDataTransformHelper.CreateTransformedBeatmapData, records are joined with the untransformed
// BeatmapData; copies the transforms make (GetCopy) inherit their original's record. Later steps look objects up by
// pointer: NoteData, ObstacleData, SliderData, BasicBeatmapEventData.

#include "chroma_read.h"

#define MATCH_EVENT CH_KINDS // kind of basic events

// Installs the hooks. Main thread, before managed code runs. Returns the number that failed.
int match_install_hooks(void);

// The Chroma data of the level being played (NULL if none), and the record of a game object: 1 with *kind (CH_NOTE ..
// CH_CHAIN, MATCH_EVENT) and *index (into map->obj[kind] or map->events) if it has Chroma data, else 0. Main thread.
const ChMap *match_map(void);
int match_find(const void *item, int *kind, int *index);

// Gives a game object the record of another kind/index (chain links take their chain's). Main thread.
void match_add(const void *item, int kind, int index);

// The Chroma data of a matched object (notes, bombs, walls, arcs, chains; chain links once added), or NULL.
const ChObjectData *match_object_data(const void *item);

// Changes each time a level's data is joined: per-level caches of game objects reset when it does.
unsigned match_generation(void);
