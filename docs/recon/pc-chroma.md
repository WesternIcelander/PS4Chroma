# PC Chroma 2.9.20: what it does (colors only)

Source: `Analysis/Heck` at commit 7a0a9cf (Chroma 2.9.20 per `Chroma/Chroma.csproj:15`, Heck 1.7.14).
Paths below are relative to `Analysis/Heck/` unless they start with `CJD/` (CustomJSONData 2.6.8, decompiled
with ilspycmd into `Analysis/PC-1.40.8-mods/CustomJSONData/`) or `PC/` (vanilla PC 1.40.6 in `Analysis/PC-1.40.6/`).
The build targets the newest game (`!PRE_V1_37_1`, `LATEST`); `#if PRE_V1_37_1` branches are ignored here.

Chroma's game-side patches are almost all SiraUtil **Affinity** patches (`[AffinityPatch]`), which are only live
while their class is bound in the player container. Binding is decided per level in
`Chroma/Installers/ChromaPlayerInstaller.cs` from three Heck modules (section 1). "Patch" below means Affinity patch
unless stated otherwise.

---

## 1. Activation

### 1.1 Heck modules

Chroma registers three Heck modules (`Chroma/Installers/ChromaAppInstaller.cs:32-34`):

| Module id | Priority | LoadType | Depends | Defined in |
|---|---|---|---|---|
| `Chroma` (FeaturesModule) | 3 | Active (has condition) | `ChromaColorizer`, `ChromaEnvironment` | `Chroma/HeckImplementation/Modules/FeaturesModule.cs:15` |
| `ChromaEnvironment` | 2 | Active (has condition) | `ChromaColorizer` | `Chroma/HeckImplementation/Modules/EnvironmentModule.cs:18` |
| `ChromaColorizer` | 0 | Passive | `Heck` | `Chroma/HeckImplementation/Modules/ColorizerModule.cs:7` |

The Chroma data deserializer (the thing that reads `customData`) is attached to `ChromaColorizer`
(`ColorizerModule.cs:9`); it is enabled exactly when that module is (`Heck/Services/Module/ModuleManager.cs:299-304`).

How Heck decides (`Heck/Services/Module/ModuleManager.cs`):
- Activation runs once per level start, as a Harmony prefix on `StandardLevelScenesTransitionSetupDataSO.Init`
  (`Heck/HarmonyPatches/ModuleActivator/StandardModuleActivator.cs:31-48`; mission/multiplayer have their own activators).
  It receives the `BeatmapKey`, so it is **per difficulty**.
- Requirements/suggestions are `_requirements` / `_suggestions` (string arrays) from the **difficulty's info.dat
  `_customData`** (`ModuleManager.cs:129-141`, via `CJD/CustomJSONData/DictionaryExtensions.cs:30-37`). If the level is
  null, all modules are disabled (`ModuleManager.cs:142-145, 207-211`).
- Modules are processed in descending priority (`ModuleManager.cs:183-196`). An Active module runs its condition; a
  Passive module is only enabled if another module depends on it (`ModuleManager.cs:214-240`). Dependencies are
  initialised first with `depended = true` (`ModuleManager.cs:259-276`). Enabling a module enables its deserializer
  and its Harmony patcher (`ModuleManager.cs:293-311`).

### 1.2 The `Chroma` (Features) condition

`FeaturesModule.Condition` (`FeaturesModule.cs:38-81`):
- `requirement` = difficulty `_requirements` contains `"Chroma"` → **always active**, even if the player set
  "Disable Chroma Events" (`:72-75`). (But with that setting on, the `"Chroma"` capability is deregistered from SongCore,
  `Chroma/Plugin.cs:57-64`, `Chroma/Settings/Config.cs:62-83`, so SongCore treats such maps as unplayable; the module
  logic itself does not block them.)
- Otherwise active if (`_suggestions` contains `"Chroma"` **or** legacy override **or** saved-custom-environment with
  `UseChromaEvents`) **and** "Disable Chroma Events" is off (`:77-80`).
- Legacy detection (`:56-57`): `_requirements` or `_suggestions` contains `"Chroma Lighting Events"`. In this build
  Chroma does **not** scan the events for RGB values ≥ 2000000000 (that scan only exists in the `PRE_V1_37_1` branch,
  `:59-61`); the comment at `:50-54` admits maps without the capability are missed.
- No version check: v2 and v3 beatmaps are treated the same by the condition.

### 1.3 Consequences

- Features active ⇒ ChromaColorizer and ChromaEnvironment are also active (dependencies).
- ChromaEnvironment can also be active **without** Features: if `ForceMapEnvironmentWhenV3` matches, or a saved custom
  environment is selected (`EnvironmentModule.cs:116-166`). Then ChromaColorizer is active too (dependency) but the
  Features-only patches are not bound and `ChromaLightSwitchEventEffect` ignores all customData
  (`Chroma/Lighting/ChromaLightSwitchEventEffect.cs:453`).
- When Features is active and "Disable Environment Enhancements" is off, the Environment module sets
  `OverrideEnvironmentSettings = null` (`EnvironmentModule.cs:123-139`): **a Chroma map always plays in its own
  environment**, ignoring the player's environment override.
- What gets bound (`ChromaPlayerInstaller.cs`):
  - ChromaColorizer active (`:39-78`): all colorizer managers, `LightIDTableManager`, `LightWithIdRegisterer`,
    `LightColorizerInitialize` (replaces every `LightSwitchEventEffect`), `ParticleColorizerInitialize`,
    `NoteEffectsColorize`, `ObstacleEffectsColorize`, mirror trackers, `ObjectInitializer`.
  - Features active (`:80-104`): `ObjectColorize`, `NoteObjectColorize` (i.e. reading per-object colors), all event
    chromafiers (rings, lasers, movement), `BeatEffectSpawnerSkip`, `DebrisSpawnerSkip`, `ChromaGradientController`,
    custom events.
  - Always (`:128-129`): zen-mode-wall patches (controlled by a setting).
