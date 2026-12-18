// Light event colors, as PC Chroma 2.9.20 (Lighting/ChromaLightSwitchEventEffect.cs, Lighting/ChromaIDColorTween.cs,
// Colorizer/LightColorizer.cs).
//
// PC replaces each LightSwitchEventEffect with ChromaLightSwitchEventEffect, which keeps one ChromaIDColorTween per
// light. Here, for levels with Chroma active, the effect's two event handlers (HandleColorChangeBeatmapEvent,
// HandleColorBoostBeatmapEvent) are replaced by a port of Chroma's BasicCallback / BoostCallback / Refresh, and each
// light of the effect's group gets its own tween, run here: started, resumed and killed as the game's Tween is, and
// updated after the song-time TweeningManager's LateUpdate, setting the light through its ColorWasSet.
//
// - Each event resolves its Chroma record (every event has one on PC; events whose data was dropped for a bad value
//   have none and keep the current colors). A color colorizes the effect (all four colors: light 0/1, boost 0/1);
//   no color resets it to the scheme's.
// - lightID (step 9) selects the lights refreshed by the event: Chroma's table for the environment maps an id to an
//   index in the light group (lightids.c); without an entry the id is the index. The other lights keep their tween.
// - Normal color = colorizer color * the ColorSO's multiplier (MultipliedColorSO._multiplierColor, else white);
//   highlight color likewise with the highlight multipliers; white (ColorW) events keep ColorManager's colors.
// - Off (0) always uses light color 0 at the off intensity; fades (4, 8, 12) look at the next event of the type that
//   reaches the light (its lightID names the light's Chroma id, or it has none) and take its own color (or the
//   scheme's when it has none).
// - Flashes and fades use the event's easing and lerpType (Heck's easings; RGB or HSV), else Chroma's defaults.
// - Boost on/off recomputes each light's previous event (PC: Refresh(false)).
// - Strobe filter: the events BeatmapDataStrobeFilterTransform makes get the record of the event that ends their
//   streak (CustomJSONData's StrobeFilterCustomify); see the strobe filter section.

#include "lights.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <orbis/libkernel.h>

#include "bridge/hook.h"
#include "bridge/il2cpp_bridge.h"
#include "easings.h"
#include "lightids.h"
#include "log.h"
#include "match.h"
#include "pages.h"
#include "unity.h"

#define F(p, off, t) (*(t *)((uint8_t *)(p) + (off)))

// Offsets from the 2.04 dump.
#define EFFECT_LIGHT_COLOR0      0x20 // LightSwitchEventEffect._lightColor0 (ColorSO)
#define EFFECT_LIGHT_COLOR1      0x28
#define EFFECT_HIGHLIGHT_COLOR0  0x30
#define EFFECT_HIGHLIGHT_COLOR1  0x38
#define EFFECT_LIGHT_COLOR0_B    0x40
#define EFFECT_LIGHT_COLOR1_B    0x48
#define EFFECT_HIGHLIGHT_COLOR0_B 0x50
#define EFFECT_HIGHLIGHT_COLOR1_B 0x58
#define EFFECT_OFF_INTENSITY     0x60
#define EFFECT_LIGHT_ON_START    0x64 // _lightOnStart
#define EFFECT_LIGHTS_ID         0x68 // _lightsID
#define EFFECT_EVENT             0x6C // _event (BasicBeatmapEventType)
#define EFFECT_LIGHT_MANAGER     0x70 // _lightManager
#define EFFECT_TWEENING_MANAGER  0x80
#define EFFECT_COLOR_MANAGER     0x88
#define EFFECT_COLOR_TWEEN       0x90
#define MANAGER_DID_CHANGE       0x40 // LightWithIdManager._didChangeSomeColorsThisFrame
#define MULT_BASE                0x18 // MultipliedColorSO._baseColor
#define MULT_MULTIPLIER          0x20 // MultipliedColorSO._multiplierColor
#define SIMPLE_COLOR             0x18 // SimpleColorSO._color
#define ITEM_TIME                0x10 // BeatmapDataItem.time
#define EVENT_NEXT_SAME_TYPE     0x28 // BeatmapEventData.nextSameTypeEventData
#define EVENT_TYPE               0x34 // BasicBeatmapEventData.basicBeatmapEventType
#define EVENT_VALUE              0x38
#define EVENT_FLOAT_VALUE        0x3C
#define BOOST_ON                 0x30 // ColorBoostBeatmapEventData.boostColorsAreOn
#define BPM_CURRENT              0x20 // BpmController._currentBpm (get_currentBpm)
#define RVA_BPM_CTOR             0x01C5EBA0 // BpmController(InitData, BeatmapCallbacksController)
#define RVA_BPM_DISPOSE          0x01C5EC80

// Tweening.Tween's constants (Tween<T>.Update, isComplete), read from the game at start.
#define RVA_TWEEN_ONE     0x0327EFC4 // progress at which a tween is complete (1)
#define RVA_TWEEN_EPSILON 0x0327F014 // added to the duration when clamping the elapsed time (kEpsilon)

// Heck easings (ChEasing) Chroma uses by default.
#define EASE_LINEAR    0
#define EASE_OUT_CUBIC 6
#define EASE_OUT_EXPO  21

enum { COLOR0, COLOR1, COLOR_W };

static const MethodInfo *m_color_for_type, *m_kill, *m_get_time;
static Il2CppClass *g_multiplied_class, *g_simple_class;
static float g_tween_one = 1.0f, g_tween_epsilon = 0.001f;

// ---- per-effect and per-light state -------------------------------------------------------------------------------

// ChromaIDColorTween: the light's color tween (Tween<Color> fields and Chroma's).
typedef struct LightTween {
    void *light;      // ILightWithId
    int id;           // Chroma id (the table's key for the light's index, else 0)
    void *prev_event; // PreviousEvent
    void *next_of, *next; // cache: the next event (for this light) after next_of
    Color from, to;
    float start, duration, progress;
    int8_t easing;    // ChEasing
    int8_t lerp;      // 0 RGB, 1 HSV
    uint8_t started, killed;
    uint8_t running;  // in the tweening manager's active tweens
} LightTween;

