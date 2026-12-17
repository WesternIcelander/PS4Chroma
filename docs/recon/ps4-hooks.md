# Chroma on PS4: hook points (recon, 2026-12-17)

What PC Chroma (Heck/Chroma, colors only) patches, and where that lands in the PS4 build
(CUSA12878 patch 2.04, `Il2cppUserAssemblies.prx`). All addresses are VAs (dump RVAs) from
`Analysis/CUSA12878-2.04/il2cpp/redux`; resolve by name at runtime, these are cross-checks.

Method: class/field layout from `il2cpp.cs`; code from `CustomMaps/tools/disasm.js`, with the
`lea rdi,[rip+X]; call 0x340010` icall-resolve strings read from the PRX (VA + 0x4000);
direct callers found by scanning the whole PRX for `E8`/`E9 rel32` to the VA. "No direct callers" means
no rel32 call/jmp; the method may still run via vtable, interface, delegate or Unity message (noted
per row). Nothing was run on the console: everything here is static analysis.

Status legend:
- **hookable**: real function, reached on the path that matters (direct call, vtable, delegate or Unity message).
- **inlined-into X**: the body was copied into X; a detour on the method never runs on that path. Hook X.
- **differs**: exists, but PS4 code or signature differs from what Chroma patches.
- **missing**: not in the PS4 build.
- **(unconfirmed)**: inferred, not checked in disasm or on the console.

## Main findings

1. **`ColorManager` is fully inlined.** `ColorForType(ColorType)` 0x1B9C140, `ColorForType(EnvironmentColorType,bool)`
   0x1B9C090, `ColorForSaberType` 0x1B9C180, `EffectsColorForSaberType` 0x1B9C1A0, `GetObstacleEffectColor` 0x1B9C330,
   `SetColorScheme` 0x1B9C080: **zero direct callers each**. Every user reads `colorManager->_colorScheme (+0x10)` and
   the colour fields directly (e.g. `ColorNoteVisuals::HandleNoteControllerDidInit` at 0x1B679A8..0x1B679ED reads
   scheme+0x34/+0x3C or +0x44/+0x4C). Chroma's key trick (prefix on `ColorManager.ColorForType` during
   `SpawnNoteCutEffect` / `HandleNoteDidStartJump` to substitute the note's colour) **cannot work by hooking**.
   Workaround: in a pre-hook of the caller, temporarily write the colour into the live `ColorScheme`
   (`_saberAColor` +0x34 / `_saberBColor` +0x44) and restore it in the post-hook (single-threaded main loop).
   ColorScheme (Main, TypeDefIndex 18185) layout: `_saberAColor` 0x34, `_saberBColor` 0x44, `_obstaclesColor` 0x54,
   `_environmentColor0` 0x68, `_environmentColor1` 0x78, `_environmentColorW` 0x88, `_supportsEnvironmentColorBoost` 0x98,
   `_environmentColor0Boost` 0x9C, `_environmentColor1Boost` 0xAC, `_environmentColorWBoost` 0xBC.
2. **`MaterialPropertyBlockController.ApplyChanges` (0x19AC010) and `MaterialPropertyBlock.SetColor` are inlined
   everywhere** (no direct callers; callers resolve the icalls `MaterialPropertyBlock::SetColorImpl_Injected(System.Int32,UnityEngine.Color&)`
   and `Renderer::Internal_SetPropertyBlock(UnityEngine.MaterialPropertyBlock)` themselves). Not a problem for Chroma: it
   only *calls* these. Their bodies exist and are callable: `ApplyChanges` 0x19AC010, `MaterialPropertyBlock.SetColor(int,Color)`
   0x2E11CD0, `GetColor(int)` 0x2E11F80 (UnityEngine.CoreModule), or call the icalls via `resolve_icall`.
3. **`BombNoteController.Init` is inlined into `BasicBeatmapObjectManager.ProcessNoteData`** (0x1B51E90: bomb path spawns from the
   bomb pool, then calls `NoteController::Init` 0x1B63310 directly at 0x1B52113). Hook `NoteController.Init` (or
   `BeatmapObjectManager.AddSpawnedNoteController` 0x1B59140) for bombs.
