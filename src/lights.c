// Light event colors, as PC Chroma 2.9.20 (Lighting/ChromaLightSwitchEventEffect.cs, Colorizer/LightColorizer.cs).
//
// PC replaces each LightSwitchEventEffect with ChromaLightSwitchEventEffect. Here, for levels with Chroma active, the
// effect's two event handlers (HandleColorChangeBeatmapEvent, HandleColorBoostBeatmapEvent) are replaced by a port of
// Chroma's BasicCallback / BoostCallback / Refresh. They drive the effect's own ColorTween and SetColor, so one tween
// covers the effect's lights (PC keeps one per light; steps 9 and 10 need that for lightID and easings).
//
// - Each event resolves its Chroma record (every event has one on PC; events whose data was dropped for a bad value
//   have none and keep the current colors). A color colorizes the effect (all four colors: light 0/1, boost 0/1);
//   no color resets it to the scheme's.
// - Normal color = colorizer color * the ColorSO's multiplier (MultipliedColorSO._multiplierColor, else white);
//   highlight color likewise with the highlight multipliers; white (ColorW) events keep ColorManager's colors.
// - Off (0) always uses light color 0 at the off intensity; fades (4, 8, 12) look at the next event of the type and
//   take its own color (or the scheme's when it has none).
// - Boost on/off recomputes the current event's colors (PC: Refresh(false)) instead of the game's saved alternatives.
// - Strobe filter: the events BeatmapDataStrobeFilterTransform makes get the record of the event that ends their
//   streak (CustomJSONData's StrobeFilterCustomify); see the strobe filter section.

#include "lights.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bridge/hook.h"
#include "bridge/il2cpp_bridge.h"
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
#define EFFECT_TWEENING_MANAGER  0x80
#define EFFECT_COLOR_MANAGER     0x88
#define EFFECT_COLOR_TWEEN       0x90
#define MULT_BASE                0x18 // MultipliedColorSO._baseColor
#define MULT_MULTIPLIER          0x20 // MultipliedColorSO._multiplierColor
#define SIMPLE_COLOR             0x18 // SimpleColorSO._color
#define TWEEN_DURATION           0x30 // Tween._duration
#define TWEEN_EASE               0x40 // Tween._easeType
#define TWEEN_FROM               0x48 // Tween<Color>.fromValue
#define TWEEN_TO                 0x58 // Tween<Color>.toValue
#define ITEM_TIME                0x10 // BeatmapDataItem.time
#define EVENT_NEXT_SAME_TYPE     0x28 // BeatmapEventData.nextSameTypeEventData
#define EVENT_TYPE               0x34 // BasicBeatmapEventData.basicBeatmapEventType
#define EVENT_VALUE              0x38
#define EVENT_FLOAT_VALUE        0x3C
#define BOOST_ON                 0x30 // ColorBoostBeatmapEventData.boostColorsAreOn

// Tweening.EaseType (Tweening.dll: None = 0, Linear = 1).
#define EASE_LINEAR    1
#define EASE_OUT_CUBIC 9
#define EASE_OUT_EXPO  18

enum { COLOR0, COLOR1, COLOR_W };

static const MethodInfo *m_set_color, *m_color_for_type, *m_kill, *m_force_on_update, *m_set_start_end, *m_restart,
    *m_resume;
static Il2CppClass *g_multiplied_class, *g_simple_class;

// ---- per-effect state ----------------------------------------------------------------------------------------------

#define EFFECTS_CAP 128

typedef struct Effect {
    void *effect;          // LightSwitchEventEffect
    void *prev_event;      // ChromaIDColorTween.PreviousEvent
    uint8_t boost;         // _usingBoostColors
    uint8_t has_custom;    // LightColorizer._colors (all four set alike by events)
    Color custom;
    void *original[4];     // SimpleColorSO of light 0, 1, boost 0, boost 1
    Color light_mult[4];   // multipliers of light 0, 1, boost 0, boost 1
    Color high_mult[4];    // multipliers of highlight 0, 1, boost 0, boost 1
} Effect;

