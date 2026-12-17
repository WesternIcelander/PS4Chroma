// The Chroma settings screen (PLAN.md step 8). PC Chroma shows its settings with BSML; a C plugin can't define
// managed classes, so the screen is put together from game objects, as BeatSaverDownloader's screen is
// (../BeatSaverDownloader/docs/recon.md, "The BeatSaver screen"):
// - a TestFlowCoordinator (its DidActivate only provides the view controllers set in its fields), presented on
//   CustomMaps' main flow coordinator from the mod-menu button, dismissed from a detour on the back-button handler;
// - its view: a copy of the Options view without its tiles, with a copy of the level detail view's Practice button
//   per setting ("Disable Note Coloring: On") and a copy of a song-list text under it saying what it does;
// - every copy injected with the menu's DiContainer before it is first enabled (copies lose their [Inject] fields).
// Everything here runs on the main thread (mod-menu button callbacks, button clicks, the back button).

#include "settings_ui.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "bridge/hook.h"
#include "bridge/il2cpp_bridge.h"
#include "custommaps_link.h"
#include "log.h"
#include "settings.h"

#define AT(obj, off, type) (*(type *)((uint8_t *)(obj) + (off)))

// Fields (2.04 dump).
#define TESTFLOW_MAIN_VC     0xB0  // TestFlowCoordinator._viewController
#define MAINFLOW_OPTIONS_VC  0x108 // MainFlowCoordinator._optionsViewController
#define LCTV_CELL_PREFAB     0x30  // LevelCollectionTableView._levelCellPrefab
#define CELL_NAME            0x90  // LevelListTableCell._songNameText
#define LCVC_CONTAINER       0x90  // LevelCollectionViewController._container ([Inject] DiContainer)

// Methods with same-arity overloads, or found by address (2.04 dump).
#define RVA_OBJECT_INSTANTIATE        0x02E6A3D0 // Instantiate(Object)
#define RVA_OBJECT_INSTANTIATE_PARENT 0x02E6A9C0 // Instantiate(Object, Transform)
#define RVA_OBJECT_DESTROY_IMMEDIATE  0x02E6AF30
#define RVA_OBJECT_SET_NAME           0x02E69920
#define RVA_GO_CTOR_NAME              0x02E641E0 // GameObject(string)
#define RVA_GO_GET_COMPONENT          0x02E5D5C0 // GetComponent(Type)
#define RVA_GO_GET_COMPONENT_CHILD    0x02E62F20 // GetComponentInChildren(Type)
#define RVA_GO_ADD_COMPONENT          0x02E63850
#define RVA_GO_SET_ACTIVE             0x02E63C60
#define RVA_GO_GET_TRANSFORM          0x02E63AB0
#define RVA_COMP_GET_GAMEOBJECT       0x02E5D4E0
#define RVA_TRANSFORM_FIND            0x02E79FB0
#define RVA_RESOURCES_FIND_ALL        0x02E5AED0 // Resources.FindObjectsOfTypeAll(Type)
#define RVA_FLOW_SET_TITLE            0x003AFC20
#define RVA_FLOW_SET_SHOW_BACK        0x003B0150
#define RVA_FLOW_PRESENT              0x003B1330
#define RVA_FLOW_DISMISS              0x003B1EC0
#define RVA_FLOW_BACK_HANDLER         0x003B4C50 // FlowCoordinator.HandleScreenSystemBackButtonWasPressed
#define RVA_DI_INJECT_GAME_OBJECT     0x0324D200 // Zenject.DiContainer.InjectGameObject(GameObject)

#define TMP_ALIGN_CENTER 514 // TextAlignmentOptions.Center

// ---- The settings shown ----------------------------------------------------------------------------------------

typedef struct {
    const char *name;
    const char *help;
    int *value;
    void *button_text; // TMP_Text of its button
} Row;

static Row g_rows[] = {
    {"Disable Chroma Events", "Maps that only suggest Chroma play without its colors. Maps that require it ask first.",
     &g_settings.chroma_events_disabled, NULL},
    {"Disable Note Coloring", "Notes and chain links keep your color scheme's colors.",
     &g_settings.note_coloring_disabled, NULL},
    {"Force Zen Mode Walls", "Zen Mode keeps the walls. They can't hurt you.", &g_settings.force_zen_walls_enabled,
     NULL},
};
#define N_ROWS (int)(sizeof(g_rows) / sizeof(g_rows[0]))

