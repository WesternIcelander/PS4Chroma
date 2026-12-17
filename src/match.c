// Matching file records to the game's objects (see match.h, docs/recon/data-path.md 2.4).
//
// Objects: per kind, both sides sorted by beat (stable); within equal beats, a game object takes the first unused file
// record with the same key (line, layer, color, cut direction / size), so v2's unstable sort and v3's insertion order
// don't matter. Events: per type, the counts must agree (the game keeps all events of a type or none); the game's
// events of equal time take the next as many file events (sorted by beat) and pair inside that window by value and
// float value.

#include "match.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <orbis/libkernel.h>

#include "bridge/hook.h"
#include "bridge/il2cpp_bridge.h"
#include "level.h"
#include "log.h"
#include "settings.h"
#include "pages.h"

// Offsets from the 2.04 dump (il2cpp.cs).
#define LEVEL_ID            0x18 // BeatmapLevel.levelID
#define ITEM_TIME           0x10 // BeatmapDataItem.time (seconds)
#define OBJ_BEAT            0x20 // BeatmapObjectData.beat
#define NOTE_GAMEPLAY_TYPE  0x28 // NoteData: Normal 0, Bomb 1, BurstSliderHead 2
#define NOTE_COLOR          0x30
#define NOTE_CUT            0x34
#define NOTE_LINE           0x40
#define NOTE_LAYER          0x44
#define WALL_LINE           0x2C // ObstacleData
#define WALL_LAYER          0x30
#define WALL_WIDTH          0x38
#define WALL_HEIGHT         0x3C
#define SLIDER_COLOR        0x28 // SliderData
#define SLIDER_TYPE         0x2C // Normal 0 (arc), Burst 1 (chain)
#define SLIDER_HEAD_LINE    0x38
#define SLIDER_HEAD_LAYER   0x3C
#define SLIDER_HEAD_CUT     0x44
#define SLIDER_TAIL_LINE    0x58
#define SLIDER_TAIL_LAYER   0x60
#define EVENT_TYPE          0x34 // BasicBeatmapEventData
#define MODIFIERS_ZEN_MODE  0x2A // GameplayModifiers._zenMode
#define EVENT_VALUE         0x38
#define EVENT_FLOAT         0x3C
#define LIST_HEAD           0x10 // LinkedList<T>.head (circular), count +0x18
#define LIST_COUNT          0x18
#define NODE_NEXT           0x18 // LinkedListNode<T>
#define NODE_ITEM           0x28

#define F(p, off, t) (*(t *)((const uint8_t *)(p) + (off)))

static const char *const k_kind_names[CH_KINDS + 1] = {"notes", "bombs", "walls", "arcs", "chains", "events"};

typedef void *(*transform_helper_fn)(void *beatmap_data, void *level, void *modifiers, uint8_t left_handed,
                                     int32_t filter_preset, void *intensity_options, const void *settings,
                                     const MethodInfo *mi);
typedef void *(*get_copy_fn)(void *self, const MethodInfo *mi);
typedef void *(*get_items_fn)(void *self, const MethodInfo *mi);

static transform_helper_fn orig_transform_helper;
static get_copy_fn orig_copy_note, orig_copy_wall, orig_copy_slider, orig_copy_event;
static const MethodInfo *g_get_items;
static Il2CppClass *g_beatmap_data_class, *g_note_class, *g_wall_class, *g_slider_class, *g_event_class;

// ---- pointer → record ----------------------------------------------------------------------------------------------

typedef struct Slot {
    const void *key;
    uint32_t value; // kind << 28 | index
} Slot;

static Slot *g_slots;
static uint32_t g_cap, g_used; // g_cap: power of two
static const ChMap *g_map;

static void table_clear(void)
{
    pages_free(g_slots);
    g_slots = NULL;
    g_cap = g_used = 0;
}

static inline uint32_t ptr_hash(const void *p)
{
    uint64_t x = (uint64_t)(uintptr_t)p;
    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdull;
    x ^= x >> 33;
    return (uint32_t)x;
}

