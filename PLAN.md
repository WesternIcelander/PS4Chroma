# PLAN: Chroma for Beat Saber on PS4

## Goal

A GoldHEN plugin (`chroma.prx`) that does what Chroma does on PC for colors: custom maps set colors per note, bomb,
arc, chain, wall and light event (v2 `_customData._color`, v3/v4 `customData.color`), aim light events at single lights
(`lightID`), and change rings and lasers (`_rotation`, `_lockPosition`, …). The maps come from CustomMaps
(`../CustomMaps`). Environment changes (moving, duplicating, hiding objects) come later if at all (Siggi, 2026-12-17).

## Status (2026-12-17)

| Area | State |
|---|---|
| Repository | ✅ Submodules for the bridge and CustomMaps, `.gitignore`, `CLAUDE.md` |
| Plan | ✅ Agreed with Siggi, 2026-12-17 |
| Plugin code | Not started. Next: step 1 (recon) |

## Environment

The same as CustomMaps; see `../CustomMaps/PLAN.md`, "Environment": PS4 at 172.23.54.11 (firmware 9.00, GoldHEN
v2.4b18.10, `ps4` MCP), the game dump and IL2CPP dump, the PC 1.40.6 decompile, `tools/disasm.js` (run it from
`../CustomMaps`), the `ps4-goldhen-build` image and FPFC's command socket for tests without the headset.

- **Build:** `Makefile` and `docker/build.sh` copied from `../CustomMaps`. Output `bin/chroma.prx`.
- **Test loop:** `docker/build.sh` → `ftp_upload bin/chroma.prx` to `/data/GoldHEN/plugins/chroma.prx` (`plugins.ini`
  `[CUSA12878]`: `fpfc.prx`, `custommaps.prx`, `chroma.prx`) → `app_launch CUSA12878` → `ftp_read_text
  /data/beatsaber/chroma.log` (truncated each start). Colors are checked with console screenshots during a level started
  through FPFC, plus log lines with counts. Quit the level once checked.
- **PC Chroma reference:** Chroma 2.9.20 / Heck 1.7.14 / CustomJSONData 2.6.8 in `BSInstances/1.40.8/Plugins`
  (Heck commit `7a0a9cf`). The source is Aeroluna/Heck at that commit, cloned to `../Analysis/Heck` in step 1.
  The DLLs can be decompiled with ilspycmd if the source and the build differ.

## What the library uses

368 of the 1,387 maps in Siggi's library name Chroma in their Info.dat, mostly as a suggestion. CustomMaps step 12
counted 28 maps that require it. Feature counts over their beatmap files (maps that use the feature; scratch survey,
the key text appearing anywhere in a beatmap file):

| Feature | Keys | Maps |
|---|---|---|
| Object and event colors | `_color`, `color` | ~320 |
| Single lights | `_lightID`, `lightID` | ~240 |
| Ring rotation and zoom | `_rotation`, `_step`, `_prop`, `_speed`, `_direction`, `_counterSpin`, `_nameFilter`, `_reset` | ~105 |
| Gradients (Chroma 2, deprecated but used) | `_lightGradient` | 98 |
| Laser speed | `_lockPosition`, `_speed`, `_direction` | ~80 |
| Transition easing | `_easing`, `easing`, `lerpType` | ~105 |
| Environment changes (not in this plan) | `_environment`, `environment`, `geometry`, `materials` | ~185 |
| Track animation (Heck; colors through tracks) | `AnimateTrack`, `AssignPathAnimation`, `_track`, `track` | ~65 |

## Approach

```
GoldHEN plugin (chroma.prx, OpenOrbis C)
 ├─ bridge (submodule): il2cpp_init hook, name lookup, detour
 ├─ custommaps:  register "Chroma" (custommaps_register_capability via custommaps_find); nothing else if not loaded
 ├─ level start: find the beatmap file of the level that starts (the FileSystemBeatmapLevelData CustomMaps
 │               gave the game, or a new CustomMaps export), and whether Chroma is active for it
 ├─ reader:      read the beatmap file in C and keep only Chroma's data, in compact tables per object kind
 │               (the game's own parsers drop customData: the PS4 dump has no CustomJSONData)
 ├─ match:       join those tables with the game's BeatmapData objects (same file, same order), keyed by pointer
 ├─ colorizers:  hooks where the game colors notes, bombs, arcs, chains, walls, debris and lights
 └─ log:         /data/beatsaber/chroma.log (truncated per start): per level, active or not, counts, unmatched objects
```

