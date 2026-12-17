# Chroma on PS4: data path, matching file objects to game objects, light ids (recon, 2026-12-17)

Static analysis only, nothing run on the console. Sources:

- PC 1.40.6 decompile: `../Analysis/PC-1.40.6/` (paths below are relative to it unless they start with `Heck/` or `CJD/`).
- PC mods: `../Analysis/Heck/` (Chroma, Heck) and `../Analysis/PC-1.40.8-mods/CustomJSONData/` (written `CJD/` below).
- PS4 dump `../Analysis/CUSA12878-2.04/il2cpp/redux/cs/il2cpp.cs` and `node tools/disasm.js` in `../CustomMaps`.
  All VAs are in `Il2cppUserAssemblies.prx`. Resolve by name at runtime; these are cross-checks.

**Unconfirmed** marks anything not shown by code. Everything about threads, run-time order and the PS4 environments'
light lists needs a check on the console.

## Summary

1. **Hook points.** The final data is `GameplayCoreSceneSetupData.transformedBeatmapData`. On PS4 `TransformBeatmapData`
   is inlined into the async `MoveNext`, so it can't be hooked. Use `BeatmapDataTransformHelper.CreateTransformedBeatmapData`
   (0x960BD0) instead: its argument is the loader's untransformed data and its return value is the final data. It runs
   as an `await` continuation, which should be the main thread (unconfirmed). `GameplayCoreInstaller.InstallBindings`
   (0x1D251D0) sees the same final data plus the setup data, and is certainly on the main thread (Heck does its PC
   deserialisation there). The file path comes from `setupData.beatmapLevelData` (CustomMaps' `FileSystemBeatmapLevelData`)
   → `_difficultyBeatmaps[(characteristic, difficulty)]` → `FileDifficultyBeatmap._beatmapPath`. A simpler way: hook
   `FileDifficultyBeatmap.GetBeatmapStringAsync` (0x9898E0) while a level is loading. Info.dat is in the same folder.
   You don't strictly need a new CustomMaps export, but `custommaps_level_folder(level_id)` would make it exact.
2. **Matching.** Notes, bombs, walls, arcs and chains carry their file beat (`BeatmapObjectData.beat`, +0x20, exact float
   from the file). Match them by (kind, beat, content key), with file order breaking ties. Basic events only have a time
   in seconds. Pair them per event type in order (file stable-sorted by beat ↔ game per-type list) and match by
   (value, floatValue) inside equal-time windows. Do the join on the **untransformed** data and carry it over with
   post-hooks on the `GetCopy` methods. Mirror, No Arrows, removals and merges then need no modelling.
3. **Light ids.** Chroma's tables map (`LightSwitchEventEffect._lightsID`, Chroma lightID) → an index into
   `LightWithIdManager._lights[lightsID]`, which is filled in registration order at run time. The PS4 build has the same
   classes and the same `RegisterLight` logic, and all 23 table environments. The order can't be checked statically in
   any useful way. The plugin should dump the lists per environment on the console (debug setting) and compare them with
   the tables (size check) and with a PC dump (order check).

## 1. From Play to the final IReadonlyBeatmapData

### 1.1 PC 1.40.6 path

| Step | Where | What |
|---|---|---|
| Scene transition | `Main/LevelScenesTransitionSetupDataSO.cs:11` | `BeforeScenesWillBeActivatedAsync` → `gameplayCoreSceneSetupData.LoadTransformedBeatmapDataAsync()` (sync variant `LoadTransformedBeatmapData`, l.17, only for asset levels). |
| Level data | `Main/GameplayCoreSceneSetupData.cs:114-142` | `beatmapLevelData ??= await LoadBeatmapLevelData(...)` → `BeatmapLevelsModel.LoadBeatmapLevelDataAsync` → `BeatmapLevelLoader` (on PS4 CustomMaps' H4 puts our `FileSystemBeatmapLevelData` into its LRU cache, `../CustomMaps/src/levels.c:1012-1050`). Then the song is loaded. |
| Parse | `GameplayCoreSceneSetupData.cs:140` → `DataModels/BeatmapDataLoader.cs:58-98` `LoadBeatmapDataAsync` | Reads audio data, beatmap, lightshow and the environment's default lightshow strings, and dispatches on `version`: <3 → v2 loader, <4 → v3, else v4 (needs audio data). Optional `LastUsedBeatmapDataCache` (l.60): with caching on, a restart of the same key, environment, modifiers and settings returns **the same BeatmapData object**. |
| Loader body | `DataModels/BeatmapDataLoaderVersion*/BeatmapDataLoader.cs` | `JsonUtility.FromJson` → `BeatmapData` (inside `Task.Run`, i.e. a worker thread). See §2. |
| Transform | `GameplayCoreSceneSetupData.cs:144-148` `TransformBeatmapData` → `DataModels/BeatmapDataTransformHelper.cs:5-41` | Mirror (left-handed), Zen, ObstaclesAndBombs (no walls, full-height-only, no bombs), NoArrows, ObstaclesMerging, StrobeFilter (environment effects preset); if nothing applied, `GetCopy()`. Result → `transformedBeatmapData`. |
| Consumers | `Main/GameplayCoreInstaller.cs:90-98` | Bound as `IReadonlyBeatmapData`, into `BeatmapCallbacksController.InitData`, spawn controller etc. |

PC Heck does the same two things the PS4 plugin needs: a prefix on `GameplayCoreSceneSetupData.TransformBeatmapData`
saves the untransformed data (`Heck/Heck/HarmonyPatches/UntransformedData/UntransformedDataSaver.cs:84-94`), and a
postfix on `GameplayCoreInstaller.InstallBindings` deserializes the final data
(`Heck/Heck/HarmonyPatches/PatchedPlayerInstaller.cs:42-102`). CJD gets the BeatmapKey and level data with a
transpiler on `LoadBeatmapDataAsync`'s state machine (`CJD/CustomJSONData.HarmonyPatches/BeatmapDataLoaderLevelInfoInjectorAsync.cs`).

### 1.2 PS4 (confirmed in the disassembly)

- `GameplayCoreSceneSetupData` field offsets (il2cpp.cs ~131412): `beatmapKey` +0x10 (struct: `beatmapCharacteristic` +0,
  `difficulty` +8, `levelId` +0x10, so key.levelId is at +0x20 in the object), `beatmapLevel` +0x30, `gameplayModifiers` +0x38,
  `playerSpecificSettings` +0x40, `targetEnvironmentInfo` +0x58, `originalEnvironmentInfo` +0x60, `colorScheme` +0x68,
  `beatmapLevelData` +0x88, `transformedBeatmapData` +0x90, `_settingsManager` +0x98.
- `LoadTransformedBeatmapDataAsync` stub 0x1BF1150 (starts the state machine). Its `MoveNext` (0x1BF1750) calls
  `LoadBeatmapLevelData` (0x1BF1280), `AudioClipAsyncLoaderExtensions.LoadSong`, `BeatmapDataLoader.LoadBeatmapDataAsync`
  (0x96D140, at 0x1BF21BC), and then **`BeatmapDataTransformHelper.CreateTransformedBeatmapData` (0x960BD0) directly
  (at 0x1BF2280)**. `TransformBeatmapData` (0x1BF1100, a 0x4B-byte wrapper) is **inlined into MoveNext**, so a hook on it
  never fires on the async path. Don't use it.
- `CreateTransformedBeatmapData` 0x960BD0 has the same branches as PC: Mirror 0x95EFE0, Zen 0x960D40, ObstaclesAndBombs
  0x95F3B0, NoArrows 0x95F1F0, ObstaclesMerging 0x95F690, StrobeFilter 0x95FAE0, and a virtual `GetCopy` when nothing applied.
- **PS4 difference:** `IsObstaclesMergingNeeded` (0x960E30) is just `!screenDisplacementEffects`, inlined as
  `cmp byte [settings+0xac],0`. The PC exception `!levelID.StartsWith("custom_level_")` is gone (the string doesn't exist on
  PS4). So **custom levels get their walls merged when screen displacement effects are off**, which PC never does.
  Proposal (CustomMaps, as PC): a pre-hook on `BeatmapDataObstaclesMergingTransform.CreateTransformedData` (0x95F690)
  that returns its argument unchanged while a `custom_level_` level is being transformed (flag set from
  `CreateTransformedBeatmapData`'s `beatmapLevel` argument, `levelID` at +0x18). The PS4 default of that setting is
  unconfirmed.
- `GameplayCoreInstaller.InstallBindings` 0x1D251D0, `_sceneSetupData` at +0x78.

### 1.3 Which hook sees the final data

| Candidate | Final data? | Thread | Has key / level data? | Verdict |
|---|---|---|---|---|
| `GameplayCoreSceneSetupData.TransformBeatmapData` 0x1BF1100 | yes | n/a | yes (this) | **inlined on the async path: unusable** |
| `BeatmapDataTransformHelper.CreateTransformedBeatmapData` 0x960BD0 | arg0 = untransformed, return = final | `await` continuation in MoveNext: with Unity's `UnitySynchronizationContext` this is the main thread (**unconfirmed**; log the thread id once) | only `BeatmapLevel` (arg1) | **best for the join** (pre: untransformed data, before any copy; post: final data) |
| `GameplayCoreInstaller.InstallBindings` 0x1D251D0 | yes, `_sceneSetupData`+0x90 | main thread (scene installer) | everything (key, level data, modifiers, left-handed) | **best single point for the final data**; the plugin freezes its per-object tables here (and Heck does it here on PC) |
| `BeatmapDataLoader.LoadBeatmapDataAsync` 0x96D140 | no (loader output only, via Task) | main (called from MoveNext) | yes, but `BeatmapKey` is passed **by value** (24 bytes, on the stack in SysV); declare the struct by value in the C prototype | good for starting the file parse early |
| `FileDifficultyBeatmap.GetBeatmapStringAsync` 0x9898E0 | no | main (called from `FileSystemBeatmapLevelData.GetBeatmapStringAsync` 0x989C50 at 0x989D10, not inlined) | `this` → `_beatmapPath` +0x10, `_lightshowPath` +0x18 | simplest way to the path, but the detail view's `LoadBasicBeatmapDataAsync` calls it too, so act only while "armed" (below) |

**Recommended set (main thread throughout, to be confirmed):**

1. `GameplayCoreSceneSetupData.LoadTransformedBeatmapDataAsync` stub 0x1BF1150, pre: remember `this` (the setup data)
   and arm. If `levelId` (this+0x20) starts with `custom_level_`, read Info.dat (§1.4) and decide whether Chroma is active
   for this difficulty.
2. `FileDifficultyBeatmap.GetBeatmapStringAsync` 0x9898E0, pre, only while armed: path = `_beatmapPath` → start the
   streaming parse of the beatmap on a plugin thread. Alternative without this hook: in step 3, read
   `setupData+0x88` (by then set) and call `FileSystemBeatmapLevelData.GetDifficultyBeatmap(in BeatmapKey)` (0x989D50,
   private; `in` = pointer to the key at setupData+0x10) → `_beatmapPath`.
3. `CreateTransformedBeatmapData` 0x960BD0, pre: wait for the parse and join records to the untransformed data (§2.4).
   Arm the GetCopy hooks. Post: disarm. The return value is the final data.
4. `GetCopy` post-hooks (virtual calls through the vtable `[rax+0x198]` in `BeatmapData.GetCopy` 0x96C320 /
   `GetFilteredCopy` 0x96C790, so hooking the bodies works): `NoteData` 0x354C90, `ObstacleData` 0x3557B0, `SliderData`
   0x355B60, `BasicBeatmapEventData` 0x3518A0. If `this` has a record, the copy gets the same record (only while armed).
5. `GameplayCoreInstaller.InstallBindings` 0x1D251D0, pre or post: take `transformedBeatmapData`, keep only the records of
   objects in it, and compute what Chroma computes on the final order (next same-type event per lightID, legacy RGB
   helper; `Heck/Chroma/HeckImplementation/CustomDataDeserializer.cs:148-228`).

With caching on, a restart gives the same untransformed BeatmapData object: keep its join keyed by that pointer. The
transforms run again and the GetCopy hooks fire again. IL2CPP's Boehm GC doesn't move objects, so pointers work as
keys. Clear the tables when another level loads.

### 1.4 File path and Info.dat

- `setupData.beatmapLevelData` (+0x88) is a `FileSystemBeatmapLevelData` for every custom level (CustomMaps builds it,
  `levels.c:931-986`). Check the class (`il2cpp_class_from_name("", "FileSystemBeatmapLevelData")`) before reading fields.
  Fields (il2cpp.cs 118370): `_audioClipPath` +0x10, `_audioDataPath` +0x18, `_name` +0x20, `_difficultyBeatmaps` +0x28
  (`Dictionary<(BeatmapCharacteristicSO, BeatmapDifficulty), FileDifficultyBeatmap>`). `FileDifficultyBeatmap`
  (il2cpp.cs 117788): `_beatmapPath` +0x10, `_lightshowPath` +0x18.
- CustomMaps builds the path as `/data/beatsaber/CustomLevels/<folder>/<_beatmapFilename>` (`levels.c:927, 950-979`).
  Info.dat = that folder + `/Info.dat`, else `/info.dat` (CustomMaps' own lookup order, `src/maphash.c:76-80`). This fails
  only if a beatmap filename contains a subfolder, which is rare.
- Difficulty in Info.dat: characteristic `BeatmapCharacteristicSO._serializedName` (+0x30; CustomMaps' Lawless/Lightshow
  SOs have it too). Difficulty: enum 0..4 → `Easy`, `Normal`, `Hard`, `Expert`, `ExpertPlus`. v2:
  `_difficultyBeatmapSets[]._beatmapCharacteristicName` / `_difficultyBeatmaps[]._difficulty` →
  `_customData._requirements` / `_suggestions`. v4: as CustomMaps step 12 reads it (`levels.c:1556`). Info.dat is small, so
  `custommaps_json_parse` is fine for it. **Not** for beatmaps: the tree costs ~24 bytes per byte of text (a 10 MB map →
  240 MB). The beatmap needs a streaming parser in the plugin.
- **CustomMaps export (optional, API v3):** `int custommaps_level_folder(const char *level_id, char *out, size_t cap)`,
  i.e. the map's absolute folder (CustomMaps already maps id → folder, `levels.c:1000-1010`). It removes the dirname
  guess and the Info.dat case question. A second useful export would be CustomMaps' streaming JSON scanner (the off-grid
  check streams 31 MB in 27 ms). Not required.

## 2. Matching file objects to game objects

### 2.1 How the game builds BeatmapData (PC 1.40.6; PS4 has the same calls, disassembly of 0x9EE220 / 0x9E80D0 / 0x9E2BD0)

**Common machinery**

- Save-data lists are walked with `MultipleSortedBeatmapObjectsListsEnumerator` (`DataModels/MultipleSortedBeatmapObjectsListsEnumerator.cs`):
  a k-way merge over the per-kind lists by beat (stable priority queue). Within one list it always yields **file
  order** (it assumes each list is sorted, but doesn't check).
- `BeatmapData.AddBeatmapObjectData` / `InsertBeatmapEventData` (`DataModels/BeatmapData.cs:121-171`) insert into one
  `SortedList` per (runtime type, `subtypeGroupIdentifier`) (`DataModels/BeatmapDataSortedListForTypeAndIds.cs:68-117`).
  `SortedList.InsertInternal` (`BeatmapCore/SortedList.cs:194-228`) is an insertion sort from the last inserted node,
  comparing (time, executionOrder) (`BeatmapCore/BeatmapDataItem.cs:31-50`):
  - an item ≥ the previous one goes **after** all equal items (stable for in-order input);
  - an item < the previous one walks back and goes **before** all items with an equal key (so out-of-order input
    reverses ties).
- `ProcessAndSortBeatmapData` (`BeatmapData.cs:200-224`) merges the per-type lists into `allBeatmapDataItems` with a heap
  (ties: `subtypeIdentifier`); the order inside each per-type list is kept.
- `BeatmapObjectsInTimeRowProcessor` (`BeatmapCore/BeatmapObjectsInTimeRowProcessor.cs`) **mutates but never adds or
  removes**: `beforeJumpNoteLineLayer`, flip line, `cutDirectionAngleOffset` of same-time notes, arc
  `hasHeadNote/hasTailNote`, and color notes under a chain head become `BurstSliderHead` (l.208-257, 278, 313-325).
  `lineIndex`, `noteLineLayer`, `colorType`, `cutDirection` and `beat` stay as loaded.
- Times: objects keep their **file beat** in `BeatmapObjectData.beat` (PS4 +0x20). `BeatmapDataItem.time` (+0x10) is in
  seconds via `BpmTimeProcessor`. **Events have no beat**, only `time` (and `BasicBeatmapEventData.sameTypeIndex` +0x30).

**v2** (`BeatmapDataLoaderVersion2_6_0AndEarlier/BeatmapDataLoader.cs:212-296`; PS4 0x9EE220)

- Version missing or < 2.5.0 → `ConvertBeatmapSaveDataPreV2_5_0Inline` (`BeatmapSaveDataVersion2_6_0AndEarlier/BeatmapSaveData.cs:59-83`):
  event type **10 becomes a BPM change** (and is then dropped as an event and used as a BPM change), every other event
  gets `floatValue = 1`. Same count otherwise. **PC with CJD differs:** CJD's replacement
  (`CJD/CustomJSONData.CustomBeatmap/Version2_6_0AndEarlierCustomBeatmapSaveData.cs:488-513`) does not turn type 10 into
  BPM. So on PS4, old v2 maps with type-10 events lose them (and may change tempo). This is a CustomMaps compatibility
  point.
- Notes, obstacles, sliders, waypoints and events are each **sorted only if not already sorted by time**, with
  `List.Sort` → `Array.Sort[Object]` (PS4 0xAC4E10), an **unstable** introsort. So a file that isn't sorted loses the order
  of equal-time items. This happens on PC too (CJD doesn't change it).
- Notes: type 0/1 → color note A/B (`CreateBasicNoteData`), type 3 → bomb (`CreateBombNoteData`), **anything else (2, ...) is
  dropped** (l.22-34). Obstacles: never dropped; `_type` 1 → layer 2 / height 3, anything else → layer 0 / height 5
  (l.44-67). Sliders (2.6): arcs only; v2 has no chains.
- Events (l.109-128, 248-292): types `Special0..3` are filtered unless the map's keyword filters and the environment's
  keywords allow them; `BpmChange` (100) is dropped; `Event5` becomes `ColorBoostBeatmapEventData` (another type); all
  others become `BasicBeatmapEventData` (incl. rotation 14/15, ring 8/9, laser speed 12/13). **All basic events are dropped**
  when `flag2` is false: NoEffects preset, or the player chose another environment that has a default lightshow
  (`num = loadingForDesignatedEnvironment || defaultLightshowSaveData == null`). The default lightshow or
  `DefaultEnvironmentEventsFactory.InsertDefaultEvents` then adds events that aren't in the file. No `BPMChangeBeatmapEventData`
  is inserted in v2.

**v3** (`BeatmapDataLoaderVersion3/BeatmapDataLoader.cs:456-605`; PS4 0x9E80D0)

- **No sorting at all** on vanilla (PC and PS4). Out-of-order lists go through the insertion rule above. **PC with CJD
  sorts every list with a stable `OrderBy`** (`CJD/.../Version3CustomBeatmapSaveData.cs:337`), so PC's order of equal-time
  items is file order. On PS4 it is file order only if the file is sorted.
- Kinds: `colorNotes` → NoteData; `bombNotes` → bomb NoteData; `obstacles`; `sliders` → arc SliderData;
  `burstSliders` → burst SliderData (**one object**; the slices are made at spawn time, §2.3); `waypoints`. None dropped.
- `bpmEvents` → `BPMChangeBeatmapEventData` (or one at 0 with the start BPM). `rotationEvents` only feed rotation (not
  events). `basicBeatmapEvents` → `BasicBeatmapEventData`, filtered by special keyword (types 40-43); `colorBoostBeatmapEvents`
  → boost events. Both only if `flag2`, otherwise the default lightshow or default events. Event box groups → light
  color/rotation/translation/fx events (no Chroma colors there).
- v3 color/bomb converters are inlined on PS4 (only ObstacleConverter 0x9E92D0, SliderConverter 0x9E93E0,
  BurstSliderConverter 0x9E95F0 and WaypointConverter 0x9E97E0 are calls). It doesn't matter for this design.

**v4** (`BeatmapDataLoaderVersion4/BeatmapDataLoader.cs`; PS4 0x9E2BD0)

- Index arrays (`colorNotes[{b,i,r}]` → `colorNotesData[i]`, chains/arcs reference note data); objects are skipped
  entirely in Zen mode (l.71-75); events come from the lightshow file.
- **PC Chroma does not color v4 maps:** CJD (1.40.8) has no v4 save data and no v4 converter patches. Only v2 and v3 are
  customified (`CJD/CustomJSONData.HarmonyPatches/`, no `Version4` anywhere except a constant in `VersionExtensions.cs`). A
  v4 beatmap loads vanilla, with no customData. "Same as PC" therefore means v4 = no Chroma.

### 2.2 Transforms (`BeatmapDataTransformHelper.cs`, per transform file in `DataModels/`)

| Transform | Effect on objects | With GetCopy propagation |
|---|---|---|
| Mirror (left-handed) | `GetFilteredCopy`: every item copied; `NoteData.Mirror` (`BeatmapCore/NoteData.cs:166-174`): line → 3-line, colorType swapped, cutDirection mirrored, angle negated; obstacles and sliders mirrored likewise | copies keep the record; PC Chroma also keeps the custom color on the mirrored object (customData is copied) |
| Zen | removes all objects except waypoints | records just vanish |
| ObstaclesAndBombs | removes walls (all / not full-height) and/or bombs | vanish |
| NoArrows | cut direction → Any, burst heads → normal notes, **all SliderData removed** | vanish |
| ObstaclesMerging (§1.2: on PS4 also for custom levels!) | a wall that follows one with the same line/layer/size/rotation within 0.5 s is removed; the first one's duration grows | the first keeps its record; the merged ones' records vanish (PC never merges custom levels) |
| StrobeFilter (environment effects preset) | builds a new BeatmapData; light-color box events get `DisableStrobe`; core light events in a streak < 0.1 s are replaced by 1-2 **new** `BasicBeatmapEventData` (ctor, not GetCopy); other events are re-inserted as the **same objects** | the new events have no record. PC CJD gives them the customData of the event being processed at the `newobj` (`CJD/CustomJSONData.HarmonyPatches/StrobeFilterCustomify.cs:29-62`). To copy that: pre-hook the transform and post-process its result, or accept missing Chroma data on synthesised strobe events |
| none applied | `GetCopy()` of the whole data | copies keep records |

### 2.3 Chains (burst sliders)

The data holds one `SliderData` (sliderType Burst) per chain. The head is the separate color note at the same
position, turned into `BurstSliderHead` by the time-row processor. Slices are created at spawn time:
`BurstSliderSpawner.ProcessSliderData` (PS4 0x1B5D0A0). On PS4 `NoteData.CreateBurstSliderNoteData` (0x354F90) and the
NoteData ctor are **inlined** into it. Each slice goes out through the `ProcessNoteDataDelegate` (`call [rax+0x18]` at
0x1B5D421). PC CJD swaps the factory so the slices get the slider's customData
(`CJD/CustomJSONData.HarmonyPatches/BurstSliderSpawnerCustomify.cs`). PS4: pre-hook `ProcessSliderData` (remember the
SliderData, main thread) and map the slice NoteData in the delegate's target (find the caller in the spawn step), or
colour chain elements from the controller's slider. This belongs to the notes step (see `ps4-hooks.md`).

### 2.4 Matching rule (join on the untransformed data, in `CreateTransformedBeatmapData` pre)

Build per-kind record lists from the file in file order, with the same filters the game applies (above). Game side:
walk the untransformed `BeatmapData` per kind (`allBeatmapDataItems`, `BeatmapData.get_allBeatmapDataItems` 0x96B5B0,
filter by class; or the per-type lists). Beats: parse JSON numbers to float32 as `JsonUtility` does (strtof should match;
double-then-float rounding differs only for numbers with more than ~9 significant digits. **Unconfirmed**; count
mismatches in the log).

| Kind (game class, how to tell) | Key (exact) | Notes |
|---|---|---|
| Color note (`NoteData`, colorType 0/1) | beat, line (+0x40), layer (+0x44), colorType (+0x30), cutDirection (+0x34) | v2 `_type` 0/1, v3 `c`; v3 angle offset optional extra key |
| Bomb (`NoteData`, gameplayType Bomb, colorType -1) | beat, line, layer | v2 `_type` 3, v3 `bombNotes` |
| Wall (`ObstacleData`) | beat, line (+0x2C), layer (+0x30), width (+0x38), height (+0x3C) | v2 layer/height derived from `_type` (§2.1); add `endBeat` (+0x28) as a tiebreaker |
| Arc (`SliderData`, sliderType Normal +0x2C) | beat, colorType (+0x28), head line/layer/cut (+0x38/+0x3C/+0x44), tail line/layer (+0x58/+0x60) | v2 `_sliders`, v3 `sliders` |
| Chain (`SliderData`, sliderType Burst) | beat, colorType, head line/layer/cut, tail line/layer | v3 `burstSliders` |
| Basic event (`BasicBeatmapEventData`, type +0x34) | per type: order + (value +0x38, floatValue +0x3C) | see below |

- **Objects:** group both sides by (kind, beat). Inside a group, match equal keys first and take ties in file order ↔
  game list order. This survives v2's unstable sort and v3's insertion order, because only same-beat items are reordered
  and the key settles everything except true duplicates. **Failure cases:** exact duplicates (same beat and key) with
  different Chroma data get their data swapped or not, since the game order of equal items isn't file order for unsorted
  files. It's invisible for stacked notes, and PC has the same ambiguity for v2. Dropped v2 notes (type 2 etc.) and
  removed game objects simply stay unmatched. Log counts of unmatched records per kind.
- **Events:** per event type the game keeps all or nothing (type filters only; `flag2` drops all). So when kept,
  counts per type are equal. Stable-sort the file events of type T by beat. Walk the game's events of type T in list
  order, grouped by equal `time`. For a game group of size k, take the next k file events (a window; this tolerates two
  different beats rounding to one float time), then match inside the window by (value, floatValue), with ties in file
  order. v2 pre-2.5: compare with floatValue = 1 (the game's conversion). **Failure cases:** count mismatch for a type
  (log it and give that type no Chroma data); same-time same-value events with different lightIDs: whichever pairing, all
  of them get applied in the same frame, only their relative order may differ from PC. PC v3 is file order (CJD OrderBy);
  PS4 is file order when the file is sorted.
- Boost (`ColorBoostBeatmapEventData`), BPM, rotation, NJS and box-group events: no Chroma color data. Skip them.
- With `flag2` false (NoEffects, or an overridden environment with a default lightshow) the file's events are absent:
  no light colors, as on PC.

**Alternative without GetCopy hooks:** match directly in `GameplayCoreInstaller.InstallBindings` against the final data,
with keys transformed the way the game did it. If left-handed: line → 3-line (walls: 4-width-line), color swapped, cut
mirrored. If No Arrows: drop cutDirection from the key. Removals are tolerated as above, and merged walls keep the first
one's record. The event pairing breaks under StrobeFilter. It's simpler (one hook), but it has to follow every
transform. The recommended way doesn't.

## 3. Light ids

### 3.1 How a light gets its index (PS4 dump; the PC 1.40.6 decompile lacks this assembly, so PC behaviour is from Chroma's patch of the same method)

- `LightWithIdManager` (il2cpp.cs 192163): `kMaxLightId = 500`, `_lights` +0x28 (`List<ILightWithId>[501]`), `_colors`
  +0x30, `_lightsToUnregister` +0x38. `RegisterLight` 0x19A6D40: skip if `isRegistered`, skip `lightId == -1`, create the
  list if null, `__SetIsRegistered`, `IndexOf`, then append and apply the current color. `UnregisterLight` 0x19A71B0 queues
  the light; `LateUpdate` 0x19A6A50 removes it. This matches the PC body that Chroma's prefix reproduces
  (`Heck/Chroma/HarmonyPatches/Colorizer/Initialize/LightWithIdRegisterer.cs:82-143`). **The index of a light is its
  position in `_lights[lightId]`, i.e. registration order.**
- `LightWithIdMonoBehaviour` (192192): `_ID` +0x20 (the light group id), `_lightManager` +0x28, `_isRegistered` +0x30;
  registers from `OnEnable` 0x19A7590 / `Start` 0x19A7810 via `RegisterLight` 0x19A76D0. `LightWithIds` (192220): a
  MonoBehaviour holding many `LightWithId` (non-MonoBehaviour, `_lightId` +0x10, parent +0x28), registered in
  `RegisterForColorChanges` 0x19A7C40 (calls `RegisterLight` at 0x19A8053). So the order depends on Unity's
  OnEnable/Start order in the environment scene, Zenject injection timing, and the order inside each `LightWithIds`.
- `LightSwitchEventEffect` (191734): `_lightsID` +0x68, `_event` +0x6C. Event type T is drawn by the effect(s) whose
  `_event == T` on the lights in `_lights[_lightsID]`.

### 3.2 Chroma's tables

`Heck/Chroma/Lighting/LightIDTableManager.cs`: tables are keyed by `environmentInfo.serializedName` (the loaded
environment, after overrides). Outer key = `lightsID` of the LightSwitchEventEffect (not the event type). Inner = Chroma
lightID → index in `_lights[lightsID]`. `LightColorizer.GetLightWithIds` (`Heck/Chroma/Colorizer/LightColorizer.cs:322-335`)
does `index = table[lightsID][id] ?? id; Lights.ElementAtOrDefault(index)`. Environments without a table (all v3-lighting
ones) use the id directly as the index, on PC too. Lights Chroma adds or duplicates register through `RegisterIndex`
(environment enhancement, not in scope).

Tables (`Heck/Chroma/LightIDTables/*.json`; per group: entries, id range → max index):

| Environment (all exist on PS4 per CustomMaps step 2) | Groups (lightsID: entries → max index) |
|---|---|
| BTSEnvironment | 1:3→5, 2:20→25, 3:27→29, 4:27→29, 5:5→13 |
| BigMirrorEnvironment | 1:10→9, 2:60→65, 3:8→10, 4:8→11, 5:16→20 |
| BillieEnvironment | 1-4:4→16, 5:5→19, 6:11→11, 7:11→10, 8:9→9, 9:9→12 |
| CrabRaveEnvironment | 1:8→13, 2:7→12, 3:5→6, 4:5→6, 5:14→21 |
| DefaultEnvironment | 1:10→15, 2:60→65, 3:11→16, 4:11→16, 5:14→21 |
| DragonsEnvironment | 1:2→7, 2:62→67, 3:5→6, 4:5→6, 5:4→11 |
| FitBeatEnvironment | 1:30→35, 2:30→35, 3:8→9, 4:8→9, 5:2→4 |
| GlassDesertEnvironment | 1:6→8, 2:8→10, 3:10→11, 4:10→11 |
| GreenDayEnvironment | 1:16→18, 2:60→65, 3:6→10, 4:6→10, 5:3→5 |
| GreenDayGrenadeEnvironment | 1:16→21, 2:60→65, 3:6→7, 4:6→7, 5:5→12 |
| HalloweenEnvironment | 1:4→8, 2:3→7, 3:18→19, 4:18→19, 5:3→6 |
| InterscopeEnvironment | 1-4:3→7, 5:3→10, 6:7→6, 7:7→6 |
| KDAEnvironment | 1:6→11, 2:5→10, 3:7→8, 4:9→13, 5:80→89 |
| KaleidoscopeEnvironment | 1:40→84, 2:40→123, 3:20→63, 4:20→63, 5:80→206 |
| LinkinParkEnvironment | 1:2→3, 2:16→8, 3:20→20, 4:20→20, 5:1→4 |
| MonstercatEnvironment | 1:8→13, 2:7→12, 3:5→6, 4:5→6, 5:15→21 |
| NiceEnvironment | 1:8→9, 2:40→44, 3:11→15, 4:11→13, 5:14→18 |
| OriginsEnvironment | 1:4→4, 2:60→65, 3:6→8, 4:6→9, 5:2→4 |
| PanicEnvironment | 1:2→7, 2:62→67, 3:7→8, 4:7→8, 5:8→16 |
| RocketEnvironment | 1:13→18, 2:4→9, 3:7→8, 4:7→8, 5:7→17 |
| SkrillexEnvironment | 1:8→7, 2:66→66, 3:23→22, 4:23→23, 5:66→68, 6:24→23, 7:24→23 |
| TimbalandEnvironment | 1:20→25, 2:20→25, 3:10→15, 4:14→19, 5:8→15 |
| TriangleEnvironment | 1:10→12, 2:60→65, 3:11→13, 4:11→14, 5:12→16 |

The max index is often greater than the entry count: the runtime lists hold more lights than Chroma names (e.g. Default
group 1: 10 ids → indices up to 15). So the tables pin both **count** (at least max+1) and **order**.

PS4 environments without a table (as on PC): Multiplayer, Gaga, Weave, Pyro, EDM, TheSecond, Lizzo, TheWeeknd,
RockMixtape, Dragons2, Panic2, Queen, LinkinPark2, TheRollingStones, Lattice, DaftPunk, HipHop, Collider, Britney,
Monstercat2, Metallica. CustomMaps lists "Origins" among the environments the PS4 lacks for some maps (step 10) while
`OriginsEnvironment` is in the PS4 list (step 2). Presumably those maps name it differently. **Unconfirmed**; check
which serialized name they use.

### 3.3 Can the PS4 order be checked statically?

Only partly. The scene hierarchies could be extracted from the PC and PS4 environment bundles (AssetRipper or similar)
and the order of `LightWithIdMonoBehaviour` / `LightWithIds` components per `_ID` compared. But the index is made at run
time (enable/Start order, injection, `LightWithIds` contents, objects the PS4 build may disable for performance), so a
static match doesn't prove the runtime order. **Use a runtime check:**

- **Dump (plugin debug setting, e.g. `dumpLightIds = 1`):** once per gameplay scene, after lights have registered (first
  `BeatmapCallbacksController` update after song time > 0.5 s, or a few frames after `LightSwitchEventEffect.Start`
  0x1C8BC90), find the `LightWithIdManager` (from any LightSwitchEventEffect +0x70). For each `lightsID` 0..500 with a
  non-null list, write: environment serialized name, lightsID, count, the event types whose `LightSwitchEventEffect` uses it
  (`Object.FindObjectsOfType`), then one line per index with the class name, GameObject hierarchy path (MonoBehaviour,
  or the parent `LightWithIds` + position in its list for `LightWithId`), world position rounded to 0.1, and
  `activeInHierarchy`. File: `/data/beatsaber/chroma/lights/<EnvironmentSerializedName>.tsv`, and a summary line in the
  klog.
- **Check 1 (no PC needed):** for each table group, PS4 count ≥ max index + 1 and every table index < count. It catches
  missing or extra lights at the end of a list (the most likely PS4 difference). Log `OK` / `MISMATCH` per group.
- **Check 2 (order):** the same dump on PC 1.40.x (a ~50-line BSIPA plugin or UnityExplorer on Siggi's modded PC), then
  a Node script that diffs the two TSVs per group by path and position. For a group whose order differs, the plugin can
  ship a per-environment remap (PS4 index for PC index, matched by path and position) applied after Chroma's table.
- Environments: run one level per table environment (23), e.g. with a tiny generated map per environment, or any library
  map that uses it.

## Unconfirmed / to check on the console

- `CreateTransformedBeatmapData` runs on the main thread (log `pthread_self` against the main thread's). Same for the
  `LoadBeatmapDataAsync` caller.
- PS4 default of `screenDisplacementEffects` (whether wall merging hits custom levels by default).
- JSON float parsing equals `JsonUtility`'s for beats (count unmatched records).
- Slice NoteData path for chains (the delegate target behind `ProcessSliderData`'s `call [rax+0x18]`).
- Light registration order on PS4 against Chroma's tables (§3.3); "Origins" naming.
- Which `flag3` CJD's `FixV2_6_0AndEarlierDefaultEnvironmentEvents` uses (CJD inserts the default events for v2 only
  conditionally; vanilla PS4 always does when `flag2` is false). Not read in detail.
