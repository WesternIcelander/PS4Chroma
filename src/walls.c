// Wall colors, as PC Chroma 2.9.20 (Colorizer/ObstacleColorizer.cs, HarmonyPatches/Colorizer/ObjectColorize.cs and
// ObstacleEffectsColorize.cs):
// - After ObstacleController.Init, a wall with a color gets it on its frame and fake glow (color, Refresh) and on its
//   core's property blocks (_AddColor = color * _addColorMultiplier with alpha 0, _TintColor = color lerped to white
//   by _obstacleCoreLerpToWhiteFactor). Like PC, _Color stays as the game set it. Walls without a color keep the
//   scheme's (PC refreshes them too, but the frame already has that color, so nothing changes).
// - The sparks where a saber touches a wall take that wall's color at full value (HSV v = 1). PC replaces
//   ObstacleSaberSparkleEffectManager.Update; here the game's own Update runs, IntersectSaberWithObstacles (a
//   separate function on PS4) is hooked to learn which wall each saber touches, and after Update the touching
//   saber's effect gets that wall's color.
// - Mirrored walls (reflections) take the color of the wall they follow (PC: MirroredObstacleChromaTracker, each
//   frame; here once, after MirroredObstacleController.Mirror, which copies the wall's scheme color).

#include "walls.h"

#include <stdint.h>
#include <string.h>

#include "bridge/hook.h"
#include "bridge/il2cpp_bridge.h"
#include "log.h"
#include "match.h"
#include "settings.h"
#include "unity.h"

#define F(p, off, t) (*(t *)((uint8_t *)(p) + (off)))

// Offsets from the 2.04 dump.
#define OBSTACLE_STRETCHABLE    0x38 // ObstacleController._stretchableObstacle
#define OBSTACLE_COLOR_MANAGER  0x60 // _colorManager
#define OBSTACLE_BOUNDS         0xA4 // _bounds
#define OBSTACLE_DATA           0xC0 // _obstacleData
#define STRETCH_ADD_MULTIPLIER  0x30 // StretchableObstacle._addColorMultiplier
#define STRETCH_LERP_TO_WHITE   0x34 // _obstacleCoreLerpToWhiteFactor
#define STRETCH_MPB_CONTROLLERS 0x50 // _materialPropertyBlockControllers
#define STRETCH_FRAME           0x58 // _obstacleFrame
#define STRETCH_FAKE_GLOW       0x60 // _obstacleFakeGlow
#define FRAME_COLOR             0x30 // ParametricBoxFrameController.color
#define FAKE_GLOW_COLOR         0x34 // ParametricBoxFakeGlowController.color
#define COLOR_MANAGER_SCHEME    0x10 // ColorManager._colorScheme
#define SCHEME_OBSTACLES        0x54 // ColorScheme._obstaclesColor
#define SPARKLE_SABERS          0x50 // ObstacleSaberSparkleEffectManager._sabers
#define SPARKLE_EFFECTS         0x58 // _effects
#define LIST_ITEMS              0x10 // List<T>._items
#define LIST_SIZE               0x18 // List<T>._size

typedef struct Bounds {
    Vector3 center, extents;
} Bounds;

typedef struct Pose {
    Vector3 position;
    Quaternion rotation;
} Pose;

static const MethodInfo *m_frame_refresh, *m_fake_glow_refresh, *m_effect_set_color, *m_get_transform,
    *m_inverse_point, *m_blade_bottom, *m_blade_top, *m_surface_pose;
static int g_id_add_color, g_id_tint_color;
static unsigned g_ids_generation = ~0u;

#define FN(m) ((m)->methodPointer)

static Color to_color(ChColor c) { return (Color){c.r, c.g, c.b, c.a}; }

static int colors_equal(Color a, Color b) { return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a; }

static void refresh(const MethodInfo *m, void *self) { ((void (*)(void *, const MethodInfo *))FN(m))(self, m); }

// The color a wall has under Chroma: its own, else the scheme's (ObstacleColorizer.Color).
static int wall_color(void *controller, Color *out)
{
    const ChObjectData *d = match_object_data(F(controller, OBSTACLE_DATA, void *));
    if (d && d->has_color) {
        *out = to_color(d->color);
        return 1;
    }
    void *cm = F(controller, OBSTACLE_COLOR_MANAGER, void *);
    void *scheme = cm ? F(cm, COLOR_MANAGER_SCHEME, void *) : NULL;
    if (!scheme)
        return 0;
    *out = F(scheme, SCHEME_OBSTACLES, Color);
    return 1;
}

