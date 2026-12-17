// Rings, lasers and movement (PLAN.md step 11), as PC Chroma 2.9.20 (HarmonyPatches/Events/*Chromafier.cs,
// Lighting/ChromaRingsRotationEffect.cs). Only on levels with Chroma active (match_map()).
//
// - Ring rotation (TrackLaneRingsRotationEffectSpawner.HandleBeatmapEvent): replaced by Chroma's handler: nameFilter,
//   direction, counterSpin, reset, step / prop / speed / rotation and the v2 multipliers. Events whose data was dropped
//   for a bad value do nothing (PC: no record, the handler returns). The rings' rotation effects run with a float
//   propagation (ChromaRingsRotationEffect): TrackLaneRingsRotationEffect.AddRingRotationEffect and FixedUpdate are
//   rerouted here.
// - Ring zoom (TrackLaneRingsPositionStepEffectSpawner.HandleBeatmapEvent): step and speed from the event.
// - Lasers (LightRotationEventEffect.HandleBeatmapEvent): Chroma's handler (lockPosition, speed, direction).
// - Laser pairs (LightPairRotationEventEffect.HandleBeatmapEvent): the game's handler, ported because the PS4 build
//   inlines one of its two UpdateRotationData calls, with Chroma's UpdateRotationData.
// - Movement (MovementBeatmapEventEffect): the last event's step and speed, in FixedUpdate.

#include "rings.h"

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
#define EVENT_SAME_TYPE_INDEX 0x30 // BasicBeatmapEventData.sameTypeIndex
#define EVENT_TYPE            0x34
#define EVENT_VALUE           0x38

#define SPAWNER_EFFECT        0x20 // TrackLaneRingsRotationEffectSpawner._trackLaneRingsRotationEffect
#define SPAWNER_ROTATION      0x2C
#define SPAWNER_STEP          0x30
#define SPAWNER_STEP_TYPE     0x34 // RotationStepType: Range0ToMax, Range, MaxOr0
#define SPAWNER_PROP          0x38 // int
#define SPAWNER_FLEXY         0x3C

#define ROT_MANAGER           0x20 // TrackLaneRingsRotationEffect._trackLaneRingsManager
#define MANAGER_RINGS         0x40 // TrackLaneRingsManager._rings (TrackLaneRing[])
#define RING_DEST_ROT         0x28 // TrackLaneRing._destRotZ (SetDestRotation: this and _rotationSpeed)
#define RING_ROT_SPEED        0x2C
#define RING_DEST_POS         0x38 // _destPosZ (SetPosition: this and _moveSpeed)
#define RING_MOVE_SPEED       0x3C

#define STEP_MANAGER          0x20 // TrackLaneRingsPositionStepEffectSpawner._trackLaneRingsManager
#define STEP_MIN              0x2C
#define STEP_MAX              0x30
#define STEP_MOVE_SPEED       0x34

#define LR_EVENT              0x20 // LightRotationEventEffect._event
#define LR_VECTOR             0x24 // _rotationVector
#define LR_START_ROTATION     0x58 // _startRotation
#define LR_SPEED              0x68 // _rotationSpeed

#define LP_EVENT_L            0x20 // LightPairRotationEventEffect._eventL
#define LP_EVENT_R            0x24
#define LP_SWITCH_EVENT       0x28 // _switchOverrideRandomValuesEvent
#define LP_VECTOR             0x2C
#define LP_OVERRIDE           0x38 // _overrideRandomValues
#define LP_USE_Z              0x39 // _useZPositionForAngleOffset
#define LP_Z_SCALE            0x3C
#define LP_RANDOM             0x68 // System.Random
#define LP_DATA_L             0x70
#define LP_DATA_R             0x78
#define LP_RANDOM_FRAME       0x80
#define LP_RANDOM_START       0x84
#define LP_RANDOM_DIRECTION   0x88
#define RD_ENABLED            0x10 // RotationData.enabled
#define RD_SPEED              0x14
#define RD_START_ROTATION     0x18 // Quaternion
#define RD_TRANSFORM          0x28
#define RD_START_ANGLE        0x30
#define RD_ANGLE              0x34

