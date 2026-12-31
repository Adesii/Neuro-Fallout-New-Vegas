# Repository Guide

## Build and verification

- Initialize the SDK submodule with `git submodule update --init --recursive`. When bumping `libs/libneurosdk`, update `SDK_JSON_SHA256` in `tools/lib/env.sh` if `vendor/json.h` changed (it pins the Cloud json.h fallback).
- This is a 32-bit Windows DLL built on Linux with real MSVC over Wine; ordinary host CMake configurations are rejected. Portable entry point: `bash tools/build.sh Debug` (CMake 3.30+, x86 toolchain at `NEURO_FNV_MSVC_ROOT` or `/opt/msvc`).
- Use `just debug` for incremental Debug compilation and `just rebuild` for a clean-first Debug build. Both use `build/cloud/` without deleting the existing local build tree; override with `NEURO_FNV_BUILD_DIR`. `just release` builds Release.
- Supported CMake presets use the repository's Windows x86 MSVC toolchain. Do not substitute MinGW or host GCC for compiler verification.
- Set `FalloutNVNeuroPlugin` before configuring to deploy `neuro-fnv.dll` and its PDB after each build to `$FalloutNVNeuroPlugin/nvse/plugins`. The ESM is not deployed by CMake.
- `bash tools/test.sh [name-filter]` (or `just test`) builds and runs the host-side unit tests in `tests/` with the host compiler. They cover engine-independent logic only (action registry/window/set state machines, `ActionData`, `JsonSchema`, item query parsing, `ItemListing`, `ScopedState`) against a fake NeuroSDK transport in `tests/stubs/` and `tests/FakeNeuro.*`; they prove nothing about engine, menu or in-game behaviour. Add a test beside any change to that logic; new engine-free sources must be added to `tests/CMakeLists.txt` (configure fails for an unlisted `tests/*Tests.cpp`, and `tools/test.sh` warns about an unlisted source in `src/Combat`, `src/Context` or `src/Movement`).
- Deterministic in-game E2E tests live in `tools/e2e/` (`python3 -m tools.e2e.run --save e2e_empty_box`, `--list`, `--filter <name>`) and drive a real FNV instance over the opt-in `TestBridge` (`NEURO_FNV_E2E_PORT`) using the `FalloutNV.esm`-verified catalog and `build_scene(...)` in `tools/e2e/scene.py`. Whenever working on or completing a `todo/` item, feature, or bug fix whose behavior can plausibly be exercised deterministically in game, add or update a Tier 3 E2E test in `tools/e2e/` (reusing `e2e_empty_box` + dynamic spawning wherever possible, with FormIDs verified from `FalloutNV.esm`) just as host unit tests are added for engine-free logic. Validate harness/runner changes offline with `python3 -m unittest tools/e2e/test_runner_unit.py -v`; live execution still requires running against FNV.
- There are no CI checks or lint targets. Format changed C/C++ files with `clang-format -i <files>` (LLVM style, 120 columns), then build.
- For Cloud setup (Claude Code cloud and Codex Cloud), private menu data, optional compiler provisioning and environment configuration, read `docs/cloud-development.md`. Run `bash tools/cloud-setup.sh` (exit 0 ready, 3 degraded, 1 failed; `--exit-zero` always exits 0); offline readiness: `bash tools/cloud-setup.sh --check`. In Claude Code cloud a SessionStart hook runs `tools/ensure-env.sh`; where hooks do not run (multi-repo sessions, Codex), run `bash tools/ensure-env.sh --force` yourself. `tools/test.sh` needs the SDK's `libs/libneurosdk/vendor/json.h`.
- Cloud cannot run FNV or prove engine/menu behavior. After relevant changes, report evidence and checks actually run, unresolved assumptions, and a concrete manual in-game checklist. Compilation is not runtime verification; no mock engine or fabricated addresses to claim completion.

## Runtime architecture