static int table_put(const void *key, uint32_t value)
{
    if ((g_used + 1) * 2 > g_cap) {
        uint32_t cap = g_cap ? g_cap * 2 : 4096;
        Slot *s = pages_realloc(NULL, (size_t)cap * sizeof(Slot));
        if (!s)
            return -1;
        memset(s, 0, (size_t)cap * sizeof(Slot));
        for (uint32_t i = 0; i < g_cap; i++)
            if (g_slots[i].key) {
                uint32_t j = ptr_hash(g_slots[i].key) & (cap - 1);
                while (s[j].key)
                    j = (j + 1) & (cap - 1);
                s[j] = g_slots[i];
            }
        pages_free(g_slots);
        g_slots = s, g_cap = cap;
    }
    uint32_t j = ptr_hash(key) & (g_cap - 1);
    while (g_slots[j].key && g_slots[j].key != key)
        j = (j + 1) & (g_cap - 1);
    if (!g_slots[j].key)
        g_used++;
    g_slots[j].key = key;
    g_slots[j].value = value;
    return 0;
}

static int table_get(const void *key, uint32_t *value)
{
    if (!g_cap || !key)
        return 0;
    for (uint32_t j = ptr_hash(key) & (g_cap - 1); g_slots[j].key; j = (j + 1) & (g_cap - 1))
        if (g_slots[j].key == key) {
            *value = g_slots[j].value;
            return 1;
        }
    return 0;
}

static unsigned g_generation;

const ChMap *match_map(void) { return g_map; }

unsigned match_generation(void) { return g_generation; }

static int g_zen_mode;
int match_zen_mode(void) { return g_zen_mode; }

void match_add(const void *item, int kind, int index)
{
    if (g_map)
        table_put(item, (uint32_t)kind << 28 | (uint32_t)index);
}

const ChObjectData *match_object_data(const void *item)
{
    int kind, index;
    if (!g_map || !match_find(item, &kind, &index) || kind >= CH_KINDS)
        return NULL;
    int32_t d = g_map->obj[kind][index].data;
    return d >= 0 ? &g_map->odata[d] : NULL;
}

int match_event_data(const void *event, const ChEventData **out)
{
    int kind, index;
    *out = NULL;
    if (!g_map || !match_find(event, &kind, &index) || kind != MATCH_EVENT)
        return 0;
    int32_t d = g_map->events[index].data;
    if (d == CH_DATA_ERROR)
        return -1;
    if (d < 0)
        return 0;
    *out = &g_map->edata[d];
    return 1;
}

int match_find(const void *item, int *kind, int *index)
{
    uint32_t v;
    if (!table_get(item, &v))
        return 0;
    *kind = (int)(v >> 28);
    *index = (int)(v & 0x0FFFFFFF);
    return 1;
}

// ---- the game's items ----------------------------------------------------------------------------------------------

typedef struct GameItems {
    void **items[CH_KINDS + 1];
    int n[CH_KINDS + 1];
    int other;
} GameItems;

static void game_items_free(GameItems *g)
{
    for (int k = 0; k <= CH_KINDS; k++)
        pages_free(g->items[k]);
    memset(g, 0, sizeof(*g));
}

// Kind of a game item, or -1 (boost, BPM, rotation, box group events, waypoints).
static int item_kind(const void *item)
{
    Il2CppClass *c = bridge_object_class((void *)item);
    if (c == g_note_class)
        return F(item, NOTE_GAMEPLAY_TYPE, int32_t) == 1 ? CH_BOMB : CH_NOTE;
    if (c == g_wall_class)
        return CH_WALL;
    if (c == g_slider_class)
        return F(item, SLIDER_TYPE, int32_t) == 1 ? CH_CHAIN : CH_ARC;
    if (c == g_event_class)
        return MATCH_EVENT;
    return -1;
}

// The items of a BeatmapData per kind, in its list order. 0, or -1 (out of memory or not a BeatmapData).
static int game_items(void *data, GameItems *g)
{
    memset(g, 0, sizeof(*g));
    if (!data || bridge_object_class(data) != g_beatmap_data_class)
        return -1;
    void *list = ((get_items_fn)g_get_items->methodPointer)(data, g_get_items);
    if (!list)
        return -1;
    int count = F(list, LIST_COUNT, int32_t);
    void *node = F(list, LIST_HEAD, void *);
    for (int k = 0; k <= CH_KINDS; k++) {
        g->items[k] = pages_realloc(NULL, (size_t)(count > 0 ? count : 1) * sizeof(void *));
        if (!g->items[k]) {
            game_items_free(g);
            return -1;
        }
    }
    for (int i = 0; i < count && node; i++, node = F(node, NODE_NEXT, void *)) {
        void *item = F(node, NODE_ITEM, void *);
        int k = item ? item_kind(item) : -1;
        if (k < 0)
            g->other++;
        else
            g->items[k][g->n[k]++] = item;
    }
    return 0;
}