#define EFFECTS_CAP 128
#define POOL_CAP    16384 // light tweens per level

typedef struct Effect {
    void *effect;          // LightSwitchEventEffect
    void *manager;         // its LightWithIdManager
    void *tweening;        // its (song-time) TweeningManager
    const MethodInfo *get_time; // its GetTime
    int lights_id;
    int event_type;        // _event: the colorizer's (and gradient's) event type
    uint8_t boost;         // _usingBoostColors
    uint8_t has_custom;    // LightColorizer._colors (all four set alike by events)
    Color custom;
    void *original[4];     // SimpleColorSO of light 0, 1, boost 0, boost 1
    Color light_mult[4];   // multipliers of light 0, 1, boost 0, boost 1
    Color high_mult[4];    // multipliers of highlight 0, 1, boost 0, boost 1
    LightTween *lights;    // the group's lights, in their order (registration order)
    int n_lights, cap;
    int prop_built;        // LightsPropagationGrouped, built on first use: groups of light indices
    int n_groups, groups_off, members_off; // into g_prop (n_groups + 1 starts, then the members)
} Effect;

static Effect g_effects[EFFECTS_CAP];
#define PROP_CAP 32768
static int32_t g_prop[PROP_CAP]; // propagation groups of this level's effects
static int g_prop_used;
static int g_n_effects;
static unsigned g_effects_generation = ~0u;
static LightTween *g_pool;
static int g_pool_used;
static int g_logged_full, g_logged_pool;
// Per level, logged when the next one starts.
static int g_handled, g_colored, g_colored_legacy, g_dropped, g_with_ids, g_ids_missing, g_gradients_started;
static int g_with_prop, g_prop_failed;
// Frame timing (PLAN.md step 12): frame-to-frame time while the level's callbacks run, and the light tick's own.
static uint64_t g_last_frame_us, g_frames_us, g_tick_us, g_tick_max_us, g_frame_max_us;
static int g_frames, g_frames_over_20, g_frames_over_33;
// The worst second: frames counted per second of play, the lowest count kept (and when, in play seconds).
static uint64_t g_sec_us, g_play_us, g_worst_at_us;
static int g_sec_frames, g_worst_sec = -1;

static Color mul(Color a, Color b) { return (Color){a.r * b.r, a.g * b.g, a.b * b.b, a.a * b.a}; }

static Color with_alpha(Color c, float a)
{
    c.a = a;
    return c;
}

static Color mult_alpha(Color c, float f)
{
    c.a *= f;
    return c;
}

// The ColorSO's multiplier and base (ChromaLightSwitchEventEffect / LightColorizer constructors).
static void color_so(void *so, Color *mult, void **base)
{
    *mult = (Color){1, 1, 1, 1};
    *base = NULL;
    if (!so)
        return;
    Il2CppClass *k = bridge_object_class(so);
    if (k == g_multiplied_class) {
        *mult = F(so, MULT_MULTIPLIER, Color);
        *base = F(so, MULT_BASE, void *);
    } else if (k == g_simple_class) {
        *base = so;
    }
}

static void level_changed(void)
{
    if (g_handled)
        LOG("lights: last level: %d events handled by %d light effects: %d with a color (%d legacy), %d with dropped "
            "data, %d with lightIDs (%d ids naming no light), %d gradients, %d with propIDs (%d failing as on PC)",
            g_handled, g_n_effects, g_colored, g_colored_legacy, g_dropped, g_with_ids, g_ids_missing,
            g_gradients_started, g_with_prop, g_prop_failed);
    g_gradients_started = g_with_prop = g_prop_failed = 0;
    if (g_frames > 1)
        LOG("perf: last level: %d frames in %.1f s, %.1f fps; slowest frame %.1f ms, %d over 20 ms, %d over 33 ms; "
            "worst second %d fps (at %.0f s); light tick %.0f us a frame, at most %.0f us; Chroma memory %zu KB, at most %zu KB",
            g_frames, g_frames_us / 1e6, g_frames * 1e6 / (double)g_frames_us, g_frame_max_us / 1e3, g_frames_over_20,
            g_frames_over_33, g_worst_sec, g_worst_at_us / 1e6, (double)g_tick_us / g_frames, (double)g_tick_max_us, pages_in_use() / 1024,
            pages_peak(1) / 1024);
    g_frames = g_frames_over_20 = g_frames_over_33 = 0;
    g_last_frame_us = g_frames_us = g_tick_us = g_tick_max_us = g_frame_max_us = 0;
    g_sec_us = g_play_us = g_worst_at_us = 0;
    g_sec_frames = 0;
    g_worst_sec = -1;
    g_handled = g_colored = g_colored_legacy = g_dropped = g_with_ids = g_ids_missing = 0;
    g_effects_generation = match_generation();
    g_n_effects = 0;
    g_pool_used = 0;
    g_prop_used = 0;
}

static Color normal_color(Effect *e, int32_t value);

// The effect's lights, as they are now: lights that registered since get a tween (PC: RegisterLight), off unless
// _lightOnStart. Their color isn't set here (on PC the light manager's color overrides it right after).
static void sync_lights(Effect *e)
{
    void **items;
    int n = lightids_group(e->manager, e->lights_id, &items);
    if (n <= e->n_lights)
        return;
    if (n > e->cap) {
        int cap = n * 2 > 32 ? n * 2 : 32;
        if (!g_pool || g_pool_used + cap > POOL_CAP) {
            if (!g_logged_pool++)
                LOG("lights: more than %d lights: the rest keep their color", POOL_CAP);
            n = e->cap;
            if (n <= e->n_lights)
                return;
        } else {
            LightTween *t = &g_pool[g_pool_used];
            g_pool_used += cap;
            if (e->n_lights)
                memcpy(t, e->lights, (size_t)e->n_lights * sizeof *t);
            e->lights = t;
            e->cap = cap;
        }
    }
    Color c = normal_color(e, 0);
    if (!F(e->effect, EFFECT_LIGHT_ON_START, uint8_t))
        c = with_alpha(c, F(e->effect, EFFECT_OFF_INTENSITY, float));
    for (int i = e->n_lights; i < n; i++) {
        LightTween *t = &e->lights[i];
        memset(t, 0, sizeof *t);
        t->light = items[i];
        t->id = lightids_reverse(e->manager, e->lights_id, i);
        t->from = t->to = c;
        t->killed = 1;
    }
    e->n_lights = n;
}