- `src/plugin.cpp` owns `NVSEPlugin_Query`/`NVSEPlugin_Load`, interface acquisition, command registration, and the DirectInput hook. xNVSE's `kMessage_MainGameLoop` drives `NeuroSDK::MainLoop()`.
- `src/NeuroSDK.cpp` owns all libneurosdk polling/sending/message destruction. Each frame it copies incoming actions, runs `MenuHandler::Process()`, dispatches owned requests through `ActionRegistry`, then stops or processes Walker. `MenuHandler` handles UI/subtitle context and action execution lockout; `WalkerHandler` owns navigation, movement, and activation; `src/hooks/` supplies controlled DirectInput state.
- Walker policy (stuck window, recovery ladder, progress stall, reminder, pause notice, failure text) is engine-free in `src/Movement/WalkerLogic.*`; aim maths and the single height table in `src/Movement/AimLogic.*`. `WalkerHandler.cpp` only feeds them engine reads. The shared line-of-sight ray is `WorldUtils::HasLineOfSight`. Distances sent to Neuro go through `Units::FormatDistance` only.
- Raycast path check (todo 48, on by default; `NWalkerDetour 0` switches it off, `5` disables only the navmesh map): on each route search `WalkerHandler` sweeps the route ahead with rays and walks around an obstacle the navmesh does not know. The sweep, the search for the waypoint and the detour policy are engine-free in `src/Movement/PathProbe.*` (host-tested against a box world); `src/Debug/WalkerProbe.cpp` owns the Havok-ray `PathProbe::World`, the switch and the `NWalkerProbe` measuring command; `WorldUtils::CastRay` is the ray that also reports the reference, layer and normal of a hit. When an obstacle cannot be walked around, the engine pathfinder is asked again and again, each time told to avoid the navmesh triangles its last route used at the blockage (`Pathing::BuildPath`'s avoid spheres), until its route is ray-clear. When it has no other way, navmesh-map chain planning (todo 54: engine-free `src/Movement/NavChain.*`, engine adapter `src/utils/NavMeshMap.*`, `NWalkerMap` diagnostic) marks the blocked navmesh crossing and plans an alternate chain over `NavMeshInfoMap` for any walk, walking it leg by leg; if that finds no way (or is off), a quest walk falls back to hopping (`PathProbe::HopBudget`) and otherwise the walk fails as `Blocked`. Designs and unverified numbers: `docs/design/raycast-path-detours.md` and `docs/design/long-range-navmesh-map.md`.
- Navigation grid (todo 45, the path check's normal way round an obstacle): `src/Movement/NavGrid.*` is an engine-free grid of 32-unit cells whose steps are checked with `PathProbe::Sweep` and searched with A*; it samples only what a search reaches and remembers it per interior or worldspace. `WalkerHandler` uses it for the way round a blocked stretch of route before falling back to the pathfinder's rerouting; `NWalkerGrid` runs one search ahead of the player. Host tests share the box world in `tests/BoxWorld.hpp`. Design, what is not built (saving, sampling ahead) and the checks: `docs/design/custom-navigation-grid.md`.
- Walker debug mode (`NWalkerDebug` console command, todo 43): `src/Debug/WalkerOverlay.cpp` owns the command and a lazily installed Direct3D 9 Present hook that draws the route; `WalkerHandler` fills the capture only while it is on and never steers by it. Projection/clipping maths are engine-free in `src/Debug/OverlayMath.*`, route data/log/scene in `src/Movement/RouteDebug.*` (both host-tested).
- New features are on by default, with a switch to turn them off (designer, 2026-11-12). Do not ship a feature that has to be enabled from the console; debugging aids (`NWalkerDebug`, `NWalkerProbe`, `NWalkerGrid`, `NWalkerMap`) may be opt-in.
- `src/CachedScripts.hpp` compiles and caches script-only xNVSE calls at runtime. Define wrappers with `CREATE_PLUGINSCRIPT`; plugin commands use `DEFINE_NEURO_COMMAND_PLUGIN`/`REG_CMD` and receive an `N` prefix (`SendContext` becomes `NSendContext`).

## Neuro actions and menu automation

- Before adding or changing NeuroSDK actions, action windows, registration/forcing/results, JSON schemas, or menu-backed visual execution, invoke the `neuro-fnv-actions` skill (`.claude/skills/neuro-fnv-actions/SKILL.md`).
- Keep one concrete action module under `src/Actions/<scope>/`; keep menu observation/window ownership/frame-driven execution under `src/Menus/`. Do not embed raw JSON schemas: use `Actions::Json::JsonSchema` and validate incoming `ActionData` locally.
- Required successful window-action order is validate, revalidate, locally close/unregister the window, send `action/result`, then execute. Invalid forced actions send `success: false` and remain available for Neuro's retry.
- Action windows are client-only and visual menu execution must lock out window regeneration and Walker until actual completion. Do not infer menu-open state from retained engine singleton pointers; use top/active menu state.
- Neuro supports only one active action force. Preserve the process-wide force ownership guard in `src/Actions/ActionWindow.cpp` when adding independently forceable systems.

- Menus without automation yet are stubbed in `src/Menus/StubMenuHandler.cpp`: while one is open Neuro gets one `close_*` action and a context saying the rest is not implemented. When you implement a menu for real, give it its own handler and delete its table entry. Exit-control paths come from the private menu XML and are unverified in game; menus whose exit is handled in code (hacking, terminals, surgery, caravan), the level-up menu and blackjack are intentionally not stubbed.

### Menu inventory scopes

- Container looting/stowing (`ContainerHandler`, `src/Actions/Container/`) and Pip-Boy inventory (`PipBoyHandler`, `InventoryHandler`) have detailed rules in `.claude/rules/container-inventory.md` and `.claude/rules/pipboy-inventory.md`. They load automatically when you read files under the matching `src/` paths; read them explicitly before designing changes elsewhere.
- Shared item query/classification code lives in `src/Inventory/`; both rules apply there.

### Combat and VATS scope

- World combat (`CombatHandler`, `query_enemies`/`attack`/`stop_attack`/`open_vats`), the engine-free rules in `src/Combat/CombatLogic.*` (host-tested), and the VATS menu window (`Menus::VatsHandler`) have detailed rules in `.claude/rules/combat.md` and evidence, unverified assumptions and the manual checklist in `docs/combat.md`. The rule loads automatically for the matching paths.

## External plugin references

- Read `docs/reference-research.md` before researching unknown engine/menu behavior. Search the project and included NVSE/JG definitions first, then compatible reference implementations and private menu XML; prefer verified behavior over inference.
- `python3 tools/references.py setup` populates pinned public sources or reuses existing local roots. Read ignored `.references` for resolved roots; stable paths are `.reference-data/repos/` and optional `.reference-data/extracts/menus/`. Purpose/upstream/revision metadata lives in `tools/reference-manifest.json`.
- External repositories and private extracts are read-only research material, not editable project dependencies. Never reset/format them, commit copies, or commit copyrighted extracts, credentials, local configuration or binaries.
- Never invent engine addresses, layouts, offsets, menu IDs, control names or undocumented behavior. Match FNV 1.4.0.525 and distinguish source/XML-backed facts from assumptions needing runtime testing.
- Before copying or adapting code, inspect the exact source license/provenance; preserve required notices and credit the plugin, revision and source file. Public availability is not permission; no license or incompatible terms means no copying.

## Designing features from the Skyrim integration

- The Skyrim Neuro integration (`Neuro-Skyrim-Integration` in `tools/reference-manifest.json`) is the behavioral target for Neuro-facing features (context content, poking/hinting, timing, suppression rules). It was tested live on stream, so where it disagrees with neuro-sdk best-practice prose, Skyrim wins. The neuro-sdk API spec still decides what messages and fields are valid.
- It is an idea source only. Do not copy code or mirror its structure. Extract the behavior and the reasoning, then adapt it to this codebase's existing owners (`NeuroSDK.cpp`, `MenuHandler`, `ActionRegistry`, `WalkerHandler`, ...). Do not add a parallel system when an existing module can be extended.
- Before implementing a feature that has a Skyrim counterpart, invoke the `skyrim-feature-port` skill (`.claude/skills/skyrim-feature-port/SKILL.md`). Design notes go in `docs/design/<feature>.md`; raw ideas stay in `todo/` (see Task tracking).
- Skyrim's script-layer and event mechanisms do not carry over to xNVSE automatically. Mark every mechanism that needs an FNV-side equivalent as unverified until it is checked against project sources, NVSE/JG definitions or reference plugins.
- Scheduling and policy logic (cooldowns, suppression, rate limits, "is this worth sending") belongs in an engine-free module with host tests, like `src/Combat/CombatLogic.*`. Only the hooks that read game state touch the engine.

## Task tracking (`todo/`)

- One file per task under `todo/`; `todo/README.md` is the index and holds the full rules. The first line of each file is `Status: ...`.
- Lifecycle by folder: `todo/` (open or partly done) -> `todo/to_verify/` (implemented and committed, not yet run in game) -> `todo/archive/` (confirmed working in game by the designer).
- When you finish implementing a task, `git mv` it to `todo/to_verify/`, set `Status: to verify`, record what was built and what is unverified in its `Result` section, list any new/updated `tools/e2e` test command (`python3 -m tools.e2e.run --save e2e_empty_box --filter ...`) plus manual in-game checks there too, and update the tables in `todo/README.md`.
- Only move a task to `todo/archive/` after the designer says it works in game. A passing build or host test is not verification (see the Cloud rule above); never archive on your own judgement.
- Do not delete task files. Tasks that were only partly implemented stay in `todo/` with a note of what is done.

## Hard constraints and boundaries

- The plugin is tied to 32-bit Fallout: New Vegas `1.4.0.525` (`RUNTIME_VERSION=0x040020D0`) and uses absolute engine addresses plus memory-layout overlays. Do not change architecture, packing, structure layouts, or runtime version without auditing hooks, `src/defs/`, and `src/itr/` together.
- `libs/libneurosdk/` is a Git submodule; its `vendor/` is third-party code. `libs/nvse/` and `libs/common/` are vendored engine/plugin sources compiled selectively by the root CMake file. Avoid broad formatting or incidental edits in these trees.
- `src/itr/` is adapted from `itr-nvse`; preserve `src/itr/itr-license.md` and its fixed-address assumptions when changing pathfinding code.
- `esms/Neuro_FNV.esm` is binary data. Editable GECK scripts are under `scripts/Neuro_FNV.esm/`, but no checked-in command regenerates the ESM from them; do not assume script edits update the binary.
- `launch_mo` contains developer-specific Wine and Mod Organizer paths and is not a portable run command.