- Net effect for a port: **map colors are applied only when the difficulty lists "Chroma" in `_requirements` or
  `_suggestions`** (or "Chroma Lighting Events"), subject to the setting for suggestions.

### 1.4 v4 beatmaps / v4 info.dat

- CustomJSONData 2.6.8 only "customifies" the v2 and v3 loaders: `CJD/CustomJSONData.HarmonyPatches/ConvertersCustomify.cs`
  patches `BeatmapDataLoaderVersion3.*Converter.Convert` (`:79-140`) and `BeatmapDataLoaderVersion2_6_0AndEarlier.*`
  (`:142-188`); `BeatmapDataLoaderV3Customify.cs` creates `CustomBeatmapData` only in the v3 loader. There is no patch on
  `BeatmapDataLoaderVersion4` (`PC/DataModels/BeatmapDataLoaderVersion4/BeatmapDataLoader.cs:69` creates a plain
  `BeatmapData`). A grep for `version4`/`Version4` in all of Heck finds nothing.
- Heck deserializes only if the beatmap is a `CustomBeatmapData`; otherwise every deserializer gets empty data
  (`Heck/HarmonyPatches/PatchedPlayerInstaller.cs:51-85`, `Heck/Services/Deserialize/DeserializerManager.cs:190-200`).
- So **a v4 beatmap gets no Chroma colors on PC**, even if the module is active (all `Resolve` calls fail, events have no
  Chroma data).
- Info.dat: CustomJSONData customifies only `CustomLevelLoader.CreateBeatmapLevelFromV3`/`CreateBeatmapLevelDataFromV3`
  (the v2-format info.dat path) (`CJD/CustomJSONData.HarmonyPatches/CustomLevelLoaderCustomify.cs:46-63`). For a v4
  info.dat, `GetBeatmapCustomData` returns an empty `CustomData` (`DictionaryExtensions.cs:30-37`), so Heck sees no
  requirements and Chroma Features stays off. (Inferred from the code paths; not tested in game.)

---

## 2. Settings

