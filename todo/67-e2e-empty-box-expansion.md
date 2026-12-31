# 67 - Expand E2E test coverage runnable right now in `e2e_empty_box`

Status: open
Area: Tooling / Testing (`tools/e2e/`)
Source: designer, 2026-12-31
Requirements: Existing `e2e_empty_box` save, current `TestBridge` (`spawn` + `console` + `ping`), `tools/e2e/scene.py`, `FalloutNV.esm`-verified FormIDs, and Python-only log assertion helpers in `tools/e2e/harness.py`. **Zero `.esp` rebuilds, zero new saves, and zero C++ changes required.**
Related: `66-expand-e2e-test-coverage.md`, `68-e2e-vanilla-world-and-named-saves.md`, `69-e2e-esp-navm-arena-generator.md`, `70-e2e-bridge-telemetry-and-startmenu.md`

## Problem
The initial 32 live Tier 3 E2E cases in `tools/e2e/` already uncovered real engine bugs (`QuantityMenu` hover-only lookup, `currentQtt` vs `tile34` mismatch, `InventoryMenu::selection` cleared on unfocus, VATS target/limb control swap, multi-click `vats_cancel`, and static Havok collision on `PlaceAtMe`). However, large parts of `src/` and `todo/to_verify/` still have **zero** automated in-game coverage even though they can be exercised deterministically inside `e2e_empty_box` today.

## Goal
Expand `tools/e2e/` inside the single `e2e_empty_box` save to cover every high-value gameplay, menu, combat, quest, perception, timer, and protocol behavior that does not need custom navmesh topology or extra saves.

## Zero-C++ Harness Helper to Add First
- Add `assert_log_contains(...)` / `wait_for_log_line(...)` helpers to `tools/e2e/harness.py` (wrapping existing `read_recent_log()` and `_log_offset`) so E2E cases can assert internal plugin diagnostics (e.g., torso-node aim logs `#56`, quest `editor=`/`plugin=` logs `#04`, zero false detour spam `#25`) whenever `--log` is supplied.

## Candidate Test Suites & Cases (Prioritized by Bug-Catching ROI)

### 1. Remaining 9 Untested `StubMenuHandler` Exit Controls (`tools/e2e/test_stub_menus.py`, `#40`, `#64`)
Only 3 of 12 stubbed menus (`sleep_wait`, `tutorial`, `lockpick`) are tested; `src/Menus/StubMenuHandler.cpp` explicitly notes the other exit paths/IDs have never been verified in game. Verify exact console commands and `FalloutNV.esm` FormIDs before scripting:
- `close_recipe` (`Recipe` — spawn campfire/reloading bench/workbench activator `ACTI` + `interact_with_object`, or console).
- `close_barter` (`Barter`) & `close_repair_services` (`VendorRepair` — spawn a vendor NPC or open via console).
- `close_repair` (`PipboyRepair` — give player 2 damaged weapons and open repair from Pip-Boy) & `close_item_mod` (`ItemModMenu` — moddable weapon + matching weapon mod).
- `close_book` (`BookMenu` — spawn & activate a readable book/note form that opens `BookMenu`).
- `close_companion_wheel` (`CompanionWheel` — spawn/recruit a companion actor + `interact_with_object`).
- `close_slot_machine` & `close_roulette` — if activators function in an interior; otherwise cover via vanilla casino `coc` in todo `68`.
- **Stubbed menu idle poke (`#40`)**: leave `SleepWaitMenu` open > 10 s → assert screen-specific idle poke fires and zero `## Status` reminders fire.