#define MOVE_TRANSITION_SPEED 0x24 // MovementBeatmapEventEffect._transitionSpeed
#define MOVE_DATA             0x28 // MovementData[]
#define MOVE_INDEX            0x40 // _currentMovementDataIdx
#define MOVE_CURRENT          0x44 // _currentPositionOffset
#define MOVE_PREV             0x50 // _prevPositionOffset
#define MD_OFFSET             0x10 // MovementData._localPositionOffset

#define EVENT12               12   // BasicBeatmapEventType.Event12 (left lasers' speed)

static int active(void) { return match_map() != NULL; }

// The event's Chroma record: 1 with *d, 0 none (PC: an empty record), -1 dropped (PC: none).
static int event_data(void *event, const ChEventData **d)
{
    static const ChEventData empty = {.step_mult = 1, .prop_mult = 1, .speed_mult = 1, .easing = -1, .lerp = -1};
    int r = match_event_data(event, d);
    if (r == 0)
        *d = &empty;
    return r;
}

static Il2CppArray *ring_array(void *manager)
{
    return manager ? F(manager, MANAGER_RINGS, Il2CppArray *) : NULL;
}

// ---- per-level state -----------------------------------------------------------------------------------------------

#define RING_EFFECTS 16
#define ROTATIONS    256 // active rotation effects per ring effect (PC: unbounded)

typedef struct Rotation {
    float progress, angle, step, prop, flexy;
} Rotation;

typedef struct RingEffect {
    void *effect; // TrackLaneRingsRotationEffect
    Rotation active[ROTATIONS];
    int n;
} RingEffect;

static RingEffect g_rings[RING_EFFECTS];
static int g_n_rings;
static unsigned g_generation = ~0u;
static int g_logged_full, g_logged_rotations;
// Per level.
static int g_ring_events, g_ring_filtered, g_ring_resets, g_steps, g_lasers, g_laser_pairs, g_movements;

#define MOVEMENTS 32
static struct {
    void *effect;
    const ChEventData *d; // the last event's (NULL: none)
} g_movement[MOVEMENTS];
static int g_n_movement;

static void level_check(void)
{
    if (g_generation == match_generation())
        return;
    if (g_ring_events + g_steps + g_lasers + g_laser_pairs + g_movements)
        LOG("rings: last level: %d ring rotations (%d filtered out by name, %d resets), %d ring zooms, %d laser and "
            "%d laser pair events, %d movement events",
            g_ring_events, g_ring_filtered, g_ring_resets, g_steps, g_lasers, g_laser_pairs, g_movements);
    g_ring_events = g_ring_filtered = g_ring_resets = g_steps = g_lasers = g_laser_pairs = g_movements = 0;
    g_generation = match_generation();
    g_n_rings = 0;
    g_n_movement = 0;
}

static RingEffect *ring_effect(void *effect, int create)
{
    level_check();
    for (int i = 0; i < g_n_rings; i++)
        if (g_rings[i].effect == effect)
            return &g_rings[i];
    if (!create)
        return NULL;
    if (g_n_rings == RING_EFFECTS) {
        if (!g_logged_full++)
            LOG("rings: more than %d ring effects: the rest run as in the game", RING_EFFECTS);
        return NULL;
    }
    RingEffect *r = &g_rings[g_n_rings++];
    r->effect = effect;
    r->n = 0;
    return r;
}

// ---- ring rotation (ChromaRingsRotationEffect) ---------------------------------------------------------------------

