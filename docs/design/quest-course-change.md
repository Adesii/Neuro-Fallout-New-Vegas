# Quest Course-Change Confirmation (Todo 51)

## Goal

Stop Neuro from abandoning a quest she was following on a whim when she calls `select_quest` for a different quest.
Instead of switching immediately, open a forced Yes/No `ActionWindow` (`confirm_quest_change`) that shows the Pip-Boy
quest overview for both the previously followed quest and the proposed new quest. Answering `"yes"` switches quests;
answering `"no"`, letting the prompt time out, or having a menu interrupt gameplay keeps the old quest and its running
route untouched.

## Skyrim behavior (idea source only)

Reference: `Neuro-Skyrim-Integration` (`8cbec85`), `src/WalkerProcessor.cpp` (lines 703–704, 11763–11807,
12231–12275, 20171–20196, 21602–21658) and `src/Socket.cpp` (lines 1478–1479).

- **Trigger:** When Neuro calls `change_quest_to_follow` for a quest different from `last_quest_chosen` (and
  `last_quest_chosen` is still active and visible in the quest list — not hidden, completed, or gone), the mod does
  not switch immediately. Note that this fires both while actively walking a quest route and after walking stopped,
  as long as `last_quest_chosen` is still active in the quest list.
- **Content:** Forces a 2-option choice (`0: "No"`, `1: "Yes"`, `force_type::confirm_change_quest_course`) whose query
  names both quests and embeds each quest's journal description (`MiscThings::get_quest_journal_description`):
  `"Previously you were following another quest: <old> <desc>\nAre you sure you want to change course and follow new quest: <new> <desc>\n?"`
- **Coordination with first-follow descriptions:** Once the force is sent, Skyrim calls
  `get_quest_journal_description_if_never_shown` on both the old and new quest so their descriptions are marked shown
  and will not be repeated when the new quest is followed.
- **Outcome:** `"Yes"` updates `last_quest_chosen` and starts walking the new quest; `"No"` leaves the old quest and
  its walk intact.
- **Suppression / actions:** Skyrim unregisters all actions before forcing the choice and re-registers them afterward.
  During combat (`is_fighting()`), its walker tick does not early-return.
- **Why:** In live play, the model frequently hopped between quests mid-way and abandoned progress; naming both quests
  and requiring explicit confirmation curbed impulsive switching without removing agency.

## Neuro-SDK contract check

Reference: `neuro-sdk` (`0cad33a`), `API/SPECIFICATION.md`.

- `actions/force` accepts `{ state?, query, ephemeral_context?, priority?, action_names }`.
- Only **one** `actions/force` may be active at a time (`ActionWindow::ForceOutstanding()` enforces this process-wide).
- `actions/force` restricts Neuro to `action_names` for that force; persistent gameplay actions do **not** need to be
  unregistered just to run a forced choice.
- Setting `ephemeral_context: false` ensures Neuro retains the quest overviews presented in `state` after the
  confirmation finishes, which is required if todo 52 suppresses repeating them on the subsequent `do_current_quest`.
- `action/result` must follow the project order: validate -> revalidate -> close/unregister `ActionWindow` -> send
  `action/result` -> execute.

## What transfers and what doesn't

**Transfers:**
- Trigger condition (designer decision, 2026-12-11): ask when `select_quest` targets a **different** quest while either
  a quest route is currently running (`g_currentQuestRoute`) **or** a previously followed quest (`do_current_quest` was
  started on it) is still active (unfinished and has at least one displayed objective).
- Forced Yes/No confirmation naming both quests and their Pip-Boy overviews (todo 52).
- Marking both quests' overviews as shown once the confirmation force is registered.
- Keeping the current quest and its active walk running while waiting for the confirmation, and keeping them unchanged
  on `"no"` or timeout.

**Does not transfer:**
- Skyrim's `unregister_all_actions()` / `register_allowed_actions()` churn: `Actions::ActionWindow` with a force already
  scopes Neuro's choice to `confirm_quest_change` without churning persistent gameplay actions.
- Skyrim's combined select-and-walk verb (`change_quest_to_follow`): FNV separates `select_quest` (selects without
  walking) and `do_current_quest` (starts walking). Confirming `"yes"` performs `select_quest` (stopping any Quest
  walk, clearing `g_currentQuestRoute`, clearing the previously followed quest tracker so a second `select_quest`
  before calling `do_current_quest` does not re-ask about the already-abandoned quest, and activating the new quest);
  Neuro then calls `do_current_quest` when ready to travel.
- Skyrim's `GetJournalTextForInstance` prose: FNV has no player-facing journal prose (see
  `docs/design/quest-description-on-first-follow.md`); the confirmation shows each quest's Pip-Boy overview instead.