Rules carried over from CustomMaps: resolve by name, dump addresses only as cross-checks tagged `2.04`; hook
signatures with the trailing `MethodInfo*`; GC handles for managed objects C keeps; swap inlined engine calls as
icalls; don't build Tasks in C.

## Steps

1. **Recon.** Clone Heck at `7a0a9cf` to `../Analysis/Heck`. Write `docs/recon.md`:
   - **PC Chroma:** when it is active (required, suggested, settings), what each customData key does, and which game
     methods it patches for notes, bombs, arcs, chains, walls, debris, light switch, ring and laser effects. Also its
     `LightIDTables` (light id → light per environment): how they're built and under what license.
   - **PS4:** the same methods in the dump and `disasm.js`. Which exist, which are inlined, whether light ids and
     environments match PC 1.40 (so the tables hold).
   - **Data path:** where to catch the final `BeatmapData` the level plays (after the game's transforms: mirror, no
     arrows, modifiers), and how to find the beatmap file and its Info.dat entry from there. If the game objects
     don't lead to the path, design the CustomMaps export that does (`custommaps.h`).
   - **Matching:** confirm that the game's converters keep file order per kind (notes, bombs, walls, arcs, chains,
     basic events) for v2, v3 and v4, or find the key that matches instead (time, line, layer, type).
   - Test maps (see Decisions): whether Chroma 2.9.20 reads v4 beatmaps; if so, download a v4 Chroma map from
     BeatSaver into the library.
   - The settings PC Chroma has, their defaults and what each does (step 8).
2. **Skeleton plugin and capability.** Move the CustomMaps submodule to its current commit (mod menu, API version 2).
   Build files, `src/main.c` (title check, bridge, lookups for the hook set from
   step 1, logged), `src/log.c`. Register "Chroma" with CustomMaps once the game runs (retry until found; CustomMaps
   may load after Chroma). Check on the console: Flares (requires Chroma) starts without the missing-mod prompt; the game
   runs with `chroma.prx` alone, and with Chroma before CustomMaps in `plugins.ini`.
3. **Read Chroma data.** When a custom level starts, read its beatmap file in C (whole file, scanned like CustomMaps'
   off-grid check, no tree: files reach 31 MB) and store per object kind the color and the other Chroma keys in file
   order. Only for levels where Chroma is active. Host test (`tests/host/`): the C reader over every Chroma map in the
   library against a Node reference (`tools/chroma-dump.js`); identical results. Log the counts and reading time.
4. **Match to the game's objects.** Hook where the final `BeatmapData` is ready (step 1), join it with the tables,
   and keep a pointer → entry map for the level. Log only: matched and unmatched counts per kind. Check on the console
   for the test set, v2, v3 and v4, with and without mirror / no arrows.
5. **Notes, bombs, arcs and chains.** Apply colors where the game colors them (and their debris and cut effects, as on
   PC). Objects without a color keep the scheme's. Checked with screenshots: Respectless and the v2 color test map.
6. **Walls.** Wall colors (`StretchableObstacle` and the frame/glow, as on PC).
7. **Light event colors.** An event's `color` replaces the scheme color for its light group, including fades, flashes
   and off, until the next event, as on PC. Events without one fall back to the scheme (and boost colors).
8. **Settings** (Siggi, 2026-12-17: every setting PC Chroma 2.9.20 has, as found in step 1). Stored in
   `/data/beatsaber/chroma/settings.ini` (missing file or key = PC's default), shown and toggled from a **Chroma**
   button in CustomMaps' mod menu (`custommaps_add_menu_button`, a screen presented on
   `custommaps_menu_flow_coordinator()`). Expected: disable Chroma events, disable note coloring, force Zen Mode
   walls. Settings that only affect environment changes (disable environment enhancements, custom environment) are
   added with environment changes (step 13.2); until then they aren't shown. A change applies from the next level
   started. Check: each switch on the console, and that the file survives a restart.