// ---- Managed calls ---------------------------------------------------------------------------------------------

static char g_err[1024];

static Il2CppObject *call(const char *what, const MethodInfo *m, void *obj, void **params)
{
    g_err[0] = 0;
    if (!m) {
        LOG("settings ui: %s: method not found", what);
        snprintf(g_err, sizeof(g_err), "method not found");
        return NULL;
    }
    Il2CppObject *r = bridge_invoke(m, obj, params, g_err, sizeof(g_err));
    if (g_err[0])
        LOG("settings ui: %s threw: %.500s", what, g_err);
    return r;
}

static void set_ref(void *obj, int off, void *value)
{
    void **field = (void **)((uint8_t *)obj + off);
    if (il2cpp.gc_wbarrier_set_field)
        il2cpp.gc_wbarrier_set_field(obj, field, value);
    else
        *field = value;
}

static const MethodInfo *M(const char *ns, const char *klass, uint32_t rva)
{
    const MethodInfo *m = bridge_find_method_rva(NULL, ns, klass, rva);
    if (!m)
        LOG("settings ui: %s.%s @0x%x not found", ns, klass, rva);
    return m;
}

static const MethodInfo *N(const char *ns, const char *klass, const char *name, int argc)
{
    const MethodInfo *m = bridge_find_method(NULL, ns, klass, name, argc);
    if (!m)
        LOG("settings ui: %s.%s::%s/%d not found", ns, klass, name, argc);
    return m;
}

static Il2CppObject *type_of(const char *ns, const char *klass)
{
    Il2CppClass *k = bridge_find_class(NULL, ns, klass);
    if (!k)
        LOG("settings ui: class %s.%s not found", ns, klass);
    return k ? bridge_type_object(k) : NULL;
}

static void *game_object(void *component)
{
    return component ? call("Component.gameObject", M("UnityEngine", "Component", RVA_COMP_GET_GAMEOBJECT), component, NULL)
                     : NULL;
}

static void *transform_of(void *go)
{
    return call("GameObject.transform", M("UnityEngine", "GameObject", RVA_GO_GET_TRANSFORM), go, NULL);
}

static void *get_component(void *go, Il2CppObject *type)
{
    void *args[1] = {type};
    return type ? call("GameObject.GetComponent", M("UnityEngine", "GameObject", RVA_GO_GET_COMPONENT), go, args) : NULL;
}

static void *get_component_in_children(void *go, Il2CppObject *type)
{
    void *args[1] = {type};
    return type ? call("GetComponentInChildren", M("UnityEngine", "GameObject", RVA_GO_GET_COMPONENT_CHILD), go, args)
                : NULL;
}

static void set_active(void *go, int active)
{
    uint8_t v = active ? 1 : 0;
    void *args[1] = {&v};
    call("GameObject.SetActive", M("UnityEngine", "GameObject", RVA_GO_SET_ACTIVE), go, args);
}

static void set_name(void *obj, const char *name)
{
    void *args[1] = {il2cpp.string_new(name)};
    call("Object.name", M("UnityEngine", "Object", RVA_OBJECT_SET_NAME), obj, args);
}

static void *instantiate(void *obj, void *parent)
{
    if (!parent) {
        void *args[1] = {obj};
        return call("Object.Instantiate", M("UnityEngine", "Object", RVA_OBJECT_INSTANTIATE), NULL, args);
    }
    void *args[2] = {obj, parent};
    return call("Object.Instantiate", M("UnityEngine", "Object", RVA_OBJECT_INSTANTIATE_PARENT), NULL, args);
}

static void set_text(void *tmp_text, const char *text)
{
    if (!tmp_text)
        return;
    void *args[1] = {il2cpp.string_new(text)};
    call("TMP_Text.text", N("TMPro", "TMP_Text", "set_text", 1), tmp_text, args);
}

typedef struct {
    float x, y;
} Vec2;

static void set_vec2(void *rect_transform, const char *setter, float x, float y)
{
    Vec2 v = {x, y};
    void *args[1] = {&v};
    call(setter, N("UnityEngine", "RectTransform", setter, 1), rect_transform, args);
}

