#include "custommaps_link.h"

#include <orbis/libkernel.h>

#include "../external/CustomMaps/src/custommaps.h"
#include "log.h"

// The capability's name, as on PC (Chroma's ChromaController.CAPABILITY, SongCore Collections.RegisterCapability).
#define CAPABILITY "Chroma"

static custommaps_register_capability_fn g_register;
static custommaps_unregister_capability_fn g_unregister;
static volatile int g_linked;

int custommaps_linked(void) { return g_linked; }

int custommaps_link_set_capability(int registered)
{
    if (!g_linked)
        return -1;
    int rc = registered ? g_register(CAPABILITY) : g_unregister(CAPABILITY);
    LOG("custommaps: capability \"%s\" %s: %d", CAPABILITY, registered ? "registered" : "unregistered", rc);
    return rc;
}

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
    LOG("custommaps: found after %lu ms, API version %d (built against %d)",
        (unsigned long)((sceKernelGetProcessTime() - start) / 1000), version, CUSTOMMAPS_API_VERSION);
    if (!g_register || !g_unregister) {
        LOG("custommaps: capability exports missing (register %p, unregister %p): Chroma stays idle",
            (void *)g_register, (void *)g_unregister);
        return 0;
    }
    g_linked = 1;
    return custommaps_link_set_capability(1) == 0;
}