9. **Single lights (`lightID`).** Events that name light ids change only those lights, using the light id tables
   (step 1). Check on two environments with screenshots.
10. **Gradients and easing.** `_lightGradient` (duration, start and end colors, easing) and v3 transition
    `easing` / `lerpType`.
11. **Rings and lasers.** Ring rotation and zoom keys (`_rotation`, `_step`, `_prop`, `_speed`, `_direction`,
    `_counterSpin`, `_nameFilter`, `_reset`) and laser keys (`_lockPosition`, `_speed` / `_preciseSpeed`,
    `_direction`).
12. **Robustness.** Start every Chroma map in the library once (scripted through FPFC; log only, quit each level once
    its log lines are in): no crash, no unmatched objects, reading time and memory logged. Frame rate on the densest
    maps (the PS4 has little headroom), measured over a stretch of the level, then quit. Maps without Chroma,
    built-in levels and levels started after a CustomMaps reload behave as before.
13. **Later / if at all.** Each needs Siggi's go-ahead:
    1. **Track animation colors** (Heck tracks: `AnimateTrack` / `AssignPathAnimation` with `_color`), about 65 maps,
       many of them Noodle Extensions maps the PS4 can't play anyway (off-grid check).
    2. **Environment changes** (`_environment` / `environment`, `geometry`, `materials`), about 185 maps, with the
       environment settings from step 8.
    3. **Legacy Chroma 1 events** (v2 values ≥ 2,000,000,000 as RGB), if the library has any.

## Risks

1. **customData is dropped by the game.** Mitigated by reading the file ourselves (step 3). The risk moves to matching
   (step 4): if the game sorts, merges or copies objects (modifiers, mirror, v2→v3 conversion of events), file order
   isn't enough and a key match is needed.
2. **Inlined color code.** PC Chroma patches small methods (e.g. `SetColor` calls) that the PS4 build may have
   inlined, so hooks move up to the callers, or icalls (`MaterialPropertyBlock.SetColor`) are swapped.
3. **Light ids.** If PS4 environments register their lights in a different order from PC 1.40, `lightID` hits
   the wrong lights. Checked in step 1; fallback: build the PS4 tables from the running game.
4. **Frame time.** Per-object lookups and light updates on the main thread. Keep lookups O(1) and allocate nothing
   per frame.
5. **Memory.** The plugin heap is small; tables are built per level and freed when it ends.

## Decisions

From `CLAUDE.md` (Siggi, 2026-12-17): colors first, environment changes later if at all; register the "Chroma"
capability; SongCore color schemes stay in CustomMaps; no dependency on FPFCMode; load without CustomMaps and do
nothing harmful then; talk to CustomMaps only through `custommaps.h`; custom scores never go to PSN (Chroma doesn't
touch scores). Chroma may depend on CustomMaps (its mod menu, capabilities, reload), but loads and stays idle
without it.

Siggi, 2026-12-17, on the draft:

1. **Behave as PC Chroma.** When it is active (required, suggested; about 340 of the 368 maps only suggest it) and
   what each key does follow Chroma 2.9.20, as found in step 1. Where the PS4 can't do the same, the plan says so.
2. **Beatmap reader:** Chroma's own, here. CustomMaps' JSON export (API v1) builds a tree, which doesn't fit beatmap
   files (up to 31 MB). Generic pieces move to `../Shared` only if both plugins end up with the same code.
3. **Test maps:** from the local library where they're there, else downloaded from BeatSaver. All of these are local:
   Respectless (3af78, v3 `color`), Flares (37c24, `color`, `lightID`, requires Chroma), Bad Apple!! (11c79, v2
   `_color` only), Beat Saber OST Megamix (176df, v2 `_lightID`, `_lightGradient`, `_lockPosition`, `_rotation`),
   Glue Gun (16f8b, v2 rings and gradients). None of the 368 has a v4 beatmap: if Chroma 2.9.20 reads v4, step 1
   downloads a v4 Chroma map from BeatSaver.

4. **Settings:** every setting PC Chroma has, with its defaults (step 8).

## Open questions for Siggi

None right now.