### 2. Popups, Dialogue, Subtitles, TextEdit & Character Creation (`tools/e2e/test_popups_and_menus.py`, currently 0 tests)
Verify exact FNV console commands (`ShowMessage`, `ShowNameMenu`, `ShowRaceMenu`, `ShowLoveTesterMenu`, `ShowTraitMenu`, tag-skills command) and `FalloutNV.esm` FormIDs in game:
- **`MessagePopupHandler` (`choose_popup_option`, `PopupPolicy`, `#31`)**:
  - 1-button `MESG` popup → silent `## Message popup`, auto-clicked after ~1.5 s, zero `choose_popup_option` force.
  - "Hardcore Mode" `MESG` popup → `PopupPolicy` auto-clicks `"No"`.
  - Multi-button `MESG` popup → forced `choose_popup_option` with dynamic schema `0..N-1`; out-of-range index returns `success=False` and remains retryable; valid index clicks tile, emits silent `Chose "<label>"`, restores gameplay.
  - **Force preemption / obstruction (`#31`)**: trigger `ShowMessage` on top of an active forced window (VATS or `confirm_quest_change`) → underlying window cancels cleanly, `500 ms` `kCancelledForceCooldown` prevents overlapping `actions/force`, covering popup resolves cleanly.
- **`DialogHandler` (`select_dialog`) + `SubtitleHandler`**:
  - Spawn a peaceful vanilla NPC with dialogue in `e2e_empty_box` → `interact_with_object` → `Observe()` buffers NPC lines (`tile034`/`tile038`) → forced `select_dialog` includes speaker, spoken line, and indexed options → invalid index fails & retries → valid index highlights/clicks topic → silent `## Confirmed dialog response` → goodbye closes cleanly & restores gameplay.
  - Ambient NPC line with subtitles enabled → `SubtitleHandler` batches into silent `## Recent subtitles` (~5 s) with speaker attribution (`SpeakerMatch`).
- **`SpecialAllocationHandler` (`set_special`)**:
  - Open `LoveTester` menu → rejects wrong point total or out-of-range values (`0` / `11`) → valid 7-stat allocation completes Reduce → Rewind → Allocate → Review page 8 → `exit_menu` → silent `## Character build: SPECIAL`.
- **`CharGenHandler` (`select_skill`, `done_char_gen_menu`)**:
  - Open tag-skills `CharGen` menu → `done_char_gen_menu` absent until `_CurrPoints == _MaxPoints`; selecting past max without `unselect` fails; `select_skill(select, unselect)` swaps cleanly; `done_char_gen_menu` closes cleanly and emits `## Character build: tagged skills`.
- **`TraitsHandler` (`select_trait`, `done_traits_menu`)**:
  - Open `TraitMenu` → `done_traits_menu` immediately available (0 traits valid); select 2 traits → 3rd without `unselect` fails → swap with `unselect` → `done_traits_menu` closes cleanly and emits `## Character build: traits`.
- **`TextEditHandler` & `CharacterEditorHandler`**:
  - `ShowNameMenu` → auto-fills character name and confirms without hanging.
  - `ShowRaceMenu` → `CharacterEditorHandler` auto-clicks `RSM_next_button` cleanly (`#59` baseline).

### 3. Combat, Object Aim, Hit Feedback, Damage, Radiation, Death & VATS Edge Cases (`tools/e2e/test_combat_and_vats.py`, `#03`, `#29`, `#34`, `#56`, `#57`)
- **Object shooting (`attack(object_id=...)`)**:
  - Holstered draw gating: holster weapon, `attack` a spawned bottle/tin can perched on `static_crate` → waits for draw animation, fires full 3-shot burst, `ObjectFinished` reports hit/miss (`#57`).
  - 1-round reload mid-burst: enter with 1 round in clip + reserve → fires 1st shot, waits through reload, finishes burst (`#57`).
  - Movable hit displacement / `ExtraObjectHealth` vs miss (`#03`, `#57`).
- **Outgoing hit/miss feedback & stop reasons (`#57`, `#34`)**:
  - Sustained miss timeout → stops with `StopReason::Missing` (~15 s), not `"invulnerable/armored"`.
  - Zero-damage target (`setav damagethreshold` / invulnerability) → outgoing `OnHit` distinguishes `StopReason::NoEffect`.
  - Stray bystander hit → second neutral actor in line of fire triggers bystander hit callout (`HitFeedback`).
  - Out of ammo (`OutOfAmmo`) → empty clip & zero reserve ends engagement cleanly.
