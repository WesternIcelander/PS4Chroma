// Colors of notes, chain links, bombs and arcs, and of their spawn flash, cut effects and debris, as PC Chroma 2.9.20
// (docs/recon/pc-chroma.md 4.3-4.5, patch list 4.2; PS4 hook points in docs/recon/ps4-hooks.md).
//
// - Notes and chain links (GameNoteController.Init / BurstSliderGameNoteController.Init, post): NoteColorizer.Refresh:
//   ColorNoteVisuals._noteColor, and _Color in each of its property blocks with the block's alpha kept.
// - Chain links are made while BurstSliderSpawner.ProcessSliderData runs; they take their chain's record.
// - Bombs (NoteController.Init post, for BombNoteController): BombColorizer: _SimpleColor and _Color in the bomb's
//   property block; bombs without a color get the bomb material's own color back (they're pooled).
// - Arcs (SliderController.Init post): _initColor, which the controller copies to its shader every frame.
// - Spawn flash (BeatEffectSpawner.HandleNoteDidStartJump) and cut effects (NoteCutCoreEffectsSpawner.SpawnNoteCutEffect):
//   on PC, ColorManager.ColorForType returns the note's color during these calls. ColorForType is inlined on PS4, so
//   the color scheme's saber A and B colors hold the note's color during the call instead. Bombs flash in their own
//   color at alpha 0.5. spawnEffect / _disableSpawnEffect override "hide note spawn effect" per note.
// - Sabers take the color of the notes they cut (sabers.c).
// - Mirrored notes and bombs (the reflections some environments draw) take the color of the note they follow
//   (PC: MirroredNoteChromaTracker, each frame; here once, after Mirror, as colors don't change during a note's life).
// - disableDebris skips NoteDebrisSpawner.SpawnDebris and BombExplosionEffect.SpawnExplosion during the cut.

#include "notes.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "bridge/hook.h"
#include "bridge/il2cpp_bridge.h"
#include "log.h"
#include "settings.h"
#include "match.h"
#include "sabers.h"
#include "unity.h"

#define F(p, off, t) (*(t *)((uint8_t *)(p) + (off)))

// Offsets from the 2.04 dump.
#define NOTE_CONTROLLER_DATA       0x78 // NoteController._noteData
#define VISUALS_MPB_CONTROLLERS    0x30 // ColorNoteVisuals._materialPropertyBlockControllers
#define VISUALS_NOTE_COLOR         0x58 // ColorNoteVisuals._noteColor
#define SLIDER_INIT_COLOR          0xE4 // SliderController._initColor
#define BEAT_EFFECT_BOMB_COLOR     0x24 // BeatEffectSpawner._bombColorEffect
#define BEAT_EFFECT_COLOR_MANAGER  0x38 // BeatEffectSpawner._colorManager
#define BEAT_EFFECT_INIT_DATA      0x50 // BeatEffectSpawner._initData
#define INIT_DATA_HIDE_SPAWN       0x10 // BeatEffectSpawner.InitData.hideNoteSpawnEffect
#define CUT_SPAWNER_COLOR_MANAGER  0x50 // NoteCutCoreEffectsSpawner._colorManager
#define COLOR_MANAGER_SCHEME       0x10 // ColorManager._colorScheme
#define SCHEME_SABER_A             0x34 // ColorScheme._saberAColor
#define SCHEME_SABER_B             0x44 // ColorScheme._saberBColor

static Il2CppClass *g_bomb_class, *g_game_note_class, *g_chain_link_class, *g_visuals_class, *g_mpb_class,
    *g_renderer_class, *g_mirrored_bomb_class;
static int g_id_color, g_id_simple_color;

// ---- per-level caches of components (pooled controllers) -----------------------------------------------------------

#define CACHE_CAP 1024 // power of two; pools hold a few hundred controllers at most

typedef struct CacheSlot {
    void *key, *value;
} CacheSlot;