// ObstacleColorizer.Refresh.
static void color_wall(void *controller, Color c)
{
    void *stretch = F(controller, OBSTACLE_STRETCHABLE, void *);
    void *frame = stretch ? F(stretch, STRETCH_FRAME, void *) : NULL;
    if (!frame || colors_equal(c, F(frame, FRAME_COLOR, Color)))
        return;
    if (g_ids_generation != match_generation()) { // PropertyToID can't run during il2cpp_init
        g_ids_generation = match_generation();
        g_id_add_color = unity_property_id("_AddColor");
        g_id_tint_color = unity_property_id("_TintColor");
    }
    F(frame, FRAME_COLOR, Color) = c;
    refresh(m_frame_refresh, frame);
    void *glow = F(stretch, STRETCH_FAKE_GLOW, void *);
    if (glow) {
        F(glow, FAKE_GLOW_COLOR, Color) = c;
        refresh(m_fake_glow_refresh, glow);
    }
    float mul = F(stretch, STRETCH_ADD_MULTIPLIER, float), t = F(stretch, STRETCH_LERP_TO_WHITE, float);
    Color add = {c.r * mul, c.g * mul, c.b * mul, 0};
    Color tint = {c.r + (1 - c.r) * t, c.g + (1 - c.g) * t, c.b + (1 - c.b) * t, c.a + (1 - c.a) * t};
    Il2CppArray *mpbs = F(stretch, STRETCH_MPB_CONTROLLERS, Il2CppArray *);
    for (uintptr_t i = 0, n = mpbs ? il2cpp.array_length(mpbs) : 0; i < n; i++) {
        void *mpb = bridge_array_data(mpbs)[i];
        void *block = mpb ? unity_mpb_controller_block(mpb) : NULL;
        if (!block)
            continue;
        unity_block_set_color(block, g_id_add_color, add);
        unity_block_set_color(block, g_id_tint_color, tint);
        unity_mpb_controller_apply(mpb);
    }
}

typedef void (*obstacle_init_fn)(void *self, void *obstacle_data, const void *spawn_data, const MethodInfo *mi);
static obstacle_init_fn orig_obstacle_init;

static void hook_obstacle_init(void *self, void *obstacle_data, const void *spawn_data, const MethodInfo *mi)
{
    orig_obstacle_init(self, obstacle_data, spawn_data, mi);
    if (!match_map())
        return;
    const ChObjectData *d = match_object_data(obstacle_data);
    if (d && d->has_color)
        color_wall(self, to_color(d->color));
}

typedef void (*mirror_fn)(void *self, void *followed, const MethodInfo *mi);
static mirror_fn orig_mirror;

static void hook_mirror(void *self, void *followed, const MethodInfo *mi)
{
    orig_mirror(self, followed, mi);
    if (!match_map() || !followed)
        return;
    const ChObjectData *d = match_object_data(F(followed, OBSTACLE_DATA, void *));
    if (d && d->has_color)
        color_wall(self, to_color(d->color)); // MirroredObstacleController._stretchableObstacle is at 0x38 too
}

// Sparks. g_touched[i]: the wall saber i touched in the current Update, NULL if none.
static void *g_touched_saber[2], *g_touched[2];
static int g_in_sparkle_update;

typedef uint8_t (*intersect_fn)(void *saber, void *obstacles, uint8_t *surface, Pose *hit, const MethodInfo *mi);
static intersect_fn orig_intersect;

// Finds the wall IntersectSaberWithObstacles hit at its surface: the first one whose surface the blade crosses.
static void *touched_wall(void *saber, void *obstacles)
{
    Vector3 bottom = ((Vector3(*)(void *, const MethodInfo *))FN(m_blade_bottom))(saber, m_blade_bottom);
    Vector3 top = ((Vector3(*)(void *, const MethodInfo *))FN(m_blade_top))(saber, m_blade_top);
    Il2CppArray *items = F(obstacles, LIST_ITEMS, Il2CppArray *);
    int32_t n = F(obstacles, LIST_SIZE, int32_t);
    for (int32_t i = 0; items && i < n; i++) {
        void *obstacle = bridge_array_data(items)[i];
        if (!obstacle)
            continue;
        Bounds bounds = F(obstacle, OBSTACLE_BOUNDS, Bounds);
        void *transform = ((void *(*)(void *, const MethodInfo *))FN(m_get_transform))(obstacle, m_get_transform);
        Vector3 start, end;
        typedef void (*inverse_fn)(void *, Vector3 *, Vector3 *, const MethodInfo *);
        ((inverse_fn)FN(m_inverse_point))(transform, &bottom, &start, m_inverse_point);
        ((inverse_fn)FN(m_inverse_point))(transform, &top, &end, m_inverse_point);
        Pose pose = {{0, 0, 0}, {0, 0, 0, 1}};
        typedef uint8_t (*surface_fn)(const Bounds *, Vector3, Vector3, Pose *, const MethodInfo *);
        if (((surface_fn)FN(m_surface_pose))(&bounds, start, end, &pose, m_surface_pose))
            return obstacle;
    }
    return NULL;
}