- **Torso-node aim log verification (`#56`)**:
  - Spawn human NPC vs `gecko` vs `radroach`, fire rifle, assert `neuro-fnv.log` reports `Aim <name>: ... from the torso target node`.
- **Weapon types, retargeting & menu persistence (`#34`)**:
  - Automatic weapon (held `Attack`), melee weapon (reach-based approach), and Placed weapon (mine) rejection.
  - Seamless retargeting from Enemy A to Enemy B mid-engagement without `stop_attack`.
  - `stop_attack` remains registered and works while a menu (Pip-Boy / SleepWait) is open.
- **VATS edge cases (`VatsHandler`)**:
  - `open_vats` with omitted/`{}` `enemy_id`.
  - `open_vats` rejected when `AP < 1` (`player.damageav actionpoints ...`).
  - Multi-shot queue (2+ shots) + multi-click `vats_cancel` unwinding every shot before exiting (`mode == 0`).
  - Invalid `target` / `body_part` rejected and retryable; `vats_execute` absent while 0 shots queued.
  - Friendly/teammate NPC excluded from `query_enemies` and VATS targets.
- **Incoming damage, combat start/end, radiation & death (`#29`)**:
  - Live unrestrained hostile actor hitting player → debounced `## Combat started` (0.75 s) with inline enemies + player status → batched `## Combat update` naming attacker & HP band drops (75/50/25/10%) → kill → debounced `## Combat ended` (4 s).
  - Out-of-combat damage (`player.damageav health ...`) and radiation stages (`player.modav radiationrads 250/...`) → `## Status update`.
  - Player death (lethal damage / enemy kill / `>=900` rads) → single non-silent `## You died` naming cause + coaching/roast before reload.

### 4. Container & Pip-Boy Inventory Edge Cases (`test_container_looting.py`, `test_pipboy_inventory.py`)
- **Container**:
  - Small stacks below FNV's `QuantityMenu` threshold (2–5 items): partial (`quantity=2` of 4) and full `loot_item` / `stow_away_item` exercising the repeated-click loop.
  - Category filter reset on transfer: run `query_items(type="Weapons")`, then `loot_item` → verifies pane filter resets to `All (0)` and loots the exact row.
  - Pane ping-pong & queued transfers: back-to-back `loot_item` + `stow_away_item` + `loot_item` (`Unk_0E(13/14, 0)`), plus verifying `loot_all`, `close_container`, and `query_items` reject while transfers are queued.
  - Popup obstruction: trigger `ShowMessage` during `close_container` / transfer → timer pauses instead of timing out, completes after dismissal.
- **Pip-Boy**:
  - Stack split & merge (`EquippedAfterSplit` / `UnequippedAfterMerge`): give player **2 identical** `9mm Pistol` or `Leather Armor` → `equip_item` (splits `ExtraDataList`) → `unequip_item` (merges back).
  - Idempotent `equip_item` / `unequip_item` (re-equipping already-equipped, unequipping already-unequipped).
  - Category filters `type="WeaponMods"`, `type="Keys"`, `"Consumable"` alias; rejecting `equip_item` on ammo/weapon mod, rejecting `drop_item` on Keys & quest objects, rejecting `use_item` on quest objects.
  - FIFO action queue: back-to-back `equip_item` + `use_item` complete sequentially without clobbering.