Two kinds: IPA config properties (stored by BSIPA's generated config, normally `UserData/Chroma.json` — file name by
BSIPA convention, unconfirmed) and five of them also exposed as Heck "settable settings" a map can ask to change.
All booleans default to `false` (C# default; no initialisers in `Config.cs:52-111`). `CustomEnvironment` defaults to null.

| Config property | UI text (Chroma tab in gameplay setup, `Settings/modifiers.bsml`) | Effect | Read by |
|---|---|---|---|
| `ChromaEventsDisabled` | "Disable Chroma Events" (`modifiers.bsml:13`) | Deregisters SongCore capability `"Chroma"` (`Config.cs:62-83`, `Plugin.cs:57-64`); Features module only activates through a hard requirement (`FeaturesModule.cs:72-80`). | `Plugin.cs:57`, `FeaturesModule.cs:80` |
| `NoteColoringDisabled` | "Disable Note Coloring" (`:12`) | Skips custom colors on color notes and chain links (`NoteObjectColorize.cs:61-64`) and all animated object colors (it stops recording the current note, `:133-136`). Bombs, walls and arcs are still colored. | `Chroma/HarmonyPatches/Colorizer/NoteObjectColorize.cs:61,133` |
| `EnvironmentEnhancementsDisabled` | "Disable Environment Enhancements" (`:10`) | Environment module does not force the map environment; materials/environment changes skipped. | `EnvironmentModule.cs:124`, `EnvironmentEnhancement/MaterialsManager.cs:63`, `HarmonyPatches/SavedEnvironmentLoading.cs:65,122,177` |
| `ForceZenWallsEnabled` | "Force Zen Mode Walls" (`:15`) | Keeps walls in Zen Mode and disables head-wall collision there. Not colors. | `HarmonyPatches/ZenModeWalls/*.cs` |
| `CustomEnvironmentEnabled` | "Use Custom Environment" (`:5`) | Use a saved environment JSON. Environment enhancement. | `EnvironmentModule.cs:145`, `FeaturesModule.cs:47`, `SavedEnvironmentLoading.cs`, `MaterialsManager.cs:68` |
| `CustomEnvironment` (string) | "Custom Environment" dropdown (`:7`) | Which saved environment. | `EnvironmentEnhancement/Saved/SavedEnvironmentLoader.cs:37` |
| `ForceMapEnvironmentWhenChroma` | (config file only) | Force map environment when Chroma is active. | `EnvironmentModule.cs:116` |
| `ForceMapEnvironmentWhenV3` | (config file only) | Force map environment when the environment is not in the "basic" (v2-lighting) list. | `EnvironmentModule.cs:117-118` |
| `PrintEnvironmentEnhancementDebug` | (config file only) | Debug logging (incl. light-ID table registration). | `Lighting/LightIDTableManager.cs:168,191`, `EnvironmentEnhancementManager.cs`, `DuplicateInitializer.cs:184` |

Map-settable (Heck SettingsSetter, from difficulty `_customData._settings._chroma.<key>`, the player is prompted):
`_disableChromaEvents`, `_disableEnvironmentEnhancements`, `_disableNoteColoring`, `_forceZenModeWalls`,
`_useCustomEnvironment` (`Config.cs:27-49`; generic reader in `Heck/SettingsSetter/SettingsSetterViewController.cs:112, 367-378`).

For a colors-only port the relevant ones are **Disable Chroma Events** and **Disable Note Coloring**.

---

## 3. Beatmap versions and keys

### 3.1 How customData reaches Chroma

- v2 (`_version` < 3.0.0, `CJD/CustomJSONData/VersionExtensions.cs:21-24`): CustomJSONData parses `_customData` on
  `_notes`, `_obstacles`, `_events`, `_sliders`, `_waypoints` and the root (`CJD/.../Version2_6_0AndEarlierCustomBeatmapSaveData.cs:120-396`).
  Bombs are `_notes` with `_type` 3 and become `CustomNoteData` via `CreateCustomBombNoteData` (`ConvertersCustomify.cs:142-151`).
- v3: `customData` on `colorNotes`, `bombNotes`, `obstacles`, `sliders`, `burstSliders`, `waypoints`,
  `basicBeatmapEvents`, `colorBoostBeatmapEvents`, BPM events, root (`CJD/.../Version3CustomBeatmapSaveData.cs:205-613`).
  Light event box groups (`lightColorEventBoxGroups` etc.) carry no Chroma data; Chroma never reads them (grep for
  `EventBox`/`LightColorBeatmapEventData` in Chroma: no hits outside environment code).
- v4: none (section 1.4).
- Chain links: the game creates their `NoteData` at spawn time; CustomJSONData gives them the parent burst slider's
  `customData` (`CJD/.../BurstSliderSpawnerCustomify.cs:16-31`) and Heck copies the slider's Chroma data onto each link
  (`Heck/HarmonyPatches/BurstSliderDataRegisterer.cs:37-70`, `ChromaNoteData.Copy`, `CustomDataTypes.cs:93-96`). The chain
  head is the ordinary color note at that position (`PC/BeatmapCore/BeatmapObjectsInTimeRowProcessor.cs:221`).
- Per-object `v2` flag comes from the object's `version` (`CustomDataDeserializer.cs:163, 238`).

Value parsing (`CJD/.../CustomData.cs:152-190`, `CJD/CustomJSONData/JsonExtensions.cs:185-245`): JSON integers become
`long`, decimals `double`; numeric `Get<T>` converts with `Convert.ChangeType`. Enum strings are parsed with
case-sensitive `Enum.Parse`, so an unknown easing/lerpType name throws, and the whole object's Chroma data is dropped
with a log line (`CustomDataDeserializer.cs:165-172`).

**Color** (`CJD/.../CustomData.cs:88-96`): an array `[r, g, b]` or `[r, g, b, a]`, read as floats, alpha defaults to 1.
No clamping, no 0–255 handling; values are used as-is (Unity `Color`, nominally 0–1; > 1 passes through).

### 3.2 Keys per object kind

| Object | v2 key (in `_customData`) | v3 key (in `customData`) | Type / default | Source |
|---|---|---|---|---|
| Color note, bomb, arc, chain | `_color` | `color` | color / none | `CustomDataTypes.cs:114`, `CustomDataDeserializer.cs:268-271` |
| Obstacle | `_color` | `color` | color / none | `CustomDataTypes.cs:114` |
| Note, bomb, arc, chain (not obstacles) | `_disableSpawnEffect` (true = hide) | `spawnEffect` (true = show) | bool / null = game default | `CustomDataTypes.cs:78`: reads `spawnEffect` first in **both** versions, else `!_disableSpawnEffect` |
| Note, bomb, arc, chain | `disableDebris` (no underscore, read in both) | `disableDebris` | bool / null | `CustomDataTypes.cs:79` |
| Note/obstacle/arc (animation, out of scope) | `_animation._color`, `_track` | `animation.color`, `track` | point definition / track | `CustomDataTypes.cs:115-121` |

Basic events (`ChromaEventData`, `CustomDataTypes.cs:131-186`):

| Meaning | v2 key | v3 key | Type / default |
|---|---|---|---|
| Light color | `_color` | `color` | color / none |
| Legacy RGB (v2 beatmap only) | event `_value` ≥ 2000000000 | – | see 3.3 |
| Light IDs | `_lightID` | `lightID` | integer **or** array of numbers; a non-integer scalar (e.g. `1.0`) is ignored (`:176-185`) |
| Propagation ID (deprecated) | `_propID` | – (v2 only) | int or array (`:146`) |
| Gradient (deprecated) | `_lightGradient` `{ _duration, _startColor, _endColor, _easing }` | – (v2 only) | duration float (beats) default 0; colors default white; easing default `easeLinear` (`:163-174`) |
| Easing | `_easing` | `easing` | Heck `Functions` name (`Heck/Animation/Easings.cs:10-44`, e.g. `easeLinear`, `easeOutCubic`) / null (`:148`) |
| Lerp type | `_lerpType` | `lerpType` | `"RGB"` or `"HSV"` / null (`:149`, enum `ChromaLightSwitchEventEffect.cs:16-20`) |
| Ring name filter | `_nameFilter` | `nameFilter` | string (`:151`) |
| Ring/laser direction | `_direction` | `direction` | int (`:152`) |
| Ring counter-spin | `_counterSpin` | – (v2 only) | bool (`:153`) |
| Ring reset | `_reset` | – (v2 only) | bool (`:154`) |
| Ring step / zoom step / movement step | `_step` | `step` | float (`:155`) |
| Ring propagation | `_prop` | `prop` | float (`:156`) |
| Ring/laser/zoom speed | `_speed`, fallback `_preciseSpeed` | `speed` | float (`:157`) |
| Ring rotation | `_rotation` | `rotation` | float degrees (`:158`, `Heck/HeckController.cs:24,37`) |
| Ring multipliers | `_stepMult`, `_propMult`, `_speedMult` | – (v2 only, 1 in v3) | float, default 1 (`:159-161`) |
| Laser lock | `_lockPosition` | `lockRotation` | bool, default false (`:150`, `ChromaController.cs:36,70`) |

Color boost events: no Chroma keys. Beatmap root: nothing color-related. Root keys Chroma reads are environment
enhancement (`_environment`/`environment`, `_materials`/`materials`) and custom events (`AssignFogTrack` v2,
`AnimateComponent` v3) (`CustomDataDeserializer.cs:39-146`). Info.dat difficulty: `_requirements`, `_suggestions`,
`_settings` (sections 1, 2). SongCore's `_colorLeft` etc. are not read by Chroma.

### 3.3 Legacy Chroma 1 RGB events (v2 only)

`Chroma/Lighting/LegacyLightHelper.cs`:
- Built only for v2 beatmaps (`CustomDataDeserializer.cs:154-158`).
- Every basic event with `value >= 2000000000` (`LegacyLightHelper.cs:10,16`) is recorded per event type with its
  time and color `rgb = value - 2000000000; r = (rgb>>16)&255, g = (rgb>>8)&255, b = rgb&255`, divided by 255,
  alpha 1 (`:51-58`).
- For every event of that type, if it has no `_color`, its color is the **last** legacy color whose time ≤ the
  event's time (`:33-49`, `CustomDataTypes.cs:140-144`). So a legacy RGB event colors all following events of its
  type until the next RGB event; the RGB event itself also gets that color.
- The RGB event is still dispatched as a light event: Chroma sets the colorizer color, then `Refresh` matches no
  `case` for such a value (`ChromaLightSwitchEventEffect.cs:234-317`), so the lights do not change, but the tween's
  `PreviousEvent` becomes the RGB event (`:214`), which makes later soft refreshes (boost) do nothing for those lights.
- Only effective when Features is active, which needs the `"Chroma Lighting Events"` capability or `"Chroma"` (1.2).

---

## 4. Semantics per feature

### 4.1 Association of data with game objects

- `CustomDataDeserializer` builds dictionaries keyed by object identity: `BeatmapObjectData → ChromaNoteData/ChromaObjectData`
  for every `CustomNoteData` (incl. bombs), `CustomSliderData` (arcs and chains) and `CustomObstacleData`
  (`CustomDataDeserializer.cs:230-266`), and `BasicBeatmapEventData → ChromaEventData` for **every** basic event
  (`:148-173`). `DeserializedData.Resolve` looks objects up by reference (`Heck/Services/Deserialize/DeserializedData.cs:109-148`).
  Because every object gets an entry (with `Color = null` if no key), `Resolve` succeeds for every object of a
  custom beatmap.
- Chain links are added at spawn time (`BurstSliderDataRegisterer.cs:37-48`).
- Each pooled game object (note/bomb/obstacle/arc controller) gets one colorizer when the pool creates it, via Heck's
  object initializer (`Chroma/HeckImplementation/ObjectInitializer.cs:303-324`, `Heck/HarmonyPatches/ObjectInitializer.cs:170-255`).
  Colorizers live in `Dictionary<controller, colorizer>`.
- `ObjectColorizer.Color = custom ?? global (API) ?? original` (`Chroma/Colorizer/ObjectColorizer.cs:9`).
  `Colorize(null)` clears the custom color, so a pooled object is reset to the default on its next spawn.

### 4.2 Patch list (every Affinity/Harmony target in HarmonyPatches/, Colorizer/, Lighting/)

| Patch class (file) | Target type.method | Kind | What it does | Bound when |
|---|---|---|---|---|
| `LightColorizerInitialize` (`HarmonyPatches/Colorizer/Initialize/LightColorizerInitialize.cs:15-21`) | `LightSwitchEventEffect.Start` | prefix, skips original | Creates a `ChromaLightSwitchEventEffect` instead; vanilla light handling never subscribes. | Colorizer |
| `LightWithIdRegisterer` (`…/LightWithIdRegisterer.cs:51-72`) | `LightWithIdManager.SetColorForId` | prefix, replaces | Same as vanilla but tolerates null list entries and skips unregistered lights. | Colorizer |
| `LightWithIdRegisterer` (`:74-80`) | `LightWithIdManager.UnregisterLight` | prefix, replaces | Only marks the light unregistered; **never removes it from the list**, so indices stay stable. | Colorizer |
| `LightWithIdRegisterer` (`:82-143`) | `LightWithIdManager.RegisterLight` | prefix, replaces (not in menu scenes) | Appends the light to `_lights[lightId]` (index = previous count), registers it with the light's `ChromaLightSwitchEventEffect` (which gives it its own tween), optionally adds a light-ID table key for new lights, sets initial color. | Colorizer |
| `ParticleColorizerInitialize` (`…/ParticleColorizerInitialize.cs:15-27`) | `ParticleSystemEventEffect.Start` (postfix), `.HandleBeatmapEvent` (prefix, skip) | | Particle systems follow the light colorizer of their event type (`Colorizer/ParticleColorizer.cs`). | Colorizer |
| `NoteEffectsColorize` (`HarmonyPatches/Colorizer/NoteEffectsColorize.cs:20-43`) | `BeatEffectSpawner.HandleNoteDidStartJump` | prefix + postfix | Spawn flash: for color notes, makes `ColorManager.ColorForType` return the note's Chroma color during the call; for bombs replaces `_bombColorEffect` with bomb color, alpha 0.5. (The prefix's `__state` is not `ref`, so the bomb field is never restored; harmless since it is set every time.) | Colorizer |
| `NoteEffectsColorize` (`:45-57`) | `NoteCutCoreEffectsSpawner.SpawnNoteCutEffect` | prefix + postfix | Same override for cut particles and debris of color notes. | Colorizer |
| `NoteEffectsColorize` (`:59-76`) | `ColorManager.ColorForType(ColorType)` | prefix | Returns the override color while one of the two calls above is running. | Colorizer |
| `ObstacleEffectsColorize` (`HarmonyPatches/Colorizer/ObstacleEffectsColorize.cs:62-101`) | `ObstacleSaberSparkleEffectManager.Update` | prefix, replaces | Reimplements it; sparkle color = wall color with HSV value forced to 1. | Colorizer |
| `MirroredNoteChromaTracker` (`HarmonyPatches/Mirror/MirroredNoteChromaTracker.cs:17-45`) | `MirroredNoteController<INoteMirrorable>` and `<IGameNoteMirrorable>.UpdatePositionAndRotation` | postfix | Mirror notes/bombs copy the followed object's color every frame. | Colorizer |
| `MirroredObstacleChromaTracker` (`…/MirroredObstacleChromaTracker.cs:15-20`) | `MirroredObstacleController.UpdatePositionAndRotation` | postfix | Same for walls. | Colorizer |
| `NoteObjectColorize` (`HarmonyPatches/Colorizer/NoteObjectColorize.cs:45-54`) | `BombNoteController.Init` | postfix | `BombColorizer.Colorize(data.Color)`. | Features |
| `NoteObjectColorize` (`:56-70`) | `GameNoteController.Init`, `BurstSliderGameNoteController.Init` | postfix | `NoteColorizer.Colorize(data.Color)` unless note coloring disabled. | Features |
| `NoteObjectColorize` (`:72-139`) | `NoteFloorMovement.ManualUpdate` (postfix), `NoteJump.ManualUpdate` (transpiler), `NoteController.ManualUpdate` (prefix) | | Per-frame track/path color animation (tracks; out of scope). | Features |
| `ObjectColorize` (`HarmonyPatches/Colorizer/ObjectColorize.cs:28-36`) | `ObstacleController.Init` | postfix | `ObstacleColorizer.Colorize(data.Color)`. | Features |
| `ObjectColorize` (`:38-83`) | `ObstacleController.GetPosForTime` | postfix | Animated wall color (tracks). | Features |
| `ObjectColorize` (`:85-93`) | `SliderController.Init` | postfix | `SliderColorizer.Colorize(data.Color)` (arcs). | Features |
| `ObjectColorize` (`:95-128`) | `SliderController.ManualUpdate` | postfix | Animated arc color (tracks). | Features |
| `BeatEffectSpawnerSkip` (`HarmonyPatches/BeatEffectSpawnerSkip.cs:33-59`) | `BeatEffectSpawner.HandleNoteDidStartJump` | transpiler | Per-note override of `hideNoteSpawnEffect` from `spawnEffect`/`_disableSpawnEffect`. | Features |
| `DebrisSpawnerSkip` (`HarmonyPatches/DebrisSpawnerSkip.cs:60-140`) | `NoteCutCoreEffectsSpawner.SpawnNoteCutEffect`, `.SpawnBombCutEffect` | transpilers | Skips `NoteDebrisSpawner.SpawnDebris` / `BombExplosionEffect.SpawnExplosion` when `disableDebris` is true. | Features |
| `RingRotationChromafier` (`HarmonyPatches/Events/RingRotationChromafier.cs:25-110`) | `TrackLaneRingsRotationEffectSpawner.HandleBeatmapEvent` | prefix, replaces | Ring rotation with Chroma keys (4.10). | Features |
| `RingRotationChromafier` (`:112-124`) | `TrackLaneRingsRotationEffectSpawner.Start` | prefix | Creates a `ChromaRingsRotationEffect` and disables the vanilla effect. | Features |
| `RingRotationChromafier` (`:126-148`) | `TrackLaneRingsRotationEffect.FixedUpdate` (skip), `.AddRingRotationEffect` (reroute) | prefixes | Vanilla ring effect replaced by `Lighting/ChromaRingsRotationEffect.cs` (float propagation). | Features |
| `RingStepChromafier` (`HarmonyPatches/Events/RingStepChromafier.cs:51-77`) | `TrackLaneRingsPositionStepEffectSpawner.HandleBeatmapEvent` | transpiler | Ring zoom step/speed override. | Features |
| `LightRotationChromafier` (`HarmonyPatches/Events/LightRotationChromafier.cs:17-74`) | `LightRotationEventEffect.HandleBeatmapEvent` | prefix, replaces when data resolves | Laser speed/direction/lock. | Features |
| `LightPairRotationChromafier` (`HarmonyPatches/Events/LightPairRotationChromafier.cs:20-106`) | `LightPairRotationEventEffect.HandleBeatmapEvent` (prefix + postfix), `.UpdateRotationData` (prefix, replaces) | | Same for paired lasers. | Features |
| `MovementBeatmapChromafier` (`HarmonyPatches/Events/MovementBeatmapChromafier.cs:19-74`) | `MovementBeatmapEventEffect.FixedUpdate` (replaces), `.HandleBeatmapEvent` (prefix) | | `step` = target offset along the movement axis, `speed` = transition speed. | Features |
| Zen walls (`HarmonyPatches/ZenModeWalls/*.cs`) | `BeatmapDataZenModeTransform.CreateTransformedData`, `PlayerHeadAndObstacleInteraction.RefreshIntersectingObstacles`, `GameplayCoreInstaller.InstallBindings` | | Setting "Force Zen Mode Walls". | Always (App/Player) |
| `SavedEnvironmentLoading`, `EnvironmentComponent/*` | v2/v3 `BeatmapDataLoader.GetBeatmapDataFromSaveData`, `DefaultEnvironmentEventsFactory.InsertDefaultEvents`, `BloomFogEnvironment.OnEnable`, `SceneDecoratorContext.Initialize`, `TrackLaneRingsManager.Start`, `TrackLaneRing.FixedUpdateRing/Init/LateUpdateRing`, `ParametricBoxController.Refresh`, `BeatmapObjectsAvoidance.Update` | | Environment enhancement / saved environments only. | App / Environment |