static CacheSlot g_visuals_cache[CACHE_CAP], g_bomb_cache[CACHE_CAP];
static unsigned g_cache_generation;
static Color g_bomb_original;
static int g_bomb_original_known;

static int g_links_resolved, g_links_unresolved;

// Starts the caches over when a new level's data was joined. Also resolves the shader property ids on first use
// (Shader.PropertyToID can't run inside the il2cpp_init hook).
static void caches_check(void)
{
    if (g_cache_generation == match_generation())
        return;
    g_cache_generation = match_generation();
    if (!g_id_color) {
        g_id_color = unity_property_id("_Color");
        g_id_simple_color = unity_property_id("_SimpleColor");
    }
    if (g_links_resolved || g_links_unresolved)
        LOG("notes: last level: chain links given their chain's record %d, made outside a chain spawn %d",
            g_links_resolved, g_links_unresolved);
    g_links_resolved = g_links_unresolved = 0;
    memset(g_visuals_cache, 0, sizeof(g_visuals_cache));
    memset(g_bomb_cache, 0, sizeof(g_bomb_cache));
    g_bomb_original_known = 0;
}

static void **cache_slot(CacheSlot *cache, void *key)
{
    uint32_t h = (uint32_t)(((uintptr_t)key >> 4) * 2654435761u) & (CACHE_CAP - 1);
    for (int n = 0; n < CACHE_CAP; n++, h = (h + 1) & (CACHE_CAP - 1)) {
        if (cache[h].key == key)
            return &cache[h].value;
        if (!cache[h].key) {
            cache[h].key = key;
            return &cache[h].value;
        }
    }
    return NULL; // full: look the component up every time
}

static void *cached_component(CacheSlot *cache, void *controller, Il2CppClass *klass, int in_children)
{
    void **slot = cache_slot(cache, controller);
    if (slot && *slot)
        return *slot;
    void *c = in_children ? unity_get_component_in_children(controller, klass, false)
                          : unity_get_component(controller, klass);
    if (slot)
        *slot = c;
    return c;
}

// ---- notes and chain links -----------------------------------------------------------------------------------------

static int colors_equal(Color a, Color b) { return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a; }

static Color to_color(ChColor c) { return (Color){c.r, c.g, c.b, c.a}; }

// Whether a note or chain link takes its Chroma color: PC's Disable Note Coloring leaves them (and so their spawn
// and cut effects and the sabers, which read the note's colorizer) with the scheme's colors. Bombs and arcs aren't
// affected.
static int note_colored(const ChObjectData *d)
{
    return d && d->has_color && !settings_level()->note_coloring_disabled;
}

// NoteColorizer.Refresh with the note's Chroma color.
static void color_note(void *controller, const ChObjectData *d)
{
    if (!note_colored(d))
        return;
    caches_check();
    void *visuals = cached_component(g_visuals_cache, controller, g_visuals_class, 0);
    if (!visuals || !unity_active_and_enabled(visuals))
        return;
    Color c = to_color(d->color);
    if (colors_equal(c, F(visuals, VISUALS_NOTE_COLOR, Color)))
        return;
    F(visuals, VISUALS_NOTE_COLOR, Color) = c;
    Il2CppArray *mpbs = F(visuals, VISUALS_MPB_CONTROLLERS, Il2CppArray *);
    uintptr_t n = mpbs ? il2cpp.array_length(mpbs) : 0;
    for (uintptr_t i = 0; i < n; i++) {
        void *mpbc = bridge_array_data(mpbs)[i];
        void *block = mpbc ? unity_mpb_controller_block(mpbc) : NULL;
        if (!block)
            continue;
        Color keep = c;
        keep.a = unity_block_color(block, g_id_color).a;
        unity_block_set_color(block, g_id_color, keep);
        unity_mpb_controller_apply(mpbc);
    }
}

typedef void (*game_note_init_fn)(void *self, void *note_data, const void *spawn_data, int32_t visual_modifier,
                                  float cut_angle_tolerance, float uniform_scale, const MethodInfo *mi);