static void add_rotation(RingEffect *r, float angle, float step, float prop, float flexy)
{
    if (r->n == ROTATIONS) { // PC keeps them all; here the oldest goes
        if (!g_logged_rotations++)
            LOG("rings: more than %d ring rotations at once: the oldest dropped", ROTATIONS);
        memmove(&r->active[0], &r->active[1], (ROTATIONS - 1) * sizeof r->active[0]);
        r->n--;
    }
    r->active[r->n++] = (Rotation){0, angle, step, prop, flexy};
}

typedef void (*add_rotation_fn)(void *self, float angle, float step, int prop, float flexy, const MethodInfo *mi);
typedef void (*void_fn)(void *self, const MethodInfo *mi);
static add_rotation_fn orig_add_rotation;
static void_fn orig_rotation_fixed_update;

static void hook_add_rotation(void *self, float angle, float step, int prop, float flexy, const MethodInfo *mi)
{
    RingEffect *r = active() ? ring_effect(self, 1) : NULL;
    if (!r) {
        orig_add_rotation(self, angle, step, prop, flexy, mi);
        return;
    }
    add_rotation(r, angle, step, (float)prop, flexy);
}

// ChromaRingsRotationEffect.FixedTick.
static void hook_rotation_fixed_update(void *self, const MethodInfo *mi)
{
    RingEffect *r = active() ? ring_effect(self, 0) : NULL;
    if (!r) {
        if (!active())
            orig_rotation_fixed_update(self, mi);
        return; // Chroma level, nothing added yet
    }
    Il2CppArray *rings = ring_array(F(self, ROT_MANAGER, void *));
    long n = rings ? (long)il2cpp.array_length(rings) : 0;
    void **items = rings ? bridge_array_data(rings) : NULL;
    for (int i = r->n - 1; i >= 0; i--) {
        Rotation *e = &r->active[i];
        long k = (long)e->progress;
        e->progress += e->prop;
        while (k < e->progress && k < n) {
            if (items[k]) {
                F(items[k], RING_DEST_ROT, float) = e->angle + (float)k * e->step;
                F(items[k], RING_ROT_SPEED, float) = e->flexy;
            }
            k++;
        }
        if (e->progress >= (float)n) {
            memmove(&r->active[i], &r->active[i + 1], (size_t)(r->n - i - 1) * sizeof *e);
            r->n--;
        }
    }
}

// ---- ring rotation events (RingRotationChromafier) -----------------------------------------------------------------

typedef void (*handler_fn)(void *self, void *event, const MethodInfo *mi);
static handler_fn orig_ring_handler, orig_step_handler, orig_laser_handler, orig_pair_handler, orig_move_handler;

static int ascii_lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static int equals_ignore_case(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if (ascii_lower((unsigned char)*a) != ascii_lower((unsigned char)*b))
            return 0;
    return *a == *b;
}

static void trigger_rotation(void *effect, int rot_right, float rotation, float step, float prop, float speed)
{
    RingEffect *r = ring_effect(effect, 1);
    Il2CppArray *rings = ring_array(F(effect, ROT_MANAGER, void *));
    if (!r || !rings || !il2cpp.array_length(rings) || !bridge_array_data(rings)[0])
        return;
    float first = F(bridge_array_data(rings)[0], RING_DEST_ROT, float); // GetFirstRingDestinationRotationAngle
    add_rotation(r, first + rotation * (rot_right ? -1.0f : 1.0f), step, prop, speed);
}

