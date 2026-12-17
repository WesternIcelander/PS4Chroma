// Light groups and light IDs (PLAN.md step 9); see lightids.h.

#include "lightids.h"

#include <stdio.h>
#include <string.h>

#include <orbis/libkernel.h>

#include "bridge/hook.h"
#include "bridge/il2cpp_bridge.h"
#include "lightid_tables.h"
#include "log.h"
#include "match.h"

#define F(p, off, t) (*(t *)((uint8_t *)(p) + (off)))

// Offsets from the 2.04 dump.
#define MANAGER_LIGHTS      0x28 // LightWithIdManager._lights (List<ILightWithId>[501])
#define LIST_ITEMS          0x10 // List<T>._items
#define LIST_SIZE           0x18 // List<T>._size
#define MB_ID               0x20 // LightWithIdMonoBehaviour._ID
#define MB_REGISTERED       0x30 // LightWithIdMonoBehaviour._isRegistered
#define LWI_ID              0x10 // LightWithIds.LightWithId._lightId
#define LWI_REGISTERED      0x24 // LightWithIds.LightWithId._isRegistered
#define LWI_PARENT          0x28 // LightWithIds.LightWithId._parentLightWithIds
#define MAX_LIGHT_ID        500  // LightWithIdManager.kMaxLightId

// Unity methods by their 2.04 address.
#define RVA_COMP_GET_GAMEOBJECT  0x02E5D4E0
#define RVA_COMP_GET_TRANSFORM   0x02E5D490
#define RVA_GO_GET_SCENE         0x02E64B30
#define RVA_SCENE_NAME_INTERNAL  0x02E82760
#define RVA_OBJECT_GET_NAME      0x02E69820
#define RVA_TRANSFORM_PARENT     0x02E75E30
#define RVA_TRANSFORM_POSITION   0x02E74380

static Il2CppClass *g_mb_class; // LightWithIdMonoBehaviour; the other implementation is LightWithIds.LightWithId
static const MethodInfo *m_get_gameobject, *m_get_transform, *m_get_scene, *m_scene_name, *m_get_name, *m_parent,
    *m_position;

// ---- ILightWithId --------------------------------------------------------------------------------------------------

static int is_mb(void *light) { return il2cpp.class_is_assignable_from(g_mb_class, bridge_object_class(light)); }

int lightids_is_mono_behaviour(void *light) { return light && is_mb(light); }

int lightids_is_registered(void *light) { return is_mb(light) ? F(light, MB_REGISTERED, uint8_t) : F(light, LWI_REGISTERED, uint8_t); }

static void set_registered(void *light, int on)
{
    if (is_mb(light))
        F(light, MB_REGISTERED, uint8_t) = (uint8_t)on;
    else
        F(light, LWI_REGISTERED, uint8_t) = (uint8_t)on;
}

static int light_id(void *light) { return is_mb(light) ? F(light, MB_ID, int32_t) : F(light, LWI_ID, int32_t); }

#define CLASS_CACHE 64
static struct {
    Il2CppClass *klass;
    const MethodInfo *m;
} g_color_was_set[CLASS_CACHE];
static int g_n_color_was_set, g_logged_no_method;

void lightids_color_was_set(void *light, Color c)
{
    Il2CppClass *k = bridge_object_class(light);
    const MethodInfo *m = NULL;
    int i;
    for (i = 0; i < g_n_color_was_set; i++)
        if (g_color_was_set[i].klass == k) {
            m = g_color_was_set[i].m;
            break;
        }
    if (i == g_n_color_was_set) {
        m = il2cpp.class_get_method_from_name(k, "ColorWasSet", 1); // the class's own override first
        if (!m && !g_logged_no_method++)
            LOG("lightids: %s has no ColorWasSet", il2cpp.class_get_name(k));
        if (g_n_color_was_set < CLASS_CACHE) {
            g_color_was_set[g_n_color_was_set].klass = k;
            g_color_was_set[g_n_color_was_set++].m = m;
        }
    }
    if (m && m->methodPointer)
        ((void (*)(void *, Color, const MethodInfo *))m->methodPointer)(light, c, m);
}

// ---- managers and their environment --------------------------------------------------------------------------------

