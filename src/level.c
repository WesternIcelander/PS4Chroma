// Level start (see level.h).
//
// Hook: BeatmapDataLoader.LoadBeatmapDataAsync(IBeatmapLevelData, BeatmapKey, ...) (pre), on the main thread when
// gameplay loads its beatmap (docs/recon/data-path.md 1.3). For a custom level the level data is CustomMaps'
// FileSystemBeatmapLevelData; its private GetDifficultyBeatmap(in BeatmapKey) gives the FileDifficultyBeatmap with
// the beatmap's path. Info.dat is in the same folder. A plugin thread then reads Info.dat (is Chroma active?) and, if
// so, the beatmap's Chroma data.

#include "level.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <orbis/libkernel.h>

#include "bridge/hook.h"
#include "bridge/il2cpp_bridge.h"
#include "custommaps_link.h"
#include "log.h"
#include "settings.h"
#include "pages.h"

#define CUSTOM_PREFIX "custom_level_"

// BeatmapKey (struct, 24 bytes: passed on the stack). Offsets from the 2.04 dump.
typedef struct BeatmapKey {
    void *characteristic; // BeatmapCharacteristicSO
    int32_t difficulty;   // BeatmapDifficulty: Easy 0 .. ExpertPlus 4
    int32_t pad;
    Il2CppString *level_id;
} BeatmapKey;
#define CHARACTERISTIC_SERIALIZED_NAME 0x30 // BeatmapCharacteristicSO._serializedName
#define FILE_DIFFICULTY_BEATMAP_PATH   0x10 // FileDifficultyBeatmap._beatmapPath

static const char *const k_difficulty_names[5] = {"Easy", "Normal", "Hard", "Expert", "ExpertPlus"};

typedef void *(*load_beatmap_data_fn)(void *self, void *level_data, BeatmapKey key, float start_bpm,
                                      uint8_t designated_environment, void *target_env, void *original_env,
                                      int32_t data_version, void *modifiers, void *player_settings, uint8_t caching,
                                      const MethodInfo *mi);
typedef void *(*get_difficulty_beatmap_fn)(void *self, const BeatmapKey *key, const MethodInfo *mi);

static load_beatmap_data_fn orig_load_beatmap_data;
static const MethodInfo *g_get_difficulty_beatmap;
static Il2CppClass *g_file_level_data_class;

// ---- the level being read --------------------------------------------------------------------------------------

enum { READ_RUNNING, READ_DONE, READ_INACTIVE, READ_FAILED };

typedef struct LevelRead {
    char level_id[128];
    char path[512];          // beatmap file
    char characteristic[64]; // serialized name, e.g. Standard
    int difficulty;
    int events_disabled; // Disable Chroma Events when the level started
    volatile int state;      // READ_*
    volatile int refs;       // the main thread's and the reading thread's: the last to let go frees it
    ChMap map;
} LevelRead;

static void unref(LevelRead *lr)
{
    if (__sync_sub_and_fetch(&lr->refs, 1) == 0) {
        chroma_free(&lr->map);
        free(lr);
    }
}

static LevelRead *g_current; // main thread only

static int read_whole_file(const char *path, char **data, size_t *len)
{
    OrbisKernelStat st;
    *data = NULL;
    *len = 0;
    int fd = sceKernelOpen(path, 0 /* O_RDONLY */, 0);
    if (fd < 0)
        return -1;
    if (sceKernelFstat(fd, &st) != 0 || st.st_size < 0 || st.st_size > 128 * 1024 * 1024) {
        sceKernelClose(fd);
        return -2;
    }
    size_t size = (size_t)st.st_size, got = 0;
    char *buf = malloc(size + 1);
    if (!buf) {
        sceKernelClose(fd);
        return -3;
    }
    while (got < size) {
        int64_t n = sceKernelRead(fd, buf + got, size - got);
        if (n <= 0)
            break;
        got += (size_t)n;
    }
    sceKernelClose(fd);
    if (got != size) {
        free(buf);
        return -4;
    }
    buf[size] = 0;
    *data = buf;
    *len = size;
    return 0;
}

// A beatmap file in memory. Large files (the library has one of 42 MB) don't fit the game's libc heap, so the file is
// mapped read-only; malloc is the fallback (and is used for empty files, which can't be mapped).
typedef struct MappedFile {
    const char *text;
    size_t len;
    void *map;      // sceKernelMmap'ed, or NULL
    size_t map_len;
    char *heap;     // malloc'ed, or NULL
} MappedFile;

#define PROT_READ_   1
#define MAP_PRIVATE_ 2