`Colorizer/` and `Lighting/` contain no patches of their own; they are the classes the patches call.

### 4.3 Note color

- `NoteColorizer.Refresh` (`Colorizer/NoteColorizer.cs:123-145`): if the `ColorNoteVisuals` is active and the color
  differs from `_noteColor`, sets `ColorNoteVisuals._noteColor` and `_Color` in each of its
  `_materialPropertyBlockControllers`, **keeping the existing alpha** (map alpha ignored), then `ApplyChanges()`.
- Original color = `ColorManager.ColorForType(noteData.colorType)` (`:121`), i.e. the scheme color.
- Applied in a postfix of `GameNoteController.Init`, after vanilla has colored the note through its init event.
- Chain links (`BurstSliderGameNoteController`) use the same colorizer; their data is the chain's (4.1).
- Saber follows: on `noteWasCutEvent`, if the note's color type equals the saber type, the saber is set to the note's
  current Chroma color (or back to the original when the note has none) (`NoteColorizer.cs:30-33, 75-83`), alpha
  forced to 1 (`Colorizer/SaberColorizer.cs:25`), via SiraUtil `SaberModelManager.SetColor` (`:89`). Disabled if
  another mod binds `dontColorizeSabers`. **There is no map key for saber colors**; this is the only saber coloring.
