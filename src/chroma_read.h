#pragma once
// Reads the Chroma data of one beatmap file (v2 or v3) into compact tables, as PC Chroma 2.9.20 / CustomJSONData 2.6.8
// deserialize it (docs/recon/pc-chroma.md section 3). Plain C with no PS4 dependencies, so tests/host can run it.
//
// Every object and basic event of the file gets a base record in file order with the fields step 4 matches on
// (docs/recon/data-path.md 2.4). Records with Chroma data point into a data table. As on PC, a value of the wrong type
// anywhere in an object's Chroma data drops all of that object's Chroma data (data = CH_DATA_ERROR).
// v4 files are recognised and left empty: PC Chroma colors nothing in v4 (step 1).

#include <stddef.h>
#include <stdint.h>

typedef struct ChColor {
    float r, g, b, a;
} ChColor;

typedef enum ChKind { CH_NOTE, CH_BOMB, CH_WALL, CH_ARC, CH_CHAIN, CH_KINDS } ChKind;

#define CH_DATA_NONE -1  // no Chroma data (same as an empty entry on PC)
#define CH_DATA_ERROR -2 // Chroma data dropped: a key had a value of the wrong type (PC logs and skips the object)

// Notes, bombs, walls, arcs (v2 _sliders, v3 sliders) and chains (v3 burstSliders), in file order per kind.
// Notes: x line index, y layer, c color type (0/1), d cut direction. Bombs: x, y. Walls: x, y layer, c width,
// d height (v2: from _type, as the game does), beat2 duration. Arcs and chains: x, y, c, d of the head, tx/ty the tail,
// beat2 the tail beat. Beats are the file's numbers as float (the game's BeatmapObjectData.beat).
typedef struct ChObject {
    float beat, beat2;
    int32_t x, y, c, d, tx, ty;
    int32_t data; // index into ChMap.odata, or CH_DATA_NONE / CH_DATA_ERROR
} ChObject;

typedef struct ChObjectData {
    ChColor color;
    uint8_t has_color;
    int8_t spawn_effect;   // -1 not set (game default), 0 hide, 1 show (spawnEffect, else !_disableSpawnEffect)
    int8_t disable_debris; // -1 not set, 0, 1 (disableDebris)
} ChObjectData;

// Basic events of the file (v2 _events, v3 basicBeatmapEvents), in file order. v2 keeps every _type here (the game
// later drops BPM 100, turns 5 into boost and, below 2.5.0, 10 into BPM); step 4 applies those rules.
typedef struct ChEvent {
    float beat;
    int32_t type, value;
    float fvalue;     // _floatValue / f as in the file (0 if missing)
    int32_t data;     // index into ChMap.edata, or CH_DATA_NONE / CH_DATA_ERROR
} ChEvent;

enum {
    CH_E_COLOR = 1 << 0,       // color (from _color/color, or a legacy RGB event: CH_E_LEGACY)
    CH_E_LEGACY = 1 << 1,      // color came from a Chroma 1 RGB event (v2, value >= 2000000000)
    CH_E_LIGHTID = 1 << 2,     // lightid_off/n
    CH_E_PROPID = 1 << 3,      // propid_off/n (v2, deprecated); propid_list: 1 array, 0 integer
    CH_E_GRADIENT = 1 << 4,    // grad_* (v2 _lightGradient)
    CH_E_EASING = 1 << 5,
    CH_E_LERP = 1 << 6,
    CH_E_NAME = 1 << 7,        // name_off (ring _nameFilter/nameFilter)
    CH_E_DIRECTION = 1 << 8,
    CH_E_COUNTER_SPIN = 1 << 9,
    CH_E_RESET = 1 << 10,
    CH_E_STEP = 1 << 11,
    CH_E_PROP = 1 << 12,
    CH_E_SPEED = 1 << 13,      // _speed, else _preciseSpeed (v2); speed (v3)
    CH_E_ROTATION = 1 << 14,
};

typedef struct ChEventData {
    uint32_t has; // CH_E_* bits
    ChColor color;
    int32_t lightid_off, lightid_n; // into ChMap.ids
    int32_t propid_off, propid_n;   // into ChMap.ids
    uint8_t propid_list;
    uint8_t propid_bad;             // the array held a value PC would fail to convert when the event plays
    int8_t easing;                  // ChEasing
    int8_t lerp;                    // 0 RGB, 1 HSV
    int8_t grad_easing;             // ChEasing, default easeLinear
    uint8_t lock_position;          // _lockPosition / lockRotation, default 0
    uint8_t counter_spin, reset;
    int32_t direction;
    int32_t name_off;               // into ChMap.strings (NUL-terminated UTF-8)
    float step, prop, speed, rotation;
    float step_mult, prop_mult, speed_mult; // v2 _stepMult etc., default 1
    float grad_duration;            // beats
    ChColor grad_start, grad_end;   // default white
} ChEventData;

// Heck's easing functions (Heck/Animation/Easings.cs), in enum order. Values beyond the names are kept as numbers
// (Enum.Parse accepts numeric strings).
#define CH_EASING_NAMES                                                                                               \
    "easeLinear", "easeStep", "easeInQuad", "easeOutQuad", "easeInOutQuad", "easeInCubic", "easeOutCubic",           \
        "easeInOutCubic", "easeInQuart", "easeOutQuart", "easeInOutQuart", "easeInQuint", "easeOutQuint",            \
        "easeInOutQuint", "easeInSine", "easeOutSine", "easeInOutSine", "easeInCirc", "easeOutCirc", "easeInOutCirc", \
        "easeInExpo", "easeOutExpo", "easeInOutExpo", "easeInElastic", "easeOutElastic", "easeInOutElastic",         \
        "easeInBack", "easeOutBack", "easeInOutBack", "easeInBounce", "easeOutBounce", "easeInOutBounce"

typedef struct ChMap {
    int version_major, version_minor; // from _version / version; v2 without one: 2.0
    ChObject *obj[CH_KINDS];
    int n_obj[CH_KINDS];
    ChEvent *events;
    int n_events;
    ChObjectData *odata;
    int n_odata;
    ChEventData *edata; // identical entries are stored once (events share them): read-only
    int n_edata;
    int32_t *ids;
    int n_ids;
    char *strings;
    int n_strings;
    int dropped_notes; // v2 _notes with a _type the game drops (not 0, 1, 3); not in obj[]
    int errors;        // records with CH_DATA_ERROR
    int legacy;        // events colored by a legacy RGB event
} ChMap;

// Reads `len` bytes of beatmap JSON. Returns 0, or -1 with a reason in err (then *map is empty). Free with chroma_free.
int chroma_read(const char *text, size_t len, ChMap *map, char *err, size_t errcap);
void chroma_free(ChMap *map);

// Memory for the tables (default: realloc and free). The PS4 plugin passes its own, since a large map needs tens of
// megabytes and the game's libc heap has only a few. Set it before the first chroma_read.
typedef void *(*chroma_realloc_fn)(void *p, size_t size);
typedef void (*chroma_free_fn)(void *p);
void chroma_set_allocator(chroma_realloc_fn realloc_fn, chroma_free_fn free_fn);