// 0 on success, else -1 open, -2 stat, -3 no memory, -4 read.
static int map_file(const char *path, MappedFile *mf)
{
    memset(mf, 0, sizeof(*mf));
    OrbisKernelStat st;
    int fd = sceKernelOpen(path, 0 /* O_RDONLY */, 0);
    if (fd < 0)
        return -1;
    if (sceKernelFstat(fd, &st) != 0 || st.st_size < 0 || st.st_size > 256 * 1024 * 1024) {
        sceKernelClose(fd);
        return -2;
    }
    size_t size = (size_t)st.st_size;
    if (size > 0) {
        size_t map_len = (size + 0x3FFF) & ~(size_t)0x3FFF; // 16 KiB pages
        void *p = NULL;
        if (sceKernelMmap(NULL, map_len, PROT_READ_, MAP_PRIVATE_, fd, 0, &p) == 0 && p) {
            sceKernelClose(fd);
            mf->text = p, mf->len = size, mf->map = p, mf->map_len = map_len;
            return 0;
        }
    }
    sceKernelClose(fd);
    char *data;
    size_t len;
    int rc = read_whole_file(path, &data, &len);
    if (rc != 0)
        return rc;
    mf->text = data, mf->len = len, mf->heap = data;
    return 0;
}

static void unmap_file(MappedFile *mf)
{
    if (mf->map)
        sceKernelMunmap(mf->map, mf->map_len);
    free(mf->heap);
    memset(mf, 0, sizeof(*mf));
}

static int list_contains(const CmJsonApi *js, const CmJsonNode *list, const char *name)
{
    if (!list || list->type != CM_JSON_ARRAY)
        return 0;
    for (const CmJsonNode *n = list->child; n; n = n->next)
        if (n->type == CM_JSON_STRING && !strcmp(n->str, name))
            return 1;
    return 0;
}

// Whether Chroma is active for the difficulty, as PC's FeaturesModule.Condition: "Chroma" required → always;
// "Chroma" or "Chroma Lighting Events" suggested (or legacy required) → unless Disable Chroma Events (step 8).
// Returns 1 active, 0 not; *why says which.
static int chroma_active(const LevelRead *lr, const char *folder, const char **why)
{
    const CmJsonApi *js = custommaps_link_json();
    char path[600];
    char *text;
    size_t len;
    *why = "no Info.dat";
    if (!js)
        return 0;
    snprintf(path, sizeof(path), "%s/Info.dat", folder);
    if (read_whole_file(path, &text, &len) != 0) {
        snprintf(path, sizeof(path), "%s/info.dat", folder);
        if (read_whole_file(path, &text, &len) != 0)
            return 0;
    }
    char err[96];
    CmJson *doc = js->parse(text, len, err, sizeof(err));
    free(text);
    if (!doc) {
        *why = "Info.dat unreadable";
        return 0;
    }
    const CmJsonNode *root = js->root(doc), *diff = NULL;
    const CmJsonNode *sets = js->get(root, "_difficultyBeatmapSets");
    for (const CmJsonNode *set = sets ? sets->child : NULL; set && !diff; set = set->next) {
        const CmJsonNode *name = js->get(set, "_beatmapCharacteristicName");
        if (!name || name->type != CM_JSON_STRING || strcmp(name->str, lr->characteristic))
            continue;
        const CmJsonNode *list = js->get(set, "_difficultyBeatmaps");
        for (const CmJsonNode *d = list ? list->child : NULL; d; d = d->next) {
            const CmJsonNode *dn = js->get(d, "_difficulty");
            if (dn && dn->type == CM_JSON_STRING && lr->difficulty >= 0 && lr->difficulty < 5 &&
                !strcmp(dn->str, k_difficulty_names[lr->difficulty])) {
                diff = d;
                break;
            }
        }
    }
    int active = 0;
    if (!diff) {
        // v4 Info.dat (no _difficultyBeatmapSets): Chroma doesn't run for those on PC (docs/recon/pc-chroma.md 1.4).
        *why = sets ? "difficulty not in Info.dat" : "not a v2 Info.dat";
    } else {
        const CmJsonNode *custom = js->get(diff, "_customData");
        const CmJsonNode *req = custom ? js->get(custom, "_requirements") : NULL;
        const CmJsonNode *sug = custom ? js->get(custom, "_suggestions") : NULL;
        int requirement = list_contains(js, req, "Chroma");
        int suggestion = list_contains(js, sug, "Chroma");
        int legacy = list_contains(js, req, "Chroma Lighting Events") || list_contains(js, sug, "Chroma Lighting Events");
        int events_disabled = lr->events_disabled;
        if (requirement) {
            active = 1, *why = "required";
        } else if ((suggestion || legacy) && !events_disabled) {
            active = 1, *why = suggestion ? "suggested" : "Chroma Lighting Events";
        } else {
            *why = (suggestion || legacy) ? "Disable Chroma Events" : "not named in Info.dat";
        }
    }
    js->free(doc);
    return active;
}