static Effect *effect_state(void *effect)
{
    if (g_effects_generation != match_generation())
        level_changed();
    for (int i = 0; i < g_n_effects; i++)
        if (g_effects[i].effect == effect) {
            sync_lights(&g_effects[i]);
            return &g_effects[i];
        }
    if (g_n_effects == EFFECTS_CAP) {
        if (!g_logged_full++)
            LOG("lights: more than %d light effects: the rest keep the game's colors", EFFECTS_CAP);
        return NULL;
    }
    if (!g_pool) {
        g_pool = pages_realloc(NULL, POOL_CAP * sizeof *g_pool);
        if (!g_pool)
            LOG("lights: no memory for light tweens");
    }
    Effect *e = &g_effects[g_n_effects++];
    memset(e, 0, sizeof *e);
    e->effect = effect;
    e->manager = F(effect, EFFECT_LIGHT_MANAGER, void *);
    e->tweening = F(effect, EFFECT_TWEENING_MANAGER, void *);
    e->get_time = e->tweening ? il2cpp.class_get_method_from_name(bridge_object_class(e->tweening), "GetTime", 0) : NULL;
    if (!e->get_time || !e->get_time->methodPointer)
        e->get_time = m_get_time;
    e->lights_id = F(effect, EFFECT_LIGHTS_ID, int32_t);
    e->event_type = F(effect, EFFECT_EVENT, int32_t);
    static const int light_off[4] = {EFFECT_LIGHT_COLOR0, EFFECT_LIGHT_COLOR1, EFFECT_LIGHT_COLOR0_B,
                                     EFFECT_LIGHT_COLOR1_B};
    static const int high_off[4] = {EFFECT_HIGHLIGHT_COLOR0, EFFECT_HIGHLIGHT_COLOR1, EFFECT_HIGHLIGHT_COLOR0_B,
                                    EFFECT_HIGHLIGHT_COLOR1_B};
    void *unused;
    for (int i = 0; i < 4; i++) {
        color_so(F(effect, light_off[i], void *), &e->light_mult[i], &e->original[i]);
        color_so(F(effect, high_off[i], void *), &e->high_mult[i], &unused);
    }
    // The effect's own tween drives the whole group through SetColorForId: it must not run any more.
    void *tween = F(effect, EFFECT_COLOR_TWEEN, void *);
    if (tween)
        ((void (*)(void *, const MethodInfo *))m_kill->methodPointer)(tween, m_kill);
    if (e->manager)
        lightids_check(e->manager);
    sync_lights(e);
    return e;
}

// ---- colors --------------------------------------------------------------------------------------------------------

static int color_type(int32_t value) // BeatmapEventDataLightsExtensions.GetLightColorTypeFromEventDataValue
{
    switch (value) {
    case 5: case 6: case 7: case 8: return COLOR1;
    case 9: case 10: case 11: case 12: return COLOR_W;
    default: return COLOR0;
    }
}

static int is_fade(int32_t v) { return v == 4 || v == 8 || v == 12; }

static int is_fixed_duration(int32_t v) { return v == 2 || v == 6 || v == 10 || v == 3 || v == 7 || v == 11 || v == -1; }

static Color white_color(Effect *e) // ColorManager.ColorForType(EnvironmentColorType.ColorW, boost)
{
    void *cm = F(e->effect, EFFECT_COLOR_MANAGER, void *);
    typedef Color (*fn)(void *, int32_t, uint8_t, const MethodInfo *);
    return cm ? ((fn)m_color_for_type->methodPointer)(cm, 2, e->boost, m_color_for_type) : (Color){1, 1, 1, 1};
}

// LightColorizer.Color[i]: the event's color, else the scheme's (the base SimpleColorSO).
static Color colorizer_color(Effect *e, int i)
{
    if (e->has_custom)
        return e->custom;
    return e->original[i] ? F(e->original[i], SIMPLE_COLOR, Color) : (Color){0, 0, 0, 0};
}

static Color normal_color(Effect *e, int32_t value)
{
    int t = color_type(value);
    if (t == COLOR_W)
        return white_color(e);
    int i = t + (e->boost ? 2 : 0);
    return mul(colorizer_color(e, i), e->light_mult[i]);
}

static Color highlight_color(Effect *e, int32_t value)
{
    int t = color_type(value);
    if (t == COLOR_W)
        return white_color(e);
    int i = t + (e->boost ? 2 : 0);
    return mul(colorizer_color(e, i), e->high_mult[i]);
}

// The game's own normal color (LightSwitchEventEffect.GetNormalColor): the scheme's.
static Color scheme_normal_color(Effect *e, int32_t value)
{
    int t = color_type(value);
    if (t == COLOR_W)
        return white_color(e);
    int i = t + (e->boost ? 2 : 0);
    Color base = e->original[i] ? F(e->original[i], SIMPLE_COLOR, Color) : (Color){0, 0, 0, 0};
    return mul(base, e->light_mult[i]);
}

// ---- light tweens (Tween<Color> and ChromaIDColorTween) ------------------------------------------------------------

static float song_time(Effect *e)
{
    return e->tweening ? ((float (*)(void *, const MethodInfo *))e->get_time->methodPointer)(e->tweening, e->get_time)
                       : 0.0f;
}

