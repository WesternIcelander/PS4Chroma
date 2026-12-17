#pragma once
// The link to CustomMaps (custommaps.prx), through its exports only (external/CustomMaps/src/custommaps.h).
// Chroma works without CustomMaps: then nothing is linked, and Chroma logs that and stays idle.

// Looks for CustomMaps, retrying for up to timeout_ms (plugins.ini may load Chroma first), and registers the
// "Chroma" capability. Returns 1 if CustomMaps was found and the capability registered. Call from a plugin thread.
int custommaps_link_start(unsigned timeout_ms);

// 1 once custommaps_link_start found CustomMaps.
int custommaps_linked(void);

// Adds or removes the "Chroma" capability (as PC's Disable Chroma Events does). Returns 0 on success.
int custommaps_link_set_capability(int registered);

// CustomMaps' JSON tree (API version 1), for small files such as Info.dat. NULL if CustomMaps isn't linked.
#include "../external/CustomMaps/src/custommaps.h"
typedef struct CmJsonApi {
    custommaps_json_parse_fn parse;
    custommaps_json_free_fn free;
    custommaps_json_root_fn root;
    custommaps_json_get_fn get;
} CmJsonApi;
const CmJsonApi *custommaps_link_json(void);

// CustomMaps' mod menu (custommaps.h): a button that calls fn on the main thread, and the main menu's flow
// coordinator to present a screen from it. -1 / NULL if CustomMaps isn't linked or has no mod menu.
int custommaps_link_add_menu_button(const char *label, custommaps_menu_fn fn, void *context);
void *custommaps_link_menu_flow_coordinator(void);