typedef void (*chain_link_init_fn)(void *self, void *note_data, const void *spawn_data, int32_t visual_modifier,
                                   float uniform_scale, const MethodInfo *mi);
typedef void (*process_slider_fn)(void *slider_data, const void *spawn_data, uint8_t force_first, void *movement,
                                  void *process_note, const MethodInfo *mi);
static game_note_init_fn orig_game_note_init;
static chain_link_init_fn orig_chain_link_init;
static process_slider_fn orig_process_slider;
static void *g_spawning_chain; // SliderData of the chain whose links are being made

static void hook_game_note_init(void *self, void *note_data, const void *spawn_data, int32_t visual_modifier,
                                float cut_angle_tolerance, float uniform_scale, const MethodInfo *mi)
{
    orig_game_note_init(self, note_data, spawn_data, visual_modifier, cut_angle_tolerance, uniform_scale, mi);
    if (match_map())
        color_note(self, match_object_data(note_data));
}

static void hook_process_slider(void *slider_data, const void *spawn_data, uint8_t force_first, void *movement,
                                void *process_note, const MethodInfo *mi)
{
    void *was = g_spawning_chain;
    g_spawning_chain = slider_data;
    orig_process_slider(slider_data, spawn_data, force_first, movement, process_note, mi);
    g_spawning_chain = was;
}

static void hook_chain_link_init(void *self, void *note_data, const void *spawn_data, int32_t visual_modifier,
                                 float uniform_scale, const MethodInfo *mi)
{
    orig_chain_link_init(self, note_data, spawn_data, visual_modifier, uniform_scale, mi);
    if (!match_map())
        return;
    caches_check();
    int kind, index;
    if (!match_find(note_data, &kind, &index)) {
        // A new link: give it the chain's record (PC: BurstSliderDataRegisterer), so effects and debris find it too.
        if (g_spawning_chain && match_find(g_spawning_chain, &kind, &index)) {
            match_add(note_data, kind, index);
            g_links_resolved++;
        } else if (!g_spawning_chain) {
            g_links_unresolved++;
            if (g_links_unresolved == 1)
                LOG("notes: a chain link was made outside BurstSliderSpawner.ProcessSliderData");
        }
    }
    color_note(self, match_object_data(note_data));
}

// ---- bombs ---------------------------------------------------------------------------------------------------------

typedef void (*note_init_fn)(void *self, void *note_data, const void *spawn_data, float end_rotation,
                             float uniform_scale, uint8_t rotate_towards_player, uint8_t use_random_rotation,
                             const MethodInfo *mi);
static note_init_fn orig_note_init;

// BombColorizer: the bomb's color, or the bomb material's (_SimpleColor of the first bomb's renderer).
static int bomb_color(void *controller, const ChObjectData *d, Color *out)
{
    if (d && d->has_color) {
        *out = to_color(d->color);
        return 1;
    }
    if (!g_bomb_original_known) {
        void *renderer = unity_get_component_in_children(controller, g_renderer_class, false);
        void *material = renderer ? unity_shared_material(renderer) : NULL;
        if (!material)
            return 0;
        g_bomb_original = unity_material_color(material, g_id_simple_color);
        g_bomb_original_known = 1;
    }
    *out = g_bomb_original;
    return 1;
}

// BombColorizer.Refresh on a bomb or mirrored bomb.
static void color_bomb(void *self, void *note_data)
{
    caches_check();
    Color c;
    if (!bomb_color(self, match_object_data(note_data), &c))
        return;
    void *mpbc = cached_component(g_bomb_cache, self, g_mpb_class, 1);
    void *block = mpbc ? unity_mpb_controller_block(mpbc) : NULL;
    if (!block || colors_equal(c, unity_block_color(block, g_id_simple_color)))
        return;
    unity_block_set_color(block, g_id_simple_color, c);
    unity_block_set_color(block, g_id_color, c);
    unity_mpb_controller_apply(mpbc);
}

