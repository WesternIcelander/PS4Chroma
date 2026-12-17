#pragma once
// The Chroma settings screen (PLAN.md step 8): a "Chroma" button in CustomMaps' mod menu opens a screen with one
// switch per setting, as PC Chroma's settings in BSML's mod settings.

// Hooks the flow coordinator's back button (main thread, at runtime start). Returns the number of failures.
int settings_ui_install_hooks(void);

// Adds the mod-menu button. Call once CustomMaps is linked (any thread).
void settings_ui_start(void);
