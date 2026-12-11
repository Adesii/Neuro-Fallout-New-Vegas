# 04 - Quest categories: main / DLC / optional

Status: to verify

## Problem
`query_quests` and `select_quest` list every quest alike, but quests differ: main story, DLC, and optional/side
quests. Neuro cannot tell what is a main objective.

## Goal
Group (or label) quests by category and make sure Neuro can choose by category or at least see it.

## Notes
- Code: `src/Actions/Gameplay/QueryQuestsAction.*`, `SelectQuestAction.*`, `DoCurrentQuestAction.*`, and the Pip-Boy
  quest handling in `src/Menus/PipBoyHandler.*`.
- Open question to answer first: what in the data distinguishes them? Candidates: the quest form's mod index (DLC
  plugin load-order prefix / master name), the quest flags (e.g. "Start Game Enabled", priority), the Pip-Boy quest
  list order, GECK quest "Priority"/"Event". Do NOT guess flags: check reference repos and `docs/reference-research.md`,
  and the private menu extracts for the Pip-Boy quest tab, and verify in game.
- DLC detection by master file is the most reliable; main vs optional probably needs a quest-priority or name-based
  rule. Ask the designer how Neuro should prefer them (e.g. main first, DLC marked, optional last).
- Keep ordering stable between calls; test the grouping/ordering logic on the host if it is engine-free.

## Decision (designer, 2026-10-21)
Ordering: **main story first, then optional/side quests, DLC quests labelled** with their DLC name but sorted by their
own priority. Neuro can still pick any quest. Every line in `query_quests` carries a category tag. The data source for
main vs optional is still the research question above.

## Done when
Quest lists show a category, ordering follows the designer's preference, and the checklist covers a DLC and a side quest.

## Grouped listing (added 2026-11-10, implemented, to verify in game)

Folded in from a review of `query_quests` after todo 41: the list was flat ("Quest: objective" on every line), an
objective with several targets showed up as several identical-looking lines, and displayed objectives without any
usable target (no map marker) were missing entirely.

Built (`src/Context/QuestListing.*`, host-tested in `tests/QuestListingTests.cpp`; `GameplayHandler::QueryQuests`):
- One `### <quest>` heading per quest, its objectives below it. The selected quest's heading says "(selected)" (the
  todo 41 line at the top stays).
- An objective with several targets: one line per target, "(place k of n)", each with its own id and location.
- A displayed objective with no usable target is listed under its quest without an id: "... - no map marker, so it
  has no id to select or follow".
- Order is unchanged (quest priority, then quest, objective, target), now shared by the catalog sort and the listing
  (`Quests::ListedBefore`), so ids still read top to bottom and `select_quest` ids mean the same entries.

Category tags: see "Categories" below.

Unverified in game: that markerless objectives really are the displayed objectives `BuildQuestCatalog` skipped (and
not hidden or stale ones), and how the headings read for Neuro.

Manual in-game checks:
1. `query_quests` with two or more active quests: each has its own heading, ids are 1..n top to bottom, and
   `select_quest` with an id picks the line it is printed on.
2. An objective with several markers (e.g. a "kill" or "collect" objective): numbered places, each id selectable.
3. An objective without a map marker: listed under its quest without an id, and the Pip-Boy shows the same objective.
4. The selected quest's heading carries "(selected)".

## Categories (2026-11-10, completed 2026-12-11)

### Research: what in the data distinguishes them
- **No main/side field.** `TESQuest` (FNV 1.4.0.525) holds flags, priority, delay, stages, objectives/variables,
  conditions, script locals, current stage and the editor ID, nothing else. Three definitions agree: vendored
  `libs/nvse/JG/nvse/GameForms.h` (`TESQuest`, +0x3C flags, +0x3D priority, +0x64 `editorName`), JIP-LN-NVSE
  `nvse/GameForms.h` (`TESQuest`, same layout, flag enum) and JohnnyGuitarNVSE `JG/internal/Game/Bethesda/TESQuest.hpp`
  (`_QuestFlags`: enabled, completed, allow repeated topics/stages, starts enabled, displayed in HUD, failed; and
  "GetEditorName ... works in vanilla"). None of the flags says "main story". Skyrim's quest type does not exist here.