static void tween_set_color(Effect *e, LightTween *t, Color c) // ChromaIDColorTween.SetColor
{
    if (!t->light || !lightids_is_registered(t->light))
        return;
    if (e->manager)
        F(e->manager, MANAGER_DID_CHANGE, uint8_t) = 1;
    lightids_color_was_set(t->light, c);
}

static Color tween_value(const LightTween *t, float progress) // ChromaIDColorTween.GetValue
{
    float p = heck_ease(progress, t->easing);
    return t->lerp == 1 ? lerp_hsv(t->from, t->to, p) : lerp_rgb(t->from, t->to, p);
}

static void tween_force_update(Effect *e, LightTween *t) { tween_set_color(e, t, tween_value(t, t->progress)); }

// TweeningManager.RestartTween / ResumeTween (Tween.Restart / Resume: started and killed cleared).
static void tween_restart(Effect *e, LightTween *t)
{
    t->start = song_time(e);
    t->progress = 0;
    t->started = t->killed = 0;
    t->running = 1;
}

static void tween_resume(LightTween *t)
{
    t->started = t->killed = 0;
    t->running = 1;
}

// Tween<Color>.Update(currentTime), then the manager drops the tween once complete.
static void tween_update(Effect *e, LightTween *t, float now)
{
    float elapsed = now - t->start, end = t->duration + g_tween_epsilon;
    if (elapsed > end)
        elapsed = end;
    if (!t->started && elapsed > 0)
        t->started = 1;
    t->progress = t->duration > 0 ? (elapsed > 0 ? elapsed : 0) / t->duration : g_tween_one;
    tween_force_update(e, t);
    if (t->progress >= g_tween_one)
        t->running = 0;
}

// ---- gradients (ChromaGradientController) --------------------------------------------------------------------------

#define GRADIENT_TYPES 64 // event types with a gradient slot (light events are below 20)

typedef struct Gradient {
    uint8_t active;
    int8_t easing;
    Color from, to;
    float start, duration; // seconds
} Gradient;

static Gradient g_gradients[GRADIENT_TYPES];
static unsigned g_gradients_generation = ~0u;
static void *g_bpm; // the level's BpmController
static int g_logged_no_bpm;

static Gradient *gradient(int type)
{
    if (g_gradients_generation != match_generation()) {
        g_gradients_generation = match_generation();
        memset(g_gradients, 0, sizeof g_gradients);
    }
    return type >= 0 && type < GRADIENT_TYPES ? &g_gradients[type] : NULL;
}

// ChromaGradientEvent.Interpolate.
static Color gradient_color(const Gradient *g, float now, int *on_last)
{
    float t = now - g->start;
    *on_last = 0;
    if (t < 0)
        return g->from;
    if (t <= g->duration)
        return lerp_rgb(g->from, g->to, heck_ease(t / g->duration, g->easing));
    *on_last = 1;
    return g->to;
}

static void refresh(Effect *e, int hard, LightTween **sel, int n_sel, void *event, int8_t easing, int8_t lerp);

// AddGradient: replaces the type's gradient; returns its color now (kept only while it isn't over).
static Color gradient_add(Effect *e, const ChEventData *d, float event_time)
{
    Gradient *g = gradient(e->event_type);
    float bpm = g_bpm ? F(g_bpm, BPM_CURRENT, float) : 0;
    if (!g_bpm && !g_logged_no_bpm++)
        LOG("lights: no BpmController: gradients end at once");
    Gradient n = {0};
    n.easing = d->grad_easing;
    n.from = (Color){d->grad_start.r, d->grad_start.g, d->grad_start.b, d->grad_start.a};
    n.to = (Color){d->grad_end.r, d->grad_end.g, d->grad_end.b, d->grad_end.a};
    n.start = event_time;
    n.duration = bpm != 0 ? (60 * d->grad_duration) / bpm : 0;
    int on_last;
    Color c = gradient_color(&n, song_time(e), &on_last);
    if (g) {
        *g = n;
        g->active = !on_last;
    }
    g_gradients_started++;
    return c;
}

static void gradient_cancel(Effect *e)
{
    Gradient *g = gradient(e->event_type);
    if (g)
        g->active = 0;
}

static int gradient_active(Effect *e)
{
    Gradient *g = gradient(e->event_type);
    return g && g->active;
}

// Tick: each running gradient colorizes its type's effects (all four colors) and refreshes them (soft).
static void gradients_tick(float now)
{
    for (int type = 0; type < GRADIENT_TYPES; type++) {
        Gradient *g = gradient(type);
        if (!g->active)
            continue;
        int on_last;
        Color c = gradient_color(g, now, &on_last);
        for (int i = 0; i < g_n_effects; i++) {
            Effect *e = &g_effects[i];
            if (e->event_type != type)
                continue;
            e->has_custom = 1;
            e->custom = c;
            refresh(e, 0, NULL, 0, NULL, -1, -1);
        }
        if (on_last)
            g->active = 0;
    }
}

// Each frame (after the beatmap callbacks): the gradients, then the running light tweens. Time is the effects'
// tweening manager's (song time), as for the game's tweens.
static void tick(void)
{
    if (g_effects_generation != match_generation() || !match_map() || !g_n_effects)
        return;
    float now = song_time(&g_effects[0]);
    int have_now = 1;
    gradients_tick(now);
    for (int i = 0; i < g_n_effects; i++) {
        Effect *e = &g_effects[i];
        for (int k = 0; k < e->n_lights; k++) {
            LightTween *t = &e->lights[k];
            if (!t->running)
                continue;
            if (t->killed) { // removed without an update
                t->running = 0;
                continue;
            }
            if (!have_now++)
                now = song_time(e);
            tween_update(e, t, now);
        }
    }
}

// ---- refresh -------------------------------------------------------------------------------------------------------

static int names_id(const ChEventData *d, int id)
{
    const ChMap *m = match_map();
    for (int i = 0; m && i < d->lightid_n; i++)
        if (m->ids[d->lightid_off + i] == id)
            return 1;
    return 0;
}