static void hook_ring_handler(void *self, void *event, const MethodInfo *mi)
{
    if (!active() || !event) {
        orig_ring_handler(self, event, mi);
        return;
    }
    level_check();
    const ChEventData *d;
    if (event_data(event, &d) < 0)
        return;
    void *effect = F(self, SPAWNER_EFFECT, void *);
    if (!effect)
        return;
    float spawner_step = F(self, SPAWNER_STEP, float), rotation_step;
    switch (F(self, SPAWNER_STEP_TYPE, int32_t)) {
    case 0: rotation_step = unity_random_range(0, spawner_step); break;
    case 1: rotation_step = unity_random_range(-spawner_step, spawner_step); break;
    case 2: rotation_step = unity_random_value() < 0.5f ? spawner_step : 0; break;
    default: rotation_step = 0; break;
    }
    char name[128];
    unity_name(self, name, sizeof name);
    if (d->has & CH_E_NAME) {
        if (!equals_ignore_case(name, match_map()->strings + d->name_off)) {
            g_ring_filtered++;
            return;
        }
    }
    int rot_right = (d->has & CH_E_DIRECTION) ? d->direction == 1 : unity_random_value() < 0.5f;
    if ((d->has & CH_E_COUNTER_SPIN) && d->counter_spin && !strstr(name, "Big"))
        rot_right = !rot_right;
    g_ring_events++;
    float spawner_rotation = F(self, SPAWNER_ROTATION, float);
    if ((d->has & CH_E_RESET) && d->reset) {
        g_ring_resets++;
        trigger_rotation(effect, rot_right, spawner_rotation, 0, 50, 50);
        return;
    }
    float step = (d->has & CH_E_STEP) ? d->step : rotation_step;
    float prop = (d->has & CH_E_PROP) ? d->prop : (float)F(self, SPAWNER_PROP, int32_t);
    float speed = (d->has & CH_E_SPEED) ? d->speed : F(self, SPAWNER_FLEXY, float);
    float rotation = (d->has & CH_E_ROTATION) ? d->rotation : spawner_rotation;
    trigger_rotation(effect, rot_right, rotation, step * d->step_mult, prop * d->prop_mult, speed * d->speed_mult);
}

// ---- ring zoom (RingStepChromafier) --------------------------------------------------------------------------------

static void hook_step_handler(void *self, void *event, const MethodInfo *mi)
{
    if (!active() || !event) {
        orig_step_handler(self, event, mi);
        return;
    }
    level_check();
    const ChEventData *d;
    int r = event_data(event, &d);
    float step = (F(event, EVENT_SAME_TYPE_INDEX, int32_t) & 1) ? F(self, STEP_MIN, float) : F(self, STEP_MAX, float);
    float speed = F(self, STEP_MOVE_SPEED, float);
    if (r >= 0 && (d->has & CH_E_STEP))
        step = d->step;
    if (r >= 0 && (d->has & CH_E_SPEED))
        speed = d->speed;
    g_steps++;
    Il2CppArray *rings = ring_array(F(self, STEP_MANAGER, void *));
    int n = rings ? (int)il2cpp.array_length(rings) : 0;
    void **items = rings ? bridge_array_data(rings) : NULL;
    for (int i = 0; i < n; i++)
        if (items[i]) {
            F(items[i], RING_DEST_POS, float) = (float)i * step;
            F(items[i], RING_MOVE_SPEED, float) = speed;
        }
}

// ---- lasers (LightRotationChromafier) ------------------------------------------------------------------------------

static void hook_laser_handler(void *self, void *event, const MethodInfo *mi)
{
    const ChEventData *d;
    if (!active() || !event || event_data(event, &d) < 0) {
        orig_laser_handler(self, event, mi);
        return;
    }
    level_check();
    g_lasers++;
    int left = F(self, LR_EVENT, int32_t) == EVENT12;
    int value = F(event, EVENT_VALUE, int32_t);
    float speed = (d->has & CH_E_SPEED) ? d->speed : (float)value;
    float direction;
    if ((d->has & CH_E_DIRECTION) && d->direction == 0)
        direction = left ? -1.0f : 1.0f;
    else if ((d->has & CH_E_DIRECTION) && d->direction == 1)
        direction = left ? 1.0f : -1.0f;
    else
        direction = unity_random_value() > 0.5f ? 1.0f : -1.0f;
    void *transform = unity_transform(self);
    Quaternion start = F(self, LR_START_ROTATION, Quaternion);
    if (value == 0) {
        unity_set_enabled(self, false);
        if (!d->lock_position && transform)
            unity_set_local_rotation(transform, start);
    } else if (value > 0) {
        unity_set_enabled(self, true);
        F(self, LR_SPEED, float) = speed * 20.0f * direction;
        if (!d->lock_position && transform) // localRotation = start, then Rotate(vector, random, Space.Self)
            unity_set_local_rotation(transform,
                                     quat_mul(start, quat_angle_axis(unity_random_range(0, 180), F(self, LR_VECTOR, Vector3))));
    }
}

