#pragma once
// Light groups and light IDs (PLAN.md step 9), as PC Chroma's LightWithIdRegisterer and LightIDTableManager.
//
// - On Chroma levels (not in the menu), a light keeps its place in LightWithIdManager._lights[lightsID] for the whole
//   level: unregistering only marks it unregistered, and registering it again doesn't append it a second time. So a
//   light's index is its first registration's, as on PC, and Chroma's tables (src/lightid_tables.c) apply.
// - The environment is the light manager's scene (its name is the environment's serialized name).

#include <stdint.h>

#include "unity.h"

int lightids_install_hooks(void);

// The lights of a group (List<ILightWithId>), in registration order. Returns the count; *items stays valid until the
// list grows.
int lightids_group(void *manager, int lights_id, void ***items);

// Chroma's table for the manager's environment: the index of a map's lightID in the group (the id itself when the
// table has no entry, as on PC), and the reverse (the first key with that index, else 0, as PC's tween Id).
int lightids_index(void *manager, int lights_id, int id);
int lightids_reverse(void *manager, int lights_id, int index);

// ILightWithId: a MonoBehaviour (LightWithIdMonoBehaviour; else LightWithIds.LightWithId), isRegistered, and
// ColorWasSet (the light's own override).
int lightids_is_mono_behaviour(void *light);
int lightids_is_registered(void *light);
void lightids_color_was_set(void *light, Color c);

// Logs (once per environment and game session) each light group's count against Chroma's table and, if the folder
// /data/beatsaber/chroma/lights/ exists, writes the groups to <environment>.tsv there. Main thread, lights up.
void lightids_check(void *manager);