int match_basic_events(void *beatmap_data, void ***events, int *n)
{
    GameItems g;
    *events = NULL;
    *n = 0;
    if (game_items(beatmap_data, &g) != 0)
        return -1;
    *events = g.items[MATCH_EVENT];
    *n = g.n[MATCH_EVENT];
    g.items[MATCH_EVENT] = NULL;
    game_items_free(&g);
    return 0;
}

// ---- objects -------------------------------------------------------------------------------------------------------

typedef struct Sorted {
    float beat;
    int32_t pos; // file index, or position in the game's list
} Sorted;

static int cmp_sorted(const void *a, const void *b)
{
    const Sorted *x = a, *y = b;
    if (x->beat != y->beat)
        return x->beat < y->beat ? -1 : 1;
    return x->pos - y->pos;
}

static int key_equal(int kind, const ChObject *o, const void *g)
{
    switch (kind) {
    case CH_NOTE:
        return o->x == F(g, NOTE_LINE, int32_t) && o->y == F(g, NOTE_LAYER, int32_t) &&
               o->c == F(g, NOTE_COLOR, int32_t) && o->d == F(g, NOTE_CUT, int32_t);
    case CH_BOMB:
        return o->x == F(g, NOTE_LINE, int32_t) && o->y == F(g, NOTE_LAYER, int32_t);
    case CH_WALL:
        return o->x == F(g, WALL_LINE, int32_t) && o->y == F(g, WALL_LAYER, int32_t) &&
               o->c == F(g, WALL_WIDTH, int32_t) && o->d == F(g, WALL_HEIGHT, int32_t);
    default: // arcs, chains
        return o->c == F(g, SLIDER_COLOR, int32_t) && o->x == F(g, SLIDER_HEAD_LINE, int32_t) &&
               o->y == F(g, SLIDER_HEAD_LAYER, int32_t) && o->d == F(g, SLIDER_HEAD_CUT, int32_t) &&
               o->tx == F(g, SLIDER_TAIL_LINE, int32_t) && o->ty == F(g, SLIDER_TAIL_LAYER, int32_t);
    }
}

typedef struct Stats {
    int file, game, matched, with_data, data_unmatched; // data_unmatched: file records with data left unmatched
} Stats;

static int join_objects(const ChMap *m, int kind, void **game, int n_game, Stats *st)
{
    const ChObject *obj = m->obj[kind];
    int n_file = m->n_obj[kind];
    st->file = n_file, st->game = n_game;
    if (!n_file || !n_game) {
        for (int i = 0; i < n_file; i++)
            st->data_unmatched += obj[i].data >= 0;
        return 0;
    }
    Sorted *fs = pages_realloc(NULL, (size_t)n_file * sizeof(Sorted));
    Sorted *gs = pages_realloc(NULL, (size_t)n_game * sizeof(Sorted));
    uint8_t *used = pages_realloc(NULL, (size_t)n_file);
    int rc = 0;
    if (!fs || !gs || !used) {
        rc = -1;
        goto out;
    }
    memset(used, 0, (size_t)n_file);
    for (int i = 0; i < n_file; i++)
        fs[i].beat = obj[i].beat, fs[i].pos = i;
    for (int i = 0; i < n_game; i++)
        gs[i].beat = F(game[i], OBJ_BEAT, float), gs[i].pos = i;
    qsort(fs, (size_t)n_file, sizeof(Sorted), cmp_sorted);
    qsort(gs, (size_t)n_game, sizeof(Sorted), cmp_sorted);
    int i = 0, j = 0;
    while (i < n_file && j < n_game) {
        if (fs[i].beat < gs[j].beat) {
            i++;
            continue;
        }
        if (gs[j].beat < fs[i].beat) {
            j++;
            continue;
        }
        int i2 = i, j2 = j;
        while (i2 < n_file && fs[i2].beat == fs[i].beat)
            i2++;
        while (j2 < n_game && gs[j2].beat == gs[j].beat)
            j2++;
        for (int b = j; b < j2; b++) {
            const void *g = game[gs[b].pos];
            for (int a = i; a < i2; a++) {
                int fi = fs[a].pos;
                if (used[fi] || !key_equal(kind, &obj[fi], g))
                    continue;
                used[fi] = 1;
                st->matched++;
                if (obj[fi].data >= 0) {
                    st->with_data++;
                    if (table_put(g, (uint32_t)kind << 28 | (uint32_t)fi)) {
                        rc = -1;
                        goto out;
                    }
                }
                break;
            }
        }
        i = i2, j = j2;
    }
    for (int k = 0; k < n_file; k++)
        st->data_unmatched += !used[k] && obj[k].data >= 0;
out:
    pages_free(fs);
    pages_free(gs);
    pages_free(used);
    return rc;
}