// Stretches a child over a part of its parent (anchors as fractions of the parent).
static void place(void *go, float x0, float y0, float x1, float y1)
{
    void *rt = transform_of(go);
    set_vec2(rt, "set_anchorMin", x0, y0);
    set_vec2(rt, "set_anchorMax", x1, y1);
    set_vec2(rt, "set_pivot", 0.5f, 0.5f);
    set_vec2(rt, "set_sizeDelta", 0, 0);
    set_vec2(rt, "set_anchoredPosition", 0, 0);
}

static void set_float(void *obj, const char *ns, const char *klass, const char *setter, float v)
{
    void *args[1] = {&v};
    call(setter, N(ns, klass, setter, 1), obj, args);
}

static void set_int(void *obj, const char *ns, const char *klass, const char *setter, int32_t v)
{
    void *args[1] = {&v};
    call(setter, N(ns, klass, setter, 1), obj, args);
}

static void set_bool_prop(void *obj, const char *ns, const char *klass, const char *setter, int v)
{
    uint8_t b = v ? 1 : 0;
    void *args[1] = {&b};
    call(setter, N(ns, klass, setter, 1), obj, args);
}

static Il2CppArray *find_all(const char *ns, const char *klass)
{
    void *args[1] = {type_of(ns, klass)};
    if (!args[0])
        return NULL;
    return (Il2CppArray *)call("Resources.FindObjectsOfTypeAll", M("UnityEngine", "Resources", RVA_RESOURCES_FIND_ALL),
                               NULL, args);
}

static void *find_first(const char *ns, const char *klass)
{
    Il2CppArray *all = find_all(ns, klass);
    return all && il2cpp.array_length(all) ? bridge_array_data(all)[0] : NULL;
}

// The level detail view's Practice button (the mod menu's buttons are copies of it too).
static void *find_button(const char *wanted)
{
    Il2CppArray *all = find_all("UnityEngine.UI", "Button");
    uintptr_t n = all ? il2cpp.array_length(all) : 0;
    for (uintptr_t i = 0; i < n; i++) {
        void *b = bridge_array_data(all)[i];
        char name[64];
        Il2CppString *s = (Il2CppString *)call("Object.name", N("UnityEngine", "Object", "get_name", 0), b, NULL);
        if (s && strcmp(bridge_string_utf8(s, name, sizeof(name)), wanted) == 0)
            return b;
    }
    return NULL;
}

static void destroy_in_children(void *go, Il2CppObject *type)
{
    if (!type)
        return;
    for (int guard = 0; guard < 8; guard++) {
        void *c = get_component_in_children(go, type);
        if (!c)
            return;
        void *args[1] = {c};
        call("Object.DestroyImmediate", M("UnityEngine", "Object", RVA_OBJECT_DESTROY_IMMEDIATE), NULL, args);
        if (g_err[0])
            return;
    }
}

static int alive(void *unity_object)
{
    if (!unity_object)
        return 0;
    void *args[1] = {unity_object};
    Il2CppObject *r = call("Object.op_Implicit", N("UnityEngine", "Object", "op_Implicit", 1), NULL, args);
    return r && *(uint8_t *)il2cpp.object_unbox(r);
}

// ---- The screen ------------------------------------------------------------------------------------------------

static void *g_flow, *g_view, *g_container;
static uint32_t g_flow_handle, g_view_handle;

static void row_label(const Row *r)
{
    char label[96];
    snprintf(label, sizeof(label), "%s: %s", r->name, *r->value ? "On" : "Off");
    set_text(r->button_text, label);
}

static void on_toggle(void *context, const MethodInfo *method)
{
    (void)method;
    Row *r = (Row *)context;
    *r->value = !*r->value;
    LOG("settings ui: %s %s", r->name, *r->value ? "on" : "off");
    if (r->value == &g_settings.chroma_events_disabled) // as PC's Config.ChromaEventsDisabled setter
        custommaps_link_set_capability(!g_settings.chroma_events_disabled);
    settings_save();
    row_label(r);
}

static int inject(void *go)
{
    void *args[1] = {go};
    call("DiContainer.InjectGameObject", M("Zenject", "DiContainer", RVA_DI_INJECT_GAME_OBJECT), g_container, args);
    return !g_err[0];
}

