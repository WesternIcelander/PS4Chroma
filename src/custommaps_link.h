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
