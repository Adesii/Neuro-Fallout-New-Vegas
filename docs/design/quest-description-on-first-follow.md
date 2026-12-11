# Quest Description on First Follow (Todo 52)

## Goal

Give Neuro the context of a quest the first time she follows it with `do_current_quest`, without repeating that
overview on later follows, without cluttering `query_quests`, and without sending it from quest-update notifications.
Coordinate with the quest course-change confirmation (todo 51) so quests already summarized in that confirmation are
not repeated when followed afterward.

## Skyrim behavior (idea source only)

Reference: `Neuro-Skyrim-Integration` (`8cbec85`), `src/Misc.cpp` (lines 1152–1170) and `src/WalkerProcessor.cpp`
(lines 137, 859–896, 12081–12087, 12355–12361, 21612–21616).

- **Trigger:** When starting to follow a quest (`walk_to_quest_by_index`), Skyrim calls
  `get_quest_journal_description_if_never_shown(current_quest_followed)`. It also marks both the old and new quests
  shown inside `confirm_change_quest_course` after that force is sent.
- **Content:** `TESQuest::GetJournalTextForInstance(bsstring, currentInstanceID)` wrapped as
  `"(Quest notes: <text>)"` and embedded into the `[Started following quest: ...]` message.
- **Memory:** `std::map<RE::TESQuest*, std::vector<uint32_t>> followed_quests` keyed by quest pointer and radiant
  `currentInstanceID`, kept in memory for the session.
- **Why:** She learns why she is heading somewhere the first time she picks up a quest, without the description
  bloating every quest listing or repeated follow.

## FNV research: what quest text actually exists

Verified against local FNV game files, vendored headers, reference plugins, and private menu XML:

- **All `QUST` subrecords in `FalloutNV.esm` (436 quests, 372 named):**
  - `EDID` (editor ID), `FULL` (`TESFullName`, quest title), `DATA`, `SCRI`, `CTDA`, `INDX`, `QSDT`, `SCHR`/`SCDA`/
    `SCTX`/`SCRO`, `NAM0` (next quest form ID), `QOBJ`, `NNAM` (`BGSQuestObjective::displayText`), `QSTA` (targets),
    and `CNAM` (stage log entry).
- **`CNAM` is NOT player-facing quest prose in FNV:**
  - `TESQuestStageItem::GetLogEntry(TESForm*)` (`0x60FDB0`, `JohnnyGuitarNVSE` `5361798`
    `JG/internal/Game/Bethesda/TESQuestStageItem.cpp`, `JIP-LN-NVSE` `5a30ac4` `nvse/GameScript.h` `QuestLogEntry`) is
    an Oblivion leftover that FNV's UI never displays.
  - Private Pip-Boy XML (`menus/main/map_menu.xml`, `MM_QuestsList` + `MM_QuestObjectivesList`) and `FalloutNVAccess`
    (`d24c62e`, `src/menus/MapMenuHandler.cpp` `HandleQuestsTab` / `ReadAllObjectives`) confirm the Pip-Boy Quests
    tab displays **only** the quest title and the quest's `BGSQuestObjective` entries (both active and completed).
  - Direct inspection of `FalloutNV.esm` and all 8 official add-on ESMs shows `CNAM` is absent on most quests (only
    97/372 named quests in `FalloutNV.esm`, 7/39 in `DeadMoney.esm`, 3/40 in `HonestHearts.esm`, 6/41 in
    `OldWorldBlues.esm`, 0/19 in `LonesomeRoad.esm`) and contains **internal Obsidian developer comments and test
    notes** (e.g. *"Quest objectives 5, 15, 25, & 35 are extra incase we want to change things after text lock."*).
    Exposing `CNAM` would violate the rule *"Give Neuro only information available to a human player."*
- **What a human player DOES see on the Pip-Boy Quests tab:**
  - Quest title (`TESFullName`) + category (`Quests::Classify`),
  - Completed displayed objectives (`status & (eQObjStatus_displayed | eQObjStatus_completed)` == `3`), which tell the
    story of what has already happened in the quest and are currently filtered out of `query_quests`,
  - All currently active displayed objectives (`(status & 3) == eQObjStatus_displayed`), including markerless ones.

## Neuro-SDK contract check

Reference: `neuro-sdk` (`0cad33a`), `API/SPECIFICATION.md`.

