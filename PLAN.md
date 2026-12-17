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
| Recon | ✅ Step 1: `docs/recon/` |
| Plugin code | ✅ Step 2: skeleton, lookups, "Chroma" capability. Next: step 3 (read Chroma data) |

## Environment

The same as CustomMaps; see `../CustomMaps/PLAN.md`, "Environment": PS4 at 172.23.54.11 (firmware 9.00, GoldHEN
v2.4b18.10, `ps4` MCP), the game dump and IL2CPP dump, the PC 1.40.6 decompile, `tools/disasm.js` (run it from
`../CustomMaps`), the `ps4-goldhen-build` image and FPFC's command socket for tests without the headset.

- **Build:** `Makefile` and `docker/build.sh` copied from `../CustomMaps`. Output `bin/chroma.prx`.
- **Test loop:** `docker/build.sh` → `ftp_upload bin/chroma.prx` to `/data/GoldHEN/plugins/chroma.prx` (`plugins.ini`
  `[CUSA12878]`: `fpfc.prx`, `custommaps.prx`, `chroma.prx`) → `app_launch CUSA12878` → `ftp_read_text
  /data/beatsaber/chroma.log` (truncated each start). Colors are checked with console screenshots during a level started
  through FPFC, plus log lines with counts. Quit the level once checked.
- **Picking a level** (Siggi: search, don't scroll): Solo → All Songs (category cell), click the `SearchInputField`,
  then `node tools/fpfc-search.js <FPFC command tool> 172.23.54.11 "<query>" "<cell text>"` types the query on the
  game's keyboard (FPFC `key` presses don't reach it), presses OK and selects the result. Then click `ActionButton`
  (Play). FPFC can't cut notes, so levels fail after a few seconds unless No Fail is on; a failed level ends on the
  results screen (Continue). The PS4 lock hook triggers on the command tool's name in a shell command line.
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