// ---- laser pairs (the game's HandleBeatmapEvent with LightPairRotationChromafier's UpdateRotationData) -------------

static const MethodInfo *m_next_double;

static double next_double(void *random)
{
    if (!random || !m_next_double)
        return unity_random_value();
    const MethodInfo *m = il2cpp.class_get_method_from_name(bridge_object_class(random), "NextDouble", 0);
    if (!m)
        m = m_next_double;
    return ((double (*)(void *, const MethodInfo *))m->methodPointer)(random, m);
}

static void set_pair_rotation(void *self, void *rd, float angle)
{
    void *transform = F(rd, RD_TRANSFORM, void *);
    Vector3 v = F(self, LP_VECTOR, Vector3);
    if (transform)
        unity_set_local_rotation(transform, quat_mul(F(rd, RD_START_ROTATION, Quaternion),
                                                     quat_euler((Vector3){v.x * angle, v.y * angle, v.z * angle})));
}

// UpdateRotationData: Chroma's when the event has a record (r >= 0), else the game's.
static void update_rotation_data(void *self, void *event, int r, const ChEventData *d, void *rd, float offset,
                                  float direction)
{
    int value = F(event, EVENT_VALUE, int32_t);
    if (r < 0) {
        if (value == 0) {
            F(rd, RD_ENABLED, uint8_t) = 0;
            set_pair_rotation(self, rd, F(rd, RD_START_ANGLE, float));
        } else if (value > 0) {
            F(rd, RD_ENABLED, uint8_t) = 1;
            F(rd, RD_ANGLE, float) = offset + F(rd, RD_START_ANGLE, float);
            set_pair_rotation(self, rd, F(rd, RD_ANGLE, float));
            F(rd, RD_SPEED, float) = (float)value * 20.0f * direction;
        }
        return;
    }
    int left = F(event, EVENT_TYPE, int32_t) == F(self, LP_EVENT_L, int32_t);
    float speed = (d->has & CH_E_SPEED) ? d->speed : (float)value;
    if ((d->has & CH_E_DIRECTION) && d->direction == 0)
        direction = left ? -1.0f : 1.0f;
    else if ((d->has & CH_E_DIRECTION) && d->direction == 1)
        direction = left ? 1.0f : -1.0f;
    if (value == 0) {
        F(rd, RD_ENABLED, uint8_t) = 0;
        if (!d->lock_position) {
            F(rd, RD_ANGLE, float) = F(rd, RD_START_ANGLE, float);
            set_pair_rotation(self, rd, F(rd, RD_START_ANGLE, float));
        }
    } else if (value > 0) {
        F(rd, RD_ENABLED, uint8_t) = 1;
        F(rd, RD_SPEED, float) = speed * 20.0f * direction;
        if (!d->lock_position) {
            F(rd, RD_ANGLE, float) = offset + F(rd, RD_START_ANGLE, float);
            set_pair_rotation(self, rd, F(rd, RD_ANGLE, float));
        }
    }
}