static uint8_t hook_intersect(void *saber, void *obstacles, uint8_t *surface, Pose *hit, const MethodInfo *mi)
{
    uint8_t r = orig_intersect(saber, obstacles, surface, hit, mi);
    if (g_in_sparkle_update && r && *surface && obstacles && match_map())
        for (int i = 0; i < 2; i++)
            if (!g_touched_saber[i] || g_touched_saber[i] == saber) {
                g_touched_saber[i] = saber;
                g_touched[i] = touched_wall(saber, obstacles);
                break;
            }
    return r;
}

typedef void (*sparkle_update_fn)(void *self, const MethodInfo *mi);
static sparkle_update_fn orig_sparkle_update;

// Unity's Color.RGBToHSV, then HSVToRGB with v = 1 (ObstacleEffectsColorize).
static Color full_value(Color c)
{
    float max = c.r > c.g ? (c.r > c.b ? c.r : c.b) : (c.g > c.b ? c.g : c.b);
    float min = c.r < c.g ? (c.r < c.b ? c.r : c.b) : (c.g < c.b ? c.g : c.b);
    float delta = max - min, h = 0, s = max > 0 ? delta / max : 0;
    if (delta > 0) {
        if (max == c.r)
            h = (c.g - c.b) / delta;
        else if (max == c.g)
            h = 2 + (c.b - c.r) / delta;
        else
            h = 4 + (c.r - c.g) / delta;
        h /= 6;
        if (h < 0)
            h += 1;
    }
    float h6 = h * 6;
    int sector = (int)h6;
    float f = h6 - sector, p = 1 - s, q = 1 - s * f, t = 1 - s * (1 - f);
    switch (sector % 6) {
    case 0: return (Color){1, t, p, 1};
    case 1: return (Color){q, 1, p, 1};
    case 2: return (Color){p, 1, t, 1};
    case 3: return (Color){p, q, 1, 1};
    case 4: return (Color){t, p, 1, 1};
    default: return (Color){1, p, q, 1};
    }
}

static void hook_sparkle_update(void *self, const MethodInfo *mi)
{
    memset(g_touched_saber, 0, sizeof g_touched_saber);
    memset(g_touched, 0, sizeof g_touched);
    g_in_sparkle_update = 1;
    orig_sparkle_update(self, mi);
    g_in_sparkle_update = 0;
    Il2CppArray *sabers = F(self, SPARKLE_SABERS, Il2CppArray *);
    Il2CppArray *effects = F(self, SPARKLE_EFFECTS, Il2CppArray *);
    if (!sabers || !effects || !g_touched_saber[0])
        return;
    uintptr_t n = il2cpp.array_length(sabers);
    for (int k = 0; k < 2; k++) {
        if (!g_touched[k])
            continue;
        Color c;
        if (!wall_color(g_touched[k], &c))
            continue;
        for (uintptr_t i = 0; i < n && i < il2cpp.array_length(effects); i++)
            if (bridge_array_data(sabers)[i] == g_touched_saber[k] && bridge_array_data(effects)[i]) {
                typedef void (*set_color_fn)(void *, Color, const MethodInfo *);
                ((set_color_fn)FN(m_effect_set_color))(bridge_array_data(effects)[i], full_value(c),
                                                       m_effect_set_color);
            }
    }
}

// ---- Force Zen Mode Walls (PC: ZenModeWalls/*.cs) -----------------------------------------------------------------
// Zen Mode's beatmap transform keeps only items ProcessData returns: with the setting, walls are kept as well. And as
// PC's ObstacleHeadCollisionDisable, the head doesn't collide with them in Zen Mode (no wall warning, no energy loss).

typedef void *(*zen_process_fn)(void *item, const MethodInfo *mi);
static zen_process_fn orig_zen_process;
static Il2CppClass *g_obstacle_data_class;
static int g_zen_kept; // walls kept in the last Zen Mode level

static void *hook_zen_process(void *item, const MethodInfo *mi)
{
    if (item && settings_level()->force_zen_walls_enabled && bridge_object_class(item) == g_obstacle_data_class) {
        g_zen_kept++;
        return item;
    }
    return orig_zen_process(item, mi);
}