- Uses ordinary `context` with `silent: true` (matching Skyrim's non-interrupting follow context and todo 52 item 3).
- Markdown formatted starting at `##` (`## Quest overview: <Name> (<category>)`), routed through `NeuroSDK::SendContext`
  (ASCII folding via `WireText::ToAscii`).

## What transfers and what doesn't

**Transfers:**
- One-time per-quest overview sent silently on first `do_current_quest`, remembered by quest FormID in memory and reset
  on game load / disconnect (`GameplayHandler::Reset()`).
- Coordinated with todo 51: marking both quests as shown when the course-change confirmation force is registered so
  following the confirmed quest does not repeat its overview.
- Never sent from `ObserveQuests()` or `QueryQuests()`.

**Does not transfer:**
- Skyrim's `GetJournalTextForInstance` prose and `currentInstanceID` (FNV quests are not radiant instances and have no
  player-facing journal prose). Replaced by the Pip-Boy quest overview (designer decision, 2026-12-11): quest name,
  category, completed objectives (quest history), and all current displayed objectives.

## Proposed design

### Modules touched / added

1. **Engine-free helper (`src/Context/QuestFollowLogic.hpp`, `src/Context/QuestFollowLogic.cpp`):**
   - `Quests::QuestOverviewInput`: `questFormId`, `questName`, `category`, `completedObjectives`, `activeObjectives`.
   - `Quests::FormatQuestOverview(const QuestOverviewInput &overview)`: builds the `## Quest overview: ...` Markdown
     block with optional `Completed so far:` and `Current objectives:` bullet lists.
   - `Quests::QuestOverviewTracker`: tracks `std::unordered_set<uint32_t>` of shown quest FormIDs, with
     `HasShown(id)`, `MarkShown(id)`, `TakeOverviewIfUnseen(overview)`, and `Reset()`.

2. **Gameplay owner (`src/GameplayHandler.cpp`):**
   - `ReadQuestOverview(TESQuest *quest)`: reads `QuestName`, `QuestCategory`, and walks `player->questObjectiveList`
     for objectives belonging to `quest`:
     - `(status & kObjectiveDisplayMask) == (eQObjStatus_displayed | eQObjStatus_completed)` -> `completedObjectives`
     - `(status & kObjectiveDisplayMask) == eQObjStatus_displayed` -> `activeObjectives`
     (deduplicating empty/repeated strings while preserving list order).
   - `DoCurrentQuest(const QuestSelection &selection)`:
     - Starts Walker as today. If `Walker::Start` succeeds:
       - Calls `g_courseChange.OnFollowStarted(selection.questFormId)`.
       - If `!g_questOverviews.HasShown(selection.questFormId)`: builds `ReadQuestOverview(quest)` and sends
         `NeuroSDK::SendContext(overview.c_str(), true)`; only calls `MarkShown(selection.questFormId)` when
         `SendContext` succeeds (so a transient send failure does not permanently suppress the overview).
       - Note: `Walker::Start` queues its `Started` event for the next `ProcessWalkerEvents()` call, so the silent
         overview arrives immediately before/with the start message.
   - `Reset()`: clears `g_questOverviews`.

## Engine-free logic and tests

Tested in `tests/QuestFollowLogicTests.cpp`:
- First `TakeOverviewIfUnseen` returns formatted overview; second call for the same quest returns `std::nullopt`.
- Different quest returns its own overview; `Reset()` clears memory so previously shown quests are shown again.
- `MarkShown` (used by todo 51 confirmation) prevents a subsequent `TakeOverviewIfUnseen` from repeating the overview.
- Formatting covers: with and without category, with completed + active objectives, active-only, completed-only, and
  empty objectives fallback.

## Unverified assumptions

- Ordering of completed objectives in `player->questObjectiveList`: assumed to reflect the game's Pip-Boy display order
  (same list read by `ObserveQuests()` and `FalloutNVAccess`'s `MapMenuHandler`), but chronological vs reverse order
  has not been checked in game.
- Whether `player->questObjectiveList` retains all completed objectives across save/load (verified in engine headers
  that completed objectives carry `eQObjStatus_displayed | eQObjStatus_completed = 3`, needs live in-game check after
  loading a mid-quest save).

## Manual in-game checklist

1. Call `do_current_quest` on a fresh quest (ideally one with at least one completed objective and one active
   objective): a silent `## Quest overview: <Name> (<category>)` context arrives once, listing completed steps and
   current objectives, immediately before the Walker start message.
2. Stop (`stop_move` or `move_to_object`) and call `do_current_quest` on the same quest again: no second overview.
3. Follow a different quest: its own overview arrives once.
4. Trigger the todo 51 confirmation for quest B (while following A), answer `"yes"`, then call `do_current_quest` on B:
   B's overview was already in the confirmation window, so no duplicate overview is sent.
5. Load a save (or start a new game): memory resets, and calling `do_current_quest` sends the overview once again.
6. Verify `query_quests` and quest-update notifications (`ObserveQuests`) remain short and never emit the overview.
