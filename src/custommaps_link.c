#include "custommaps_link.h"

#include <orbis/libkernel.h>


#include "log.h"
#include "settings.h"

// The capability's name, as on PC (Chroma's ChromaController.CAPABILITY, SongCore Collections.RegisterCapability).
#define CAPABILITY "Chroma"

static custommaps_register_capability_fn g_register;
static custommaps_unregister_capability_fn g_unregister;
static CmJsonApi g_json;
static custommaps_add_menu_button_fn g_add_menu_button;
static custommaps_menu_flow_coordinator_fn g_menu_flow;
static volatile int g_linked;

int custommaps_linked(void) { return g_linked; }

const CmJsonApi *custommaps_link_json(void) { return g_linked ? &g_json : NULL; }

int custommaps_link_set_capability(int registered)
{
    if (!g_linked)
        return -1;
    int rc = registered ? g_register(CAPABILITY) : g_unregister(CAPABILITY);
    LOG("custommaps: capability \"%s\" %s: %d", CAPABILITY, registered ? "registered" : "unregistered", rc);
    return rc;
}

int custommaps_link_add_menu_button(const char *label, custommaps_menu_fn fn, void *context)
{
    if (!g_linked || !g_add_menu_button || !g_menu_flow) {
        LOG("custommaps: no mod menu (add_menu_button %p, menu_flow_coordinator %p)", (void *)g_add_menu_button,
            (void *)g_menu_flow);
        return -1;
    }
    return g_add_menu_button(label, fn, context);
}

void *custommaps_link_menu_flow_coordinator(void) { return g_linked && g_menu_flow ? g_menu_flow() : NULL; }

int custommaps_link_start(unsigned timeout_ms)
{
    uint64_t start = sceKernelGetProcessTime();
    custommaps_api_version_fn api_version = NULL;
    for (;;) {
        api_version = (custommaps_api_version_fn)custommaps_find("custommaps_api_version");
        if (api_version)
            break;
        if ((sceKernelGetProcessTime() - start) / 1000 >= timeout_ms) {
            LOG("custommaps: not loaded (looked for %u ms): Chroma stays idle", timeout_ms);
            return 0;
        }
        sceKernelUsleep(500 * 1000);
    }

    int version = api_version();
    g_register = (custommaps_register_capability_fn)custommaps_find("custommaps_register_capability");
    g_unregister = (custommaps_unregister_capability_fn)custommaps_find("custommaps_unregister_capability");
    g_add_menu_button = (custommaps_add_menu_button_fn)custommaps_find("custommaps_add_menu_button");
    g_menu_flow = (custommaps_menu_flow_coordinator_fn)custommaps_find("custommaps_menu_flow_coordinator");
    g_json.parse = (custommaps_json_parse_fn)custommaps_find("custommaps_json_parse");
    g_json.free = (custommaps_json_free_fn)custommaps_find("custommaps_json_free");
    g_json.root = (custommaps_json_root_fn)custommaps_find("custommaps_json_root");
    g_json.get = (custommaps_json_get_fn)custommaps_find("custommaps_json_get");
    if (!g_json.parse || !g_json.free || !g_json.root || !g_json.get) {
        LOG("custommaps: JSON exports missing: Chroma stays idle");
        return 0;
    }
    LOG("custommaps: found after %lu ms, API version %d (built against %d)",
        (unsigned long)((sceKernelGetProcessTime() - start) / 1000), version, CUSTOMMAPS_API_VERSION);
    if (!g_register || !g_unregister) {
        LOG("custommaps: capability exports missing (register %p, unregister %p): Chroma stays idle",
            (void *)g_register, (void *)g_unregister);
        return 0;
    }
    g_linked = 1;
    if (g_settings.chroma_events_disabled) { // as PC's Plugin.OnEnable
        LOG("custommaps: Disable Chroma Events is on: the \"%s\" capability isn't registered", CAPABILITY);
        return 1;
    }
    return custommaps_link_set_capability(1) == 0;
}