- Skyrim's lack of timeout: in neuro-FNV the confirmation window times out after a bounded duration (`45 s`) and
  defaults to `"no"`, so a dropped or ignored force never strands the global force guard.

## Proposed design

### Modules touched / added

1. **Engine-free policy & formatting (`src/Context/QuestFollowLogic.hpp`, `src/Context/QuestFollowLogic.cpp`):**
   - `Quests::CourseChangeController` tracks:
     - `followedQuestFormId` (set when `do_current_quest` begins a route, cleared on `"yes"` confirmation or when the
       followed quest is no longer active, reset on load/disconnect).
     - Pending confirmation state: generation counter, `oldQuestFormId`, `oldQuestSummary`, `newQuestFormId`,
       `newQuestSummary`, `newObjectiveDescription`, elapsed timer (`kCourseChangeConfirmTimeout = 45.0f`).
   - Decision API:
     - `EvaluateSwitch(activeRouteQuestId, previousFollowedStillActive, targetQuestId, gameplayBlocked, forceOutstanding)`:
       returns `SwitchDecision`:
       - `Immediate` (same quest, or no active followed quest / previous quest finished),
       - `NeedConfirmation` (different quest while route runs or previously followed quest is still active, and no
         menu/force blocks opening the confirmation),
       - `RejectPendingConfirmation` (a confirmation is already open),
       - `RejectForceBusy` (another `ActionWindow` owns the global force),
       - `RejectMenuOpen` (a menu is currently blocking gameplay, so a gameplay confirmation force should not fight
         menus for the force guard).
     - `StartConfirmation(...)` -> begins pending confirmation and returns the force `query` and `state`.
     - `Tick(dt, oldQuestStillActive, newTargetStillValid, gameplayBlocked)` -> returns `TickOutcome` (`None`,
       `TimedOut`, `CancelledByMenu`, `CancelledTargetInvalid`, `CancelledOldQuestFinished`).
     - `Resolve(generation, confirm)` -> validates generation, transitions state, clears `followedQuestFormId` on
       confirm, and returns the silent context message to send.
   - `FormatSelectQuestMessage(previousQuestId, previousQuestName, stoppedRoute, newSelectionName, newSelectionDescription)`:
     clear, consistent `## Selected quest` wording including what changed (aligned with todo 41).

2. **Concrete action (`src/Actions/Gameplay/ConfirmQuestChangeAction.hpp`, `.cpp`):**
   - Action name: `confirm_quest_change`.
   - Schema (`JsonSchema`): object with one required property `"choice"` of type `string`, `enum: ["yes", "no"]`.
   - Validation: `ActionData::Parse`, checks object with `Size() == 1`, `GetString("choice", choice)`, normalizes ASCII
     case (`"yes"` / `"no"`), calls `GameplayHandler::ValidateQuestChangeConfirmation(confirm, snapshot, error)`.
   - Revalidation: `GameplayHandler::RevalidateQuestChangeConfirmation(snapshot, error)`. For `"yes"`, also revalidates
     that the proposed quest/objective/target is still active (`RevalidateQuestSelection`). For `"no"`, only checks that
     the same confirmation generation is still pending (so `"no"` always succeeds cleanly).
   - Execution (after `ActionRegistry` closes/unregisters the `ActionWindow` and sends `action/result`): calls
     `GameplayHandler::ExecuteQuestChangeConfirmation(snapshot)`.