static void hook_note_init(void *self, void *note_data, const void *spawn_data, float end_rotation,
                           float uniform_scale, uint8_t rotate_towards_player, uint8_t use_random_rotation,
                           const MethodInfo *mi)
{
    orig_note_init(self, note_data, spawn_data, end_rotation, uniform_scale, rotate_towards_player,
                   use_random_rotation, mi);
    if (match_map() && bridge_object_class(self) == g_bomb_class)
        color_bomb(self, note_data);
}

// ---- mirrored notes and bombs --------------------------------------------------------------------------------------

typedef void (*mirror_fn)(void *self, void *followed, const MethodInfo *mi);
static mirror_fn orig_mirror_game_note, orig_mirror_note;

// MirroredGameNoteController.Mirror: the base Mirror (whose init events reset ColorNoteVisuals), then the scheme color.
static void hook_mirror_game_note(void *self, void *followed, const MethodInfo *mi)
{
    orig_mirror_game_note(self, followed, mi);
    if (match_map() && followed)
        color_note(self, match_object_data(F(followed, NOTE_CONTROLLER_DATA, void *)));
}

// MirroredNoteController<T>.Mirror, shared by all T: only mirrored bombs are handled here.
static void hook_mirror_note(void *self, void *followed, const MethodInfo *mi)
{
    orig_mirror_note(self, followed, mi);
    if (match_map() && followed && bridge_object_class(self) == g_mirrored_bomb_class)
        color_bomb(self, F(followed, NOTE_CONTROLLER_DATA, void *));
}

// ---- arcs ----------------------------------------------------------------------------------------------------------

typedef void (*slider_init_fn)(void *self, int32_t length_type, void *slider_data, const void *spawn_data,
                               float uniform_scale, float random_value, const MethodInfo *mi);
static slider_init_fn orig_slider_init;

static void hook_slider_init(void *self, int32_t length_type, void *slider_data, const void *spawn_data,
                             float uniform_scale, float random_value, const MethodInfo *mi)
{
    orig_slider_init(self, length_type, slider_data, spawn_data, uniform_scale, random_value, mi);
    const ChObjectData *d = match_map() ? match_object_data(slider_data) : NULL;
    if (d && d->has_color)
        F(self, SLIDER_INIT_COLOR, Color) = to_color(d->color);
}

// ---- effects -------------------------------------------------------------------------------------------------------

// The color scheme's saber colors hold `c` until restored (PC: ColorForType returns the note's color).
typedef struct SchemeSwap {
    void *scheme;
    Color a, b;
} SchemeSwap;

static void scheme_swap(SchemeSwap *s, void *color_manager, Color c)
{
    s->scheme = color_manager ? F(color_manager, COLOR_MANAGER_SCHEME, void *) : NULL;
    if (!s->scheme)
        return;
    s->a = F(s->scheme, SCHEME_SABER_A, Color);
    s->b = F(s->scheme, SCHEME_SABER_B, Color);
    F(s->scheme, SCHEME_SABER_A, Color) = c;
    F(s->scheme, SCHEME_SABER_B, Color) = c;
}

static void scheme_restore(SchemeSwap *s)
{
    if (!s->scheme)
        return;
    F(s->scheme, SCHEME_SABER_A, Color) = s->a;
    F(s->scheme, SCHEME_SABER_B, Color) = s->b;
}

typedef void (*note_jump_fn)(void *self, void *note_controller, const MethodInfo *mi);
static note_jump_fn orig_note_jump;