static void *read_thread(void *arg)
{
    LevelRead *lr = arg;
    char folder[512];
    snprintf(folder, sizeof(folder), "%s", lr->path);
    char *slash = strrchr(folder, '/');
    if (slash)
        *slash = 0;
    const char *file = slash ? lr->path + (slash - folder) + 1 : lr->path;
    const char *name = strrchr(folder, '/') ? strrchr(folder, '/') + 1 : folder;

    const char *why;
    uint64_t t0 = sceKernelGetProcessTime();
    if (!chroma_active(lr, folder, &why)) {
        LOG("level: %s/%s (%s %s): Chroma not active (%s)", name, file, lr->characteristic,
            k_difficulty_names[lr->difficulty % 5], why);
        lr->state = READ_INACTIVE;
    } else {
        MappedFile mf;
        char err[128] = "";
        uint64_t t1 = sceKernelGetProcessTime();
        int rc_file = map_file(lr->path, &mf);
        if (rc_file != 0) {
            LOG("level: %s/%s: can't read the beatmap file (%s)", name, file,
                rc_file == -1 ? "open" : rc_file == -2 ? "stat" : rc_file == -3 ? "no memory" : "read");
            lr->state = READ_FAILED;
        } else {
            uint64_t t2 = sceKernelGetProcessTime();
            size_t len = mf.len;
            int mapped = mf.map != NULL;
            int rc = chroma_read(mf.text, mf.len, &lr->map, err, sizeof(err));
            uint64_t t3 = sceKernelGetProcessTime();
            unmap_file(&mf);
            const ChMap *m = &lr->map;
            if (rc != 0) {
                LOG("level: %s/%s: beatmap not read: %s", name, file, err);
                lr->state = READ_FAILED;
            } else {
                int with[CH_KINDS] = {0}, ev = 0;
                for (int k = 0; k < CH_KINDS; k++)
                    for (int i = 0; i < m->n_obj[k]; i++)
                        with[k] += m->obj[k][i].data >= 0;
                for (int i = 0; i < m->n_events; i++)
                    ev += m->events[i].data >= 0;
                LOG("level: %s/%s (%s %s): Chroma active (%s), v%d.%d, %zu KB (%s): Info.dat %lu ms, "
                    "file %lu ms, parse %lu ms",
                    name, file, lr->characteristic, k_difficulty_names[lr->difficulty % 5], why, m->version_major,
                    m->version_minor, len / 1024, mapped ? "mapped" : "heap", (unsigned long)((t1 - t0) / 1000),
                    (unsigned long)((t2 - t1) / 1000), (unsigned long)((t3 - t2) / 1000));
                LOG("level:   with Chroma data: notes %d/%d, bombs %d/%d, walls %d/%d, arcs %d/%d, chains %d/%d, "
                    "events %d/%d (legacy colors %d, %d distinct); dropped for bad values %d",
                    with[CH_NOTE], m->n_obj[CH_NOTE], with[CH_BOMB], m->n_obj[CH_BOMB], with[CH_WALL],
                    m->n_obj[CH_WALL], with[CH_ARC], m->n_obj[CH_ARC], with[CH_CHAIN], m->n_obj[CH_CHAIN], ev,
                    m->n_events, m->legacy, m->n_edata, m->errors);
                lr->state = READ_DONE;
            }
        }
    }
    __sync_synchronize();
    unref(lr);
    scePthreadExit(NULL);
    return NULL;
}

// Drops the current level's data (main thread). A thread still reading frees it when it finishes.
static void release_current(void)
{
    if (g_current)
        unref(g_current);
    g_current = NULL;
}

