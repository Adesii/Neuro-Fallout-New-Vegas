# TODO

One file per task, so each can be handed to an agent on its own. Status is in the first line of each file
(`Status: open | in progress | to verify | archived`). A task lives in the folder that matches its state:

| Folder | Meaning |
| ------ | ------- |
| `todo/` | Open or in progress: not implemented, or only partly. |
| `todo/to_verify/` | Implemented and committed, but never run in the game (Cloud cannot run FNV). The task's own `Result` section records what was built, what is unverified, and the manual in-game checks. |
| `todo/archive/` | Implemented and confirmed working in game by the designer. |

Flow: `todo/` -> `to_verify/` when the code is done -> `archive/` only when the designer confirms it works in game.
Use `git mv` and update the `Status:` line and the tables below.

Tasks 24-38 come from `docs/code-review.md` (2026-10-21). Their "Decisions" sections record what the designer chose;
"Open questions" sections must be answered before coding that part.

## Open

| # | Task | Area |
| - | ---- | ---- |
| 09 | [Hacking menu (terminal lock minigame)](09-hacking-menu.md) | Menus |
| 10 | [Terminal / computers menu](10-terminal-menu.md) | Menus |
| 11 | [Level-up menu](11-level-up-menu.md) | Menus |
| 12 | [Barter / trading menu](12-barter-menu.md) | Menus |
| 13 | [Lockpicking menu](13-lockpick-menu.md) | Menus |
| 14 | [Repair menus (item repair and repair services)](14-repair-menus.md) | Menus |
| 15 | [Weapon mod and crafting recipe menus](15-crafting-menus.md) | Menus |
| 16 | [Sleep / wait menu](16-sleep-wait-menu.md) | Menus |
| 17 | [Casino menus (slot machine, roulette, blackjack)](17-gambling-menus.md) | Menus |
| 18 | [Caravan card game](18-caravan-menu.md) | Menus |
| 19 | [Surgery and medical questionnaire menus](19-surgery-medical-menus.md) | Menus |
| 20 | [Companion wheel](20-companion-wheel.md) | Menus |
| 21 | [Tutorial, book and SPECIAL book menus](21-tutorial-and-books.md) | Menus |
| 44 | [Debug camera: free or top-down view while the Walker runs](44-debug-camera.md) | Tooling |
| 47 | [Aim down sights automatically past 10 meters](47-auto-aim-down-sights.md) | Combat |
| 53 | [Custom (plugin-defined) quests](53-custom-quests.md) | Quests |
| 59 | [Properly implement the character creation screen (RaceSexMenu)](59-character-creation-screen.md) | Menus |
| 60 | [Stop do_current_quest when the quest objective changes or updates](60-stop-quest-route-on-objective-change.md) | Quests / Walker |
| 61 | [Rethink auto-interacting with targets when following quests](61-quest-following-target-interaction.md) | Quests / Walker |
| 62 | [Pip-Boy Stats and Data tabs (status, notes, radio, map)](62-pipboy-stats-and-data-tabs.md) | Menus |
| 63 | [Automated in-game test harness via Gary MCP for to_verify scenarios](63-in-game-automated-test-harness.md) | Tooling / Testing |
| 66 | [Expand deterministic E2E test coverage across todos and codebase](66-expand-e2e-test-coverage.md) | Tooling / Testing |
| 67 | [Expand E2E test coverage runnable right now in `e2e_empty_box`](67-e2e-empty-box-expansion.md) | Tooling / Testing |
| 68 | [E2E tests requiring vanilla `coc` cells or 1-2 named saves](68-e2e-vanilla-world-and-named-saves.md) | Tooling / Testing |
| 69 | [Offline Python `.esp` + `NAVM` arena generator and navmesh topology E2E suite](69-e2e-esp-navm-arena-generator.md) | Tooling / Testing |
| 70 | [Optional `TestBridge` engine telemetry & `StartMenuHandler` E2E tests](70-e2e-bridge-telemetry-and-startmenu.md) | Tooling / Testing |

## To verify (implemented, waiting for an in-game test)

See the combined playtest guide: [to_verify/checklist.md](to_verify/checklist.md) (5 short passes covering all 22 items below).