- Spawn flash and cut effects/debris use the note's Chroma color (patch list). Sparkle color for walls in 4.6.

### 4.4 Bomb color

`BombColorizer` (`Colorizer/BombColorizer.cs:59-85`): original = renderer material `_SimpleColor`; refresh sets
`_SimpleColor` and `_Color` (full color incl. alpha) on the bomb's `MaterialPropertyBlockController`. Not affected by
"Disable Note Coloring". Spawn flash uses the bomb color with alpha 0.5.

### 4.5 Arc and chain color

- Arcs: `SliderColorizer.Refresh` sets `SliderController._initColor` (`Colorizer/SliderColorizer.cs:74-77`).
  Vanilla sets `_initColor` in `Init` and copies it into the shader each `ManualUpdate`
  (`PC/Main/SliderController.cs:199`, `PC/Main/SliderShaderHelper.cs:115`), so Chroma's postfix value is visible from
  the next update. Original = scheme color by `sliderData.colorType`. Mirrored arcs are not handled (comment `:56`).
- Chains: links are notes (4.3) with the chain's `color`. The chain head is a normal color note with its own `color`.

### 4.6 Wall color

`ObstacleColorizer.Refresh` (`Colorizer/ObstacleColorizer.cs:80-106`): sets `ParametricBoxFrameController.color`
(+ `Refresh()`), `ParametricBoxFakeGlowController.color` if present, and on every material property block of the
`StretchableObstacle`: `_AddColor = color * _addColorMultiplier` with alpha 0, `_TintColor = Lerp(color, white,
_obstacleCoreLerpToWhiteFactor)`. Original = `ColorManager.obstaclesColor`. Sparkles: wall color's hue/saturation
with value 1 (`ObstacleEffectsColorize.cs:82-83`).