4. **`NoteCutCoreEffectsSpawner.SpawnBombCutEffect` is inlined into `HandleNoteWasCut`** (0x1C76130 calls
   `BombExplosionEffect::SpawnExplosion` itself at 0x1C7624E). Bomb debris skip: hook `SpawnExplosion` with the note taken
   from a `HandleNoteWasCut` pre-hook.
5. **Ring rotation: `TrackLaneRingsRotationEffect.AddRingRotationEffect` is inlined into the spawner's `HandleBeatmapEvent`**;
   `TrackLaneRing.SetPosition`/`SetDestRotation` are 2-store leaf functions inlined everywhere. Chroma replaces these handlers
   wholesale anyway, so: replace `HandleBeatmapEvent` and call `AddRingRotationEffect` (body intact, 0x1C9FCC0) or write the
   ring fields directly.
6. **`LightSwitchEventEffect.SetupTweenAndSaveOtherColors` is inlined** (no callers). `SetColor` (0x1C8C5D0) is a
   `jmp LightWithIdManager::SetColorForId` thunk reached only through the tween's `Action<Color>`; `HandleColorChangeBeatmapEvent`
   calls `SetColorForId` directly. Hook `SetColorForId` or the handlers, not `SetColor`.
7. Saber colouring needs a workaround: `SetSaberGlowColor.SetColors` / `SetSaberFakeGlowColor.SetColors` and
   `SaberTrail.Setup` have no callers (inlined into `SaberModelController.InitColor`/`Init`).
8. Everything else Chroma patches for colours exists on PS4 with the PC 1.40.6 signature and is hookable.

PC 1.40.6 decompile gaps: `HMRendering.dll` is not decompiled (`LightWithIdManager`, `MaterialPropertyBlockController`,
`ParametricBoxFrameController`, `ParametricBoxFakeGlowController`, `LightWithIdMonoBehaviour`, `LightWithIds`,
`TubeBloomPrePassLight`); the `Tweening` assembly (`ColorTween`, `TweeningManager`) is not either. PS4-vs-PC comparison for those
rows is from the dump and Chroma's own use only.

## Notes, bombs, chains (colour)