// A text in the song list's row style (a copy of its song-name text).
static void *make_text(void *parent_t, void *template_text, const char *text, float size, float x0, float y0,
                       float x1, float y1)
{
    void *go = instantiate(game_object(template_text), parent_t);
    if (!go)
        return NULL;
    set_name(go, "ChromaSettingHelp");
    place(go, x0, y0, x1, y1);
    void *t = get_component(go, type_of("TMPro", "TMP_Text"));
    if (t) {
        set_bool_prop(t, "TMPro", "TMP_Text", "set_enableAutoSizing", 0);
        set_float(t, "TMPro", "TMP_Text", "set_fontSize", size);
        set_int(t, "TMPro", "TMP_Text", "set_alignment", TMP_ALIGN_CENTER);
        set_bool_prop(t, "TMPro", "TMP_Text", "set_enableWordWrapping", 1);
        set_int(t, "TMPro", "TMP_Text", "set_overflowMode", 0); // Overflow: never cut
        set_text(t, text);
    }
    set_active(go, 1);
    return t;
}

static int build(void *main_flow)
{
    void *options = AT(main_flow, MAINFLOW_OPTIONS_VC, void *);
    void *level_table = find_first("", "LevelCollectionTableView");
    void *level_vc = find_first("", "LevelCollectionViewController");
    void *practice = find_button("PracticeButton");
    g_container = level_vc ? AT(level_vc, LCVC_CONTAINER, void *) : NULL;
    void *prefab = level_table ? AT(level_table, LCTV_CELL_PREFAB, void *) : NULL;
    void *text_template = prefab ? AT(prefab, CELL_NAME, void *) : NULL;
    if (!options || !g_container || !practice || !text_template) {
        LOG("settings ui: templates missing: options %p, container %p, Practice button %p, text %p", options,
            g_container, practice, text_template);
        return 0;
    }

    // The view: a copy of the Options view without its tiles.
    void *args[1] = {game_object(options)};
    void *view_go = call("Object.Instantiate", M("UnityEngine", "Object", RVA_OBJECT_INSTANTIATE), NULL, args);
    if (!view_go)
        return 0;
    set_name(view_go, "ChromaSettingsView");
    set_active(view_go, 0); // children copied in below must not run OnEnable before they're injected
    g_view = get_component(view_go, type_of("HMUI", "ViewController"));
    if (!g_view)
        return 0;
    g_view_handle = il2cpp.gchandle_new(g_view, false);
    void *fargs[1] = {il2cpp.string_new("Wrapper")};
    void *wrapper = call("Transform.Find", M("UnityEngine", "Transform", RVA_TRANSFORM_FIND), transform_of(view_go), fargs);
    if (wrapper)
        set_active(game_object(wrapper), 0);
    void *view_t = transform_of(view_go);

    Il2CppClass *action_k = bridge_find_class(NULL, "UnityEngine.Events", "UnityAction");
    for (int i = 0; i < N_ROWS; i++) {
        Row *r = &g_rows[i];
        float top = 0.92f - i * 0.28f; // a button, and its help text below
        void *bgo = instantiate(game_object(practice), view_t);
        if (!bgo)
            return 0;
        set_name(bgo, "ChromaSettingButton");
        destroy_in_children(bgo, type_of("BGLib.Polyglot", "LocalizedTextMeshProUGUI"));
        destroy_in_children(bgo, type_of("", "LocalizedHoverHint"));
        destroy_in_children(bgo, type_of("HMUI", "HoverHint"));
        place(bgo, 0.22f, top - 0.11f, 0.78f, top);
        void *button = get_component(bgo, type_of("UnityEngine.UI", "Button"));
        r->button_text = get_component_in_children(bgo, type_of("TMPro", "TMP_Text"));
        void *event = button ? call("Button.onClick", N("UnityEngine.UI", "Button", "get_onClick", 0), button, NULL) : NULL;
        Il2CppObject *action = action_k ? bridge_new_delegate(action_k, (void *)on_toggle, r) : NULL;
        if (!event || !action)
            return 0;
        void *largs[1] = {action};
        call("UnityEvent.AddListener", N("UnityEngine.Events", "UnityEvent", "AddListener", 1), event, largs);
        set_active(bgo, 1);
        make_text(view_t, text_template, r->help, 3.2f, 0.06f, top - 0.24f, 0.94f, top - 0.12f);
    }
    if (!inject(view_go))
        return 0;

    // The flow coordinator.
    Il2CppClass *go_k = bridge_find_class(NULL, "UnityEngine", "GameObject");
    void *flow_go = go_k ? il2cpp.object_new(go_k) : NULL;
    if (!flow_go)
        return 0;
    void *ctor_args[1] = {il2cpp.string_new("ChromaSettingsFlowCoordinator")};
    call("GameObject..ctor", M("UnityEngine", "GameObject", RVA_GO_CTOR_NAME), flow_go, ctor_args);
    void *aargs[1] = {type_of("", "TestFlowCoordinator")};
    g_flow = call("GameObject.AddComponent", M("UnityEngine", "GameObject", RVA_GO_ADD_COMPONENT), flow_go, aargs);
    if (!g_flow)
        return 0;
    g_flow_handle = il2cpp.gchandle_new(g_flow, false);
    if (!inject(flow_go))
        return 0;
    set_ref(g_flow, TESTFLOW_MAIN_VC, g_view);
    uint8_t yes = 1;
    void *bargs[1] = {&yes};
    call("FlowCoordinator.showBackButton", M("HMUI", "FlowCoordinator", RVA_FLOW_SET_SHOW_BACK), g_flow, bargs);
    LOG("settings ui: screen built (flow %p, view %p)", g_flow, g_view);
    return 1;
}