### 4.7 Light event color

Chroma replaces every `LightSwitchEventEffect` with a `ChromaLightSwitchEventEffect` (`Lighting/ChromaLightSwitchEventEffect.cs`)
whenever ChromaColorizer is active. Structure:
- One `LightColorizer` per event type (`Colorizer/LightColorizer.cs:85-98`) holding 4 optional colors
  `[color0, color1, color0Boost, color1Boost]`; effective color per slot = map color ?? API global ?? original base
  color (`MultipliedColorSO._baseColor` or the `SimpleColorSO`) (`LightColorizer.cs:191-232`).
- The environment's multiplier stays: normal color = `Colorizer.Color[0|1] * _lightColorXMult` (boost:
  `[2|3] * boostMult`); highlight uses the highlight multipliers (`ChromaLightSwitchEventEffect.cs:82-89, 131-181`).
  White (`ColorW`, values 9–12) is never recolored (`:152-153, 178-179`).
- **One tween per light** (`ChromaIDColorTween`, `Lighting/ChromaIDColorTween.cs`), created when the light registers
  (`ChromaLightSwitchEventEffect.cs:409-433`); it writes directly to `ILightWithId.ColorWasSet` (`ChromaIDColorTween.cs:57-66`),
  not through `LightWithIdManager.SetColorForId`. Vanilla has one tween per effect.

Event handling, `BasicCallback` (`ChromaLightSwitchEventEffect.cs:446-516`), only with Features active:
1. Selection: `_propID` (v2) → propagation groups; else `lightID` → lights by ID (4.8); else all lights.
2. If `_lightGradient`: start gradient, color = its current value (`:481-488`).
3. If `color`: color = it, cancel any gradient of this type (`:490-495`).
4. If a color resulted: `Colorizer.Colorize(false, c, c, c, c)` — **all four slots of the whole event type** get the
   same color, without refreshing (`:497-500`). Else, if no gradient is running for this type, reset all four slots to
   default (`:502-505`).
5. Then `Refresh(hard: true, selectLights, event, easing, lerpType)` (`:515`).

So: **a color does not persist on its own**. Each event without `color` (and without a running gradient) resets the
type to the environment's colors. The colorizer color is per event type even when the event targets a `lightID`:
non-selected lights are not refreshed now, but pick up the new type color at their next refresh (their own next event,
boost change, gradient tick).