#define MANAGERS 8
static struct {
    void *manager;
    unsigned generation;
    int is_menu;
    const ChLightIdTable *table;
    char environment[64];
} g_managers[MANAGERS];
static int g_next_manager;

static void *call_obj(const MethodInfo *m, void *self)
{
    return m ? ((void *(*)(void *, const MethodInfo *))m->methodPointer)(self, m) : NULL;
}

static int manager_slot(void *manager)
{
    for (int i = 0; i < MANAGERS; i++)
        if (g_managers[i].manager == manager && g_managers[i].generation == match_generation())
            return i;
    int i = g_next_manager++ % MANAGERS;
    memset(&g_managers[i], 0, sizeof g_managers[i]);
    g_managers[i].manager = manager;
    g_managers[i].generation = match_generation();
    void *go = call_obj(m_get_gameobject, manager);
    if (go && m_get_scene && m_scene_name) {
        int32_t scene = ((int32_t(*)(void *, const MethodInfo *))m_get_scene->methodPointer)(go, m_get_scene);
        Il2CppString *name =
            ((Il2CppString * (*)(int32_t, const MethodInfo *)) m_scene_name->methodPointer)(scene, m_scene_name);
        if (name)
            bridge_string_utf8(name, g_managers[i].environment, sizeof g_managers[i].environment);
    }
    g_managers[i].is_menu = strstr(g_managers[i].environment, "Menu") != NULL;
    for (int t = 0; t < k_lightid_table_count; t++)
        if (!strcmp(k_lightid_tables[t].environment, g_managers[i].environment))
            g_managers[i].table = &k_lightid_tables[t];
    return i;
}

static const ChLightIdGroup *table_group(void *manager, int lights_id)
{
    const ChLightIdTable *t = g_managers[manager_slot(manager)].table;
    for (int g = 0; t && g < t->n_groups; g++)
        if (t->groups[g].lights_id == lights_id)
            return &t->groups[g];
    return NULL;
}

int lightids_index(void *manager, int lights_id, int id)
{
    const ChLightIdGroup *g = table_group(manager, lights_id);
    for (int i = 0; g && i < g->n; i++)
        if (g->pairs[i].key == id)
            return g->pairs[i].index;
    return id;
}

int lightids_reverse(void *manager, int lights_id, int index)
{
    const ChLightIdGroup *g = table_group(manager, lights_id);
    for (int i = 0; g && i < g->n; i++)
        if (g->pairs[i].index == index)
            return g->pairs[i].key;
    return 0;
}

int lightids_group(void *manager, int lights_id, void ***items)
{
    *items = NULL;
    Il2CppArray *lists = manager ? F(manager, MANAGER_LIGHTS, Il2CppArray *) : NULL;
    if (!lists || lights_id < 0 || (uintptr_t)lights_id >= il2cpp.array_length(lists))
        return 0;
    void *list = bridge_array_data(lists)[lights_id];
    Il2CppArray *arr = list ? F(list, LIST_ITEMS, Il2CppArray *) : NULL;
    if (!arr)
        return 0;
    *items = bridge_array_data(arr);
    return F(list, LIST_SIZE, int32_t);
}

// ---- registration (PC: LightWithIdRegisterer) ----------------------------------------------------------------------

typedef void (*light_fn)(void *self, void *light, const MethodInfo *mi);
static light_fn orig_register, orig_unregister;
static int g_reregistered, g_unregistered, g_removed; // this level's
static unsigned g_counts_generation;
static int g_keeping; // this level's effects have started

static void level_check(void)
{
    if (g_counts_generation != match_generation()) {
        g_counts_generation = match_generation();
        g_reregistered = g_unregistered = g_removed = 0;
        g_keeping = 0;
    }
}

// PC's patches belong to the level's (player) container and are active only once it is up: lights that come and go
// while the level is set up (the BeatLine pool's 16 lights) are removed as in the game, and the others move up, as
// Chroma's tables expect (in DragonsEnvironment, group 5's ids 1-4 name the glow lines and neon tubes only then).
// The level's first LightSwitchEventEffect.Start stands for that point.
static int chroma_level(void *manager)
{
    level_check();
    return g_keeping && match_map() && !g_managers[manager_slot(manager)].is_menu;
}

