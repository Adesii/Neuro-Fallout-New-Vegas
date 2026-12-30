# 60 - Stop do_current_quest when the quest objective changes or updates

Status: open
Area: Quests / Walker (`src/GameplayHandler.cpp`: `ContinueCurrentQuest`, `ObserveQuests`, `ClearCurrentQuestRoute`; new engine-free helper beside `src/Context/QuestFollowLogic.*`)
Source: designer, 2026-12-30
Related: `61-quest-following-target-interaction.md`, `to_verify/50-quest-route-interrupt-by-move-interact.md`, `to_verify/41-query-quests-selected-line.md`, `archive/35-quest-and-object-query-fixes.md`

## Problem
While `do_current_quest` is running, the route does not reliably stop when the followed quest's objective changes,
completes, or updates mid-walk.

Concrete example seen at the start of the game (Goodsprings tutorial, *Back in the Saddle*):
- The active objective is to meet Sunny Smiles behind the Prospector Saloon.
- Walking near Sunny automatically triggers a quest/objective update (the "meet Sunny" objective completes / advances
  to the next objective).
- Despite the objective updating, the active `Owner::Quest` Walker keeps going and still tries to interact with Sunny,
  which is wrong.

Inspecting `src/GameplayHandler.cpp` reveals why this happens:
1. **`ClearCurrentQuestRoute()` never stops Walker:** In `ContinueCurrentQuest()` (`src/GameplayHandler.cpp`), when the
   tracked `objectiveId` is no longer `eQObjStatus_displayed`, the quest finishes, or `player->activeQuest` changes, the
   code calls `ClearCurrentQuestRoute()` and returns — **without** calling `Walker::Stop()`. The already-running
   `Owner::Quest` Walker command keeps executing to completion (including activating/interacting with the stale target).
2. **Only `objectiveId` display status is checked, not broader objective/quest updates:** `ContinueCurrentQuest()` does
   not detect when the followed quest gains a new displayed objective, when the tracked objective's text or active
   targets change, or when the quest's set of displayed objectives changes while the old one is still briefly listed or
   reused.
3. **500 ms observation lag:** `ObserveQuests()` runs on a `kQuestObservationInterval` (500 ms) timer, so Neuro's
   `## Quest updates` notification can trail behind `ContinueCurrentQuest()` / `Walker::Process()`, leaving a half-second
   window where Walker can complete/activate the stale step before the update is processed.

## Goal
As soon as the followed quest's objective completes, disappears, changes text/targets, or updates to a new objective
while `do_current_quest` is active, immediately stop the `Owner::Quest` Walker (releasing all held inputs), clear
`g_currentQuestRoute`, and let Neuro react to the updated objective instead of finishing or interacting with the stale
target.

## Notes
- **Stop Walker cleanly when clearing an invalid/changed quest route:** Whenever `ContinueCurrentQuest()` detects that
  the followed objective is no longer current (completed, hidden, quest finished, active quest changed, objective text
  or target changed, or a new objective appeared on the followed quest), it must call `Walker::Stop()` if
  `Walker::IsActive() && Walker::GetOwner() == Walker::Owner::Quest`, clear `g_currentQuestRoute`, and make sure no
  held movement/activation state remains.
- **Snapshot the followed quest's objective state at `DoCurrentQuest` start:** Record enough engine-free state for the
  followed quest (e.g., tracked `objectiveId`, `displayText`, resolved `targetFormId`, and the set of currently
  displayed objectives / quest stage or flags on that quest) and check it every frame while `g_currentQuestRoute` is
  active — do not wait for the 500 ms `ObserveQuests()` cadence to notice a change on the followed quest.
- **Preserve multi-cell door transitions:** Passing through a load door on the way to an objective in another area
  (`IsDoorStep`) changes the intermediate Walker step from the door to the next door or target, *without* the objective
  itself changing. Do not mistake a normal area/door transition for an objective update.
- **Clear, non-duplicative feedback to Neuro:** When the route stops due to an objective update, flush/sync
  `ObserveQuests()` (or coordinate with it) so Neuro receives the updated objective immediately together with a concise
  note that her `do_current_quest` movement stopped because the objective changed (and that she can call
  `do_current_quest` again or `query_quests` if she wants to follow the new objective). Avoid spamming duplicate
  messages.
- **Check `g_selectedObjective`:** If the previously selected objective completed or vanished, make sure
  `g_selectedObjective` does not stay pinned to a stale completed objective (check how `ReadSelectedQuest()` and
  `PrepareCurrentQuest()` handle it).
- **Engine-free logic:** Extract the objective-change detection ("given the snapshot when following started and the
  current quest/objective snapshot, should the active route stop and why?") and message formatting into an engine-free
  helper (e.g., beside `src/Context/QuestFollowLogic.*`) with host tests in `tests/`.
- **Scope boundary:** Whether `do_current_quest` should auto-interact with targets in general (even when the objective
  has *not* changed) is tracked separately in `todo/61-quest-following-target-interaction.md`.

## Open questions (for the designer)
1. When a quest has multiple simultaneous objectives and an *unrelated* objective on the *same* quest changes or is
   added while following another objective, should that also stop `do_current_quest`, or only changes affecting the
   followed objective (plus any newly added objective on that quest)?
2. When the objective updates and stops `do_current_quest`, should the stop message be non-silent (prompting Neuro to
   decide her next step right away), or rely on `ObserveQuests()`'s non-silent `## Quest updates` message with a silent
   route-stopped note?

## Done when
- Any objective completion, text update, target invalidation, or new objective on the followed quest immediately stops
  the active `Owner::Quest` Walker and clears `g_currentQuestRoute` on that frame (no stale interaction or walk
  continuation).
- Multi-cell door transitions for an unchanged objective still continue automatically across doors.
- Engine-free change detection and formatting have host tests (`bash tools/test.sh`), changed files are formatted with
  `clang-format -i`, and `just debug` passes.

## Manual in-game checks
1. Start *Back in the Saddle* in Goodsprings and call `do_current_quest` for "Meet Sunny Smiles behind the Prospector
   Saloon": as soon as approaching Sunny updates the objective, Walker stops immediately and does **not** interact with
   Sunny; Neuro receives the updated objective cleanly.
2. While following another quest objective, complete or advance it mid-walk (e.g. via proximity trigger or console
   `SetStage`): movement stops on that frame, no held inputs remain, and `query_quests` shows the route is no longer
   running.
3. Follow a quest whose objective is behind a load door in another cell (objective itself does not change): Walker
   walks through the door and continues the route in the next cell without falsely stopping.
4. After an objective-update stop, calling `do_current_quest` again follows the new active objective without needing to
   re-run `select_quest` if the same quest is still selected.
