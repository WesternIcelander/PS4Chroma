# CLAUDE.md

Chroma for Beat Saber on PS4 (CUSA12878, patch 2.04): a GoldHEN plugin, like Chroma on PC, that applies the colors custom maps set per note, light event and wall (`_customData._color` in v2 beatmaps, `customData.color` in v3/v4). The maps are loaded by the CustomMaps plugin (`../CustomMaps`, submodule `external/CustomMaps`); about 370 maps in the test library use Chroma, e.g. Respectless. Environment changes (moving, duplicating, hiding objects) come later if at all (decision of Siggi, 2026-12-17; see step 15 in `../CustomMaps/PLAN.md`).

- Register the "Chroma" capability with CustomMaps (`custommaps_register_capability`, found with `custommaps_find`), so maps that require Chroma start without CustomMaps' missing-mod prompt.
- CustomMaps already applies SongCore's per-difficulty color schemes (`_colorLeft` etc.); that stays in CustomMaps.
- Reference: the PC Chroma source (Aeroluna/Chroma, part of Heck) and SongCore.

## Rules

- Python is not installed on this machine. Write helper scripts in Node (or PowerShell).
- In Git Bash, prefix `docker` commands with `MSYS_NO_PATHCONV=1`, or bind-mount paths get mangled.
- The IL2CPP bridge, the detour and the Dockerfile live in the shared repo `goldhen-il2cpp-bridge`: submodule `external/goldhen-il2cpp-bridge`, working copy `../Shared` (also used by CustomMaps and FPFCMode; see its README.md and how `../CustomMaps` builds with `docker/build.sh SHARED=../Shared`). Edit and commit in `../Shared`, then move the submodule (`git submodule update --remote`) and commit that here. Keep it free of project-specific code, and run its host test (`tests/host/run.sh`) after changing `hook.c`.
- Use only the `CUSA12878-patch0` files from `../GameDump/` for analysis. The `app0` files are the v1.00 base game. Decompiled PC sources (1.40.6) are in `../Analysis/`.
- **The plugin must not depend on FPFCMode** (`../FPFCMode`, a first-person testing aid). It may depend on CustomMaps (the mod menu of CustomMaps step 14, capabilities, reload): anyone modding Beat Saber on PS4 has it. Without CustomMaps it must still load and do nothing harmful (log and stay idle).
- Talk to CustomMaps only through `external/CustomMaps/src/custommaps.h` (prx exports found with `custommaps_find`, and files under `/data/beatsaber/custommaps/`). If CustomMaps needs a new interface, add it in `../CustomMaps` (its own repo, plan and rules), then move the submodule here.
- Commit when a step of the plan is complete, with a message naming the step, then push (push `../Shared` first if the submodule moved). Create a `PLAN.md` with the steps first and agree it with Siggi.
- On the console (PS4 MCP tools): if the game crashes, do not `app_quit` it. Empty `/data/GoldHEN/plugins.ini` (`[CUSA12878]` only), read the klog and ask Siggi before restoring it. Quit test levels once checked; do not play them to the end.
- Custom scores must never be uploaded to PSN.