### 5. Quests (In-Box), Navigation, Perception, Timers & Protocol Edge Cases (`test_quests.py`, `test_navigation_and_stance.py`, `test_idle_and_reminders.py`, `test_protocol_resilience.py`)
- **In-box Quests (`#04`, `#41`, `#50`, `#51`, `#52`)**:
  - `ObserveQuests` (`## Quest updates`): console `StartQuest` + `SetObjectiveDisplayed` / `SetObjectiveCompleted` / `CompleteQuest` / `FailQuest` → asserts `- New quest objective`, `- Quest objective completed`, `- Quest completed`, `- Quest failed`.
  - `query_quests` grouping/category tags (`main story` / `side quest` / `DLC`) & markerless objectives (using console-started vanilla quests; full cross-cell quest routing is covered in todo `68`).
- **Navigation & Interaction (`#07`, `#25`, `#26`, `#45`, `#46`, `#48`, `#55`)**:
  - `query_nearby` > 20 items pagination (page 1 = 20, page 2 = remainder), priority ranking (living actors/containers ahead of closer clutter), and `query_nearby({"search": "..."})` rejection hinting `search_nearby`.
  - `explore` walks to a spawned object `>= 300 u` away and avoids immediately repeating recent FormIDs (`g_recentExploration`).
  - `interact_with_object` on loose ground pickups (`stimpak`/`tin_can`) and actors (`InteractionGate` aim settle + direct `Activate`).
  - Menu pause during walk: open Pip-Boy / Wait mid-walk → `stop_move` works while menu is open (case 1), and closing menu without `stop_move` resumes & finishes the walk (case 2); optional > 30 s pause verifies silent `"on hold"` notice (`#25`).
  - Multi-obstacle Havok barricade (L/U wall of `cover_wall` + `hall_pillar`) for deeper `NavGrid`/`StepReroute` detour coverage, complete 4-wall Havok enclosure for `Blocked` / `attack(approach=True)` `Unreachable` coverage, and `NWalkerDetour 0`/`1`/`3` mode toggles.
  - `crouch_toggle` rejections (dead / `DisablePlayerControls`) and back-to-back toggle respecting 80 ms release gap.
- **Perception, Timers & Dedupe (`#06`, `#24`, `#28`, `#30`)**:
  - Unprompted `## You see` (`SeePush`): spawn container + living actor within 10 m while idle → fires within ~3 s, respects 20 s cooldown, stays silent in combat/menus.
  - `StatusReminder` (`#06`): > 7 s on a forced screen (`MessageMenu` or VATS) and > 7 s under `DisablePlayerControls` (cutscene) → silent `## Status` fires at ~7 s & repeats at ~10 s, with zero idle pokes.
  - Plain idle gameplay (> 10 s) → non-silent idle poke fires (with backoff), zero `## Status`.
  - `ContextGate` 3 s dedupe & `WireText::ToAscii`: `NSendContext` twice within 1 s deduplicates, after > 3 s sends again; non-ASCII / curly quotes fold cleanly.
- **Protocol, Validation & Input Safety (`#32`, `#49`)**:
  - `ActionData` / `ActionRegistry`: malformed JSON, extra unexpected keys, float `1.5` for int, non-positive IDs, unknown action name, and **recently unregistered action** (within 10 s of opening a container → specific `"the game state changed"` error).
  - Disconnect **mid-combat** (firing an automatic weapon) → `held_keys == 0` within 0.5 s + clean reconnect `FreshStatus`.
  - Save load **mid-walk** and **mid-combat** → `held_keys == 0` after `PostLoadGame`, zero phantom firing/movement.

## Guidelines
- Verify every new base FormID directly from `FalloutNV.esm` (add reusable ones to `tools/e2e/scene.py::CATALOG`).
- Keep offline unit tests in `tools/e2e/test_runner_unit.py` green (`python3 -m unittest tools/e2e/test_runner_unit.py -v`).
- When a new E2E test exposes a real plugin bug, fix the plugin cleanly and keep the E2E test strict as a regression check.

## Done when
- High-ROI suites above are added to `tools/e2e/`, offline harness unit tests pass, and live runs against `e2e_empty_box` verify them in FNV (or cleanly record any vanilla-console quirk that moved a case to todo `68` / `69`).
