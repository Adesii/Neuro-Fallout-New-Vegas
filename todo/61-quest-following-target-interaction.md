# 61 - Rethink auto-interacting with targets when following quests

Status: open
Area: Quests / Walker (`src/GameplayHandler.cpp`: `DoCurrentQuest`, `ContinueCurrentQuest`, `ProcessWalkerEvents`; `src/Actions/Gameplay/DoCurrentQuestAction.cpp`; `src/WalkerHandler.cpp`)
Source: designer, 2026-12-30
Related: `60-stop-quest-route-on-objective-change.md`, `to_verify/50-quest-route-interrupt-by-move-interact.md`, `to_verify/26-walker-interaction-and-feedback.md`, `to_verify/41-query-quests-selected-line.md`

## Problem
Currently, `DoCurrentQuest()` and `ContinueCurrentQuest()` (`src/GameplayHandler.cpp`) choose the Walker intent for
every quest step with:

```cpp
const Walker::Intent intent =
    Walker::CanInteract(target->GetFormID()) ? Walker::Intent::Interact : Walker::Intent::Move;
```

Because almost every NPC, container, door, activator, and item is classified as interactable, following a quest via
`do_current_quest` automatically activates/interacts with the quest target upon arrival.

In practice, blindly interacting with quest targets is often the wrong behavior:
- Many objectives only ask you to go to a location, meet/follow an NPC, or investigate a scene; interacting with the
  target automatically can force unwanted dialogue, steal owned items, pick up objects prematurely, open containers, or
  walk up to activate a hostile enemy or combat objective instead of letting Neuro decide how to approach it.
- Even when talking or interacting *is* what Neuro wants, separating "navigate to the objective" from "choose what to
  do when you get there" gives Neuro real agency over how to handle the target (talk, attack, sneak, inspect nearby
  objects, loot, etc.).

## Goal
Design and implement a better arrival/interaction model for `do_current_quest` so following a quest navigates reliably
to the objective without blindly auto-interacting with final quest targets, while still making it effortless for Neuro
to act once she arrives.

## Design options (to settle with the designer)
1. **Option A — Move-only on final targets, auto-use intermediate load doors only (recommended baseline):**
   - Intermediate teleport/load doors on the way to another cell (`IsDoorStep(stepFormId, route)`) keep
     `Walker::Intent::Interact` so multi-cell quest routes still walk through doors automatically.
   - The final quest target (`stepFormId == route.targetFormId`) uses `Walker::Intent::Move`: Walker walks up to the
     target, faces it, stops, clears `g_currentQuestRoute` (marking the walk complete), and tells Neuro she has arrived
     (naming the target and its category, e.g., NPC, enemy/hostile, container, door, item, activator) so she can choose
     to `interact_with_object`, `attack`, `query_nearby`, etc.
   - Note on usability: if Neuro arrives at a target and wants to interact with it right away, she currently needs its
     object id from `query_nearby` (unless we also populate/expose a way to interact, or remind her to run
     `query_nearby` / include a refreshed nearby snippet). Worth deciding how smooth that follow-up step should be!
2. **Option B — Optional `interact` flag on `do_current_quest` (default `false`):**
   - Same as Option A by default (`do_current_quest` navigates to the target and stops), with an optional boolean
     parameter (e.g., `interact: true`) if Neuro explicitly wants to both travel to and interact with the target in one
     call.
   - Tradeoff: slightly richer action schema, and Neuro might still pass `interact: true` out of habit when she shouldn't.
3. **Option C — Selective auto-interaction by target type:**
   - Auto-interact only for specific safe target types (e.g., intermediate load doors, or non-hostile doors/activators)
     and move-only for NPCs, enemies, items, and containers.
   - Tradeoff: harder to explain clearly in the action description and still has edge cases (e.g. trapped/locked/owned
     activators or doors leading into danger).

## Notes
- **Arrival completion and route state:** Today, `ProcessWalkerEvents()` sets `g_completedQuestStep = event.targetFormId`
  on `EventType::Completed`, leaving `g_currentQuestRoute` set so `ContinueCurrentQuest()` idles on that step until the
  objective changes. If final quest targets stop auto-interacting, arriving at the final target should probably clear
  `g_currentQuestRoute` (keeping the quest selected) and send a **non-silent** arrival message so Neuro knows she has
  reached the destination and is expected to decide what to do next — rather than sitting silently waiting for an idle
  poke while `query_quests` still says the route is running.
