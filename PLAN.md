# PLAN: Chroma for Beat Saber on PS4

## Goal

A GoldHEN plugin (`chroma.prx`) that does what Chroma does on PC for colors: custom maps set colors per note, bomb,
arc, chain, wall and light event (v2 `_customData._color`, v3/v4 `customData.color`), aim light events at single lights
(`lightID`), and change rings and lasers (`_rotation`, `_lockPosition`, …). The maps come from CustomMaps
(`../CustomMaps`). Environment changes (moving, duplicating, hiding objects) come later if at all (Siggi, 2026-12-17).

## Status (2026-12-18)

| Area | State |
|---|---|
| Repository | ✅ Submodules for the bridge and CustomMaps, `.gitignore`, `CLAUDE.md` |
| Plan | ✅ Agreed with Siggi, 2026-12-17 |
| Recon | ✅ Step 1: `docs/recon/` |
| Plugin code | ✅ Step 11: colors notes, bombs, arcs, chains, walls (with their reflections, cut effects, wall sparks and sabers on cut) and light events of custom levels, with PC Chroma's settings on a Chroma screen in the mod menu, single lights (`lightID`) through Chroma's light id tables, gradients, easings and HSV fades, rings, lasers and propID. Step 12: robust and cheap on the heaviest maps in the library. Next: step 13 only with Siggi's go-ahead |

## Environment

The same as CustomMaps; see `../CustomMaps/PLAN.md`, "Environment": PS4 at 172.23.54.11 (firmware 9.00, GoldHEN
v2.4b18.10, `ps4` MCP), the game dump and IL2CPP dump, the PC 1.40.6 decompile, `tools/disasm.js` (run it from
`../CustomMaps`), the `ps4-goldhen-build` image and FPFC's command socket for tests without the headset.

- **Build:** `Makefile` and `docker/build.sh` copied from `../CustomMaps`. Output `bin/chroma.prx`.
- **Test loop:** `docker/build.sh` → `ftp_upload bin/chroma.prx` to `/data/GoldHEN/plugins/chroma.prx` (`plugins.ini`
  `[CUSA12878]`: `fpfc.prx`, `custommaps.prx`, `chroma.prx`) → `app_launch CUSA12878` → `ftp_read_text
  /data/beatsaber/chroma.log` (truncated each start). Colors are checked with console screenshots during a level started
  through FPFC, plus log lines with counts. Quit the level once checked.