// ---- events --------------------------------------------------------------------------------------------------------

typedef struct EvSorted {
    int32_t type;
    float beat;
    int32_t pos;
} EvSorted;

static int cmp_ev(const void *a, const void *b)
{
    const EvSorted *x = a, *y = b;
    if (x->type != y->type)
        return x->type < y->type ? -1 : 1;
    if (x->beat != y->beat)
        return x->beat < y->beat ? -1 : 1;
    return x->pos - y->pos;
}

typedef struct EvStats {
    Stats s;
    int loose;          // paired inside a window without equal value and float value
    int defaults;       // the game's default events (time 0, types 0 and 4), not in the file
    int types_skipped;  // types whose counts differ
    char skipped[160];  // the first of them: "type (file/game)"
} EvStats;

static int join_events(const ChMap *m, void **game, int n_game, EvStats *st)
{
    int n_file = m->n_events;
    st->s.file = n_file, st->s.game = n_game;
    // Below 2.5.0 the game sets every v2 event's float value to 1 (ConvertBeatmapSaveDataPreV2_5_0Inline).
    int ignore_float = m->version_major == 2 && m->version_minor < 5;
    EvSorted *fs = pages_realloc(NULL, (size_t)(n_file + 1) * sizeof(EvSorted));
    EvSorted *gs = pages_realloc(NULL, (size_t)(n_game + 1) * sizeof(EvSorted));
    uint8_t *used = pages_realloc(NULL, (size_t)n_file + 1);
    int rc = 0;
    if (!fs || !gs || !used) {
        rc = -1;
        goto out;
    }
    memset(used, 0, (size_t)n_file + 1);
    for (int i = 0; i < n_file; i++)
        fs[i].type = m->events[i].type, fs[i].beat = m->events[i].beat, fs[i].pos = i;
    for (int i = 0; i < n_game; i++) // beat unused: the game's events keep list order within their type
        gs[i].type = F(game[i], EVENT_TYPE, int32_t), gs[i].beat = 0, gs[i].pos = i;
    qsort(fs, (size_t)n_file, sizeof(EvSorted), cmp_ev);
    qsort(gs, (size_t)n_game, sizeof(EvSorted), cmp_ev);
    int i = 0, j = 0;
    while (i < n_file || j < n_game) {
        int32_t type = i < n_file && (j >= n_game || fs[i].type <= gs[j].type) ? fs[i].type : gs[j].type;
        int i2 = i, j2 = j;
        while (i2 < n_file && fs[i2].type == type)
            i2++;
        while (j2 < n_game && gs[j2].type == type)
            j2++;
        int j_next = j2;
        // DefaultEnvironmentEventsFactory.InsertDefaultEvents: the v2 loader (and v3's when the file's events aren't
        // used) adds (time 0, type 0 or 4, value 1, float 1). Leave it out of the pairing; it has no record.
        if ((type == 0 || type == 4) && j2 - j == i2 - i + 1) {
            for (int b = j; b < j2; b++) {
                const void *g = game[gs[b].pos];
                if (F(g, ITEM_TIME, float) == 0 && F(g, EVENT_VALUE, int32_t) == 1 && F(g, EVENT_FLOAT, float) == 1) {
                    memmove(&gs[b], &gs[b + 1], (size_t)(j2 - b - 1) * sizeof(EvSorted));
                    j2--;
                    st->defaults++;
                    break;
                }
            }
        }
        if (i2 - i != j2 - j) {
            int with = 0;
            for (int a = i; a < i2; a++)
                with += m->events[fs[a].pos].data >= 0;
            st->s.data_unmatched += with;
            if (with || j2 > j) {
                size_t len = strlen(st->skipped);
                if (st->types_skipped < 6 && len + 32 < sizeof(st->skipped))
                    snprintf(st->skipped + len, sizeof(st->skipped) - len, "%s%d (%d/%d)", len ? ", " : "", type,
                             i2 - i, j2 - j);
                st->types_skipped++;
            }
            i = i2, j = j_next;
            continue;
        }
        int a = i;
        for (int b = j; b < j2;) {
            float t = F(game[gs[b].pos], ITEM_TIME, float);
            int b2 = b;
            while (b2 < j2 && F(game[gs[b2].pos], ITEM_TIME, float) == t)
                b2++;
            int a2 = a + (b2 - b); // the window
            for (int x = b; x < b2; x++) {
                const void *g = game[gs[x].pos];
                int32_t value = F(g, EVENT_VALUE, int32_t);
                float fv = F(g, EVENT_FLOAT, float);
                int pick = -1;
                for (int y = a; y < a2; y++) {
                    const ChEvent *e = &m->events[fs[y].pos];
                    if (!used[fs[y].pos] && e->value == value && (ignore_float || e->fvalue == fv)) {
                        pick = y;
                        break;
                    }
                }
                if (pick < 0) {
                    for (int y = a; y < a2; y++)
                        if (!used[fs[y].pos]) {
                            pick = y;
                            break;
                        }
                    st->loose++;
                }
                int fi = fs[pick].pos;
                used[fi] = 1;
                st->s.matched++;
                // Events whose data was dropped are kept too: on PC they have no record, so they keep the color.
                if (m->events[fi].data != CH_DATA_NONE) {
                    st->s.with_data += m->events[fi].data >= 0;
                    if (table_put(g, (uint32_t)MATCH_EVENT << 28 | (uint32_t)fi)) {
                        rc = -1;
                        goto out;
                    }
                }
            }
            a = a2, b = b2;
        }
        i = i2, j = j_next;
    }
out:
    pages_free(fs);
    pages_free(gs);
    pages_free(used);
    return rc;
}