- **Keep intermediate door behavior intact:** `IsDoorStep(stepFormId, route)` in `src/GameplayHandler.cpp` already
  distinguishes a load door leading to another area from the objective's own target. Intermediate doors should still be
  opened/used automatically so cross-cell travel works seamlessly.
- **Check `Walker::InteractionReach` for Move vs Interact on moving NPCs:** `src/WalkerHandler.cpp` uses
  `kInteractionDistance` (100 units) for `Intent::Move`, versus `kActorInteractionDistance` (150 units) for
  `Intent::Interact` with actors. Verify that moving to a walking/patrolling quest NPC completes cleanly at 100 units
  (or uses an actor-appropriate arrival reach for `Intent::Move` on actors) without chasing them endlessly.
- **Update action documentation:** Update `DoCurrentQuestAction`'s description in
  `src/Actions/Gameplay/DoCurrentQuestAction.cpp` (and any related context strings in `WalkerLogic` / `GameplayHandler`)
  so Neuro isn't told that `do_current_quest` automatically interacts with the target when it no longer does.
- **Engine-free policy:** Put the step-intent decision (door step vs final target, and any target-category / option
  rules) and arrival message formatting in an engine-free helper (e.g. `src/Movement/WalkerLogic.*` or
  `src/Context/QuestFollowLogic.*`) with host tests in `tests/`.
- **Interaction with todo 60:** Todo 60 stops the route immediately if the objective changes *before* arrival (e.g.,
  proximity trigger). This task governs what happens *on arrival* (and whether `Intent::Interact` is used at all) when
  the objective has not changed yet.

## Open questions (for the designer)
1. Which option fits best: **Option A** (always move-only for final targets; auto-use intermediate load doors only),
   **Option B** (move-only by default with an opt-in `interact` parameter), or **Option C** (selective auto-interact by
   target type)?
2. Upon arriving at a final quest target without interacting, should we also give Neuro an immediate way to act on it
   (e.g., include a fresh `query_nearby` slice or assign/report the target's nearby id, or simply send a non-silent
   arrival notice and let her call `query_nearby` / `query_enemies` as needed)?
3. Should arriving at the final quest target clear `g_currentQuestRoute` right away (so `query_quests` reports the
   route is idle and `do_current_quest` can be called again if the NPC walks away)?

## Before starting
- Read `CLAUDE.md` and `.claude/skills/neuro-fnv-actions/SKILL.md` (if changing `do_current_quest`'s schema or
  description).
- Check `todo/60-stop-quest-route-on-objective-change.md` so arrival handling and objective-update stopping share clean
  lifecycle logic without conflicting messages.

## Done when
- `do_current_quest` follows the agreed intent policy (does not blindly auto-interact with final quest targets; still
  traverses intermediate load doors smoothly).
- Arriving at a final quest target gives Neuro clear, actionable context and leaves route state clean.
- `DoCurrentQuestAction`'s description matches the implemented behavior.
- Engine-free policy and formatting logic have host tests (`bash tools/test.sh`), changed files are formatted with
  `clang-format -i`, and `just debug` passes.

## Manual in-game checks
1. Follow a quest whose final target is an NPC (in the same area): Walker navigates up to the NPC, stops and faces
   them without forcing dialogue automatically, and sends a clear arrival message so Neuro can choose whether to talk
   or do something else.
2. Follow a quest whose final target is an item, container, or hostile enemy: Walker navigates up to the target without
   auto-stealing, auto-opening, or trying to activate an enemy.
3. Follow a quest whose target is behind one or more load doors in another cell: Walker still automatically opens/uses
   the intermediate load doors, then uses the new non-auto-interact behavior once it reaches the final target in the
   destination cell.
4. Follow a quest targeting a patrolling/moving NPC: Walker reaches them and completes cleanly without chasing them
   forever.
5. After arrival, verify `query_quests` reports the route state accurately and calling `interact_with_object`,
   `attack`, or `do_current_quest` works cleanly.