static void start_level(void *level_data, const BeatmapKey *key)
{
    char id[128];
    if (!custommaps_linked() || !level_data || !key->level_id || !key->characteristic) {
        release_current();
        return;
    }
    if (strncmp(bridge_string_utf8(key->level_id, id, sizeof(id)), CUSTOM_PREFIX, strlen(CUSTOM_PREFIX)) != 0) {
        release_current();
        return;
    }
    if (!g_file_level_data_class || bridge_object_class(level_data) != g_file_level_data_class) {
        LOG("level: %s: level data isn't a FileSystemBeatmapLevelData", id);
        release_current();
        return;
    }
    void *fdb = ((get_difficulty_beatmap_fn)g_get_difficulty_beatmap->methodPointer)(level_data, key,
                                                                                    g_get_difficulty_beatmap);
    Il2CppString *path = fdb ? *(Il2CppString **)((uint8_t *)fdb + FILE_DIFFICULTY_BEATMAP_PATH) : NULL;
    Il2CppString *ch = *(Il2CppString **)((uint8_t *)key->characteristic + CHARACTERISTIC_SERIALIZED_NAME);
    if (!path || !ch) {
        LOG("level: %s: no beatmap path for this difficulty", id);
        release_current();
        return;
    }

    LevelRead *lr = calloc(1, sizeof(LevelRead));
    if (!lr)
        return;
    snprintf(lr->level_id, sizeof(lr->level_id), "%s", id);
    bridge_string_utf8(path, lr->path, sizeof(lr->path));
    bridge_string_utf8(ch, lr->characteristic, sizeof(lr->characteristic));
    lr->difficulty = key->difficulty;
    lr->events_disabled = g_settings.chroma_events_disabled;

    // Restart, or the same difficulty again: keep what was read (the file can't have changed in between unless a
    // CustomMaps reload ran, which builds new level data and so a new start).
    if (g_current && g_current->state != READ_FAILED && !strcmp(g_current->level_id, lr->level_id) &&
        !strcmp(g_current->path, lr->path) &&
        !strcmp(g_current->characteristic, lr->characteristic) && g_current->difficulty == lr->difficulty &&
        g_current->events_disabled == lr->events_disabled) { // Disable Chroma Events can change whether it's active
        free(lr);
        LOG("level: same beatmap again, Chroma data kept");
        return;
    }
    release_current();
    g_current = lr;
    lr->state = READ_RUNNING;
    lr->refs = 2;
    OrbisPthread thread;
    if (scePthreadCreate(&thread, NULL, read_thread, lr, "chroma_read") != 0) {
        LOG("level: can't start the reading thread");
        lr->state = READ_FAILED;
        lr->refs = 1;
        return;
    }
    scePthreadDetach(thread);
}

const ChMap *level_wait_map(const char *level_id, uint32_t timeout_ms)
{
    LevelRead *lr = g_current;
    if (!lr || strcmp(lr->level_id, level_id))
        return NULL;
    uint64_t start = sceKernelGetProcessTime();
    while (lr->state == READ_RUNNING) {
        if (sceKernelGetProcessTime() - start > (uint64_t)timeout_ms * 1000) {
            LOG("level: still reading after %u ms: no Chroma data for this level", timeout_ms);
            return NULL;
        }
        sceKernelUsleep(1000);
    }
    __sync_synchronize();
    if (start + 1000 < sceKernelGetProcessTime())
        LOG("level: waited %lu ms for the reading thread", (unsigned long)((sceKernelGetProcessTime() - start) / 1000));
    return lr->state == READ_DONE ? &lr->map : NULL;
}

static void *hook_load_beatmap_data(void *self, void *level_data, BeatmapKey key, float start_bpm,
                                    uint8_t designated_environment, void *target_env, void *original_env,
                                    int32_t data_version, void *modifiers, void *player_settings, uint8_t caching,
                                    const MethodInfo *mi)
{
    start_level(level_data, &key);
    return orig_load_beatmap_data(self, level_data, key, start_bpm, designated_environment, target_env, original_env,
                                  data_version, modifiers, player_settings, caching, mi);
}

int level_install_hooks(void)
{
    chroma_set_allocator(pages_realloc, pages_free);
    g_file_level_data_class = bridge_find_class(NULL, "", "FileSystemBeatmapLevelData");
    g_get_difficulty_beatmap = bridge_find_method(NULL, "", "FileSystemBeatmapLevelData", "GetDifficultyBeatmap", 1);
    uintptr_t addr = bridge_method_addr(NULL, "", "BeatmapDataLoader", "LoadBeatmapDataAsync", 10);
    if (!g_file_level_data_class || !g_get_difficulty_beatmap || !addr ||
        !hook_install("BeatmapDataLoader::LoadBeatmapDataAsync", addr, (void *)hook_load_beatmap_data,
                      (void **)&orig_load_beatmap_data)) {
        LOG("level: hook not installed (class %p, GetDifficultyBeatmap %p, LoadBeatmapDataAsync 0x%lx)",
            (void *)g_file_level_data_class, (void *)g_get_difficulty_beatmap, (unsigned long)addr);
        return 1;
    }
    return 0;
}