1. ✅ **Recon.** Done 2026-12-17. Heck cloned at `7a0a9cf` to `../Analysis/Heck` (MIT, LightIDTables included);
   CustomJSONData 2.6.8 decompiled to `../Analysis/PC-1.40.8-mods/CustomJSONData/`. Three parallel subagents, static
   analysis only (no console); key claims re-checked by hand (activation code, v4, inlining by a separate caller scan
   of the PRX, wall merging in the disassembly). Write-ups in `docs/recon/`: `pc-chroma.md` (what PC Chroma does, with
   Heck file:line), `ps4-hooks.md` (every PC patch target on PS4: hookable, inlined, workaround), `data-path.md`
   (hook point, file path, matching, light ids). In short:
   - **Active** per difficulty, from Info.dat `_requirements` / `_suggestions`: required → always on (even with
     *Disable Chroma Events*); suggested (`Chroma` or `Chroma Lighting Events`) → on unless *Disable Chroma Events*.
     That setting also deregisters the capability, so required maps prompt again (`FeaturesModule.cs:72-80`,
     `Plugin.cs:57`).
   - **v4: PC Chroma colors nothing** (CustomJSONData only hooks the v2 and v3 loaders). Same here: v2 and v3 only, no
     v4 test map needed. Legacy RGB event scanning is compiled out in 2.9.20, so step 13.3 is dropped.
   - **Settings** (`Settings/Config.cs`), all default off: *Disable Chroma Events*, *Disable Note Coloring* (color
     notes and chain links only), *Force Zen Mode Walls*, *Disable Environment Enhancements*, *Use Custom Environment*
     (+ environment); config-file only: *ForceMapEnvironmentWhenChroma*, *ForceMapEnvironmentWhenV3*,
     *PrintEnvironmentEnhancementDebug*.
   - **PS4 hooks:** every PC patch target exists with the PC signature, but several are inlined: all of
     `ColorManager` (no callers; code reads the `ColorScheme` fields), `BombNoteController.Init`, `SpawnBombCutEffect`,
     ring `SetPosition` / `SetDestRotation`, saber glow `SetColors`, the light tween setup. Workarounds per row in
     `ps4-hooks.md` (swap the live `ColorScheme` colors around a caller, hook `NoteController.Init`, replace the ring
     spawners' handlers, own per-light tweens ticked per frame).
   - **Hook point:** `BeatmapDataTransformHelper.CreateTransformedBeatmapData` (argument: untransformed data, result:
     final) or `GameplayCoreInstaller.InstallBindings` (main thread, as Heck). `TransformBeatmapData` is inlined.
   - **File path:** setup data `beatmapLevelData` is CustomMaps' `FileSystemBeatmapLevelData`;
     `GetDifficultyBeatmap` → `_beatmapPath`; Info.dat is next to it.
   - **Matching:** join on the untransformed data and follow copies through post-hooks on the `GetCopy` methods (mirror,
     No Arrows and the other transforms then need no special cases). Objects: kind + beat + position/color fields,
     file order breaks ties. Events: per type, in file order within equal times, checked on value and float value.
     PS4 turns v2 type-10 events below version 2.5 into BPM changes (PC keeps them as lights).
   - **Light ids:** same classes and registration on PS4, and all 23 environments with tables exist. Order can't be
     checked statically: step 9 starts with a console dump of each group's lights to compare with the tables.
   - **Found on the way (CustomMaps):** PS4's `IsObstaclesMergingNeeded` is just `!screenDisplacementEffects`
     (0x960E30); PC adds `&& !custom_level_`. So with screen displacement off, custom maps get their walls merged,
     unlike PC. Reported to CustomMaps; fixed there in `6e2519a`.
2. ✅ **Skeleton plugin and capability.** Done 2026-12-17. Submodules moved: CustomMaps `6e2519a` (wall merging fix,
   `custommaps_unregister_capability`), bridge `d17e3dc`. `Makefile` and `docker/build.sh` from CustomMaps,
   `src/main.c` (title check, bridge, lookups), `src/log.c` (`/data/beatsaber/chroma.log`), `src/game.h` (the 44
   methods of the step 1 hook set, generated from the dump by `tools/gen-game-methods.js`),
   `src/custommaps_link.c` (finds CustomMaps through `custommaps_find`, retrying for 30 s; registers "Chroma"; can
   unregister it for step 8). No hooks yet. On the console:
   - All 44 lookups resolve by name at their dump addresses. The bridge chains its `il2cpp_init` hook onto the other
     plugins' as designed.
   - Chroma loaded **before** CustomMaps: found it at once, API version 2, capability registered. Flares (Chroma
     required on every difficulty) starts without the missing-mod prompt. Same with the usual order (FPFC,
     CustomMaps, Chroma).
   - Chroma **without** CustomMaps: "custommaps: not loaded (looked for 30000 ms): Chroma stays idle"; the game runs
     normally.
   - CustomMaps logs "gameplay: custom level: walls not merged (as on PC)" for Flares.
3. **Read Chroma data.** When a custom level starts, read its beatmap file in C (whole file, scanned like CustomMaps'
   off-grid check, no tree: files reach 31 MB) and store per object kind the color and the other Chroma keys in file
   order. Only for v2 and v3 beatmaps of difficulties where Chroma is active (step 1). Host test (`tests/host/`): the C reader over every Chroma map in the
   library against a Node reference (`tools/chroma-dump.js`); identical results. Log the counts and reading time.
4. **Match to the game's objects.** Hook where the final `BeatmapData` is ready (step 1), join it with the tables,
   and keep a pointer → entry map for the level. Log only: matched and unmatched counts per kind. Check on the console
   for the test set, v2 and v3, with and without mirror / no arrows.
5. **Notes, bombs, arcs and chains.** Apply colors where the game colors them (and their debris and cut effects, as on
   PC). Objects without a color keep the scheme's. Checked with screenshots: Respectless and the v2 color test map.
6. **Walls.** Wall colors (`StretchableObstacle` and the frame/glow, as on PC).
7. **Light event colors.** An event's `color` replaces the scheme color for its light group, including fades, flashes
   and off, until the next event, as on PC. Events without one fall back to the scheme (and boost colors).
8. **Settings** (Siggi, 2026-12-17: every setting PC Chroma 2.9.20 has, as found in step 1). Stored in
   `/data/beatsaber/chroma/settings.ini` (missing file or key = PC's default), shown and toggled from a **Chroma**
   button in CustomMaps' mod menu (`custommaps_add_menu_button`, a screen presented on
   `custommaps_menu_flow_coordinator()`). Found in step 1: *Disable Chroma Events*, *Disable Note Coloring*,
   *Force Zen Mode Walls*. As on PC, *Disable Chroma Events* also removes the "Chroma" capability (required maps prompt
   again): CustomMaps needs an export for that (`custommaps_unregister_capability`, added in `../CustomMaps`). Settings
   that only affect environment changes (*Disable Environment Enhancements*, *Use Custom Environment*, the config-only
   *ForceMapEnvironment…* and *PrintEnvironmentEnhancementDebug*) are added with environment changes (step 13.2);
   until then they aren't shown. A change applies from the next level started. Check: each switch on the console, and that the file survives a restart.
9. **Single lights (`lightID`).** Events that name light ids change only those lights, using the light id tables
   (step 1). First a log-only dump per environment (each light group: count, object paths, positions) to compare
   with Chroma's tables; then check two environments with screenshots.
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
    3. ~~**Legacy Chroma 1 events**~~ Dropped in step 1: PC Chroma 2.9.20 no longer applies them.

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
   Glue Gun (16f8b, v2 rings and gradients). None of the 368 has a v4 beatmap, and PC Chroma doesn't color v4
   (step 1), so no v4 map is needed.

4. **Settings:** every setting PC Chroma has, with its defaults (step 8).
5. **CustomMaps problems and requests** go to the agent working on CustomMaps (session `PS4-CustomMaps`). Sent
   2026-12-17: wall merging for custom levels (PS4 merges custom maps' walls with screen displacement off, PC never
   does; needed before step 6) and `custommaps_unregister_capability` (needed for step 8).

## Open questions for Siggi

None right now.