// ---- hooks ---------------------------------------------------------------------------------------------------------

static OrbisPthread g_armed_thread; // set while CreateTransformedBeatmapData runs with a map: copies inherit records
static int g_armed, g_copies;

static void *copied(void *self, void *copy)
{
    uint32_t v;
    if (g_armed && copy && scePthreadSelf() == g_armed_thread && table_get(self, &v)) {
        if (table_put(copy, v) == 0)
            g_copies++;
    }
    return copy;
}

static void *hook_copy_note(void *self, const MethodInfo *mi) { return copied(self, orig_copy_note(self, mi)); }
static void *hook_copy_wall(void *self, const MethodInfo *mi) { return copied(self, orig_copy_wall(self, mi)); }
static void *hook_copy_slider(void *self, const MethodInfo *mi) { return copied(self, orig_copy_slider(self, mi)); }
static void *hook_copy_event(void *self, const MethodInfo *mi) { return copied(self, orig_copy_event(self, mi)); }

static void log_stats(const char *what, const Stats *s)
{
    LOG("match:   %-6s file %d, game %d, matched %d, with Chroma data %d, data unmatched %d", what, s->file, s->game,
        s->matched, s->with_data, s->data_unmatched);
}

// Joins the map with the untransformed data. 0, or -1 (then the table is empty).
static int join(const ChMap *m, void *data)
{
    GameItems g;
    if (game_items(data, &g) != 0) {
        LOG("match: can't walk the beatmap data (class %p)", (void *)bridge_object_class(data));
        return -1;
    }
    uint64_t t0 = sceKernelGetProcessTime();
    Stats st[CH_KINDS];
    EvStats ev;
    memset(st, 0, sizeof(st));
    memset(&ev, 0, sizeof(ev));
    int rc = 0;
    for (int k = 0; k < CH_KINDS && !rc; k++)
        rc = join_objects(m, k, g.items[k], g.n[k], &st[k]);
    if (!rc)
        rc = join_events(m, g.items[MATCH_EVENT], g.n[MATCH_EVENT], &ev);
    uint64_t t1 = sceKernelGetProcessTime();
    game_items_free(&g);
    if (rc) {
        LOG("match: out of memory");
        table_clear();
        return -1;
    }
    LOG("match: joined in %lu ms (%d other items):", (unsigned long)((t1 - t0) / 1000), g.other);
    for (int k = 0; k < CH_KINDS; k++)
        if (st[k].file || st[k].game)
            log_stats(k_kind_names[k], &st[k]);
    ev.s.game -= ev.defaults;
    log_stats("events", &ev.s);
    if (ev.defaults)
        LOG("match:   events the game added (time 0, types 0 and 4): %d", ev.defaults);
    if (ev.loose || ev.types_skipped)
        LOG("match:   events paired without equal value: %d; types with different counts (file/game): %d%s%s",
            ev.loose, ev.types_skipped, ev.types_skipped ? ": " : "", ev.skipped);
    return 0;
}