// The next event of the same type for a light (PC: ChromaEventData.NextSameTypeEvent[tween.Id], else [-1]): the first
// later event of the type whose lightID names the light's id or that has no lightID; events whose data was dropped
// don't count. Resolved for several lights at once, scanning until each has one.
static void next_events(void *event, LightTween **sel, int n_sel, void **out)
{
    int pending = n_sel;
    for (int i = 0; i < n_sel; i++)
        out[i] = NULL;
    for (void *n = F(event, EVENT_NEXT_SAME_TYPE, void *); n && pending; n = F(n, EVENT_NEXT_SAME_TYPE, void *)) {
        const ChEventData *d;
        int r = match_event_data(n, &d);
        if (r < 0)
            continue;
        int plain = r == 0 || !(d->has & CH_E_LIGHTID);
        for (int i = 0; i < n_sel; i++)
            if (!out[i] && (plain || names_id(d, sel[i]->id))) {
                out[i] = n;
                pending--;
            }
    }
}

// CheckNextEventForFadeBetter for one light.
static void check_next_fade(Effect *e, LightTween *t, void *event, void *next, int hard, int8_t easing, int8_t lerp)
{
    if (!next || !is_fade(F(next, EVENT_VALUE, int32_t)))
        return;
    int32_t value = F(event, EVENT_VALUE, int32_t), next_value = F(next, EVENT_VALUE, int32_t);
    float fvalue = F(event, EVENT_FLOAT_VALUE, float), next_fvalue = F(next, EVENT_FLOAT_VALUE, float);
    int next_type = color_type(next_value);
    const ChEventData *nd;
    Color next_color;
    if (next_type != COLOR_W && match_event_data(next, &nd) == 1 && (nd->has & CH_E_COLOR)) {
        int i = next_type + (e->boost ? 2 : 0);
        next_color = mul((Color){nd->color.r, nd->color.g, nd->color.b, nd->color.a}, e->light_mult[i]);
    } else {
        next_color = scheme_normal_color(e, next_value);
    }
    next_color = mult_alpha(next_color, next_fvalue);
    Color prev = t->to;
    if (value == 0)
        prev = with_alpha(next_color, 0);
    else if (!is_fixed_duration(value))
        prev = mult_alpha(normal_color(e, value), fvalue);
    t->from = prev;
    t->to = next_color;
    tween_force_update(e, t);
    if (!hard)
        return;
    t->start = F(event, ITEM_TIME, float); // SetStartTimeAndEndTime
    t->duration = F(next, ITEM_TIME, float) - t->start;
    t->easing = easing >= 0 ? easing : EASE_LINEAR;
    t->lerp = lerp >= 0 ? lerp : 0;
    tween_resume(t);
}

#define SELECT_CAP 1024

// ChromaLightSwitchEventEffect.Refresh: sel = the selected lights (NULL: all of the effect's); easing and lerp -1
// when the event has none.
static void refresh(Effect *e, int hard, LightTween **sel, int n_sel, void *event, int8_t easing, int8_t lerp)
{
    static LightTween *all[SELECT_CAP];
    static void *nexts[SELECT_CAP];
    if (!sel) {
        n_sel = e->n_lights < SELECT_CAP ? e->n_lights : SELECT_CAP;
        for (int i = 0; i < n_sel; i++)
            all[i] = &e->lights[i];
        sel = all;
    }
    // The fade check needs each light's next event: found for all selected lights at once (for a hard refresh, all
    // share the event; a soft one is per light's own previous event).
    if (hard) {
        next_events(event, sel, n_sel, nexts);
        for (int k = 0; k < n_sel; k++) {
            sel[k]->next_of = event;
            sel[k]->next = nexts[k];
        }
    }
    float off = F(e->effect, EFFECT_OFF_INTENSITY, float);
    for (int k = 0; k < n_sel; k++) {
        LightTween *t = sel[k];
        void *prev;
        if (hard) {
            t->prev_event = prev = event;
        } else {
            if (!t->prev_event)
                return; // as PC: a light without a previous event ends the whole refresh
            prev = t->prev_event;
            if (t->next_of != prev) {
                next_events(prev, &t, 1, &t->next);
                t->next_of = prev;
            }
            nexts[k] = t->next;
        }
        int32_t value = F(prev, EVENT_VALUE, int32_t);
        float fvalue = F(prev, EVENT_FLOAT_VALUE, float);
        switch (value) {
        case 0:
        case 1: case 5: case 9:
        case 4: case 8: case 12: {
            if (hard)
                t->killed = 1;
            Color c = value == 0 ? with_alpha(normal_color(e, 0), off * fvalue) : mult_alpha(normal_color(e, value), fvalue);
            t->from = t->to = c;
            tween_set_color(e, t, c);
            check_next_fade(e, t, prev, nexts[k], hard, easing, lerp);
            break;
        }
        case 2: case 6: case 10:
        case 3: case 7: case 11: case -1: {
            int flash = value == 2 || value == 6 || value == 10;
            t->from = mult_alpha(highlight_color(e, value), fvalue);
            t->to = flash ? mult_alpha(normal_color(e, value), fvalue) : with_alpha(normal_color(e, value), off * fvalue);
            tween_force_update(e, t);
            if (hard) {
                t->duration = flash ? 0.6f : 1.5f;
                t->easing = easing >= 0 ? easing : flash ? EASE_OUT_CUBIC : EASE_OUT_EXPO;
                t->lerp = lerp >= 0 ? lerp : 0;
                tween_restart(e, t);
            }
            break;
        }
        default:
            break;
        }
    }
}

// ---- propagation groups (LightColorizer.LightsPropagationGrouped, for the deprecated propID) ----------------------

#define RINGS_MANAGER_RINGS 0x40 // TrackLaneRingsManager._rings
static Il2CppClass *g_rings_manager_class;