static Effect g_effects[EFFECTS_CAP];
static int g_n_effects;
static unsigned g_effects_generation = ~0u;
static int g_logged_full, g_logged_ease;
static int g_handled, g_colored, g_colored_legacy, g_dropped; // per level, logged when the next one starts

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

static Effect *effect_state(void *effect)
{
    if (g_effects_generation != match_generation()) {
        if (g_handled)
            LOG("lights: last level: %d events handled by %d light effects: %d with a color (%d legacy), %d with dropped "
                "data", g_handled, g_n_effects, g_colored, g_colored_legacy, g_dropped);
        g_handled = g_colored = g_colored_legacy = g_dropped = 0;
        g_effects_generation = match_generation();
        g_n_effects = 0;
    }
    for (int i = 0; i < g_n_effects; i++)
        if (g_effects[i].effect == effect)
            return &g_effects[i];
    if (g_n_effects == EFFECTS_CAP) {
        if (!g_logged_full++)
            LOG("lights: more than %d light effects: the rest keep the game's colors", EFFECTS_CAP);
        return NULL;
    }
    Effect *e = &g_effects[g_n_effects++];
    memset(e, 0, sizeof *e);
    e->effect = effect;
    static const int light_off[4] = {EFFECT_LIGHT_COLOR0, EFFECT_LIGHT_COLOR1, EFFECT_LIGHT_COLOR0_B,
                                     EFFECT_LIGHT_COLOR1_B};
    static const int high_off[4] = {EFFECT_HIGHLIGHT_COLOR0, EFFECT_HIGHLIGHT_COLOR1, EFFECT_HIGHLIGHT_COLOR0_B,
                                    EFFECT_HIGHLIGHT_COLOR1_B};
    void *unused;
    for (int i = 0; i < 4; i++) {
        color_so(F(effect, light_off[i], void *), &e->light_mult[i], &e->original[i]);
        color_so(F(effect, high_off[i], void *), &e->high_mult[i], &unused);
    }
    if (!g_logged_ease++) {
        void *tween = F(effect, EFFECT_COLOR_TWEEN, void *);
        LOG("lights: the game's light tween starts with ease type %d (Linear expected: %d)",
            tween ? F(tween, TWEEN_EASE, int32_t) : -1, EASE_LINEAR);
    }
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

// ---- tween ---------------------------------------------------------------------------------------------------------

static void call0(const MethodInfo *m, void *self) { ((void (*)(void *, const MethodInfo *))m->methodPointer)(self, m); }

static void set_color(Effect *e, Color c)
{
    ((void (*)(void *, Color, const MethodInfo *))m_set_color->methodPointer)(e->effect, c, m_set_color);
}

static void tween_start(Effect *e, void *tween, const MethodInfo *m)
{
    void *manager = F(e->effect, EFFECT_TWEENING_MANAGER, void *);
    if (manager)
        ((void *(*)(void *, void *, void *, uint8_t, const MethodInfo *))m->methodPointer)(manager, tween, e->effect, 0,
                                                                                         m);
}

// ChromaLightSwitchEventEffect.Refresh(hard, null, event) for the effect's tween; CheckNextEventForFadeBetter.
static void check_next_fade(Effect *e, void *tween, void *event, int hard)
{
    void *next = F(event, EVENT_NEXT_SAME_TYPE, void *);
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
    Color prev = F(tween, TWEEN_TO, Color);
    if (value == 0)
        prev = with_alpha(next_color, 0);
    else if (!is_fixed_duration(value))
        prev = mult_alpha(normal_color(e, value), fvalue);
    F(tween, TWEEN_FROM, Color) = prev;
    F(tween, TWEEN_TO, Color) = next_color;
    call0(m_force_on_update, tween);
    if (!hard)
        return;
    ((void (*)(void *, float, float, const MethodInfo *))m_set_start_end->methodPointer)(
        tween, F(event, ITEM_TIME, float), F(next, ITEM_TIME, float), m_set_start_end);
    F(tween, TWEEN_EASE, int32_t) = EASE_LINEAR;
    tween_start(e, tween, m_resume);
}

static void refresh(Effect *e, int hard, void *event)
{
    void *tween = F(e->effect, EFFECT_COLOR_TWEEN, void *);
    if (!tween)
        return;
    if (hard)
        e->prev_event = event;
    else if (!(event = e->prev_event))
        return;
    int32_t value = F(event, EVENT_VALUE, int32_t);
    float fvalue = F(event, EVENT_FLOAT_VALUE, float), off = F(e->effect, EFFECT_OFF_INTENSITY, float);
    Color from, to;
    switch (value) {
    case 0:
    case 1: case 5: case 9:
    case 4: case 8: case 12:
        if (hard)
            call0(m_kill, tween);
        from = value == 0 ? with_alpha(normal_color(e, 0), off * fvalue) : mult_alpha(normal_color(e, value), fvalue);
        F(tween, TWEEN_FROM, Color) = from;
        F(tween, TWEEN_TO, Color) = from;
        set_color(e, from);
        check_next_fade(e, tween, event, hard);
        break;
    case 2: case 6: case 10:
    case 3: case 7: case 11: case -1: {
        int flash = value == 2 || value == 6 || value == 10;
        from = mult_alpha(highlight_color(e, value), fvalue);
        to = flash ? mult_alpha(normal_color(e, value), fvalue) : with_alpha(normal_color(e, value), off * fvalue);
        F(tween, TWEEN_FROM, Color) = from;
        F(tween, TWEEN_TO, Color) = to;
        call0(m_force_on_update, tween);
        if (hard) {
            F(tween, TWEEN_DURATION, float) = flash ? 0.6f : 1.5f;
            F(tween, TWEEN_EASE, int32_t) = flash ? EASE_OUT_CUBIC : EASE_OUT_EXPO;
            tween_start(e, tween, m_restart);
        }
        break;
    }
    default:
        break;
    }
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
    const ChEventData *d;
    int r = match_event_data(event, &d);
    g_handled++;
    if (r >= 0) { // a record: its color, or none (gradients: step 10)
        e->has_custom = r == 1 && (d->has & CH_E_COLOR);
        if (e->has_custom) {
            e->custom = (Color){d->color.r, d->color.g, d->color.b, d->color.a};
            g_colored++;
            g_colored_legacy += (d->has & CH_E_LEGACY) != 0;
        }
    } else {
        g_dropped++;
    }
    refresh(e, 1, event);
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
    refresh(e, 0, NULL);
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
    g_simple_class = bridge_find_class(NULL, "", "SimpleColorSO");
    m_set_color = bridge_find_method(NULL, "", "LightSwitchEventEffect", "SetColor", 1);
    m_color_for_type = bridge_find_method_rva(NULL, "", "ColorManager", 0x01B9C090);
    m_kill = bridge_find_method(NULL, "Tweening", "Tween", "Kill", 0);
    m_set_start_end = bridge_find_method(NULL, "Tweening", "Tween", "SetStartTimeAndEndTime", 2);
    m_force_on_update = bridge_find_method(NULL, "Tweening", "ColorTween", "ForceOnUpdate", 0); // in Tween<Color>
    m_restart = bridge_find_method(NULL, "Tweening", "TweeningManager", "RestartTween", 3);
    m_resume = bridge_find_method(NULL, "Tweening", "TweeningManager", "ResumeTween", 3);
    if (!g_multiplied_class || !g_simple_class || !m_set_color || !m_color_for_type || !m_kill || !m_set_start_end ||
        !m_force_on_update || !m_restart || !m_resume) {
        LOG("lights: game methods not found: lights keep the game's colors");
        return 1;
    }
    int failed = hook_method("", "LightSwitchEventEffect", "HandleColorChangeBeatmapEvent", 1,
                             (void *)hook_color_change, (void **)&orig_color_change) +
                 hook_method("", "LightSwitchEventEffect", "HandleColorBoostBeatmapEvent", 1,
                             (void *)hook_color_boost, (void **)&orig_color_boost);
    if (failed)
        return failed;
    // The strobe filter: without this hook its events keep no record (they reset colors to the scheme's).
    return hook_method("", "BeatmapDataStrobeFilterTransform", "CreateTransformedData", 2,
                       (void *)hook_strobe_transform, (void **)&orig_strobe_transform);
}