static void hook_pair_handler(void *self, void *event, const MethodInfo *mi)
{
    void *rd_l = F(self, LP_DATA_L, void *), *rd_r = F(self, LP_DATA_R, void *);
    if (!active() || !event || !rd_l || !rd_r) {
        orig_pair_handler(self, event, mi);
        return;
    }
    level_check();
    g_laser_pairs++;
    const ChEventData *d;
    int r = event_data(event, &d);
    int type = F(event, EVENT_TYPE, int32_t);
    int ev_l = F(self, LP_EVENT_L, int32_t), ev_r = F(self, LP_EVENT_R, int32_t);
    int ev_switch = F(self, LP_SWITCH_EVENT, int32_t);
    if (type == ev_switch)
        F(self, LP_OVERRIDE, uint8_t) = (F(event, EVENT_SAME_TYPE_INDEX, int32_t) % 2) == 1;
    int frame = unity_frame_count();
    if (F(self, LP_RANDOM_FRAME, int32_t) != frame) {
        F(self, LP_RANDOM_FRAME, int32_t) = frame;
        if (F(self, LP_OVERRIDE, uint8_t)) {
            F(self, LP_RANDOM_DIRECTION, float) = 1.0f;
            float start = (float)(frame % 360);
            if (F(self, LP_USE_Z, uint8_t)) {
                void *t = unity_transform(self);
                if (t)
                    start += unity_position(t).z * F(self, LP_Z_SCALE, float);
            }
            F(self, LP_RANDOM_START, float) = start;
        } else {
            void *random = F(self, LP_RANDOM, void *);
            F(self, LP_RANDOM_DIRECTION, float) = next_double(random) < 0.5 ? 1.0f : -1.0f; // GetBool
            F(self, LP_RANDOM_START, float) = (float)(next_double(random) * 360.0);       // GetRange(0, 360)
        }
    }
    float start = F(self, LP_RANDOM_START, float), dir = F(self, LP_RANDOM_DIRECTION, float);
    if (type == ev_l) {
        update_rotation_data(self, event, r, d, rd_l, start, dir);
    } else if (type == ev_r) {
        update_rotation_data(self, event, r, d, rd_r, -start, -dir);
    } else if (type == ev_switch) {
        F(rd_l, RD_ANGLE, float) = start + F(rd_l, RD_START_ANGLE, float);
        F(rd_l, RD_SPEED, float) = __builtin_fabsf(F(rd_l, RD_SPEED, float));
        set_pair_rotation(self, rd_l, F(rd_l, RD_ANGLE, float));
        F(rd_r, RD_ANGLE, float) = -start + F(rd_r, RD_START_ANGLE, float);
        F(rd_r, RD_SPEED, float) = -__builtin_fabsf(F(rd_r, RD_SPEED, float));
        set_pair_rotation(self, rd_r, F(rd_r, RD_ANGLE, float));
    }
    unity_set_enabled(self, F(rd_l, RD_ENABLED, uint8_t) || F(rd_r, RD_ENABLED, uint8_t));
}

// ---- movement (MovementBeatmapChromafier) --------------------------------------------------------------------------

static void hook_move_handler(void *self, void *event, const MethodInfo *mi)
{
    orig_move_handler(self, event, mi);
    if (!active() || !event)
        return;
    level_check();
    g_movements++;
    const ChEventData *d;
    int r = event_data(event, &d);
    int i;
    for (i = 0; i < g_n_movement; i++)
        if (g_movement[i].effect == self)
            break;
    if (i == g_n_movement) {
        if (g_n_movement == MOVEMENTS)
            return;
        g_movement[g_n_movement++].effect = self;
    }
    g_movement[i].d = r >= 0 ? d : NULL;
}

static void_fn orig_move_fixed_update;

