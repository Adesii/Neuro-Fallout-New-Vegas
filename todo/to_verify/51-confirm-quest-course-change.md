# 51 - Ask for confirmation before changing the followed quest

Status: to verify
Area: Gameplay actions / quests (`SelectQuestAction`, `GameplayHandler::SelectQuest`, `ActionWindow` force)
Source: designer, 2026-11-09, from reading how the Skyrim integration handles quests
Related: `50-quest-route-interrupt-by-move-interact.md`, `to_verify/41-query-quests-selected-line.md`,
`52-quest-description-on-first-follow.md`

## Skyrim behaviour (idea source only)
`change_quest_to_follow` while another quest is being followed does not switch at once. The mod unregisters all
actions and forces a Yes/No choice (`force_type::confirm_change_quest_course`, `WalkerProcessor.cpp` around line 21600)
whose text names both quests: "Previously you were following another quest: <old> <description>. Are you sure you
want to change course and follow new quest: <new> <description>?". Only "Yes" switches; "No" keeps the old route.
Reason: the model hops between quests on a whim and abandons work half done.

## Here
`select_quest` today switches immediately and silently: `GameplayHandler::SelectQuest` stops a Quest-owned Walker
command, clears the route and activates the new quest. Neuro gets only "Selected quest: ...".

## Work
1. Settle with the designer (see questions), then invoke `skyrim-feature-port` and write `docs/design/quest-course-change.md`.
2. When `select_quest` names a **different** quest than the active one **and** a route is running (or recently ran),
   do not switch yet: open a confirmation window (`Actions::ActionWindow` with a force, two choices) that names the
   old and the new quest and each one's objective text. Yes: close/unregister the window, send the result, then switch
   (the required order from `CLAUDE.md`: validate, revalidate, close, `action/result`, execute). No: keep the old quest
   and route, say so.
3. Respect the process-wide force guard in `src/Actions/ActionWindow.cpp` (Neuro supports one active force) and do not
   offer it while another window or menu owns the force. Time out like the other windows and treat a timeout as No.
4. Selecting the quest that is already selected, or any quest while no route runs, switches without asking (but still
   says what changed, see todo 41's wording).
5. Put the decision logic (when to ask, what Yes/No/timeout do) in an engine-free helper with host tests.

## Questions for the designer
- Ask whenever a route runs, or only when the old quest has progressed / was followed for a while?
- A forced window costs an extra round trip and unregisters other actions. Is that acceptable, or should it be a plain
  warning line in the `select_quest` result with the switch still happening?
- Does `move_to`/`interact_with` (todo 50) also get a confirmation? Current decision: no, they just interrupt.

## Done when
Switching quests while one is being followed asks first, naming both; No leaves everything unchanged; Yes behaves as
`select_quest` does today.

## Manual in-game checks
1. Follow quest A with `do_current_quest`, `select_quest` quest B: the confirmation arrives, A keeps walking.
2. Answer No: A continues, nothing changed. Answer Yes: B selected, route stopped.
3. No route running (and no previously followed active quest): `select_quest` switches immediately with no question.
4. Interrupt quest A's walk with `move_to_object` or `stop_move` while A is still active, then `select_quest` quest B: confirmation still triggers (Skyrim-style).
5. Complete or fail quest A, or select another objective on quest A: switches immediately with no confirmation.
6. Open a menu/dialogue/popup while confirmation is pending: confirmation cancels as No, releases the force guard, and the menu's own force opens cleanly.
7. Load a save or disconnect while confirmation is pending: state resets cleanly with no stale force held.

## Decisions (designer, 2026-12-11)
- Mechanism: forced `ActionWindow` (Yes/No) blocking the switch until confirmed, respecting the process-wide force guard. No client-side force timeout (the Neuro API has no cancel-force command, and official Unity/Godot `ActionWindow`s disable end-timeouts once `Forced`, matching every other forced window in `neuro-FNV`); only live game-state changes (menu opening, old quest finishing, target vanishing, load/disconnect) cancel it as No.
- Trigger: Skyrim-style — ask whenever a quest route is running OR a previously followed quest is still active (unfinished with displayed objectives), and `select_quest` targets a different quest.
- `move_to_object`/`interact_with` remain immediate interrupts (todo 50), no confirmation.

## Result (2026-12-11)
Design note: `docs/design/quest-course-change.md`.

Built:
- Engine-free policy and formatting in `src/Context/QuestFollowLogic.{hpp,cpp}` (`Quests::CourseChangeController`, `Quests::ParseConfirmationChoice`, `Quests::FormatSelectQuestMessage`), host-tested in `tests/QuestFollowLogicTests.cpp`.
- Concrete action `confirm_quest_change` (`src/Actions/Gameplay/ConfirmQuestChangeAction.{hpp,cpp}`): required `choice` string enum `["yes", "no"]`, strict local validation and live revalidation, wired through `Actions::ActionWindow` so `ActionRegistry::Dispatch` closes/unregisters the window before sending `action/result` and executing.
- `GameplayHandler` (`src/GameplayHandler.{hpp,cpp}`): tracks the followed quest via `OnFollowStarted` on `do_current_quest`, opens a forced `confirm_quest_change` window (`priority = Medium`, `ephemeralContext = false`) containing Pip-Boy overviews for both the old and proposed quests, marks both quests' overviews shown in `QuestOverviewTracker` (todo 52 coordination), keeps the current quest walking while waiting, rejects switching away when a confirmation/force/menu is active, yields immediately if a menu opens or the old quest/proposed target becomes invalid, and resets on load/disconnect.
- Updated `select_quest` description in `src/Actions/Gameplay/SelectQuestAction.cpp`.

Checks run:
- `clang-format -i` on all changed C++ files.
- `bash tools/test.sh`: 445 tests pass (including `tests/QuestFollowLogicTests.cpp` covering policy decisions, Yes/No/menu/stale-target transitions, and `ActionWindow` + `ActionRegistry` dispatch order against `FakeNeuro`).
- `just debug`: 32-bit Windows MSVC Debug build (`neuro-fnv.dll`) succeeded.

Unverified in game:
- All live runtime behavior in FNV, including `Medium` force priority feel, Quest A continuing to walk cleanly during the prompt and after No, and force handoff if a popup/dialogue opens on the exact same frame.