// The ring (index in its manager, first manager first) whose transform is the light's or one of its parents', else -1.
static int ring_index(void *transform, Il2CppArray *managers)
{
    int nm = managers ? (int)il2cpp.array_length(managers) : 0;
    for (void *t = transform; t; t = unity_parent(t))
        for (int m = 0; m < nm; m++) {
            void *mgr = bridge_array_data(managers)[m];
            Il2CppArray *rings = mgr ? F(mgr, RINGS_MANAGER_RINGS, Il2CppArray *) : NULL;
            int n = rings ? (int)il2cpp.array_length(rings) : 0;
            for (int i = 0; i < n; i++) {
                void *ring = bridge_array_data(rings)[i];
                if (ring && unity_transform(ring) == t)
                    return i;
            }
        }
    return -1;
}

// Groups by the rounded z of each MonoBehaviour light (rings: 1000 + the ring's index), in the order the keys first
// appear (Dictionary order).
static void build_propagation(Effect *e)
{
    e->prop_built = 1;
    e->n_groups = 0;
    int n = e->n_lights;
    if (g_prop_used + 3 * n + 1 > PROP_CAP) {
        LOG("lights: no room for propagation groups");
        return;
    }
    static int32_t keys[4096], light_key[4096];
    if (n > 4096)
        n = 4096;
    Il2CppArray *managers = g_rings_manager_class ? unity_find_objects(g_rings_manager_class) : NULL;
    int n_keys = 0;
    for (int i = 0; i < n; i++) {
        void *light = e->lights[i].light;
        light_key[i] = -1;
        if (!lightids_is_mono_behaviour(light))
            continue;
        void *t = unity_transform(light);
        if (!t)
            continue;
        int z = (int)rintf(unity_position(t).z); // Mathf.RoundToInt: half to even
        int ring = ring_index(t, managers);
        if (ring >= 0)
            z = 1000 + ring;
        int k;
        for (k = 0; k < n_keys; k++)
            if (keys[k] == z)
                break;
        if (k == n_keys)
            keys[n_keys++] = z;
        light_key[i] = k;
    }
    e->n_groups = n_keys;
    e->groups_off = g_prop_used;
    e->members_off = g_prop_used + n_keys + 1;
    int at = e->members_off;
    for (int k = 0; k < n_keys; k++) {
        g_prop[e->groups_off + k] = at;
        for (int i = 0; i < n; i++)
            if (light_key[i] == k)
                g_prop[at++] = i;
    }
    g_prop[e->groups_off + n_keys] = at;
    g_prop_used = at;
}

// GetPropagationLightWithId(s): the lights of the groups named (duplicates once). Returns -1 where PC throws (an id
// it can't convert, a negative id).
static int select_propagation(Effect *e, const ChEventData *d, LightTween **sel, int cap)
{
    if (d->propid_bad)
        return -1;
    if (!e->prop_built)
        build_propagation(e);
    const ChMap *m = match_map();
    int n = 0;
    for (int i = 0; i < d->propid_n; i++) {
        int id = m->ids[d->propid_off + i];
        if (id < 0)
            return -1;
        if (id >= e->n_groups)
            continue;
        for (int k = g_prop[e->groups_off + id]; k < g_prop[e->groups_off + id + 1] && n < cap; k++) {
            LightTween *t = &e->lights[g_prop[k]];
            int dup = 0;
            for (int j = 0; j < n && !dup; j++)
                dup = sel[j] == t;
            if (!dup)
                sel[n++] = t;
        }
    }
    return n;
}

// ---- hooks ---------------------------------------------------------------------------------------------------------

typedef void (*handler_fn)(void *self, void *event, const MethodInfo *mi);
static handler_fn orig_color_change, orig_color_boost;

// ChromaLightSwitchEventEffect.BasicCallback.
static void hook_color_change(void *self, void *event, const MethodInfo *mi)
{
    Effect *e = match_map() && event ? effect_state(self) : NULL;
    if (!e) {
        orig_color_change(self, event, mi);
        return;
    }
    static LightTween *sel[SELECT_CAP];
    LightTween **selp = NULL;
    int n_sel = 0;
    int8_t easing = -1, lerp = -1;
    const ChEventData *d;
    int r = match_event_data(event, &d);
    g_handled++;
    if (r == 1 && (d->has & CH_E_PROPID)) { // propID, deprecated: before lightID, which it then overrides
        g_with_prop++;
        n_sel = select_propagation(e, d, sel, SELECT_CAP);
        if (n_sel < 0) { // PC throws here: the event does nothing
            g_prop_failed++;
            return;
        }
        selp = sel;
    }
    if (r >= 0) { // a record: its gradient or color, else none
        int has = 0;
        Color c = {0, 0, 0, 0};
        if (r == 1 && (d->has & CH_E_GRADIENT)) {
            c = gradient_add(e, d, F(event, ITEM_TIME, float));
            has = 1;
        }
        if (r == 1 && (d->has & CH_E_COLOR)) {
            c = (Color){d->color.r, d->color.g, d->color.b, d->color.a};
            has = 1;
            gradient_cancel(e);
            g_colored++;
            g_colored_legacy += (d->has & CH_E_LEGACY) != 0;
        }
        if (has) {
            e->has_custom = 1;
            e->custom = c;
        } else if (!gradient_active(e)) {
            e->has_custom = 0;
        }
        if (r == 1 && (d->has & CH_E_LIGHTID) && !(d->has & CH_E_PROPID)) { // LightColorizer.GetLightWithIds
            const ChMap *m = match_map();
            g_with_ids++;
            selp = sel;
            for (int i = 0; i < d->lightid_n && n_sel < SELECT_CAP; i++) {
                int index = lightids_index(e->manager, e->lights_id, m->ids[d->lightid_off + i]);
                if (index >= 0 && index < e->n_lights)
                    sel[n_sel++] = &e->lights[index];
                else
                    g_ids_missing++;
            }
        }
        if (r == 1 && (d->has & CH_E_EASING))
            easing = d->easing;
        if (r == 1 && (d->has & CH_E_LERP))
            lerp = d->lerp;
    } else {
        g_dropped++;
    }
    refresh(e, 1, selp, n_sel, event, easing, lerp);
}