static void hook_move_fixed_update(void *self, const MethodInfo *mi)
{
    if (!active()) {
        orig_move_fixed_update(self, mi);
        return;
    }
    level_check();
    const ChEventData *d = NULL;
    for (int i = 0; i < g_n_movement; i++)
        if (g_movement[i].effect == self)
            d = g_movement[i].d;
    if (!d) {
        orig_move_fixed_update(self, mi);
        return;
    }
    Il2CppArray *data = F(self, MOVE_DATA, Il2CppArray *);
    int n = data ? (int)il2cpp.array_length(data) : 0;
    int idx = F(self, MOVE_INDEX, int32_t);
    if (!n || idx < 0 || idx >= n) {
        orig_move_fixed_update(self, mi);
        return;
    }
    void **items = bridge_array_data(data);
    Vector3 target;
    if (n == 2 && (d->has & CH_E_STEP) && items[0] && items[1]) {
        Vector3 a = F(items[0], MD_OFFSET, Vector3), b = F(items[1], MD_OFFSET, Vector3);
        Vector3 v = {b.x - a.x, b.y - a.y, b.z - a.z};
        float len = __builtin_sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
        if (len > 1e-5f) // Vector3.normalized (zero below kEpsilon)
            v = (Vector3){v.x / len, v.y / len, v.z / len};
        else
            v = (Vector3){0, 0, 0};
        target = (Vector3){d->step * v.x, d->step * v.y, d->step * v.z};
    } else {
        target = items[idx] ? F(items[idx], MD_OFFSET, Vector3) : (Vector3){0, 0, 0};
    }
    float speed = (d->has & CH_E_SPEED) ? d->speed : F(self, MOVE_TRANSITION_SPEED, float);
    Vector3 cur = F(self, MOVE_CURRENT, Vector3);
    F(self, MOVE_PREV, Vector3) = cur;
    float t = unity_fixed_delta_time() * speed;
    cur = (Vector3){cur.x + (target.x - cur.x) * t, cur.y + (target.y - cur.y) * t, cur.z + (target.z - cur.z) * t};
    F(self, MOVE_CURRENT, Vector3) = cur;
    Vector3 diff = {cur.x - target.x, cur.y - target.y, cur.z - target.z};
    if (diff.x * diff.x + diff.y * diff.y + diff.z * diff.z < 0.01f)
        unity_set_enabled(self, false);
}

// ---- install -------------------------------------------------------------------------------------------------------

static int hook_method(const char *klass, const char *method, int argc, void *replacement, void **orig)
{
    uintptr_t addr = bridge_method_addr(NULL, "", klass, method, argc);
    char name[128];
    snprintf(name, sizeof name, "%s::%s", klass, method);
    if (addr && hook_install(name, addr, replacement, orig))
        return 0;
    LOG("rings: can't hook %s", name);
    return 1;
}

int rings_install_hooks(void)
{
    m_next_double = bridge_find_method("mscorlib", "System", "Random", "NextDouble", 0);
    int failed = 0;
    failed += hook_method("TrackLaneRingsRotationEffect", "AddRingRotationEffect", 4, (void *)hook_add_rotation,
                          (void **)&orig_add_rotation);
    failed += hook_method("TrackLaneRingsRotationEffect", "FixedUpdate", 0, (void *)hook_rotation_fixed_update,
                          (void **)&orig_rotation_fixed_update);
    failed += hook_method("TrackLaneRingsRotationEffectSpawner", "HandleBeatmapEvent", 1, (void *)hook_ring_handler,
                          (void **)&orig_ring_handler);
    failed += hook_method("TrackLaneRingsPositionStepEffectSpawner", "HandleBeatmapEvent", 1,
                          (void *)hook_step_handler, (void **)&orig_step_handler);
    failed += hook_method("LightRotationEventEffect", "HandleBeatmapEvent", 1, (void *)hook_laser_handler,
                          (void **)&orig_laser_handler);
    failed += hook_method("LightPairRotationEventEffect", "HandleBeatmapEvent", 1, (void *)hook_pair_handler,
                          (void **)&orig_pair_handler);
    failed += hook_method("MovementBeatmapEventEffect", "HandleBeatmapEvent", 1, (void *)hook_move_handler,
                          (void **)&orig_move_handler);
    failed += hook_method("MovementBeatmapEventEffect", "FixedUpdate", 0, (void *)hook_move_fixed_update,
                          (void **)&orig_move_fixed_update);
    return failed;
}