typedef void (*start_fn)(void *self, const MethodInfo *mi);
static start_fn orig_effect_start;

static void hook_effect_start(void *self, const MethodInfo *mi)
{
    level_check();
    if (!g_keeping && match_map()) {
        void *manager = F(self, 0x70, void *); // LightSwitchEventEffect._lightManager
        if (manager && !g_managers[manager_slot(manager)].is_menu) {
            g_keeping = 1;
            LOG("lightids: lights keep their places from now (%d removed before, as in the game)", g_removed);
        }
    }
    orig_effect_start(self, mi);
}

static void hook_register(void *self, void *light, const MethodInfo *mi)
{
    if (light && chroma_level(self) && !lightids_is_registered(light)) {
        void **items;
        int n = lightids_group(self, light_id(light), &items);
        for (int i = 0; i < n; i++)
            if (items[i] == light) { // already in its group: keep its place (PC doesn't recolor it either)
                set_registered(light, 1);
                g_reregistered++;
                return;
            }
    }
    orig_register(self, light, mi);
}

static void hook_unregister(void *self, void *light, const MethodInfo *mi)
{
    if (!light || !chroma_level(self)) {
        g_removed += light && match_map();
        orig_unregister(self, light, mi);
        return;
    }
    set_registered(light, 0); // PC: __SetIsUnRegistered only, the light stays in the list
    g_unregistered++;
}

// ---- check and dump ------------------------------------------------------------------------------------------------

static char g_checked[32][64]; // environments checked this game session
static int g_n_checked;

static void path_of(void *component, char *out, size_t cap)
{
    char parts[12][64];
    int n = 0;
    void *t = call_obj(m_get_transform, component);
    while (t && n < 12) {
        Il2CppString *s = call_obj(m_get_name, t);
        bridge_string_utf8(s, parts[n], sizeof parts[n]);
        n++;
        t = call_obj(m_parent, t);
    }
    size_t len = 0;
    out[0] = 0;
    for (int i = n - 1; i >= 0 && len < cap; i--)
        len += (size_t)snprintf(out + len, cap - len, "%s%s", parts[i], i ? "/" : "");
}

static Vector3 position_of(void *component)
{
    void *t = call_obj(m_get_transform, component);
    if (!t || !m_position)
        return (Vector3){0, 0, 0};
    return ((Vector3(*)(void *, const MethodInfo *))m_position->methodPointer)(t, m_position);
}

static void dump(void *manager, const char *env)
{
    char path[160];
    snprintf(path, sizeof path, "/data/beatsaber/chroma/lights/%s.tsv", env);
    int fd = sceKernelOpen(path, 0x0001 | 0x0200 | 0x0400, 0666); // O_WRONLY | O_CREAT | O_TRUNC
    if (fd < 0)
        return; // the folder is missing: no dump (it's a debugging aid)
    static char line[1024];
    int n = snprintf(line, sizeof line, "lightsID\tindex\tChroma id\tclass\tregistered\tx\ty\tz\tpath\n");
    sceKernelWrite(fd, line, (size_t)n);
    for (int g = 0; g <= MAX_LIGHT_ID; g++) {
        void **items;
        int count = lightids_group(manager, g, &items);
        for (int i = 0; i < count; i++) {
            void *light = items[i];
            if (!light)
                continue;
            void *component = is_mb(light) ? light : F(light, LWI_PARENT, void *);
            char p[600] = "";
            Vector3 pos = {0, 0, 0};
            if (component) {
                path_of(component, p, sizeof p);
                pos = position_of(component);
            }
            n = snprintf(line, sizeof line, "%d\t%d\t%d\t%s\t%d\t%.2f\t%.2f\t%.2f\t%s\n", g, i,
                         lightids_reverse(manager, g, i), il2cpp.class_get_name(bridge_object_class(light)),
                         lightids_is_registered(light), pos.x, pos.y, pos.z, p);
            sceKernelWrite(fd, line, (size_t)(n < (int)sizeof line ? n : (int)sizeof line - 1));
        }
    }
    sceKernelClose(fd);
    LOG("lightids: wrote %s", path);
}