// ChromaLightSwitchEventEffect.BoostCallback.
static void hook_color_boost(void *self, void *event, const MethodInfo *mi)
{
    Effect *e = match_map() && event ? effect_state(self) : NULL;
    if (!e) {
        orig_color_boost(self, event, mi);
        return;
    }
    uint8_t on = F(event, BOOST_ON, uint8_t) != 0;
    if (on == e->boost)
        return;
    e->boost = on;
    refresh(e, 0, NULL, 0, NULL, -1, -1);
}

// The light tweens and gradients run after the frame's events. Not from TweeningManager.LateUpdate: the song-time
// manager switches itself off while it has no tweens of its own, and the effects' own tweens are killed here.
typedef void (*manual_update_fn)(void *self, float song_time, const MethodInfo *mi);
static manual_update_fn orig_callbacks_update;

static void hook_callbacks_update(void *self, float song_time, const MethodInfo *mi)
{
    orig_callbacks_update(self, song_time, mi);
    // ManualUpdate runs several times a frame (one per callbacks controller): the tick runs once.
    static int last_frame = -1;
    int frame = unity_frame_count();
    if (frame == last_frame)
        return;
    last_frame = frame;
    if (!match_map()) {
        tick();
        return;
    }
    uint64_t t0 = sceKernelGetProcessTime();
    tick();
    uint64_t t1 = sceKernelGetProcessTime();
    if (g_effects_generation == match_generation()) {
        if (g_last_frame_us && t0 > g_last_frame_us && t0 - g_last_frame_us < 1000000) { // gaps over 1 s: paused
            uint64_t dt = t0 - g_last_frame_us;
            g_frames++;
            g_frames_us += dt;
            g_frames_over_20 += dt > 20000;
            g_frames_over_33 += dt > 33333;
            g_play_us += dt;
            g_sec_us += dt;
            g_sec_frames++;
            if (g_sec_us >= 1000000) {
                if (g_worst_sec < 0 || g_sec_frames < g_worst_sec) {
                    g_worst_sec = g_sec_frames;
                    g_worst_at_us = g_play_us;
                }
                g_sec_us = 0;
                g_sec_frames = 0;
            }
            if (dt > g_frame_max_us)
                g_frame_max_us = dt;
            g_tick_us += t1 - t0;
            if (t1 - t0 > g_tick_max_us)
                g_tick_max_us = t1 - t0;
        }
        g_last_frame_us = t0;
    }
}

// ---- strobe filter -------------------------------------------------------------------------------------------------
// BeatmapDataStrobeFilterTransform.CreateTransformedData merges each streak of core light events (types 0-4, not
// fades) less than 0.1 s apart into two new events, made when the next event of the type (the one that ends the streak)
// arrives; CustomJSONData gives both that event's customData. On PS4 the event constructor and StrobeStreakData are
// inlined into the method, so: before it runs, its streak logic is replayed on the input to find the event that ends
// each merged streak, per type; after it, the events not in the input are the new ones, two per merged streak in time
// order, and the k-th pair of a type takes the record of the k-th streak end of that type.

#define STROBE_TYPES 5

typedef void *(*strobe_transform_fn)(void *data, void *options, const MethodInfo *mi);
static strobe_transform_fn orig_strobe_transform;

// Mathf.Approximately: |a - b| < max(1e-6 * max(|a|, |b|), Mathf.Epsilon * 8). The second bound is a denormal, which
// the console flushes to zero (two event times of 0 compared unequal here, while the game merges them): equal values
// count as approximately equal.
static int approximately(float a, float b)
{
    float d = a > b ? a - b : b - a, m = (a < 0 ? -a : a) > (b < 0 ? -b : b) ? (a < 0 ? -a : a) : (b < 0 ? -b : b);
    return d == 0 || d < 1e-6f * m;
}

static int cmp_ptr(const void *a, const void *b)
{
    uintptr_t x = *(const uintptr_t *)a, y = *(const uintptr_t *)b;
    return x < y ? -1 : x > y;
}

static void *hook_strobe_transform(void *data, void *options, const MethodInfo *mi)
{
    void **in = NULL, **out = NULL, **ends = NULL;
    int n_in = 0, n_out = 0;
    if (!match_map() || match_basic_events(data, &in, &n_in) != 0)
        return orig_strobe_transform(data, options, mi);
    // Replay: ends[] lists the streak-ending events per type, in order (CreateTransformedData's loop).
    ends = pages_realloc(NULL, (size_t)(n_in > 0 ? n_in : 1) * sizeof(void *));
    int n_ends[STROBE_TYPES] = {0}, first_end[STROBE_TYPES], total_ends = 0;
    struct { int active; float start, last; } st[STROBE_TYPES] = {{0}};
    if (ends) {
        // Two passes: count per type, then fill per-type ranges.
        for (int pass = 0; pass < 2; pass++) {
            memset(st, 0, sizeof st);
            int fill[STROBE_TYPES] = {0};
            for (int i = 0; i < n_in; i++) {
                void *ev = in[i];
                int32_t type = F(ev, EVENT_TYPE, int32_t), value = F(ev, EVENT_VALUE, int32_t);
                float t = F(ev, ITEM_TIME, float);
                if (type < 0 || type >= STROBE_TYPES || is_fade(value))
                    continue;
                if (st[type].active && t - st[type].last < 0.1f) {
                    st[type].last = t;
                    continue;
                }
                if (st[type].active && !approximately(st[type].start, st[type].last)) {
                    if (pass == 0)
                        n_ends[type]++;
                    else
                        ends[first_end[type] + fill[type]++] = ev;
                }
                st[type].active = 1;
                st[type].start = st[type].last = t;
            }
            if (pass == 0)
                for (int k = 0; k < STROBE_TYPES; k++) {
                    first_end[k] = total_ends;
                    total_ends += n_ends[k];
                }
        }
        qsort(in, (size_t)n_in, sizeof(void *), cmp_ptr);
    }
    void *r = orig_strobe_transform(data, options, mi);
    int given = 0, unpaired = 0;
    if (ends && match_basic_events(r, &out, &n_out) == 0) {
        int seen[STROBE_TYPES] = {0};
        for (int i = 0; i < n_out; i++) {
            void *ev = out[i];
            if (bsearch(&ev, in, (size_t)n_in, sizeof(void *), cmp_ptr))
                continue;
            int32_t type = F(ev, EVENT_TYPE, int32_t);
            int pair = type >= 0 && type < STROBE_TYPES ? seen[type]++ / 2 : -1;
            if (pair < 0 || pair >= n_ends[type]) {
                unpaired++;
                continue;
            }
            int kind, index;
            if (match_find(ends[first_end[type] + pair], &kind, &index))
                match_add(ev, kind, index);
            given++;
        }
        for (int k = 0; k < STROBE_TYPES; k++) // streak ends without their two new events
            if (seen[k] != 2 * n_ends[k]) {
                unpaired += seen[k] < 2 * n_ends[k] ? 2 * n_ends[k] - seen[k] : 0;
                LOG("lights: strobe filter: type %d: %d streak ends, %d new events", k, n_ends[k], seen[k]);
            }
    }
    LOG("lights: strobe filter: %d streaks merged, %d new events given the record of the event that ends their "
        "streak, %d not paired%s",
        total_ends, given, unpaired, ends ? "" : " (out of memory)");
    pages_free(in);
    pages_free(out);
    pages_free(ends);
    return r;
}

