// Saber colors on note cuts, as PC Chroma 2.9.20 (Colorizer/NoteColorizer.cs ColorizeSaber, SaberColorizer.cs):
// when a note is cut by the saber of its own color type, that saber takes the note's color (the map's, else the
// scheme's) with alpha 1. PC colors the saber through SiraUtil's SaberModelController.SetColor
// (SiraUtil.Extras/SaberExtensions.cs), ported here: trail color (alpha kept, or the trail's forced color), each
// SetSaberGlowColor's property block (color times each property's tint), each SetSaberFakeGlowColor's sprite
// (color times tint, Refresh) and the saber light.

#include "sabers.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "bridge/hook.h"
#include "bridge/il2cpp_bridge.h"
#include "log.h"
#include "match.h"
#include "unity.h"

#define F(p, off, t) (*(t *)((uint8_t *)(p) + (off)))

// Offsets from the 2.04 dump.
#define MODEL_TRAIL           0x20 // SaberModelController._saberTrail
#define MODEL_GLOWS           0x28 // _setSaberGlowColors
#define MODEL_FAKE_GLOWS      0x30 // _setSaberFakeGlowColors
#define MODEL_LIGHT           0x38 // _saberLight
#define MODEL_COLOR_MANAGER   0x40 // _colorManager
#define TRAIL_COLOR_OVERWRITE 0x38 // SaberTrail._colorOverwrite
#define TRAIL_FORCED_COLOR    0x3C // _forcedColor
#define TRAIL_COLOR           0x4C // _color
#define GLOW_RENDERER         0x28 // SetSaberGlowColor._meshRenderer
#define GLOW_PAIRS            0x30 // _propertyTintColorPairs
#define GLOW_BLOCK            0x40 // _materialPropertyBlock
#define PAIR_TINT             0x10 // PropertyTintColorPair.tintColor
#define PAIR_PROPERTY         0x20 // .property
#define FAKE_GLOW_TINT        0x20 // SetSaberFakeGlowColor._tintColor
#define FAKE_GLOW_SPRITE      0x38 // _parametric3SliceSprite
#define SPRITE_COLOR          0x30 // Parametric3SliceSpriteController.color
#define COLOR_MANAGER_SCHEME  0x10 // ColorManager._colorScheme
#define SCHEME_SABER_A        0x34
#define SCHEME_SABER_B        0x44
#define CUT_INFO_SABER_TYPE   0x1C // NoteCutInfo.saberType
#define NOTE_DATA_COLOR_TYPE  0x30 // NoteData.colorType

typedef struct Saber {
    void *model;     // SaberModelController (from InitColor)
    Color last;      // SaberColorizer._lastColor
    Color original;  // the scheme's saber color
} Saber;

static Saber g_sabers[2];
static const MethodInfo *m_light_set_color, *m_sprite_refresh;

static Color mul(Color a, Color b) { return (Color){a.r * b.r, a.g * b.g, a.b * b.b, a.a * b.a}; }

static int colors_equal(Color a, Color b) { return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a; }