static void forget(void)
{
    if (g_flow_handle)
        il2cpp.gchandle_free(g_flow_handle);
    if (g_view_handle)
        il2cpp.gchandle_free(g_view_handle);
    g_flow = g_view = NULL;
    g_flow_handle = g_view_handle = 0;
    for (int i = 0; i < N_ROWS; i++)
        g_rows[i].button_text = NULL;
}

// Mod-menu button.
static void open_screen(void *context)
{
    (void)context;
    void *main_flow = custommaps_link_menu_flow_coordinator();
    LOG("settings ui: open (main flow %p, ours %p)", main_flow, g_flow);
    if (!main_flow)
        return;
    if (g_flow && (!alive(g_flow) || !alive(g_view))) {
        LOG("settings ui: the menu was rebuilt: building the screen again");
        forget(); // the menu scene was reloaded
    }
    if (!g_flow && !build(main_flow)) {
        LOG("settings ui: can't build the screen");
        forget();
        return;
    }
    for (int i = 0; i < N_ROWS; i++)
        row_label(&g_rows[i]);
    void *targs[1] = {il2cpp.string_new("Chroma")};
    call("FlowCoordinator.SetTitle", M("HMUI", "FlowCoordinator", RVA_FLOW_SET_TITLE), g_flow, targs);
    int32_t direction = 0; // Horizontal
    uint8_t no = 0;
    void *args[5] = {g_flow, NULL, &direction, &no, &no};
    call("FlowCoordinator.PresentFlowCoordinator", M("HMUI", "FlowCoordinator", RVA_FLOW_PRESENT), main_flow, args);
    LOG("settings ui: opened");
}

typedef void (*back_fn)(void *self, const MethodInfo *mi);
static back_fn orig_back;

static void hook_back(void *self, const MethodInfo *mi)
{
    if (!self || self != g_flow) {
        orig_back(self, mi);
        return;
    }
    void *main_flow = custommaps_link_menu_flow_coordinator();
    if (!main_flow)
        return;
    int32_t direction = 0;
    uint8_t no = 0;
    void *args[4] = {g_flow, &direction, NULL, &no};
    call("FlowCoordinator.DismissFlowCoordinator", M("HMUI", "FlowCoordinator", RVA_FLOW_DISMISS), main_flow, args);
    LOG("settings ui: closed");
}

int settings_ui_install_hooks(void)
{
    if (!hook_install("FlowCoordinator::HandleScreenSystemBackButtonWasPressed", il2cpp_module.base + RVA_FLOW_BACK_HANDLER,
                      (void *)hook_back, (void **)&orig_back)) {
        LOG("settings ui: back button not hooked: no settings screen");
        return 1;
    }
    return 0;
}

void settings_ui_start(void)
{
    if (!orig_back)
        return;
    custommaps_link_add_menu_button("Chroma", open_screen, NULL);
}