static void hook_note_jump(void *self, void *note_controller, const MethodInfo *mi)
{
    if (!match_map() || !note_controller) {
        orig_note_jump(self, note_controller, mi);
        return;
    }
    void *note_data = F(note_controller, NOTE_CONTROLLER_DATA, void *);
    const ChObjectData *d = match_object_data(note_data);
    Il2CppClass *klass = bridge_object_class(note_controller);
    SchemeSwap swap = {0};
    if (klass == g_bomb_class) {
        // PC sets the field for every bomb (and never puts it back).
        Color c;
        caches_check();
        if (bomb_color(note_controller, d, &c)) {
            c.a = 0.5f;
            F(self, BEAT_EFFECT_BOMB_COLOR, Color) = c;
        }
    } else if ((klass == g_game_note_class || klass == g_chain_link_class) && note_colored(d)) {
        scheme_swap(&swap, F(self, BEAT_EFFECT_COLOR_MANAGER, void *), to_color(d->color));
    }
    void *init_data = F(self, BEAT_EFFECT_INIT_DATA, void *);
    uint8_t hide = 0;
    int override = init_data && d && d->spawn_effect >= 0;
    if (override) {
        hide = F(init_data, INIT_DATA_HIDE_SPAWN, uint8_t);
        F(init_data, INIT_DATA_HIDE_SPAWN, uint8_t) = d->spawn_effect ? 0 : 1;
    }
    orig_note_jump(self, note_controller, mi);
    if (override)
        F(init_data, INIT_DATA_HIDE_SPAWN, uint8_t) = hide;
    scheme_restore(&swap);
}

typedef void (*note_cut_effect_fn)(void *self, const void *cut_info, void *note_controller, int32_t sparkles,
                                   int32_t explosions, const MethodInfo *mi);
static note_cut_effect_fn orig_note_cut_effect;

static void hook_note_cut_effect(void *self, const void *cut_info, void *note_controller, int32_t sparkles,
                                 int32_t explosions, const MethodInfo *mi)
{
    const ChObjectData *d =
        match_map() && note_controller ? match_object_data(F(note_controller, NOTE_CONTROLLER_DATA, void *)) : NULL;
    SchemeSwap swap = {0};
    if (note_colored(d))
        scheme_swap(&swap, F(self, CUT_SPAWNER_COLOR_MANAGER, void *), to_color(d->color));
    orig_note_cut_effect(self, cut_info, note_controller, sparkles, explosions, mi);
    scheme_restore(&swap);
}

typedef void (*note_was_cut_fn)(void *self, void *note_controller, const void *cut_info, const MethodInfo *mi);
static note_was_cut_fn orig_note_was_cut;
static void *g_cut_note; // NoteController being cut (NoteCutCoreEffectsSpawner.HandleNoteWasCut)

static void hook_note_was_cut(void *self, void *note_controller, const void *cut_info, const MethodInfo *mi)
{
    void *was = g_cut_note;
    g_cut_note = note_controller;
    orig_note_was_cut(self, note_controller, cut_info, mi);
    g_cut_note = was;
    // PC: NoteColorizerManager.ColorizeSaber on BeatmapObjectManager.noteWasCutEvent.
    if (match_map() && note_controller) {
        void *note_data = F(note_controller, NOTE_CONTROLLER_DATA, void *);
        const ChObjectData *d = match_object_data(note_data);
        sabers_note_cut(note_data, cut_info, note_colored(d) ? d : NULL);
    }
}

static int cut_without_debris(void)
{
    if (!g_cut_note || !match_map())
        return 0;
    const ChObjectData *d = match_object_data(F(g_cut_note, NOTE_CONTROLLER_DATA, void *));
    return d && d->disable_debris == 1;
}

typedef void (*spawn_debris_fn)(void *self, int32_t gameplay_type, Vector3 cut_point, Vector3 cut_normal,
                                float saber_speed, Vector3 saber_dir, Vector3 note_pos, Quaternion note_rotation,
                                Vector3 note_scale, int32_t color_type, float time_to_next, Vector3 move_vec,
                                const MethodInfo *mi);
static spawn_debris_fn orig_spawn_debris;

static void hook_spawn_debris(void *self, int32_t gameplay_type, Vector3 cut_point, Vector3 cut_normal,
                              float saber_speed, Vector3 saber_dir, Vector3 note_pos, Quaternion note_rotation,
                              Vector3 note_scale, int32_t color_type, float time_to_next, Vector3 move_vec,
                              const MethodInfo *mi)
{
    if (cut_without_debris())
        return;
    orig_spawn_debris(self, gameplay_type, cut_point, cut_normal, saber_speed, saber_dir, note_pos, note_rotation,
                      note_scale, color_type, time_to_next, move_vec, mi);
}

