#pragma once
// Chroma's settings (PLAN.md step 8): those of PC Chroma 2.9.20 (Settings/Config.cs) that apply without environment
// changes. Stored in /data/beatsaber/chroma/settings.ini; a missing file or key means PC's default (all off).

typedef struct ChSettings {
    int chroma_events_disabled;  // Disable Chroma Events: maps that only suggest Chroma play without it, and the
                                 // "Chroma" capability is taken back (maps that require it prompt again)
    int note_coloring_disabled;  // Disable Note Coloring: notes and chain links keep the scheme's colors
    int force_zen_walls_enabled; // Force Zen Mode Walls: Zen Mode keeps the walls (they can't hurt)
} ChSettings;

// The settings as last loaded or changed (main thread for changes; reads from any thread).
extern ChSettings g_settings;

// Reads the file. Call once at start, before the capability is registered.
void settings_load(void);

// Writes g_settings to the file. Returns 0 on success.
int settings_save(void);

// The settings the current level started with (a change applies from the next level).
const ChSettings *settings_level(void);

// Takes the settings for a level that starts now (main thread, as the level's beatmap data is made).
void settings_level_start(void);