- **DLC: by defining plugin.** A form id's top byte is the load-order index of the file that defines it. The file is
  `TESDataHandler::pFileArray[index]` with `uiCompiledFileCount` as bound (JG `TESDataHandler.hpp`, singleton
  `0x11C3F2C`), `TESFile::GetName()` the file name. JIP `GameData.h` reads the same array as
  `ModList::loadedMods` in `GetNthModName`, also from `*(DataHandler**)0x11C3F2C`. (JG's offset comments for
  `uiCompiledFileCount`/`pFileArray` say 0x214/0x218, but with an 8-byte `BSSimpleList` at 0x210 the compiled offsets
  are 0x218/0x21C, which is what JIP's `ModList` (`loadedModCount` +0x08, `loadedMods` +0x0C at 0x210) says.)
- **Main vs side & add-on master filenames (verified 2026-12-11 from local ESMs).** The 2026-11-10 Cloud session could
  not access the ESMs or wikis; on 2026-12-11 all 9 official add-on master filenames were verified from local game
  `Data/*.esm` files and the 27 base-game main-story Editor IDs were verified from `FalloutNV.esm` `QUST` records.
- **Pip-Boy:** FalloutNVAccess `src/menus/MapMenuHandler.cpp` reads the quest list flat (name, `_selected` trait,
  flags); nothing in it groups quests by category.

## Result (2026-12-11)

Built (`src/Context/QuestListing.*`, `src/Actions/Gameplay/QueryQuestsAction.cpp`, `src/GameplayHandler.cpp`, host-tested
in `tests/QuestListingTests.cpp`):
- `Quests::Classify(pluginFile, editorId, mainEditorIds)` in `src/Context/QuestListing.*`:
  - Base game (`FalloutNV.esm`, any case) or empty plugin name: matches `editorId` (case-insensitively) against
    `MainQuestEditorIds()` to tag `"main story"` (`CategoryKind::Main`) or `"side quest"` (`CategoryKind::Side`).
    Passing an empty span still falls back to `"base game"` (`CategoryKind::BaseGame`).
  - Official add-on masters (all 9 filenames verified against local `Data/*.esm` files): `DeadMoney.esm` -> `"DLC: Dead
    Money"`, `HonestHearts.esm` -> `"DLC: Honest Hearts"`, `OldWorldBlues.esm` -> `"DLC: Old World Blues"`,
    `LonesomeRoad.esm` -> `"DLC: Lonesome Road"`, `GunRunnersArsenal.esm` -> `"DLC: Gun Runners' Arsenal"`, and
    `CaravanPack.esm`, `ClassicPack.esm`, `MercenaryPack.esm`, `TribalPack.esm` -> `"DLC: Courier's Stash"`.
  - Any other plugin: `"mod: <file name without extension>"`.
- `kMainQuestEditorIds` (`src/Context/QuestListing.cpp`) populated with the 27 base-game main-story Editor IDs verified
  from `FalloutNV.esm` `QUST` records:
  - Act I (3): `VCG01` (Ain't That a Kick in the Head), `VMQ01` (They Went That-a-Way), `VMQTops` (Ring-a-Ding-Ding!)
  - Mr. House (9): `VMQHouse1`..`VMQHouse8`, `VHDHouseBattle` (All or Nothing)
  - Independent / Yes Man (6): `VMQYesManFailsafe` (Wild Card: Ace in the Hole), `VMQYesMan01` (Wild Card: Change in
    Management), `VMQYesMan01a` (Wild Card: You and What Army?), `VMQYesMan02` (Wild Card: Side Bets), `VMQYesMan03`
    (Wild Card: Finishing Touches), `VHDIndependentBattle` (No Gods, No Masters)
  - NCR (5): `VMS23` (Things That Go Boom), `VMS29` (Kings' Gambit), `VMQ05` (For the Republic, Part 2), `VMQ03a`
    (You'll Know It When It Happens), `vHDBattleController` (Eureka!)
  - Caesar's Legion (4): `VMQ02` (Render Unto Caesar), `VMS35` (Et Tumor, Brute?), `VMQ03b` (Arizona Killer),
    `VHDLegionBattle` (Veni, Vidi, Vici)
  - Deliberately excluded: cut content (`VMQHouseLockdown`, `VMQHouse`, `VMQ04`, `VMQ06`), optional Goodsprings
    tutorials (`VCG02`, `VCG03`), and passive warning quests (`VMQCaesarFail`, `VMQNCRFail`, `VMQHouseFail`).
- Ordering (`Quests::CategoryRank` + `Quests::ListedBefore`): main story sits first (rank 0), and side/DLC/mod quests
  share rank 1 so DLC and side quests interleave by quest priority. Catalog ids and `BuildQuestListing` share this order.
- `GameplayHandler`: `QuestPluginFile`, `QuestEditorId`, and diagnostic `_DMESSAGE` lines
  (`Quest <formid> "<name>" editor=<id> plugin=<file> priority=<n> category=<tag>`).
- `QueryQuestsAction` (`src/Actions/Gameplay/QueryQuestsAction.cpp`): description updated to note that quests are
  grouped with category tags (main story first).

Unverified in game:
- Runtime `TESDataHandler::pFileArray` offset (`0x218`/`0x21C` vs JG comment `0x214`/`0x218`): verify `Quest ... plugin=`
  log lines report `FalloutNV.esm`, DLC masters, and mod filenames properly.
- Runtime `TESQuest::editorName` population: verify `Quest ... editor=` log lines are populated in game and match the
  `FalloutNV.esm` `QUST` Editor IDs.
- Designer confirmation on whether NCR/Legion Act II lead-ins `VMS23` (Things That Go Boom), `VMS29` (Kings' Gambit),
  and `VMS35` (Et Tumor, Brute?) count as main story (currently included).
- Full Windows DLL build (`just debug`) and host tests (`bash tools/test.sh`) pass; in-game verification of runtime behavior and grouped/markerless objectives (see `## Grouped listing`) remains.

Manual in-game checklist:
1. Main quest is listed first with `"main story"`, even when active side/DLC quests have higher priority.
2. Side quest is tagged `"side quest"`.
3. DLC quest is tagged `"DLC: <name>"` and priority-ordered (interleaved) with side quests.
4. Mod quest is tagged `"mod: <file>"`.
5. `select_quest` ids match the printed lines in `query_quests`.
6. Check `Quest ... editor=` and `plugin=` log lines to confirm runtime `TESQuest::editorName` and `TESDataHandler::pFileArray`.