3. **Gameplay owner (`src/GameplayHandler.hpp`, `src/GameplayHandler.cpp`):**
   - Owns `Quests::CourseChangeController`, `Quests::QuestOverviewTracker`, and
     `std::unique_ptr<Actions::ActionWindow> g_confirmWindow`.
   - `ValidateQuestSelection` / `RevalidateQuestSelection`: checks `EvaluateSwitch` when a confirmation is already
     pending, or when confirmation is needed while a menu or another force is active (rejecting cleanly with an
     actionable message instead of silently bypassing confirmation or fighting the force guard).
   - `SelectQuest`:
     - If `EvaluateSwitch` says `Immediate`: performs the switch immediately (stops Quest-owned Walker if running,
       clears `g_currentQuestRoute`, sets `g_selectedObjective`, activates quest, sends `## Selected quest` context).
     - If `EvaluateSwitch` says `NeedConfirmation`: builds Pip-Boy overviews for both the old followed quest and the
       proposed new quest, creates `g_confirmWindow` with `ConfirmQuestChangeAction`, sets force
       (`priority = Medium`, `ephemeralContext = false`), and calls `g_confirmWindow->Register()`.
       - On `Register()` success: records pending confirmation in `CourseChangeController` and calls
         `QuestOverviewTracker::MarkShown` for **both** the old and new quest IDs. Quest A keeps walking!
       - On `Register()` failure: retains `Closing` window if needed, otherwise discards; leaves old quest untouched and
         notifies Neuro that the confirmation could not be opened.
   - `Process(bool gameplayBlocked)`:
     - Cleans up `Ended` confirmation windows and retries `Closing` windows.
     - While a confirmation is pending (and not awaiting `HasPendingResult("confirm_quest_change")`):
       - Ticks the controller (`TimeUtils::FrameSeconds()`).
       - If `gameplayBlocked` becomes true (e.g., dialogue or popup opened), closes `g_confirmWindow` immediately to
         yield the process-wide force guard to the menu, treats the interruption as `"no"`, and sends a brief silent
         note.
       - If the timeout (`45 s`) expires, closes `g_confirmWindow`, treats as `"no"`, and sends a silent note.
       - If the old followed quest finishes/disappears or the proposed target becomes invalid, closes `g_confirmWindow`
         and notifies Neuro.
   - `Reset()`: calls `g_confirmWindow->Release()`, resets both `CourseChangeController` and `QuestOverviewTracker`.
   - `SelectQuestAction.cpp`: updates action description to mention confirmation when switching away from a followed
     quest.

## Engine-free logic and tests

`src/Context/QuestFollowLogic.*` compiles on the host with zero engine headers and is tested in
`tests/QuestFollowLogicTests.cpp` (registered in `tests/CMakeLists.txt`), covering:
- Immediate switch when no quest was followed, when selecting the same quest (same or different objective), or when the
  previously followed quest is no longer active.
- Confirmation required while a quest route is running and while a previously followed quest is still active even after
  the walk stopped/was interrupted (Skyrim-style).
- Rejection when a confirmation is already pending, another force is outstanding, or a menu is open.
- `"yes"` clears `followedQuestFormId` so a subsequent `select_quest` before calling `do_current_quest` does not re-ask;
  `"no"` keeps `followedQuestFormId` so another switch attempt asks again.
- Timeout (`45 s`) resolves as `"no"`, keeping `followedQuestFormId`.
- Menu interruption, old quest finishing, and target invalidation cancel the pending confirmation cleanly.
- Stale generation rejection.
- ActionWindow + ActionRegistry dispatch order test (`FakeNeuro`): validate -> revalidate -> unregister window ->
  `action/result` -> execute.

## Unverified assumptions

- `45 s` confirmation timeout and `Medium` force priority have not been playtested on stream; tune if Neuro needs more
  or less time to finish speaking.
- Interaction when a game popup or dialogue opens on the exact same frame as `confirm_quest_change`: `GameplayHandler`
  releases the force on that frame in `Process(true)` and menu handlers retry after `kRegisterRetryDelay` (`500 ms`),
  which matches existing menu obstruction handling but needs live verification.
- Exact runtime behavior of `select_quest` while a Quest-owned Walker route is mid-leg (confirming Quest A keeps
  walking undisturbed during the prompt and after `"no"`).

## Manual in-game checklist

1. Follow quest A with `do_current_quest`, then call `select_quest` for quest B: `confirm_quest_change` force arrives
   naming both A and B with their Pip-Boy overviews; quest A keeps walking.
2. Answer `"no"`: window unregisters, quest A stays selected and continues walking, silent note confirms keeping A.
3. Call `select_quest` for quest B again and answer `"yes"`: window unregisters, quest A's walk stops, quest B becomes
   selected (`player->activeQuest`), and `do_current_quest` on B does **not** repeat B's overview (todo 52).
4. Interrupt quest A's walk with `move_to_object` (todo 50) or `stop_move` while A is still active, then call
   `select_quest` for quest B: confirmation still triggers (Skyrim-style).
5. Complete or fail quest A, then call `select_quest` for quest B: switches immediately with no confirmation.
6. With quest A selected and followed, call `select_quest` for another objective/target of quest A: switches immediately
   with no confirmation.
7. With no quest followed yet (fresh load), call `select_quest`: switches immediately with no confirmation.
8. Ignore `confirm_quest_change` for 45 seconds: times out as `"no"`, unregisters cleanly, quest A keeps walking, and
   subsequent forces (e.g., dialogue/popup) still work.
9. While `confirm_quest_change` is pending, open a menu or trigger a dialogue/popup: confirmation cancels as `"no"`,
   releases the force guard, and the menu's own force opens cleanly.
10. Load a save or disconnect while `confirm_quest_change` is pending: state resets cleanly with no stale force held.