- **Picking a level** (Siggi: search, don't scroll): `node tools/fpfc-start-level.js <FPFC command tool>
  172.23.54.11 "<query>" "<cell text>" [--no-play]` goes Solo → All Songs, clears the search, types the query on the
  game's keyboard with `tools/fpfc-search.js` (FPFC `key` presses don't reach it), presses OK, selects the first
  result containing the cell text (`<text>#2`: the second; maps can share a label) and presses Play. With `--no-play` it stops on the level's details (to pick a
  difficulty: click its segment, then `ActionButton`). `tools/fpfc-leave-level.js` leaves a level (pause, then the
  pause menu's PC key M: FPFC can't click in gameplay; or Continue on the results screen). FPFC can't cut notes, so levels fail after a few seconds unless No Fail is on; a failed level ends on the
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
     v4 test map needed. *Correction (step 3):* legacy Chroma 1 RGB events (`_value` ≥ 2000000000) still color v2
     maps (`LegacyLightHelper`, built for every v2 beatmap; `pc-chroma.md` 3.3). Only the scan that turned Chroma
     on for maps naming neither capability is compiled out. So legacy colors are part of step 3, not 13.3.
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
3. ✅ **Read Chroma data.** Done 2026-12-17.
   - `src/chroma_read.c`: one pass over the beatmap text, no tree. Per kind (notes, bombs, walls, arcs, chains,
     basic events) in file order: beat, the fields step 4 matches on, and an index into the Chroma data (or none, or
     "dropped": a value of the wrong type drops the object's Chroma data, as CustomJSONData's exceptions do on PC).
     Follows CustomJSONData's value rules (integers vs decimals, `Convert` rules for numbers in strings, case-sensitive
     enums, null = absent), the v2/v3 key names, v2 derived fields (wall layer/height, dropped note types) and legacy
     RGB colors on v2 maps. v4 maps give empty tables (PC Chroma colors nothing there). A root array that appears twice
     adds to the same list, as CustomJSONData reads it (one map in the library repeats `bombNotes` and `obstacles`;
     corrected in step 4, where the game kept the first arrays too). Identical event data is stored once.
   - Host test `tests/host/run.sh`: the C reader against a Node reference (`tools/chroma-dump.js`) over the 1,387
     beatmap files of the library's Chroma maps (v2.0–v3.3; 1.8 M objects, 23.9 M events, 22.2 M records with Chroma
     data, 344 k legacy colors, 2,383 records dropped for bad values, e.g. `"_counterSpin": "false"`): identical.
     Slowest file 155 ms on the PC (42 MB). `KEEP_JS=1` reuses the Node output (5 min → 1 min).
   - `src/level.c`: pre-hook on `BeatmapDataLoader.LoadBeatmapDataAsync` (main thread, when gameplay loads its
     beatmap; earlier than step 1's `CreateTransformedBeatmapData`, so reading overlaps the game's own load). For
     `custom_level_` ids: `FileSystemBeatmapLevelData.GetDifficultyBeatmap(key)` → `_beatmapPath`; Info.dat next to
     it (through CustomMaps' JSON export) decides whether Chroma is active (as step 1; *Disable Chroma Events* comes in
     step 8); a thread then reads the file. A restart of the same difficulty keeps what was read.
   - Memory: the game's libc heap can't hold a 42 MB file or its 16 MB of tables, so the file is mapped
     (`sceKernelMmap`) and the tables live in anonymous mappings (`chroma_set_allocator`).
   - On the console: Respectless (v3.3, suggested): 1 ms, 232/324 notes and 143/387 events with data. Abyss Watchers
     Expert+ (v2.5, 41.7 MB): 1.0 s on the thread, 140,189/141,643 events with data (102,300 distinct). Last Surprise
     (v2.0): Expert+ (suggests "Chroma") 1,310/3,250 events; Expert (suggests only "Chroma Lighting Events") 2,135
     legacy colors. All counts equal the host test's. A map without Chroma in Info.dat logs "not active".
4. ✅ **Match to the game's objects.** Done 2026-12-17.
   - `src/match.c`: hook on `BeatmapDataTransformHelper.CreateTransformedBeatmapData` (chained with CustomMaps' own).
     Before the transforms it waits for step 3's reading thread (up to 15 s), then joins the records with the
     untransformed `BeatmapData` (`allBeatmapDataItems`) as `data-path.md` 2.4 describes: objects per kind by beat,
     then by key (line, layer, color, cut direction; walls: size; arcs and chains: head and tail); events per type, in
     windows of equal time, paired by value and float value. While the transforms run, post-hooks on the four
     `GetCopy` methods give each copy its original's record. The result: a pointer → record table for later steps
     (`match_find`), holding only records with Chroma data. Tables live in mapped memory (`src/pages.c`).
   - The game adds two events of its own (`DefaultEnvironmentEventsFactory`: time 0, types 0 and 4, value 1) to every
     v2 map that uses its file's events, and to v3 maps that don't. They're left out of the pairing.
   - On the console, every record matched, and every record with data reached the final data: Respectless (v3.3:
     324 notes, 3 bombs, 19 walls, 387 events), Laser Beam One Saber Expert (v3.1: data on 704 notes, 70 walls, 86 arcs,
     32 chains), Last Surprise Expert (v2.0: 2,135 legacy colors), Abyss Watchers Expert+ (v2.5: 141,643 events,
     joined in 170 ms during the loading screen), YoiYoi Kokon Hard (repeated root arrays). Left-handed (mirror), No
     Arrows (arcs and chains removed, notes keep their data) and Restart (cached data, joined again) work.
   - The environment effects filter's strobe events (new events without a record; PC gives them the record of the
     event that ends their streak): done in step 7.