void lightids_check(void *manager)
{
    int slot = manager_slot(manager);
    const char *env = g_managers[slot].environment;
    for (int i = 0; i < g_n_checked; i++)
        if (!strcmp(g_checked[i], env))
            return;
    if (g_n_checked < 32)
        snprintf(g_checked[g_n_checked++], sizeof g_checked[0], "%s", env);
    const ChLightIdTable *t = g_managers[slot].table;
    char line[400];
    size_t len = 0;
    int bad = 0;
    for (int g = 0; g <= MAX_LIGHT_ID; g++) {
        void **items;
        int count = lightids_group(manager, g, &items);
        const ChLightIdGroup *tg = NULL;
        for (int k = 0; t && k < t->n_groups; k++)
            if (t->groups[k].lights_id == g)
                tg = &t->groups[k];
        if (!count && !tg)
            continue;
        int need = 0;
        for (int k = 0; tg && k < tg->n; k++)
            if (tg->pairs[k].index + 1 > need)
                need = tg->pairs[k].index + 1;
        if (tg && count < need)
            bad++;
        if (len < sizeof line)
            len += (size_t)snprintf(line + len, sizeof line - len, " %d:%d%s", g, count,
                                    !tg ? "" : count < need ? "<table" : count == need ? "=table" : ">table");
    }
    LOG("lightids: %s (%s): light groups (id:count, against the highest index in Chroma's table):%s", env,
        t ? "has a Chroma table" : "no Chroma table: lightIDs are indices", line);
    if (t)
        LOG("lightids: %s: %s", env, bad ? "MISMATCH: groups with fewer lights than the table names" : "every table index exists");
    LOG("lightids: so far this level: %d removed before the effects started, then %d unregistered (kept), %d "
        "re-registered in place", g_removed, g_unregistered, g_reregistered);
    dump(manager, env);
}

int lightids_install_hooks(void)
{
    g_mb_class = bridge_find_class(NULL, "", "LightWithIdMonoBehaviour");
    m_get_gameobject = bridge_find_method_rva("UnityEngine.CoreModule", "UnityEngine", "Component", RVA_COMP_GET_GAMEOBJECT);
    m_get_transform = bridge_find_method_rva("UnityEngine.CoreModule", "UnityEngine", "Component", RVA_COMP_GET_TRANSFORM);
    m_get_scene = bridge_find_method_rva("UnityEngine.CoreModule", "UnityEngine", "GameObject", RVA_GO_GET_SCENE);
    m_scene_name = bridge_find_method_rva("UnityEngine.CoreModule", "UnityEngine.SceneManagement", "Scene",
                                          RVA_SCENE_NAME_INTERNAL);
    m_get_name = bridge_find_method_rva("UnityEngine.CoreModule", "UnityEngine", "Object", RVA_OBJECT_GET_NAME);
    m_parent = bridge_find_method_rva("UnityEngine.CoreModule", "UnityEngine", "Transform", RVA_TRANSFORM_PARENT);
    m_position = bridge_find_method_rva("UnityEngine.CoreModule", "UnityEngine", "Transform", RVA_TRANSFORM_POSITION);
    uintptr_t reg = bridge_method_addr(NULL, "", "LightWithIdManager", "RegisterLight", 1);
    uintptr_t unreg = bridge_method_addr(NULL, "", "LightWithIdManager", "UnregisterLight", 1);
    uintptr_t start = bridge_method_addr(NULL, "", "LightSwitchEventEffect", "Start", 0);
    if (!g_mb_class || !m_get_gameobject || !m_get_transform || !m_get_scene || !m_scene_name || !m_get_name ||
        !m_parent || !m_position || !reg || !unreg || !start ||
        !hook_install("LightSwitchEventEffect::Start", start, (void *)hook_effect_start, (void **)&orig_effect_start) ||
        !hook_install("LightWithIdManager::RegisterLight", reg, (void *)hook_register, (void **)&orig_register) ||
        !hook_install("LightWithIdManager::UnregisterLight", unreg, (void *)hook_unregister, (void **)&orig_unregister)) {
        LOG("lightids: not set up (class %p, scene %p/%p, register 0x%lx, unregister 0x%lx)", (void *)g_mb_class,
            (void *)m_get_scene, (void *)m_scene_name, (unsigned long)reg, (unsigned long)unreg);
        return 1;
    }
    return 0;
}