`Refresh` per selected light (`:183-407`), using the light's previous event (value v, floatValue f):
- `0` (off): kill tween; color = normal color0 with alpha `_offColorIntensity * f` (Chroma always uses color0;
  vanilla used the tween's current color) (`:236-252`). Then fade check.
- `1, 5, 9` (on) and `4, 8, 12` (transition values): kill tween; color = normal color with alpha × f (`:254-273`).
  Then fade check.
- `2, 6, 10` (flash): from highlight×f to normal×f over **0.6 s**, easing = event's `easing` ?? `easeOutCubic`,
  lerp = `lerpType` ?? RGB (`:275-294`).
- `3, 7, 11, -1` (fade out): from highlight×f to normal with alpha `_offColorIntensity*f` over **1.5 s**, easing ??
  `easeOutExpo` (`:296-317`).
- Other values (incl. ≥ 2000000000): nothing.
- Fade check (`CheckNextEventForFadeBetter`, `:323-403`): find the next event of the same type **for this light**
  (with Features: from the per-lightID table built at load, `CustomDataDeserializer.cs:175-211`, keyed by the light's
  table ID, falling back to the next event without lightID; without Features: vanilla `nextSameTypeEventData`). If it
  has value 4/8/12 (`PC/BeatmapCore/BeatmapEventDataLightsExtensions.cs:65-72`), tween from the current color (or
  from the next color with alpha 0 if current is off; or the normal color if current is not a flash/fade) to the next
  event's color (its `color` × light multiplier, or the vanilla normal color if none; × its floatValue) between the two
  event times, with easing = **current event's** `easing` ?? `easeLinear` and its `lerpType` ?? RGB. Note the
  easing/lerpType used for a transition is taken from the event *before* the transition event.
- Boost (`ColorBoostBeatmapEventData`): toggles `_usingBoostColors` and soft-refreshes all lights (`:518-528`). Since a
  map color fills all four slots, boost only changes the multiplier on custom colors.
- Particle systems of the same type follow (`Colorizer/ParticleColorizer.cs:96-150`).
- Initial color of a newly registered light: normal color0, alpha `_offColorIntensity` unless `_lightOnStart`
  (`ChromaLightSwitchEventEffect.cs:413-417`).

### 4.8 lightID targeting

`LightColorizer.GetLightWithIds` (`Colorizer/LightColorizer.cs:321-335`): for each requested id,
`index = table[lightsID][id] ?? id`, then `Lights[index]` if it exists. `Lights` is `LightWithIdManager._lights[lightsID]`
(`:196-205`), i.e. the registration-order list. Out-of-range ids are skipped. Section 5 for the table.

`_propID` (v2, deprecated) (`LightColorizer.cs:236-362`): lights grouped by rounded world Z position, or by ring index
(`1000 + index`) for lights inside a `TrackLaneRing`; groups in dictionary insertion order; `_propID` n selects group n.

### 4.9 Gradients (`_lightGradient`, v2 only)

`ChromaGradientController` (`Lighting/ChromaGradientController.cs`): one gradient per event type. Start = event time
(seconds), duration = `60 * _duration / currentBpm` seconds (`:51-74`). Each frame (`Tick`, `:31-49`) it computes
`LerpUnclamped(start, end, ease(t))` and sets all four colorizer slots with a soft refresh of all lights; it removes
itself after the end. Canceled by a later event of the type with `color` or replaced by a new gradient. Events without
color during a gradient do not reset the color.

### 4.10 Rings

Ring rotation (`RingRotationChromafier.cs:29-110`), replacing vanilla entirely (vanilla
`PC/Main/TrackLaneRingsRotationEffectSpawner.cs:59-77`):
- `nameFilter`: only spawners whose GameObject name equals it (case-insensitive) react (`:56-63`).
- `direction`: 1 → angle offset `-rotation`, 0 (any other value) → `+rotation`; missing → random (`:65-75`).
- `_counterSpin`: invert direction for spawners whose name does not contain "Big" (`:77-84`).
- `_reset`: rotate by the spawner's default rotation with step 0, propagation 50, speed 50; ignores other keys (`:86-91`).
- Otherwise step = `step` ?? random step (by the spawner's step type), prop = `prop` ?? spawner propagation speed,
  speed = `speed` ?? flexy speed, rotation = `rotation` ?? spawner rotation; v2 multipliers applied (`:93-108`).
- Angle = first ring's destination angle ± rotation (`:150-164`). `ChromaRingsRotationEffect` advances `progressPos`
  by the (float) propagation speed per FixedUpdate and sets `ring[i].SetDestRotation(angle + i*step, speed)`
  (`Lighting/ChromaRingsRotationEffect.cs:47-73`); it also replays the effect's startup rotation (`:16-34`).
- Randomness uses `UnityEngine.Random`, not the game's seeded `System.Random`.

Ring zoom (`RingStepChromafier.cs:39-77`): `step` replaces the max/min position step; `speed` replaces `_moveSpeed`.

### 4.11 Lasers

`LightRotationEventEffect` (`LightRotationChromafier.cs:19-74`) and `LightPairRotationEventEffect`
(`LightPairRotationChromafier.cs:36-98`):
- Speed = `speed` (v2: `_speed` or `_preciseSpeed`) ?? event value; rotation speed = speed × 20 × direction.
- On/off is still decided by the integer event value (0 = off, > 0 = on).
- `direction` 0: left laser (event 12 / `_eventL`) −1, right +1; 1: the opposite; missing: random (single) or the
  vanilla-chosen direction (pair).
- `lockRotation` / `_lockPosition`: do not reset/randomise the current angle.
- For single lasers the start offset is `UnityEngine.Random.Range(0,180)` (vanilla uses its seeded random).

---

## 5. LightID tables

`Chroma/Lighting/LightIDTableManager.cs`:
- Each `Chroma/LightIDTables/<EnvironmentSerializedName>.json` is an embedded resource loaded at startup (`:64-93`).
  Format: `{ "<lightsID>": { "<chromaLightID>": <index>, ... }, ... }`. The outer key is the light group id
  (`LightSwitchEventEffect._lightsID`, the `LightWithIdManager` list index used by that event type); the inner map
  goes from the map's `lightID` to the index of the light in `LightWithIdManager._lights[lightsID]`.
  Example: `DefaultEnvironment.json` group 1: `1→9, 2→10, 3→13, …`.
- Per level, the table for `environmentInfo.serializedName` is copied (`:40-62`). No table → a default with empty
  groups 0–9 and a warning (`:17-29, 55-59`).
- Runtime index of a light: its position in `_lights[lightId]` when it registered. Chroma's `RegisterLight` replacement
  appends (`index = lights.Count`) and `UnregisterLight` never removes (`LightWithIdRegisterer.cs:74-143`), so the index
  is the registration order and is stable. Registration order comes from the vanilla light components' enable/start
  order (not analysed; the tables encode the observed order).
- Lookup (`:95-120`): `table[lightsID][id]`; if missing → null → `GetLightWithIds` uses `id` itself as the list index
  (`LightColorizer.cs:326`). So **without a table, `lightID` is the raw 0-based registration index**; with a table,
  ids outside the table are also raw indices.
- Reverse lookup (`:122-139`) gives each light's tween its Chroma id (`ChromaLightSwitchEventEffect.cs:424`), default
  0 without a table; it is used for the per-lightID "next event" lookup in fades.
- New lights from environment enhancement get keys: requested id (bumped until free) or max+1 (`:141-177`).

Environments with tables (23): BigMirror, Billie, BTS, CrabRave, Default, Dragons, FitBeat, GlassDesert, GreenDay,
GreenDayGrenade, Halloween, Interscope, Kaleidoscope, KDA, LinkinPark, Monstercat, Nice, Origins, Panic, Rocket,
Skrillex, Timbaland, Triangle (each `…Environment.json`). Groups per table:

| Table | groups: entries |
|---|---|
| BigMirror | 1:10 2:60 3:8 4:8 5:16 |
| Billie | 1:4 2:4 3:4 4:4 5:5 6:11 7:11 8:9 9:9 |
| BTS | 1:3 2:20 3:27 4:27 5:5 |
| CrabRave | 1:8 2:7 3:5 4:5 5:14 |
| Default | 1:10 2:60 3:11 4:11 5:14 |
| Dragons | 1:2 2:62 3:5 4:5 5:4 |
| FitBeat | 1:30 2:30 3:8 4:8 5:2 |
| GlassDesert | 1:6 2:8 3:10 4:10 |
| GreenDay | 1:16 2:60 3:6 4:6 5:3 |
| GreenDayGrenade | 1:16 2:60 3:6 4:6 5:5 |
| Halloween | 1:4 2:3 3:18 4:18 5:3 |
| Interscope | 1:3 2:3 3:3 4:3 5:3 6:7 7:7 |
| Kaleidoscope | 1:40 2:40 3:20 4:20 5:80 |
| KDA | 1:6 2:5 3:7 4:9 5:80 |
| LinkinPark | 1:2 2:16 3:20 4:20 5:1 |
| Monstercat | 1:8 2:7 3:5 4:5 5:15 |
| Nice | 1:8 2:40 3:11 4:11 5:14 |
| Origins | 1:4 2:60 3:6 4:6 5:2 |
| Panic | 1:2 2:62 3:7 4:7 5:8 |
| Rocket | 1:13 2:4 3:7 4:7 5:7 |
| Skrillex | 1:8 2:66 3:23 4:23 5:66 6:24 7:24 |
| Timbaland | 1:20 2:20 3:10 4:14 5:8 |
| Triangle | 1:10 2:60 3:11 4:11 5:12 |

Not covered: e.g. GagaEnvironment (in Chroma's "basic environments" list, `EnvironmentModule.cs:24-49`, but no table)
and all v3-lighting environments (Weave, Pyro, EDM, …). Whether the PS4 2.04 prefabs register lights in the same
order as PC is unconfirmed.

---

## 6. Coupling with environment enhancement and tracks (brief)

- **Light IDs** are shared with environment enhancement: `environment[].components.ILightWithId.{lightID,type}`
  re-registers lights under a new group/id (`EnvironmentEnhancement/Component/LightWithIdCustomizer.cs:32-101`);
  duplicated/geometry lights are appended with new table keys (`DuplicateInitializer.cs:81-87`, `GeometryFactory.cs:134`,
  `LightIDTableManager.cs:141-177`). The non-removing `UnregisterLight` exists for this.
- **Environment forcing**: Chroma maps force their own environment (1.3) — part of the Environment module, which
  Features depends on.
- **Tracks/animation colors**: `_animation._color` / `animation.color` and track `color` (animated by Heck
  `AnimateTrack`/`AssignPathAnimation`) recolor notes, bombs, walls and arcs per frame
  (`NoteObjectColorize.cs:96-127`, `ObjectColorize.cs:38-128`, `Animation/AnimationHelper.cs`). The value multiplies
  track color and path color.
- **Material colors** (`_materials`/`materials`, `MaterialColorAnimator`), fog (`AssignFogTrack` v2, `AnimateComponent`
  v3 with `BloomFogEnvironment`/`TubeBloomPrePassLight`) are environment features.
- Saved custom environments can inject default light events (`SavedEnvironmentLoading.cs:118-152`) and enable Chroma
  events (`FeaturesModule.cs:47-48`).

## Unconfirmed / not checked

- Exact IPA config file name (`UserData/Chroma.json`).
- v4 info.dat behaviour was inferred from code, not observed.
- Registration order of lights on PS4 versus the PC tables.
- `LightWithIdManager` source on PC 1.40.6 was not available in the decompiled tree (only the PS4 il2cpp dump
  declaration), so side effects of bypassing `SetColorForId` (e.g. `GetColorForId` users) were not checked.