| # | Task | Area |
| - | ---- | ---- |
| 04 | [Quest categories: main / DLC / optional](to_verify/04-quest-categories.md) (grouped listing, 9 official DLC masters, and 27 base-game main-story Editor IDs from `FalloutNV.esm`) | Quests |
| 06 | [Periodic status reminders (busy/blocked moments)](to_verify/06-periodic-status.md) (engine-free `StatusReminder` 7 s / 10 s silent reminders + `DescribeStatus()` across menus, combat, Walker, loading, and cutscenes) | Context |
| 25 | [Walker stuck detection, recovery, jump, doors, timeouts](to_verify/25-walker-stuck-recovery.md) (stricter recovery after the 2026-11-07 playtest) | Walker |
| 26 | [Walker interaction line-of-sight and progress/failure feedback](to_verify/26-walker-interaction-and-feedback.md) | Walker / Context |
| 29 | [Damage, death and combat-start messages](to_verify/29-player-status-and-damage-context.md) (cause/lesson texts are drafts) | Context / Combat |
| 32 | [Input injection safety (held keys, pulses, hook)](to_verify/32-input-injection-safety.md) | Input (bugs) |
| 34 | [Combat engagement timing and small fixes](to_verify/34-combat-engagement-fixes.md) | Combat (bugs) |
| 40 | [Opening a container leaves Neuro idle](to_verify/40-container-open-poke.md) (state-first non-silent menu openings, screen-specific draft idle pokes, Pip-Boy/stub `AwaitsDecision`, `gameplayActive`/`NotifyPrompted` poker fixes) | Context / Menus |
| 41 | [query_quests says which quest is selected](to_verify/41-query-quests-selected-line.md) (top line, "(selected)" tag, route state) | Gameplay actions |
| 42 | [attack with no weapon equipped only looks at the target](to_verify/42-attack-without-weapon.md) (through todo 50: attack stops the walk that was running, so the melee approach is free) | Combat |
| 43 | [In-game Walker debug mode: show the computed path](to_verify/43-walker-debug-path-overlay.md) (`NWalkerDebug` console command, D3D9 overlay) | Walker / tooling |
| 48 | [Check the path ahead with raycasts and detour around blockers](to_verify/48-raycast-path-detours.md) (on by default since 2026-11-12, `NWalkerDetour 0` switches it off; side-step did not help at the Primm car; rerouting reacts but twice left a way through the wrecks; now a loop that asks the pathfinder until its route is ray-clear, then hops to another loaded cell for quest walks, 2026-11-12; hops not yet run) | Walker / pathing |
| 49 | [Fix JSON string escaping upstream in libneurosdk](to_verify/49-libneurosdk-json-escaping.md) (fixed in `Adesii/libneurosdk` `0166cea` + new speech/silent API `0e1079e`; JSON escaping verified in game 2026-12-30; fork push + S2C/disconnect transport checks remain) | SDK / transport |
| 50 | [Anything Neuro starts herself interrupts the do_current_quest route](to_verify/50-quest-route-interrupt-by-move-interact.md) (move, interact, explore, attack, VATS; menus and queries do not) | Walker / Gameplay actions |
| 51 | [Ask for confirmation before changing the followed quest](to_verify/51-confirm-quest-course-change.md) (Skyrim-style forced `confirm_quest_change` `ActionWindow` naming both quests and their Pip-Boy overviews; no force timer, cancels on menu/quest state change) | Gameplay actions |
| 52 | [Send a quest's description the first time she follows it](to_verify/52-quest-description-on-first-follow.md) (one-time silent Pip-Boy quest overview on first `do_current_quest`, coordinated with todo 51; ESM check confirmed `CNAM` is dev notes) | Context |
| 54 | [Plan long routes over the game's map of navmeshes](to_verify/54-long-range-navmesh-map.md) (stages 1-5 built: engine chain log, engine-free `NavChain`, engine `NavMeshMap` + `NWalkerMap`, leg-by-leg chain following on every walk with `NWalkerDetour 5` switch, and target-cell snap fallback) | Walker / pathing |
| 55 | [attack can walk toward a target that is not in view](to_verify/55-attack-approach-for-line-of-sight.md) (`approach` parameter, off unless asked for) | Combat |
| 56 | [Shoot actors in the chest, not at a guessed height](to_verify/56-aim-at-the-chest.md) (the torso node from the game's body part data; the 70 / 35 heights are gone) | Aim / Combat |
| 57 | [Fix hit feedback while attacking (hits and misses)](to_verify/57-attack-hit-feedback.md) (outgoing `OnHit` + shot/flight tracking in `src/Combat/HitFeedback.*`, `StopReason::Missing`, zero-damage distinction, bystander callouts) | Combat |
| 58 | [Replace the main menu flow with a C++ handler](to_verify/58-cpp-main-menu-flow.md) (`StartMenuHandler` + engine-free `StartMenuPolicy` for automatic Continue/New Game, confirmation, and startup popups; triple-guarded against in-game Pause menu; `NeuroMainMenuScript.gek` retired — ESM rebuild still needed) | Menus |
| 64 | [Fix TutorialMenu closing (`close_tutorial` fails to find/use exit control)](to_verify/64-fix-tutorial-menu-closing.md) (`UIUtils::GetMenuByType` fixing upstream JG `0xA09030` `TileMenu*`/`Menu*` bug across all 12 stubbed menus + `LoveTester`, top-menu priority in `StubMenuHandler`, and `UIUtils::FindControl` path/name/ID fallback + diagnostics) | Menus (bug) |

## Archive

| # | Task | Area |
| - | ---- | ---- |
| 01 | [crouch_toggle action](archive/01-crouch-toggle.md) | Gameplay actions |
| 02 | [stop_move action](archive/02-stop-move.md) | Walker |
| 03 | [Attacking objects misses (bottles on the fence)](archive/03-attack-object-aim.md) | Combat |
| 05 | [close_container action](archive/05-close-container.md) (also the stub `close_*` actions) | Container |
| 07 | [query_nearby top 20 with priority](archive/07-query-nearby-priority.md) | Gameplay actions |
| 22 | [Audit of the remaining menus (Pip-Boy tabs, options, map, credits, loading)](archive/22-remaining-menus-audit.md) (Pip-Boy Stats/Data split into todo 62; title-screen StartMenu tracked in todo 58) | Menus |
| 23 | [Keep the game running and unpaused when the window is unfocused](archive/23-background-focus.md) (forces `bAlwaysActive` on and patches the window procedure's pause on focus loss; INI no longer matters) | Plugin |
| 24 | [Idle poke, post-action wake-up and greeting](archive/24-idle-poke-and-wakeup.md) (phrase list is a draft) | Context / scheduling |
| 27 | [Aim unification: camera origin, one target point, safe angle maths](archive/27-aim-unification.md) | Aim / Combat |
| 28 | [Location notices and throttled "you see" push](archive/28-location-and-world-context.md) | Context |
| 30 | [Context reliability: disconnects, dedupe, subtitles](archive/30-sdk-context-reliability.md) | SDK / Context |
| 31 | [Menu window lifecycle and timeout fixes (popup starvation)](archive/31-menu-window-lifecycle-fixes.md) | Menus (bugs) |
| 33 | [Action registry, scripts and tooling correctness](archive/33-action-registry-and-infra-correctness.md) | Infrastructure (bugs) |
| 35 | [Quest routing and object classification fixes](archive/35-quest-and-object-query-fixes.md) | Gameplay (bugs) |
| 36 | [Cross-module duplication and hygiene](archive/36-shared-utilities-cleanup.md) | Cleanup |
| 37 | [Menu executor refactors (large merges, low priority)](archive/37-menu-executor-refactors.md) (items 3, 4, 6 verified via `close_container` and container/inventory testing; 1, 2, 5 deliberately skipped) | Cleanup |
| 38 | [Engine-free extraction and missing host tests](archive/38-engine-free-extraction-and-tests.md) | Tests |
| 39 | [Report all distances to Neuro in metres](archive/39-distances-in-metres.md) | Context formatting |
| 45 | [Custom navigation grid from raycasts, with A*](archive/45-custom-navigation-grid.md) (Stage 1 on-demand ray grid + A* works well in playtesting; long-range routing superseded by todo 54) | Walker / pathing |
| 46 | [query_nearby: pages past the first 20, and search by name](archive/46-query-nearby-paging-and-search.md) | Gameplay actions |
| 65 | [Deterministic in-game E2E test suite (Tier 3 isolated fixtures + direct Neuro-SDK server)](archive/65-deterministic-e2e-test-suite.md) (opt-in `NEURO_FNV_E2E_PORT` `TestBridge` with dynamic `spawn` + `tools/e2e/` chest looting suite; caught real `QuantityPrompt` & redundant row-suffix bugs) | Tooling / Testing |

See [archive/](archive/README.md).

Suggested order (from `docs/code-review.md` section F): 24, then 31/32/30 (bugs that can strand her), then 39 (metres,
so later messages use the formatter from the start), then 25/26, 27 together with 03, then 29/28, then 33-35, then
36-38.

Notes for whoever picks one up:

- Read `CLAUDE.md` first; for anything touching actions invoke the `neuro-fnv-actions` skill.
- Features that exist in Skyrim (24, 26, 28, 29, 30): invoke the `skyrim-feature-port` skill and write
  `docs/design/<feature>.md` first.
- Cloud cannot run FNV: report what was verified, what is assumed, and give a manual in-game checklist.
- Never invent engine addresses; follow `docs/reference-research.md`.
- Add host tests beside any engine-free logic (`bash tools/test.sh`), format with `clang-format -i`, build with `just debug`.
- Commit when a task is done, with explicit paths and the `Co-Authored-By` line, and move its file to `to_verify/` (never straight to `archive/`).