| PC patch / call target | PS4 method | VA | Status | Notes |
|---|---|---|---|---|
| `GameNoteController.Init` postfix (`NoteObjectColorize.NoteColorize`) | `GameNoteController::Init(NoteData, in NoteSpawnData, NoteVisualModifierType, float, float)` | 0x1B68100 | hookable | Same signature as PC. Called directly from `BasicBeatmapObjectManager::ProcessNoteData` 0x1B5202B/0x1B5208B. Calls `NoteController::Init` at 0x1B6837F, so a postfix runs after `ColorNoteVisuals` (as on PC). |
| `BurstSliderGameNoteController.Init` postfix (chains) | `BurstSliderGameNoteController::Init(NoteData, in NoteSpawnData, NoteVisualModifierType, float)` | 0x1B65330 | hookable | Called from `ProcessNoteData` 0x1B52187. Chain links carry `ColorNoteVisuals` like normal notes. |
| `BombNoteController.Init` postfix | `BombNoteController::Init(NoteData, in NoteSpawnData)` | 0x1B632B0 | **inlined-into `BasicBeatmapObjectManager::ProcessNoteData`** 0x1B51E90 | Body is `get_noteData`-ish vcall + `jmp NoteController::Init`, but nothing calls it. Hook `NoteController::Init` 0x1B63310 (direct calls from Basic/Tutorial/Multiplayer `ProcessNoteData` and all `*NoteController::Init`) and filter by class, or `BeatmapObjectManager::AddSpawnedNoteController` 0x1B59140. |
| (base) `NoteController.Init` | `NoteController::Init(NoteData, in NoteSpawnData, float, float, bool, bool)` | 0x1B63310 | hookable | Fires `INoteControllerDidInitEvent.HandleNoteControllerDidInit` on its listeners (interface dispatch via `0x2B7040` + `call [rax]`, 0x1B63539). |
| colour set: `ColorNoteVisuals` (Chroma reads `_materialPropertyBlockControllers`, writes `_noteColor`, MPB `_Color` + `ApplyChanges`) | `ColorNoteVisuals::HandleNoteControllerDidInit(NoteControllerBase)` | 0x1B677A0 | hookable | No direct callers; reached via the interface event from `NoteController::Init` (method pointer referenced twice in data). `ColorForType` inlined (0x1B679A8..). Sets arrow/circle `Renderer::set_enabled`, then per MPB controller: inlined `SetColorImpl_Injected` (`_colorId`, `_noteColor` with alpha `_defaultColorAlpha`) and `Renderer::Internal_SetPropertyBlock`. Fields: `_defaultColorAlpha` 0x20, `_noteController` 0x28, `_materialPropertyBlockControllers` 0x30, `_colorManager` 0x48, `_noteColor` 0x58; static `_colorId`. Recolour after it (post-hook or from `GameNoteController.Init` post) the way `NoteColorizer.Refresh` does. |
| `MaterialPropertyBlockController` | `ApplyChanges()` | 0x19AC010 | inlined everywhere; body callable | Fields `_renderers` 0x20, `_materialPropertyBlock` 0x28 (lazily created; inlined callers call `MaterialPropertyBlock::CreateImpl()` when null). |
| `BombColorizer` (MPB `_SimpleColor` + `_Color` on the bomb's child `MaterialPropertyBlockController`) | no PS4 method to hook; write MPB from `NoteController::Init` post | — | needs workaround | Bomb prefab's MPB controller / `_SimpleColor` property: **(unconfirmed)**, depends on the PS4 bomb prefab. |
| `NoteController.ManualUpdate` prefix, `NoteFloorMovement.ManualUpdate` postfix, `NoteJump.ManualUpdate` transpiler | `NoteController::ManualUpdate()` 0x1B66320 (virtual, no direct callers), `NoteFloorMovement::ManualUpdate()` 0x1B6EDB0, `NoteJump::ManualUpdate()` 0x1B70210 | — | hookable | Only for track/path colour animation (`_track`, `_animation`); out of scope now. Both movement methods are called directly from `NoteMovement::ManualUpdate` (0x1B6B2F8, 0x1B6B3C8). A transpiler-style mid-function insert in `NoteJump` is not possible; a post-hook recomputing the jump progress would be. |
| Mirrored notes `MirroredNoteController<T>.UpdatePositionAndRotation` postfix | `MirroredNoteController\`1[System/Object]::UpdatePositionAndRotation()` (shared by `<INoteMirrorable>`/`<IGameNoteMirrorable>`) | 0x186E930 | hookable (unconfirmed which variant runs) | No direct callers (called from `Update` 0x186E750 or inlined there; not checked). A fully-shared variant exists at 0x186F9B0. Reflections only appear in environments with mirrors. |

## Arcs (sliders)

| PC patch / call target | PS4 method | VA | Status | Notes |
|---|---|---|---|---|
| `SliderController.Init` postfix (sets `_initColor`) | `SliderController::Init(LengthType, SliderData, in SliderSpawnData, float, float)` | 0x1C53690 | hookable | Direct call from `BasicBeatmapObjectManager::ProcessSliderData` 0x1B52615. `ColorForType` inlined; result stored in `_initColor` (0xE4). Init then builds the MPB through `SliderShaderHelper::SetInitialProperties` 0x1C5D370 and `SliderShaderHelper::UpdateMaterialPropertyBlock` 0x1C570B0 (both real calls). Fields: `_sliderIntensityEffect` 0x38, `_sliderMovement` 0x48, `_colorManager` 0x58, `_sliderData` 0xB0, `_initColor` 0xE4. |
| `SliderController.ManualUpdate` postfix (animated colour) | `SliderController::ManualUpdate()` | 0x1C56690 | hookable | `Update` 0x1C56680 is `jmp ManualUpdate`; also called from `BeatmapObjectManager::AddSpawnedSliderController` 0x1B5987D. Re-reads `initColor` each frame via `SliderShaderHelper::UpdateMaterialPropertyBlock`, so writing `_initColor` in the Init post-hook is enough (as on PC, takes effect on the next update; or call `UpdateMaterialPropertyBlock` once). `SliderController::UpdateMaterialPropertyBlock(float)` 0x1C55150 has no callers (inlined). |

## Walls (obstacles)

| PC patch / call target | PS4 method | VA | Status | Notes |
|---|---|---|---|---|
| `ObstacleController.Init` postfix | `ObstacleController::Init(ObstacleData, in ObstacleSpawnData)` (virtual) | 0x1B75460 | hookable | Called through the vtable (`call [rax+0x1A8]` in `BasicBeatmapObjectManager::ProcessObstacleData` 0x1B51DE6) and directly from `MultiplayerConnectedPlayerObstacleController::Init`. Reads `_colorManager` (0x60) obstacles colour inline into `_color` (0xDC), then calls `StretchableObstacle::SetAllProperties` at 0x1B75903. |
| colour set (PC `StretchableObstacle.SetSizeAndColor`; 1.40.6 and PS4: `SetAllProperties`) | `StretchableObstacle::SetAllProperties(float, float, float, Color, float)` | 0x1C51C70 | hookable | No `SetSizeAndColor` in 1.40.6/PS4. Callers: `ObstacleController::Init`, `MirroredObstacleController::Mirror` 0x1B5F410, `OnValidate`. Calls `ParametricBoxFrameController::Refresh` 0x1999770 and `ParametricBoxFakeGlowController::Refresh` 0x1999000 (real calls), sets core MPB `_TintColor`/`_AddColor` via inlined `SetColorImpl_Injected` + `Internal_SetPropertyBlock`. Easiest recolour: pre-hook and replace the `Color` argument; or re-do `ObstacleColorizer.Refresh` after Init. Fields: `_addColorMultiplier` 0x30, `_obstacleCoreLerpToWhiteFactor` 0x34, `_materialPropertyBlockControllers` 0x50, `_obstacleFrame` 0x58, `_obstacleFakeGlow` 0x60. |
| `ParametricBoxFrameController.Refresh` (called by Chroma) | `Refresh()` | 0x1999770 | hookable / callable | `color` field 0x30. Also called from `OnEnable`, `SetSizeAndOffset`. |
| `ParametricBoxFakeGlowController.Refresh` (called by Chroma) | `Refresh()` | 0x1999000 | hookable / callable | `color` field 0x34. |
| `ObstacleController.GetPosForTime` postfix (animated colour) | `ObstacleController::GetPosForTime(float)` | 0x1B75B90 | hookable | Direct call from `ObstacleController::ManualUpdate` 0x1B58D23 (`Update` jmps to `ManualUpdate`). Track/path colour only: later. |
| Mirrored walls `MirroredObstacleController.UpdatePositionAndRotation` postfix | `UpdatePositionAndRotation()` | 0x1B74E00 | inlined-into `MirroredObstacleController::Update` 0x1B74AA0 **(likely)** | No direct callers and not virtual. Initial colour comes through `Mirror` 0x1B5F1C0 → `SetAllProperties` (hookable there). |
| `ObstacleSaberSparkleEffectManager.Update` prefix (replaces it; sparkle colour = hit wall's colour) | `ObstacleSaberSparkleEffectManager::Update()` | 0x1C79560 | hookable, needs reimplementation | Same as PC: `IntersectSaberWithObstacles(Saber, List, ref bool, ref Pose)` 0x1C79D90 (static, direct calls) does not return the hit wall, which is why Chroma reimplements the loop. On PS4 the effect's `color` setter 0x1C79450 has no callers (inlined into `Start`); callable. Cheaper option: before the original `Update`, find the hit wall yourself and set the effect colour. Low priority. |

## Note effects, debris, spawn effect

| PC patch / call target | PS4 method | VA | Status | Notes |
|---|---|---|---|---|
| `NoteCutCoreEffectsSpawner.SpawnNoteCutEffect` prefix/postfix (sets colour override for `ColorForType`) + transpiler (debris skip) | `SpawnNoteCutEffect(in NoteCutInfo, NoteController, int, int)` | 0x1C76340 | hookable; colour override **differs** | 3 direct calls from `HandleNoteWasCut` 0x1C76130. `ColorForType` is inlined (reads `_colorManager` 0x50 → scheme +0x34/+0x44 at 0x1C76432..), so the PC prefix on `ColorManager` does nothing. Workarounds: (a) ColorScheme swap around the call; (b) hook the two consumers below. |
| ↳ sparkles colour | `NoteCutParticlesEffect::SpawnParticles(Vector3, Vector3, Vector3, float, Vector3, Color32, int, int, float)` | 0x1C6C1D0 | hookable | Direct call 0x1C766C3. Colour arrives as a `Color32` argument: replace it in a pre-hook. |
| ↳ debris colour (`NoteDebris.Init` reads `ColorForType`) | `NoteDebris::Init(ColorType, ...14 args)` | 0x1B6C930 | hookable | Direct calls from `NoteDebrisSpawner::SpawnDebris` 0x1C77E41/0x1C78009. Colour from its own `_colorManager` (0x50), written with inlined `SetColorImpl_Injected` into `_materialPropertyBlockController` (0x30) MPB. Recolour in a post-hook (MPB `_colorID` static +0x04) or ColorScheme swap. |
| debris skip (`DebrisSpawnerSkip`, replaces `SpawnDebris` call) | `NoteDebrisSpawner::SpawnDebris(GameplayType, Vector3, Vector3, float, Vector3, Vector3, Quaternion, Vector3, ColorType, float, Vector3)` | 0x1C76DD0 | hookable | Calls: `SpawnNoteCutEffect` 0x1C76A95, `MultiplayerConnectedPlayerEffectsSpawner` 0x1CC4FB4. No `NoteController` argument: take it from a `SpawnNoteCutEffect` pre-hook. |
| `NoteCutCoreEffectsSpawner.SpawnBombCutEffect` transpiler (bomb debris skip) | `SpawnBombCutEffect(in NoteCutInfo, NoteController)` | 0x1C76C90 | **inlined-into `HandleNoteWasCut`** 0x1C76130 | No callers. Hook `BombExplosionEffect::SpawnExplosion(Vector3)` 0x1C62D60 (direct calls 0x1C7624E, 0x1C76CB6) and get the note from a `HandleNoteWasCut` pre-hook (delegate target, no direct callers). |
| `BeatEffectSpawner.HandleNoteDidStartJump` prefix/postfix (colour) + transpiler (`hideNoteSpawnEffect` override) | `BeatEffectSpawner::HandleNoteDidStartJump(NoteController)` | 0x1C73CB0 | hookable; colour **differs** | No direct callers (event delegate). Bomb colour read from field `_bombColorEffect` 0x24 (PC trick of swapping the field works). Note colour from inlined `ColorForType` (`_colorManager` 0x38 → +0x34/+0x44): ColorScheme swap. `BeatEffect::Init` 0x1C62560 is inlined (no callers): colour goes to `SpriteRenderer::set_color_Injected` and the tube light. `hideNoteSpawnEffect`: `_initData` at 0x50 (bool, offset in InitData **unconfirmed**); flip/restore around the call, or skip the call to hide. |

## Sabers (Chroma colours the saber on cut via SiraUtil `SaberModelManager.SetColor`)

| PC patch / call target | PS4 method | VA | Status | Notes |
|---|---|---|---|---|
| saber colour (SiraUtil, not vanilla) | `SaberModelController::InitColor(SaberType)` | 0x1D16900 | callable, needs workaround | Called only from `SaberModelController::Init` 0x1D166C1 (which `SaberModelContainer::Start` jmps to). `SetSaberGlowColor::SetColors` 0x1D17AA0, `SetSaberFakeGlowColor::SetColors` 0x1D17880 and `SaberTrail::Setup` 0x21F9A00: no callers (inlined into `InitColor`/`Init`). To recolour: ColorScheme swap + call `InitColor`, plus write `SaberTrail._color` (0x4C) for the trail. Fields: `_saberTrail` 0x20, `_setSaberGlowColors` 0x28, `_setSaberFakeGlowColors` 0x30, `_saberLight` 0x38, `_colorManager` 0x40. **(unconfirmed on console)** |

## Lights (basic events, lightID, gradients, boost)

PC Chroma replaces `LightSwitchEventEffect` entirely: prefix on `Start` returning false, then its own
`ChromaLightSwitchEventEffect` registers beatmap callbacks and drives one `ChromaIDColorTween` per `ILightWithId`, calling
`ILightWithId.ColorWasSet` directly; `LightWithIdManager` patches keep registration order (lightID tables).

| PC patch / call target | PS4 method | VA | Status | Notes |
|---|---|---|---|---|
| `LightSwitchEventEffect.Start` prefix (skip original, create Chroma effect) | `LightSwitchEventEffect::Start()` | 0x1C8BC90 | hookable | Unity message. Builds `ColorTween(… SetColor …)`, `ForceOnUpdate`, and `AddBeatmapCallback<BasicBeatmapEventData>(HandleColorChangeBeatmapEvent, subtype)` / `<ColorBoostBeatmapEventData>(HandleColorBoostBeatmapEvent)` via `BeatmapCallbacksController::AddBeatmapCallback[Object]` 0xB06CC0. Fields: `_lightColor0..1` 0x20/0x28, `_highlightColor0..1` 0x30/0x38, boost variants 0x40..0x58, `_offColorIntensity` 0x60, `_lightOnStart` 0x64, `_lightsID` 0x68, `_event` 0x6C, `_lightManager` 0x70, `_beatmapCallbacksController` 0x78, `_tweeningManager` 0x80, `_colorManager` 0x88, `_colorTween` 0x90, `_usingBoostColors` 0xB8. |
| (PC `HandleBeatmapEvent`/`ProcessLightSwitchEvent`; 1.40.6 and PS4) `HandleColorChangeBeatmapEvent` | `HandleColorChangeBeatmapEvent(BasicBeatmapEventData)` | 0x1C8C1E0 | hookable | Delegate target, no direct callers. Same structure as PC: calls `GetNormalColor` / `GetHighlightColor` (real calls), `LightWithIdManager::SetColorForId` 0x1C8C2CF, `jmp CheckNextEventForFade`, `jmp TweeningManager::RestartTween` 0x28143B0. |
| boost | `HandleColorBoostBeatmapEvent(ColorBoostBeatmapEventData)` | 0x1C8CA20 | hookable | Delegate target. Swaps colours inline and calls `ColorTween.ForceOnUpdate` via vtable. |
| colours (for a light-wide override without full replacement) | `GetNormalColor(int, bool)` 0x1C8C8A0, `GetHighlightColor(int, bool)` 0x1C8C960 | — | hookable | 6+4 / 4 direct calls from `HandleColorChangeBeatmapEvent` and `CheckNextEventForFade` 0x1C8C5F0. Overriding their return value gives event-wide `_color` (not per-lightID). |
| `SetColor` | `SetColor(Color)` | 0x1C8C5D0 | thunk | `jmp SetColorForId`; only reached via the tween's `Action<Color>`. `SetupTweenAndSaveOtherColors` 0x1C8C060: **inlined** (no callers). |
| `LightWithIdManager.SetColorForId` prefix (allow null lights) | `SetColorForId(int, Color)` | 0x19A21E0 | hookable | Many direct callers (LightSwitchEventEffect, LightColorGroupEffect, LightGroup, MenuLightsManager, fire effects…). Body: `_colors[id] = color`, loop `_lights[id]`, interface calls `isRegistered` / `ColorWasSet`. Needed only if Chroma's null-slot unregister scheme is copied. |
| `LightWithIdManager.RegisterLight` prefix (own registration + table index) | `RegisterLight(ILightWithId)` | 0x19A6D40 | hookable | Called (jmp) from `LightWithIdMonoBehaviour::OnEnable/RegisterLight/Start/SetLightId`, `LightWithIds::RegisterForColorChanges`. Fields: `_lights` 0x28 (`List<ILightWithId>[]`), `_colors` 0x30 (`Color?[]`), `_lightsToUnregister` 0x38, `_didChangeSomeColorsThisFrame` 0x40. |
| `LightWithIdManager.UnregisterLight` prefix | `UnregisterLight(ILightWithId)` | 0x19A71B0 | hookable | Callers: `LightWithIdMonoBehaviour::OnDisable/SetLightId`, `LightWithIds::UnregisterFromColorChanges`. |
| `LightWithIdManager.LateUpdate` (task list; not patched by Chroma) | `LateUpdate()` | 0x19A6A50 | hookable | Processes `_lightsToUnregister`, fires `didChangeSomeColorsThisFrameEvent`. Candidate per-frame tick for our own tweens. |
| `ILightWithId.ColorWasSet` (Chroma calls it per light) | interface; implementors e.g. `LightWithIdMonoBehaviour` (abstract, 18 subclasses: `TubeBloomPrePassLightWithId`, `MaterialLightWithId`, `SpriteLightWithId`, …), `LightWithIds.LightWithId::ColorWasSet` 0x19A3A80 (virtual, 6 subclasses) | — | callable | No virtual-dispatch helper in the bridge: find the method on the object's class (`bridge_object_class` + `class_get_method_from_name`, walking parents) and cache by class. `LightWithIdMonoBehaviour`: `_ID` 0x20, `_isRegistered` 0x30. |
| `ColorTween` / `SongTimeTweeningManager` (Chroma subclasses ColorTween) | `Tweening.ColorTween` ctor 0x2813390, `GetValue` 0x2813460; `TweeningManager::RestartTween` 0x28143B0, `ResumeTween` 0x2814520, `KillAllTweens` 0x2814540 | — | exist | A C port cannot subclass; run our own per-light tweens from a per-frame hook (`BeatmapCallbacksController::ManualUpdate` or `LightWithIdManager::LateUpdate`). |
| `LightColorGroupEffect` (v3 light groups) | `HandleColorChangeBeatmapEvent(LightColorBeatmapEventData)` 0x1C82A40, `GetColor` (virtual) 0x1C834A0, `SetColor(float)` 0x1C830E0, `UseBoostColors` 0x1C83280 | — | hookable | **Not patched by Chroma** (it colours only basic events). Listed for completeness. |
| `ParticleSystemEventEffect.Start` postfix / `HandleBeatmapEvent` prefix (skip, Chroma drives particles from the light colorizer) | `Start()` 0x1C90300, `HandleBeatmapEvent(BasicBeatmapEventData)` 0x1C90C90, `RefreshParticles()` 0x1C90700 | — | hookable; `RefreshParticles` inlined | `Start` is a Unity message, `HandleBeatmapEvent` a delegate target (registered at 0x1C90430). `RefreshParticles` has no callers (inlined into `Start`/`HandleBeatmapEvent`; still callable). Fields: `_lightColor0..` 0x20..0x38, `_colorEvent` 0x44, `_particleSystem` 0x48, `_offColor` 0x5C, `_highlightValue` 0x6C, `_afterHighlightColor` 0x70, `_highlightColor` 0x80, `_particleColor` 0xA8. |

## Rings and laser rotation (Chroma event extras: speed, direction, step, prop, lockPosition, nameFilter…)

| PC patch target | PS4 method | VA | Status | Notes |
|---|---|---|---|---|
| `TrackLaneRingsRotationEffectSpawner.HandleBeatmapEvent` prefix (replace) | `HandleBeatmapEvent(BasicBeatmapEventData)` | 0x1CA0390 | hookable | Delegate target (registered in `Start` 0x1CA0240). **`AddRingRotationEffect` is inlined into it** (calls `SpawnRingRotationEffect` 0x1CA0010 itself). Fields: `_trackLaneRingsRotationEffect` 0x20, `_beatmapEventType` 0x28, `_rotation` 0x2C, `_rotationStep` 0x30, `_rotationStepType` 0x34, `_rotationPropagationSpeed` 0x38, `_rotationFlexySpeed` 0x3C, `_random` 0x48. |
| `TrackLaneRingsRotationEffectSpawner.Start` prefix (create ChromaRingsRotationEffect, disable vanilla) | `Start()` | 0x1CA0240 | hookable | Unity message. |
| `TrackLaneRingsRotationEffect.AddRingRotationEffect` prefix | `AddRingRotationEffect(float, float, int, float)` | 0x1C9FCC0 | **inlined-into spawner `HandleBeatmapEvent`** | No direct callers. Since the spawner handler is replaced anyway, the C port drives its own ring rotation (or calls this body, which is intact). |
| `TrackLaneRingsRotationEffect.FixedUpdate` prefix (skip) | `FixedUpdate()` | 0x1C9FD90 | hookable | Unity message. Fields: `_trackLaneRingsManager` 0x20, `_activeRingRotationEffects` 0x38. `TrackLaneRing::SetDestRotation` 0x1C9E9E0 = stores `_destRotZ` 0x28, `_rotationSpeed` 0x2C (inlined everywhere; write fields). |
| `TrackLaneRingsPositionStepEffectSpawner.HandleBeatmapEvent` transpiler (step, speed) | `HandleBeatmapEvent(BasicBeatmapEventData)` | 0x1C9F9A0 | hookable (replace whole) | 0x59-byte leaf: picks `_minPositionStep` 0x2C / `_maxPositionStep` 0x30 by `sameTypeIndex` (event +0x30) parity, writes `ring._destPosZ` (+0x38) = step·i and `_moveSpeed` (+0x3C) = `_moveSpeed` 0x34 for every ring in `_trackLaneRingsManager(0x20)._rings(+0x40)`. `SetPosition` inlined. Reimplement in C with Chroma's step/speed. |
| `LightRotationEventEffect.HandleBeatmapEvent` prefix (replace) | `HandleBeatmapEvent(BasicBeatmapEventData)` | 0x1C8B9E0 | hookable | Delegate target. Fields: `_event` 0x20, `_rotationVector` 0x24, `_rotationSpeedMultiplier` 0x30, `_random` 0x48, `_transform` 0x50, `_startRotation` 0x58, `_rotationSpeed` 0x68. Uses `Transform::Rotate` 0x2E778B0 (real call), `Behaviour::set_enabled` icall. |
| `LightPairRotationEventEffect.HandleBeatmapEvent` prefix/postfix, `UpdateRotationData` prefix | `HandleBeatmapEvent` 0x1C89DC0, `UpdateRotationData(int, RotationData, float, float)` 0x1C8A3B0 | — | hookable | `UpdateRotationData` direct call 0x1C89FD5: the compiler merged PC's two call sites (L: `_rotationDataL`, offsets as is; R: `_rotationDataR`, offsets negated at 0x1C89FCA) into one call, so it runs for both sides as on PC. Fields: `_eventL` 0x20, `_eventR` 0x24, `_rotationDataL` 0x70, `_rotationDataR` 0x78. |
| `MovementBeatmapEventEffect.FixedUpdate` / `HandleBeatmapEvent` prefixes (step, speed) | `FixedUpdate()` 0x1C98EA0, `HandleBeatmapEvent` 0x1C99190 | — | hookable (unconfirmed) | Unity message / delegate target; not disassembled. |

## General hook points

| Purpose | PS4 method | VA | Status | Notes |
|---|---|---|---|---|
| per-frame tick for gradients/tweens | `BeatmapCallbacksController::ManualUpdate(float songTime)` | 0x1B53630 | hookable | `jmp` from `BeatmapCallbacksUpdater::LateUpdate` 0x1B54F1C; also `StandardLevelGameplayManager` start. |
| own event callbacks (alternative to hooking each effect) | `BeatmapCallbacksController::AddBeatmapCallback[Object](float, BeatmapDataCallback<object>, int[])` | 0xB06CC0 | callable | Shared generic used by all effects; would need a delegate built with `bridge_new_delegate`. |
| object spawn | `BeatmapObjectSpawnController::HandleNoteDataCallback` 0x1B5C480, `HandleObstacleDataCallback` 0x1B5C780, `HandleSliderDataCallback` 0x1B5CA60 | — | hookable | Delegate targets. |
| object spawn (after Init) | `BeatmapObjectManager::AddSpawnedNoteController` 0x1B59140, `AddSpawnedObstacleController` 0x1B58110, `AddSpawnedSliderController` 0x1B596A0 | — | hookable | Direct calls from `BasicBeatmapObjectManager::Process*Data`. Good single place to apply all object colours (covers bombs). |
| `BeatmapCallbacksController::TriggerBeatmapEvent` | 0x1B53C80 | — | hookable | Not needed for colours. |

## Not colour-related (skipped)

EnvironmentEnhancement / `EnvironmentComponent/*` (`ParametricBoxController.Refresh`, `TrackLaneRing.FixedUpdateRing/LateUpdateRing/Init`,
`TrackLaneRingsManager.Start`, `BeatmapObjectsAvoidance.Update`, `SceneDecoratorContext.Initialize`), `SavedEnvironmentLoading`,
`ZenModeWalls/*`, `Animation/*`. `TrackLaneRing` and `TrackLaneRingsManager` exist on PS4 (0x1C9E770…, 0x1C9EA80…) if needed later.

## Open points

- Bomb prefab MPB / `_SimpleColor` on PS4, `BeatEffectSpawner.InitData.hideNoteSpawnEffect` offset, mirrored note/wall
  update path: check on the console or in the dump before implementing.
- Light ID tables (`LightIDTableManager`, Chroma's per-environment JSON) assume PC registration order; PS4 environments may
  register lights differently or have fewer lights **(unconfirmed)**.
- The detour's minimum prologue size versus the small thunks (`LightSwitchEventEffect.SetColor` 0x20 bytes, ring setters
  0x10 bytes): hook their callers instead (listed above).