typedef void (*refresh_head_fn)(void *self, Vector3 world_pos, const MethodInfo *mi);
static refresh_head_fn orig_refresh_head;
static unsigned g_zen_logged_generation;

static void hook_refresh_head(void *self, Vector3 world_pos, const MethodInfo *mi)
{
    if (settings_level()->force_zen_walls_enabled && match_zen_mode()) {
        if (g_zen_logged_generation != match_generation()) {
            g_zen_logged_generation = match_generation();
            LOG("walls: Force Zen Mode Walls: %d walls kept, head collisions off", g_zen_kept);
            g_zen_kept = 0;
        }
        return;
    }
    orig_refresh_head(self, world_pos, mi);
}

static int zen_install_hooks(void)
{
    g_obstacle_data_class = bridge_find_class(NULL, "", "ObstacleData");
    uintptr_t process = bridge_method_addr(NULL, "", "BeatmapDataZenModeTransform",
                                           "<CreateTransformedData>g__ProcessData|0_0", 1);
    uintptr_t refresh = bridge_method_addr(NULL, "", "PlayerHeadAndObstacleInteraction", "RefreshIntersectingObstacles", 1);
    if (!g_obstacle_data_class || !process || !refresh ||
        !hook_install("BeatmapDataZenModeTransform::ProcessData", process, (void *)hook_zen_process,
                      (void **)&orig_zen_process) ||
        !hook_install("PlayerHeadAndObstacleInteraction::RefreshIntersectingObstacles", refresh,
                      (void *)hook_refresh_head, (void **)&orig_refresh_head)) {
        LOG("walls: Force Zen Mode Walls not set up (0x%lx, 0x%lx)", (unsigned long)process, (unsigned long)refresh);
        return 1;
    }
    return 0;
}

int walls_install_hooks(void)
{
    int zen_failed = zen_install_hooks();
    m_frame_refresh = bridge_find_method(NULL, "", "ParametricBoxFrameController", "Refresh", 0);
    m_fake_glow_refresh = bridge_find_method(NULL, "", "ParametricBoxFakeGlowController", "Refresh", 0);
    m_effect_set_color = bridge_find_method(NULL, "", "ObstacleSaberSparkleEffect", "set_color", 1);
    m_get_transform = bridge_find_method_rva("UnityEngine.CoreModule", "UnityEngine", "Component", 0x02E5D490);
    m_inverse_point = bridge_find_method_rva("UnityEngine.CoreModule", "UnityEngine", "Transform", 0x02E79900);
    m_blade_bottom = bridge_find_method(NULL, "", "Saber", "get_saberBladeBottomPosForVisualEffects", 0);
    m_blade_top = bridge_find_method(NULL, "", "Saber", "get_saberBladeTopPosForVisualEffects", 0);
    m_surface_pose = bridge_find_method(NULL, "", "ObstacleSaberSparkleEffectManager", "IntersectBoxSurfacePose", 4);
    uintptr_t init = bridge_method_addr(NULL, "", "ObstacleController", "Init", 2);
    uintptr_t intersect =
        bridge_method_addr(NULL, "", "ObstacleSaberSparkleEffectManager", "IntersectSaberWithObstacles", 4);
    uintptr_t update = bridge_method_addr(NULL, "", "ObstacleSaberSparkleEffectManager", "Update", 0);
    uintptr_t mirror = bridge_method_addr(NULL, "", "MirroredObstacleController", "Mirror", 1);
    if (!m_frame_refresh || !m_fake_glow_refresh || !init ||
        !hook_install("ObstacleController::Init", init, (void *)hook_obstacle_init, (void **)&orig_obstacle_init)) {
        LOG("walls: not set up: walls stay uncolored");
        return 1 + zen_failed;
    }
    int failed = 0;
    if (!mirror ||
        !hook_install("MirroredObstacleController::Mirror", mirror, (void *)hook_mirror, (void **)&orig_mirror)) {
        LOG("walls: mirrored walls not set up: they keep the scheme's color");
        failed = 1;
    }
    if (!m_effect_set_color || !m_get_transform || !m_inverse_point || !m_blade_bottom || !m_blade_top ||
        !m_surface_pose || !intersect || !update ||
        !hook_install("ObstacleSaberSparkleEffectManager::IntersectSaberWithObstacles", intersect,
                      (void *)hook_intersect, (void **)&orig_intersect) ||
        !hook_install("ObstacleSaberSparkleEffectManager::Update", update, (void *)hook_sparkle_update,
                      (void **)&orig_sparkle_update)) {
        LOG("walls: sparks not set up: they keep the scheme's color");
        return failed + 1 + zen_failed;
    }
    return failed + zen_failed;
}
