# 52 - Send a quest's description the first time she follows it

Status: to verify
Area: Context / quests (`GameplayHandler`, quest observation, `do_current_quest`)
Source: designer, 2026-11-09, from reading how the Skyrim integration handles quests
Related: `51-confirm-quest-course-change.md`, `to_verify/41-query-quests-selected-line.md`

## Skyrim behaviour (idea source only)
`get_quest_journal_description_if_never_shown` (`WalkerProcessor.cpp` around line 859, used at 12081 and 12355) sends
the quest's long journal description once, the first time the quest is followed (and again inside the course-change
confirmation). Later follows do not repeat it. Reason: she learns what the quest is about and why she is going
there, without the description cluttering every query or message.

## Here
The listing and notifications carry only `QuestName: objective text` (`ObjectiveText`). Nothing tells her the story of
the quest, so she walks to targets without knowing why.

## Work
1. Find out what FNV offers (**unverified**): objective text is known (`BGSQuestObjective`), but whether a quest has a
   longer journal-style description reachable from `TESQuest` (notes, stage log entries, the Pip-Boy quest page text)
   must be checked in `src/defs/`, NVSE/JG definitions and `docs/reference-research.md` sources before designing. If only
   the objective text exists, the "description" is that text plus the quest name, and this todo shrinks to "say it once
   with context when the follow starts".
2. Remember which quests already had their description shown (set of quest form ids, reset on game load, like the
   other observation state in `GameplayHandler`), in an engine-free helper with host tests.
3. On the first `do_current_quest` for a quest, send the description as a silent context before/with the start message;
   not again on later follows, and not for quests whose description was shown through the course-change window (todo 51).
4. Never send it from the notification path; the `query_quests` result stays short.

## Done when
The first time a quest is followed Neuro gets its description once; following it again does not repeat it.

## Manual in-game checks
1. `do_current_quest` on a fresh quest (ideally mid-quest with completed and active objectives): a silent `## Quest overview: <Name> (<category>)` context arrives once, immediately before the Walker start message.
2. Stop (`stop_move` or `move_to_object`) and follow it again: no second overview.
3. Follow a different quest: its own overview arrives once.
4. Trigger todo 51 confirmation for quest B while following A, confirm Yes, then `do_current_quest` on B: no duplicate overview is sent for B.
5. Load a save / start a new game: memory resets and the overview is shown again once.
6. Confirm `query_quests` and quest-update notifications (`ObserveQuests`) remain short and never send the overview.

## Decisions & FNV findings (2026-12-11)
- Inspected `FalloutNV.esm` (436 `QUST` records, 372 named) and all 8 official add-on ESMs plus `menus/main/map_menu.xml` and `FalloutNVAccess` (`MapMenuHandler.cpp`): FNV has no player-facing journal prose. `CNAM` (`TESQuestStageItem::GetLogEntry`, `0x60FDB0`) is never rendered by the Pip-Boy and holds internal Obsidian developer notes/comments on only 97/372 base-game quests.
- Designer decision (2026-12-11): send the **Pip-Boy quest overview** (quest name, category, completed objectives as quest history, and all current displayed objectives including markerless ones).

## Result (2026-12-11)
Design note: `docs/design/quest-description-on-first-follow.md`.

Built:
- Engine-free `Quests::QuestOverviewInput`, `Quests::FormatQuestOverview`, `Quests::FormatQuestSummaryBlock`, and `Quests::QuestOverviewTracker` in `src/Context/QuestFollowLogic.{hpp,cpp}`, host-tested in `tests/QuestFollowLogicTests.cpp`.
- `GameplayHandler::ReadQuestOverview` (`src/GameplayHandler.cpp`): collects completed (`eQObjStatus_displayed | eQObjStatus_completed`) and active (`eQObjStatus_displayed`) objectives for a quest from `player->questObjectiveList`, along with `QuestName` and `QuestCategory`.
- `GameplayHandler::DoCurrentQuest`: after `Walker::Start` succeeds, sends the formatted overview silently (`silent = true`) once per quest and marks it shown only on `SendContext` success.
- Coordinated with todo 51: registering the persistent (`ephemeralContext = false`) `confirm_quest_change` window marks both the old and new quests shown so `do_current_quest` does not repeat them.
- `GameplayHandler::Reset`: clears `QuestOverviewTracker` on load/new game/disconnect. `ObserveQuests` and `QueryQuests` remain untouched.

Checks run:
- `clang-format -i` on all changed C++ files.
- `bash tools/test.sh`: 445 tests pass (including `tests/QuestFollowLogicTests.cpp`).
- `just debug`: 32-bit Windows MSVC Debug build (`neuro-fnv.dll`) succeeded.

Unverified in game:
- Ordering of completed objectives in `player->questObjectiveList` (chronological vs reverse) and retention of completed objectives after loading a mid-quest save.
- Delivery timing relative to the Walker `Started` context message in live gameplay.