// Counts the records of the final data (after the transforms).
static void count_final(void *data)
{
    GameItems g;
    if (game_items(data, &g) != 0) {
        LOG("match: final data: can't walk it (class %p)", (void *)bridge_object_class(data));
        return;
    }
    int with[CH_KINDS + 1] = {0};
    uint32_t v;
    for (int k = 0; k <= CH_KINDS; k++)
        for (int i = 0; i < g.n[k]; i++)
            with[k] += table_get(g.items[k][i], &v);
    LOG("match: final data (%d copies followed): notes %d/%d, bombs %d/%d, walls %d/%d, arcs %d/%d, chains %d/%d, "
        "events %d/%d with Chroma data",
        g_copies, with[CH_NOTE], g.n[CH_NOTE], with[CH_BOMB], g.n[CH_BOMB], with[CH_WALL], g.n[CH_WALL],
        with[CH_ARC], g.n[CH_ARC], with[CH_CHAIN], g.n[CH_CHAIN], with[MATCH_EVENT], g.n[MATCH_EVENT]);
    game_items_free(&g);
}

static void *hook_transform_helper(void *beatmap_data, void *level, void *modifiers, uint8_t left_handed,
                                   int32_t filter_preset, void *intensity_options, const void *settings,
                                   const MethodInfo *mi)
{
    char id[128] = "";
    Il2CppString *s = level ? F(level, LEVEL_ID, Il2CppString *) : NULL;
    if (s)
        bridge_string_utf8(s, id, sizeof(id));
    table_clear();
    g_map = NULL;
    g_generation++;
    settings_level_start();
    g_zen_mode = modifiers && F(modifiers, MODIFIERS_ZEN_MODE, uint8_t);
    const ChMap *m = id[0] ? level_wait_map(id, 15000) : NULL;
    if (m && join(m, beatmap_data) == 0) {
        g_map = m;
        g_armed_thread = scePthreadSelf();
        g_armed = 1;
        g_copies = 0;
    }
    void *result = orig_transform_helper(beatmap_data, level, modifiers, left_handed, filter_preset,
                                         intensity_options, settings, mi);
    if (g_armed) {
        g_armed = 0;
        LOG("match: transforms: left-handed %d, environment effects filter %d", left_handed, filter_preset);
        count_final(result);
    }
    return result;
}

static int hook(const char *klass, const char *method, int argc, void *replacement, void **orig)
{
    uintptr_t addr = bridge_method_addr(NULL, "", klass, method, argc);
    char name[128];
    snprintf(name, sizeof(name), "%s::%s", klass, method);
    if (addr && hook_install(name, addr, replacement, orig))
        return 0;
    LOG("match: hook %s not installed (0x%lx)", name, (unsigned long)addr);
    return 1;
}

int match_install_hooks(void)
{
    g_beatmap_data_class = bridge_find_class(NULL, "", "BeatmapData");
    g_note_class = bridge_find_class(NULL, "", "NoteData");
    g_wall_class = bridge_find_class(NULL, "", "ObstacleData");
    g_slider_class = bridge_find_class(NULL, "", "SliderData");
    g_event_class = bridge_find_class(NULL, "", "BasicBeatmapEventData");
    g_get_items = bridge_find_method(NULL, "", "BeatmapData", "get_allBeatmapDataItems", 0);
    if (!g_beatmap_data_class || !g_note_class || !g_wall_class || !g_slider_class || !g_event_class || !g_get_items) {
        LOG("match: classes not found");
        return 1;
    }
    return hook("BeatmapDataTransformHelper", "CreateTransformedBeatmapData", 7, (void *)hook_transform_helper,
                (void **)&orig_transform_helper) +
           hook("NoteData", "GetCopy", 0, (void *)hook_copy_note, (void **)&orig_copy_note) +
           hook("ObstacleData", "GetCopy", 0, (void *)hook_copy_wall, (void **)&orig_copy_wall) +
           hook("SliderData", "GetCopy", 0, (void *)hook_copy_slider, (void **)&orig_copy_slider) +
           hook("BasicBeatmapEventData", "GetCopy", 0, (void *)hook_copy_event, (void **)&orig_copy_event);
}