5. ✅ **Notes, bombs, arcs and chains.** Done 2026-12-17. Apply colors where the game colors them (and their debris and
   cut effects, as on PC). Objects without a color keep the scheme's.
   - Ported from PC: NoteColorizer (ColorNoteVisuals `_noteColor` and its property blocks' `_Color`, alpha kept),
     BombColorizer (`_SimpleColor` and `_Color`; uncolored bombs get the bomb material's own color back),
     SliderColorizer (`_initColor`), chain links (they get their chain's record: the links are spawned in
     `BurstSliderSpawner.ProcessSliderData`), note effects (spawn and cut effects in the note's color, bomb cut effect
     at alpha 0.5), `spawnEffect` and `disableDebris`, and sabers on cut (SiraUtil's SaberModelController.SetColor:
     trail, glow property blocks, fake glows, saber light). `ColorManager.ColorForType` is inlined on PS4: during
     the effect calls the note's color is written into the scheme's saber colors and restored afterwards.
   - Console: Respectless (map colors from beat 43: pink-red left, magenta right; earlier notes keep the scheme's),
     Laser Beam One Saber Expert (notes change color through the map: red, grey, green, purple; 48 chain links got
     their chain's record, 0 outside a chain spawn), Abyss Watchers (2,254 bombs in the map's grey instead of
     near-black). All hooks installed. Not seen on the console: arcs (the first one in Laser Beam is red at alpha 0.05,
     barely visible) and the saber colors (FPFC can't cut notes); `spawnEffect`/`disableDebris` likewise need cuts.
   - Mirrored notes (reflections some environments draw): ported in step 6, see there.
6. ✅ **Walls.** Done 2026-12-17. Wall colors (`StretchableObstacle` and the frame/glow, as on PC).
   - Ported from PC: ObstacleColorizer (frame and fake glow color + Refresh; core property blocks `_AddColor` =
     color × `_addColorMultiplier` with alpha 0, `_TintColor` = color lerped to white), the spark color where a
     saber touches a wall (the wall's color at full HSV value; PC replaces the sparkle manager's Update, here the
     game's Update runs and the hooked `IntersectSaberWithObstacles` tells which wall is touched), and the mirror
     trackers: mirrored notes, bombs and walls (the floor reflections; the PS4 has them) take the color of what they
     follow. PC copies it every frame; here once after `Mirror`, since colors don't change during an object's life
     until tracks/animation (not planned). Mirrored bombs: `MirroredBombNoteController.Mirror` resolves to the
     shared generic `MirroredNoteController<T>.Mirror`, filtered by class.
   - Console: Deep Breath Expert (120 violet walls from 1.4 s: violet frame and body instead of red; the wall's
     reflection below the floor violet too), Laser Beam One Saber (red chain links have red reflections; vanilla
     would be blue). All hooks installed. Not seen: the sparks (FPFC can't touch walls with a saber).
7. ✅ **Light event colors.** Done 2026-12-17. An event's `color` replaces the scheme color for its light group,
   including fades, flashes and off, until the next event, as on PC. Events without one fall back to the scheme (and
   boost colors). On v2 maps that includes the legacy RGB colors read in step 3. With an environment effects filter,
   the strobe events the filter makes get the record of the event that ends their streak (as CustomJSONData does).
   - Port of ChromaLightSwitchEventEffect's BasicCallback/BoostCallback/Refresh (`src/lights.c`): for Chroma levels
     the effect's two handlers are replaced; they drive the effect's own ColorTween (one per effect; PC keeps one
     per light, which steps 9 and 10 need). Colorizer color × the ColorSO multiplier; off uses color 0; fades take
     the next event's own color; boost recomputes the current event. Events whose data was dropped keep the color
     (`match_event_data` returns -1; the match table now keeps them).
   - Strobe filter: on PS4 the event constructor and StrobeStreakData are inlined into
     `BeatmapDataStrobeFilterTransform.CreateTransformedData`, so its streak logic is replayed on the input, and the
     events not in the input (two per merged streak, in time order) take the k-th streak end's record. Found on the
     console: `Mathf.Epsilon * 8` is a denormal the console flushes to zero, so `Mathf.Approximately(0, 0)` must be
     special-cased (the game's default events at time 0 made extra streaks).
   - Console: Respectless (purple flash-and-fades from 0:01 where vanilla is red), Last Surprise Expert (legacy
     colors: 117 of 187 events handled in the first seconds took a legacy color; its environment scheme is grey/red,
     so not visible on screenshots), Last Surprise with "No Flickering" (115 streaks merged, 230 new events given
     records, 0 unpaired; the host replay of the filter also finds 115), Abyss Watchers (141,645 events, red lasers
     as the map sets them, plays smoothly). The game's tween ease type is checked at runtime (Linear = 1). Not seen:
     boost events with custom colors.
8. ✅ **Settings** (Siggi, 2026-12-17: every setting PC Chroma 2.9.20 has, as found in step 1). Stored in
   `/data/beatsaber/chroma/settings.ini` (missing file or key = PC's default), shown and toggled from a **Chroma**
   button in CustomMaps' mod menu (`custommaps_add_menu_button`, a screen presented on
   `custommaps_menu_flow_coordinator()`). Found in step 1: *Disable Chroma Events*, *Disable Note Coloring*,
   *Force Zen Mode Walls*. As on PC, *Disable Chroma Events* also removes the "Chroma" capability (required maps prompt
   again): CustomMaps needs an export for that (`custommaps_unregister_capability`, added in `../CustomMaps`). Settings
   that only affect environment changes (*Disable Environment Enhancements*, *Use Custom Environment*, the config-only
   *ForceMapEnvironment…* and *PrintEnvironmentEnhancementDebug*) are added with environment changes (step 13.2);
   until then they aren't shown. A change applies from the next level started. Check: each switch on the console, and that the file survives a restart.
   Done 2026-12-17:
   - `src/settings.c`: the file (`[Chroma]`, keys as PC's Config properties: `ChromaEventsDisabled`,
     `NoteColoringDisabled`, `ForceZenWallsEnabled`; other lines are kept when it is written, through a .tmp and a
     rename). A level takes the settings when its beatmap data is made (`settings_level()`).
   - Disable Chroma Events: `level.c`'s activation check; the "Chroma" capability isn't registered at start and is
     taken back or given again when switched. The "same beatmap again" shortcut now also compares this setting (found
     on the console: replaying a map kept Chroma on after the switch).
   - Disable Note Coloring: notes and chain links (and their mirrors, spawn and cut effects, and the sabers on cut,
     which read the note's colorizer on PC) keep the scheme's colors; bombs, arcs, walls and lights don't change.
   - Force Zen Mode Walls (`walls.c`): a detour on Zen Mode's `ProcessData` keeps `ObstacleData`, and
     `PlayerHeadAndObstacleInteraction.RefreshIntersectingObstacles` is skipped in Zen Mode (zen flag read from
     `GameplayModifiers._zenMode` in `match.c`). As on PC this applies to every level.
   - `src/settings_ui.c`: the screen, built as BeatSaverDownloader's (a `TestFlowCoordinator` with a copy of the
     Options view, one Practice-button copy per setting labelled "<name>: On/Off" and a help text under it; injected
     with the menu's DiContainer; back button through a detour on `HandleScreenSystemBackButtonWasPressed`, chained
     with BeatSaverDownloader's).
   - Console: the screen opens, closes and reopens (also after a level); each switch saves the file; the file is read
     at start (capability not registered with Disable Chroma Events); Respectless played without Chroma (suggested
     only), Bad Apple (requires Chroma) got CustomMaps' Missing Mod prompt naming Chroma; Respectless notes in the
     scheme's red with Disable Note Coloring while its lights stayed purple; Deep Breath in Zen Mode kept its 120
     walls (seen by Siggi). One crash while testing, not reproduced: no Chroma log line after the click, which came
     right after FPFC clicks sent while the game was still on its way back to the menu.
9. ✅ **Single lights (`lightID`).** Done 2026-12-17. Events that name light ids change only those lights, using the
   light id tables (step 1).
   - `src/lightid_tables.c` is generated from Heck's `LightIDTables/*.json` (MIT) by `tools/gen-lightid-tables.js`
     (23 environments). `src/lightids.c`: the environment is the light manager's scene name; table lookups as PC
     (id → index, else the id itself; a light's Chroma id = the first key with its index, else 0).
   - Registration as PC's `LightWithIdRegisterer`: on Chroma levels a light that unregisters stays in its group
     (only marked unregistered) and keeps its place when it registers again. As on PC, where these patches come with
     the level's container, this starts with the level's first `LightSwitchEventEffect.Start`: lights that leave
     before (the BeatLine pool's 16 prewarmed lights, 24 in all) are removed as in the game. Without that,
     DragonsEnvironment's group 5 started with 16 BeatLines and ids 1-4 named BeatLines instead of the glow lines
     and neon tubes.
   - `src/lights.c` now runs one tween per light (ChromaIDColorTween), in C: Tween<Color> timing (constants read
     from the game), updated after the song-time TweeningManager's LateUpdate, set through each light's ColorWasSet
     when it is registered. The effect's own tween is killed. Per light: previous event, fade target = the next
     event of the type whose lightID names the light or has none; PC's soft-refresh quirk (a light without a
     previous event ends the refresh) kept (step 10 moved the tick; see there). The event's `easing` and `lerpType` are applied already (Heck's
     easings and Unity's HSV conversion in `src/easings.c`); gradients stay for step 10.
   - Once per environment the log compares each group's light count with the table; with the folder
     `/data/beatsaber/chroma/lights/` present, the groups (class, path, position, Chroma id) go to
     `<environment>.tsv` there.
   - Console: DragonsEnvironment (Abyss Watchers, 10864 lightID events in the first minute, 0 ids naming no light)
     and DefaultEnvironment (Nobody's Christmas!) match their tables in every group; the dump confirmed the laser
     pairs, glow lines and neon tubes by name. Screenshots show single lasers and ring segments lit on their own.
     Respectless (no lightID) unchanged.
10. ✅ **Gradients and easing.** Done 2026-12-17. `_lightGradient` (duration, start and end colors, easing) and v3
    transition `easing` / `lerpType`.
    - Gradients as PC's `ChromaGradientController`: one per event type, started by an event's `_lightGradient`
      (duration in beats at the current BPM: the level's `BpmController`, caught in its constructor, `_currentBpm`
      0x20), cancelled by an event with a `color`; while one runs, events without a color keep it. Each frame it
      colors its type's effects (all four colors) and refreshes them softly; at its end it leaves the end color.
    - Easings (Heck's 31 functions) and HSV lerp (Unity's RGBToHSV / HSVToRGB, alpha lerped apart) were ported in
      step 9, checked here against PC's `ChromaIDColorTween.GetValue`.
    - Bug from step 9 fixed: the light tweens were ticked after `TweeningManager.LateUpdate`, but the song-time
      manager switches itself off while it has no tweens of its own (and the effects' own tweens are killed), so
      it ran once per level and flashes and fades stood still. The tick now follows
      `BeatmapCallbacksController.ManualUpdate` (each frame after the events, stopped with the song when paused).
      Each light also caches its next event, so the per-frame soft refresh doesn't scan the event list.
    - Console: Fallen Symphony (TimbalandEnvironment, 2440 gradients) logged BPM 250, 16 beats = 3.84 s, and the
      colors along each gradient matched easeInQuad / easeInCubic; a gradient replaced the running one and an event
      with `_color` ended one (65.04 s), as on PC. Domestic Drastic (BigMirrorEnvironment, 275 HSV fades): lights
      fade and flash. Every table index exists in Timbaland and BigMirror (BigMirror has more lights than its table
      names in four groups).
11. ✅ **Rings and lasers.** Done 2026-12-17. Ring rotation and zoom keys (`_rotation`, `_step`, `_prop`, `_speed`,
    `_direction`, `_counterSpin`, `_nameFilter`, `_reset`) and laser keys (`_lockPosition`, `_speed` /
    `_preciseSpeed`, `_direction`). `src/rings.c`, as PC's `*Chromafier` patches, on Chroma levels only:
    - Ring rotation: the spawner's handler replaced by Chroma's (random step by the spawner's step type, name filter
      against the spawner's name, direction, counter spin unless the name has "Big", reset, the v2 multipliers);
      events whose data was dropped do nothing. The rotations run with a float propagation
      (`ChromaRingsRotationEffect`): `AddRingRotationEffect` and `FixedUpdate` of the game's effect are rerouted.
    - Ring zoom: step and speed from the event. Lasers (`LightRotationEventEffect`): Chroma's handler (speed x 20 x
      direction, no `_rotationSpeedMultiplier`, as PC). Laser pairs: the game's `HandleBeatmapEvent` ported with
      Chroma's `UpdateRotationData`, because the PS4 build inlines one of its two calls to it.
    - `MovementBeatmapEventEffect`: the last event's step (along the two movement points) and speed.
    - `_propID` (deprecated, in `lights.c`): PC's propagation groups (MonoBehaviour lights by rounded z, ring lights
      1000 + ring index, in the order keys first appear), built on first use; it overrides `lightID`. Events PC
      fails to convert (`propid_bad`, negative ids) do nothing, as the exception does there.
    - Console: Beat Saber OST Megamix (Dragons): 166 ring rotations, 2 filtered out by name, 585 laser and 2925 laser
      pair events, lasers swept out symmetrically. Art Of The Devil (Panic): 840 propID events (0 failing), a ring
      reset, 17 zooms, 648 laser and 4536 laser pair events. No crash; Respectless unchanged.
12. ✅ **Robustness.** Done 2026-12-18.
    - **Library run** (`tools/robustness-run.js`, summary `tools/robustness-summary.js`): 84 of the 296 Chroma maps
      the PS4 can play (the other 72 also need Noodle Extensions, Vivify, Mapping Extensions or Cinema) started
      through FPFC, each level's log read, then left. Siggi stopped it there (2026-12-18: "find the top 10 most likely
      to stress the system" instead). 79 active, every object matched (0 data unmatched). 2 inactive as on PC (the
      difficulty played doesn't name Chroma; others of the map do). 3 not reached by the search (names shared by too
      many songs). Records dropped for bad values in 4 maps, as on PC (e.g. Multicolored: 395 events whose
      `_counterSpin` is a string; PC's typed read throws and drops the event's data). One map names a lightID no light
      has (as on PC: nothing happens).
    - **Crashes during the run were not Chroma's:** the game closed in the menu after about 22 levels, with and without
      chroma.prx. CustomMaps found the cause (map covers up to 4096x4096 loaded at full size) and fixed it in
      `500357f` (512 px copies); the submodule is there now. GoldHEN's FTP server stopped answering twice after long
      runs that read chroma.log every 2 s; the runner now reads it every 8 s and renews the PS4 lock
      (`ps4-lock.js renew`) per map.
    - **Stress test** (`tools/stress-rank.js` picks, `tools/stress-run.js` plays): the 10 maps with the most light
      changes (events x lights named) in any 10 s, each on its heaviest difficulty, played from the start through
      that peak. Chroma logs each level's frames (`perf:` line: fps, worst second, slow frames, the light tick's time,
      Chroma's memory):

      | Map | Peak light changes / 10 s | fps (worst second) | Light tick avg / max | Memory peak | Read + parse |
      |---|---|---|---|---|---|
      | Deity Mode (Expert) | 82,719 | 290 (198) | 12 / 102 us | 32 MB | 0.4 s |
      | Butterfly Wing (Easy) | 58,556 | 304 (269) | 11 / 83 us | 34 MB | 0.5 s |
      | Like Water (Easy) | 52,806 | 322 (306) | 17 / 97 us | 24 MB | 0.5 s |
      | Bill Nye Spits Fire (Expert) | 35,879 | 295 (271) | 21 / 132 us | 17 MB | 0.2 s |
      | Nobody's Christmas! (Easy) | 29,947 | 295 (264) | 11 / 82 us | 32 MB | 0.8 s |
      | Shadow Shadow (Normal) | 26,153 | 283 (244) | 27 / 104 us | 19 MB | 0.5 s |
      | Feel Good Inc. (Hard) | 24,684 | 296 (269) | 17 / 100 us | 49 MB | 0.6 s |
      | Abyss Watchers (Expert+, 41 MB file) | 23,484 | 270 (160) | 12 / 82 us | 40 MB | 1.4 s |
      | Wonderland - AleXa (Normal) | 22,552 | 289 (272) | 47 / 145 us | 33 MB | 0.3 s |
      | Kanzen Houki Sengen (Easy) | 19,867 | 280 (256) | 103 / 530 us | 33 MB | 0.8 s |

      No crash, no frame over 20 ms after the level's start. FPFC renders flat and uncapped; in the headset the game
      runs at 60 Hz (16.7 ms a frame), so Chroma's at most 0.5 ms is no concern (Siggi, 2026-12-18). The worst
      seconds don't fall on the light peaks.
    - **As before:** a map without Chroma (RUSH E) logs "Chroma not active (not named in Info.dat)" and is left alone;
      built-in levels get no Chroma at all; after a CustomMaps reload (`/data/beatsaber/custommaps/reload`) a Chroma
      map (Chroma, Pixel Terror) is matched and lit as before.
13. **Later / if at all.** Each needs Siggi's go-ahead:
    1. **Track animation colors** (Heck tracks: `AnimateTrack` / `AssignPathAnimation` with `_color`), about 65 maps,
       many of them Noodle Extensions maps the PS4 can't play anyway (off-grid check).
    2. **Environment changes** (`_environment` / `environment`, `geometry`, `materials`), about 185 maps, with the
       environment settings from step 8.
    3. ~~**Legacy Chroma 1 events**~~ Moved into step 3 (read) and step 7 (applied with the other event colors): PC
       Chroma 2.9.20 still applies them on v2 maps.

## Risks

1. **customData is dropped by the game.** Mitigated by reading the file ourselves (step 3). The risk moves to matching
   (step 4): if the game sorts, merges or copies objects (modifiers, mirror, v2→v3 conversion of events), file order
   isn't enough and a key match is needed.
2. **Inlined color code.** PC Chroma patches small methods (e.g. `SetColor` calls) that the PS4 build may have
   inlined, so hooks move up to the callers, or icalls (`MaterialPropertyBlock.SetColor`) are swapped.
3. **Light ids.** If PS4 environments register their lights in a different order from PC 1.40, `lightID` hits
   the wrong lights. Checked in step 1; fallback: build the PS4 tables from the running game. Step 9: the order
   matches in Dragons and Default once the lights that leave during level setup are removed as on PC.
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