// SiraUtil SaberExtensions.SetColor(SaberModelController, Color).
static void model_set_color(void *model, Color c)
{
    void *trail = F(model, MODEL_TRAIL, void *);
    if (trail) {
        Color keep = c;
        keep.a = F(trail, TRAIL_COLOR, Color).a;
        F(trail, TRAIL_COLOR, Color) = F(trail, TRAIL_COLOR_OVERWRITE, uint8_t) ? F(trail, TRAIL_FORCED_COLOR, Color) : keep;
    }
    Il2CppArray *glows = F(model, MODEL_GLOWS, Il2CppArray *);
    for (uintptr_t i = 0, n = glows ? il2cpp.array_length(glows) : 0; i < n; i++) {
        void *glow = bridge_array_data(glows)[i];
        void *renderer = glow ? F(glow, GLOW_RENDERER, void *) : NULL;
        void *block = glow ? F(glow, GLOW_BLOCK, void *) : NULL;
        Il2CppArray *pairs = glow ? F(glow, GLOW_PAIRS, Il2CppArray *) : NULL;
        if (!renderer || !block) // the game makes the block in Start; SiraUtil would make one here
            continue;
        for (uintptr_t j = 0, m = pairs ? il2cpp.array_length(pairs) : 0; j < m; j++) {
            void *pair = bridge_array_data(pairs)[j];
            Il2CppString *property = pair ? F(pair, PAIR_PROPERTY, Il2CppString *) : NULL;
            if (property)
                unity_block_set_color(block, unity_property_id_string(property), mul(c, F(pair, PAIR_TINT, Color)));
        }
        unity_renderer_set_block(renderer, block);
    }
    Il2CppArray *fakes = F(model, MODEL_FAKE_GLOWS, Il2CppArray *);
    for (uintptr_t i = 0, n = fakes ? il2cpp.array_length(fakes) : 0; i < n; i++) {
        void *fake = bridge_array_data(fakes)[i];
        void *sprite = fake ? F(fake, FAKE_GLOW_SPRITE, void *) : NULL;
        if (!sprite)
            continue;
        F(sprite, SPRITE_COLOR, Color) = mul(c, F(fake, FAKE_GLOW_TINT, Color));
        ((void (*)(void *, const MethodInfo *))m_sprite_refresh->methodPointer)(sprite, m_sprite_refresh);
    }
    void *light = F(model, MODEL_LIGHT, void *);
    if (light)
        ((void (*)(void *, Color, const MethodInfo *))m_light_set_color->methodPointer)(light, c, m_light_set_color);
}

void sabers_note_cut(void *note_data, const void *cut_info, const ChObjectData *d)
{
    if (!note_data || !cut_info)
        return;
    int32_t saber = F(cut_info, CUT_INFO_SABER_TYPE, int32_t);
    if (saber < 0 || saber > 1 || F(note_data, NOTE_DATA_COLOR_TYPE, int32_t) != saber || !g_sabers[saber].model)
        return;
    Saber *s = &g_sabers[saber];
    Color c = d && d->has_color ? (Color){d->color.r, d->color.g, d->color.b, 1} : s->original;
    c.a = 1;
    if (colors_equal(c, s->last))
        return;
    s->last = c;
    model_set_color(s->model, c);
}

typedef void (*init_color_fn)(void *self, int32_t saber_type, const MethodInfo *mi);
static init_color_fn orig_init_color;

static void hook_init_color(void *self, int32_t saber_type, const MethodInfo *mi)
{
    orig_init_color(self, saber_type, mi);
    if (saber_type < 0 || saber_type > 1)
        return;
    void *cm = F(self, MODEL_COLOR_MANAGER, void *);
    void *scheme = cm ? F(cm, COLOR_MANAGER_SCHEME, void *) : NULL;
    if (!scheme)
        return;
    Saber *s = &g_sabers[saber_type];
    s->model = self;
    s->original = F(scheme, saber_type ? SCHEME_SABER_B : SCHEME_SABER_A, Color);
    s->last = s->original;
}

int sabers_install_hooks(void)
{
    m_light_set_color = bridge_find_method_rva(NULL, "", "TubeBloomPrePassLight", 0x0199A2D0);
    m_sprite_refresh = bridge_find_method(NULL, "", "Parametric3SliceSpriteController", "Refresh", 0);
    uintptr_t addr = bridge_method_addr(NULL, "", "SaberModelController", "InitColor", 1);
    if (!m_light_set_color || !m_sprite_refresh || !addr ||
        !hook_install("SaberModelController::InitColor", addr, (void *)hook_init_color, (void **)&orig_init_color)) {
        LOG("sabers: not set up (light %p, sprite %p, InitColor 0x%lx)", (void *)m_light_set_color,
            (void *)m_sprite_refresh, (unsigned long)addr);
        return 1;
    }
    return 0;
}