typedef void (*spawn_explosion_fn)(void *self, Vector3 pos, const MethodInfo *mi);
static spawn_explosion_fn orig_spawn_explosion;

static void hook_spawn_explosion(void *self, Vector3 pos, const MethodInfo *mi)
{
    if (cut_without_debris())
        return;
    orig_spawn_explosion(self, pos, mi);
}

// ---- install -------------------------------------------------------------------------------------------------------

static int hook(const char *klass, const char *method, int argc, void *replacement, void **orig)
{
    uintptr_t addr = bridge_method_addr(NULL, "", klass, method, argc);
    char name[128];
    snprintf(name, sizeof(name), "%s::%s", klass, method);
    if (addr && hook_install(name, addr, replacement, orig))
        return 0;
    LOG("notes: hook %s not installed (0x%lx)", name, (unsigned long)addr);
    return 1;
}

int notes_install_hooks(void)
{
    int bad = unity_init();
    g_bomb_class = bridge_find_class(NULL, "", "BombNoteController");
    g_game_note_class = bridge_find_class(NULL, "", "GameNoteController");
    g_chain_link_class = bridge_find_class(NULL, "", "BurstSliderGameNoteController");
    g_visuals_class = bridge_find_class(NULL, "", "ColorNoteVisuals");
    g_mpb_class = bridge_find_class(NULL, "", "MaterialPropertyBlockController");
    g_renderer_class = bridge_find_class("UnityEngine.CoreModule", "UnityEngine", "Renderer");
    g_mirrored_bomb_class = bridge_find_class(NULL, "", "MirroredBombNoteController");
    if (bad || !g_bomb_class || !g_game_note_class || !g_chain_link_class || !g_visuals_class || !g_mpb_class ||
        !g_renderer_class || !g_mirrored_bomb_class) {
        LOG("notes: classes or Unity methods not found: notes stay uncolored");
        return 1;
    }
    return hook("GameNoteController", "Init", 5, (void *)hook_game_note_init, (void **)&orig_game_note_init) +
           hook("BurstSliderGameNoteController", "Init", 4, (void *)hook_chain_link_init,
                (void **)&orig_chain_link_init) +
           hook("BurstSliderSpawner", "ProcessSliderData", 5, (void *)hook_process_slider,
                (void **)&orig_process_slider) +
           hook("NoteController", "Init", 6, (void *)hook_note_init, (void **)&orig_note_init) +
           hook("SliderController", "Init", 5, (void *)hook_slider_init, (void **)&orig_slider_init) +
           hook("BeatEffectSpawner", "HandleNoteDidStartJump", 1, (void *)hook_note_jump, (void **)&orig_note_jump) +
           hook("NoteCutCoreEffectsSpawner", "SpawnNoteCutEffect", 4, (void *)hook_note_cut_effect,
                (void **)&orig_note_cut_effect) +
           hook("NoteCutCoreEffectsSpawner", "HandleNoteWasCut", 2, (void *)hook_note_was_cut,
                (void **)&orig_note_was_cut) +
           hook("NoteDebrisSpawner", "SpawnDebris", 11, (void *)hook_spawn_debris, (void **)&orig_spawn_debris) +
           hook("BombExplosionEffect", "SpawnExplosion", 1, (void *)hook_spawn_explosion,
                (void **)&orig_spawn_explosion) +
           hook("MirroredGameNoteController", "Mirror", 1, (void *)hook_mirror_game_note,
                (void **)&orig_mirror_game_note) +
           // Found in the parent MirroredNoteController<INoteMirrorable> (shared generic code).
           hook("MirroredBombNoteController", "Mirror", 1, (void *)hook_mirror_note, (void **)&orig_mirror_note);
}