typedef void (*bpm_ctor_fn)(void *self, void *init, void *callbacks, const MethodInfo *mi);
typedef void (*bpm_dispose_fn)(void *self, const MethodInfo *mi);
static bpm_ctor_fn orig_bpm_ctor;
static bpm_dispose_fn orig_bpm_dispose;

static void hook_bpm_ctor(void *self, void *init, void *callbacks, const MethodInfo *mi)
{
    orig_bpm_ctor(self, init, callbacks, mi);
    g_bpm = self;
}

static void hook_bpm_dispose(void *self, const MethodInfo *mi)
{
    if (g_bpm == self)
        g_bpm = NULL;
    orig_bpm_dispose(self, mi);
}

// ---- install -------------------------------------------------------------------------------------------------------

static int hook_method(const char *ns, const char *klass, const char *method, int argc, void *replacement, void **orig)
{
    uintptr_t addr = bridge_method_addr(NULL, ns, klass, method, argc);
    char name[128];
    snprintf(name, sizeof name, "%s::%s", klass, method);
    if (addr && hook_install(name, addr, replacement, orig))
        return 0;
    LOG("lights: can't hook %s", name);
    return 1;
}

int lights_install_hooks(void)
{
    g_multiplied_class = bridge_find_class(NULL, "", "MultipliedColorSO");
    g_rings_manager_class = bridge_find_class(NULL, "", "TrackLaneRingsManager");
    g_simple_class = bridge_find_class(NULL, "", "SimpleColorSO");
    m_color_for_type = bridge_find_method_rva(NULL, "", "ColorManager", 0x01B9C090);
    m_kill = bridge_find_method(NULL, "Tweening", "Tween", "Kill", 0);
    m_get_time = bridge_find_method(NULL, "Tweening", "SongTimeTweeningManager", "GetTime", 0);
    if (!g_multiplied_class || !g_simple_class || !m_color_for_type || !m_kill || !m_get_time) {
        LOG("lights: game methods not found: lights keep the game's colors");
        return 1;
    }
    g_tween_one = *(const float *)(il2cpp_module.base + RVA_TWEEN_ONE);
    g_tween_epsilon = *(const float *)(il2cpp_module.base + RVA_TWEEN_EPSILON);
    LOG("lights: Tween constants: complete at %g, epsilon %g", g_tween_one, g_tween_epsilon);
    // Found by address (the dump's), checked against the class's methods.
    const MethodInfo *m_bpm_ctor = bridge_find_method_rva(NULL, "", "BpmController", RVA_BPM_CTOR);
    const MethodInfo *m_bpm_dispose = bridge_find_method_rva(NULL, "", "BpmController", RVA_BPM_DISPOSE);
    uintptr_t bpm_ctor = m_bpm_ctor ? (uintptr_t)m_bpm_ctor->methodPointer : 0;
    uintptr_t bpm_dispose = m_bpm_dispose ? (uintptr_t)m_bpm_dispose->methodPointer : 0;
    if (!bpm_ctor || !bpm_dispose ||
        !hook_install("BpmController::.ctor", bpm_ctor, (void *)hook_bpm_ctor, (void **)&orig_bpm_ctor) ||
        !hook_install("BpmController::Dispose", bpm_dispose, (void *)hook_bpm_dispose, (void **)&orig_bpm_dispose))
        LOG("lights: BpmController not hooked: gradients end at once");
    int failed = hook_method("", "BeatmapCallbacksController", "ManualUpdate", 1, (void *)hook_callbacks_update,
                             (void **)&orig_callbacks_update);
    if (failed)
        return failed; // without the tick the light tweens wouldn't run: leave the game's handlers alone
    failed = hook_method("", "LightSwitchEventEffect", "HandleColorChangeBeatmapEvent", 1, (void *)hook_color_change,
                         (void **)&orig_color_change) +
             hook_method("", "LightSwitchEventEffect", "HandleColorBoostBeatmapEvent", 1, (void *)hook_color_boost,
                         (void **)&orig_color_boost);
    if (failed)
        return failed;
    // The strobe filter: without this hook its events keep no record (they reset colors to the scheme's).
    return hook_method("", "BeatmapDataStrobeFilterTransform", "CreateTransformedData", 2,
                       (void *)hook_strobe_transform, (void **)&orig_strobe_transform);
}
