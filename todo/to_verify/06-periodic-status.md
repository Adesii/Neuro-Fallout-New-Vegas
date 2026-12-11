# 06 - Periodic status reminders

Status: to verify

## Problem
While waiting for something to finish (long dialogue sequences, the Vit-O-Matic during character creation, other
cutscene-like moments) Neuro hears nothing and does not know what is going on.

## Scope note (2026-10-21)
The generic idle/post-action nudge is a separate system, see `24-idle-poke-and-wakeup.md` (designer decision: Skyrim-style
generic non-silent poke, which also fires during idle gameplay). This todo is only about *describing what is going on*
while the game is busy or blocked. Do not merge the two; make sure a status reminder counts as activity for the poke
timer so they never stack.

Update (2026-10-24): the poke from todo 24 is in (`Context::IdlePoker`). A non-silent status reminder only has to be sent through
`NeuroSDK::SendContext`: that already calls `IdlePoker::NotifyPrompted()`, so a reminder counts as activity and the two never
stack. The poker treats a busy game (menus, Walker, combat, forces) as "not idle" on its own.

## Goal
A status reminder sent every ~5-10 s while the game is busy or blocked, describing where she is and what she is doing
(current menu/phase, active Walker command, combat engagement, dialogue speaker, waiting for ...).

## Notes
- Follow the SDK practices: occasional, meaningful, no streaming of small changes. Reminders should repeat only when
  something is ongoing and state is not already known, and should be silent vs non-silent by design (ask the designer;
  default to silent so she is not interrupted).
- Central place: `MenuHandler::Process()` / `NeuroSDK::MainLoop()`; each handler can contribute a one-line status
  (`DescribeStatus()`-style) rather than the loop knowing every system.
- Keep the throttle and "what changed" logic engine-free so it can be host-tested (timer, dedupe, interval).
- Beware overlap with combat updates (batched >= 3 s) and subtitle context; avoid duplicating them.
- Examples to cover: dialogue playback, Vit-O-Matic / character creation screens, loading, VATS playback, a Walker
  command in progress, an `attack` engagement, a menu waiting for her choice.

## Result

- **Engine-free reminder scheduler (`src/Context/StatusReminder.*`, `tests/StatusReminderTests.cpp`):** `Context::StatusReminder` triggers a silent `"## Status\n<status>"` reminder after `kFirstInterval` (7 s) of an uninterrupted busy or blocked state, repeats every `kRepeatInterval` (10 s) while the same status continues, and enforces `kMinGap` (5 s) between any two reminders. `NotifyActivity()` resets the elapsed timer without forgetting the active status so outgoing context (combat batches, subtitles, walker progress), action forces, and Neuro actions postpone redundant reminders; status changes or returning to an empty/idle status reset the timer back to `kFirstInterval`.
- **Per-subsystem `DescribeStatus()` coverage:**
  - `MenuHandler::DescribeStatus()` checks loading (`Interface::IsLoadingMenuVisible() || Menu::IsMenuVisible(Interface::Loading)`), `StartMenu::Get()`, all specialized menu handlers (`MessagePopupHandler`, `TextEditHandler`, `CharacterEditorHandler`, `DialogHandler`, `CharGenHandler`, `TraitsHandler`, `SpecialAllocationHandler`, `ContainerHandler`, `StubMenuHandler`, `PipBoyHandler`, `VatsHandler`), and other `InterfaceManager::IsInMenuMode()` menus by `Interface::GetTopMenuID()`, plus disabled-control cutscenes via `PlayerCharacter::pcControlFlags` movement/look checks in the main loop.
  - `CombatHandler::DescribeStatus()` summarizes active attack engagements (including moving into line of sight when `seekSight && !lineOfSight`) and general `"In combat."` state.
  - `Walker::DescribeStatus()` reports stable one-line quest, exploration, and object walk states without per-frame distance churn (`Owner::Combat` yields to `CombatHandler`).
- **Separation from `IdlePoker` and forced-menu state clarity:** Returns empty during plain idle gameplay and while non-forced waiting menus await Neuro (`ContainerHandler`, `PipBoyHandler`, `StubMenuHandler` via `AwaitsDecision()`, which short-circuits `MenuHandler::DescribeStatus()` before the generic menu-mode fallback), so `IdlePoker` and `StatusReminder` never overlap or stack. Forced decision menus (`MessagePopupHandler`, `DialogHandler`, `CharGenHandler`, `TraitsHandler`, `SpecialAllocationHandler`) also lead their force context/state with explicit "not in gameplay" state-first lines (todo 40 item 4).
- **Draft wording:** All status strings and state-first openings are drafts for designer review.

### Unverified (all in game)
- `Interface::IsLoadingMenuVisible()` and `Menu::IsMenuVisible(Interface::Loading)` behavior across load screens, area transitions, and initial startup.
- `pcControlFlags` movement/look flags during scripted scenes and cutscenes (e.g., Doc Mitchell intro, slideshows, elevator/scripted locks).
- `DescribeStatus()` accuracy across every menu handler, `StubMenuHandler` / `PipBoyHandler` / `ContainerHandler` `AwaitsDecision()` transitions, and fallback `Interface::Menus` IDs.
- Reminder cadence (7 s first, 10 s repeat, 5 s min gap) and silence vs non-silence feel on stream alongside combat updates and subtitles.

### Manual in-game checks
1. **Dialogue playback:** Talk to an NPC with multi-line spoken text (`_ShowingText` active) and wait > 7 s without subtitles arriving or when speech pauses. Expected: silent `"## Status\nIn dialogue with <NPC>; listening while they speak."` reminder at ~7 s, repeating at ~10 s; no duplicate when a new spoken line/subtitle just fired.
2. **Vit-O-Matic / character creation:** Stand at the Vit-O-Matic (`LoveTester`), `Traits`, `CharGen`, `TextEdit`, or `RaceSexMenu` and wait or let execution run. Expected: state-first opening in the force state ("You are in the ... menu, not in gameplay."), and silent `"## Status\n..."` reminders every 7 s / 10 s while waiting or applying changes.
3. **Loading screen:** Trigger a save load or exterior/interior cell load taking > 7 s. Expected: `"## Status\nThe game is loading."` fires if loading exceeds 7 s, with no `IdlePoker` overlap.
4. **VATS playback:** Execute queued VATS shots with long slow-motion playback. Expected: `"## Status\nWatching VATS attack playback."` during long playback, and targeting status while waiting in VATS.
5. **Long Walker move:** Run a long `do_current_quest` or `move_to_object` walk when no progress/arrival context goes out for > 7 s. Expected: stable one-line status (`Following quest route toward ...` / `Walking toward ...`) without per-frame distance spam, postponed whenever Walker progress fires.
6. **Combat engagement:** Attack an enemy (`attack` with or without `approach: true`). Expected: active combat updates postpone `StatusReminder`; if 7-10 s pass with no combat note, silent `"## Status\nAttacking <target>..."` fires.
7. **Waiting-for-choice popup/dialog vs non-forced menus:** Pause at a forced `MessageMenu` popup or `DialogMenu` choices (> 7 s): expected silent `"waiting for your choice"` reminder. Pause inside a `Container`, `PipBoy`, or `StubMenu` awaiting Neuro: expected NO `StatusReminder` (only `IdlePoker`). Pause in plain idle gameplay: expected NO `StatusReminder`.

## Done when
Reminders arrive at the chosen interval during the examples above, never during plain idle gameplay (the poke in todo 24
owns that), and are tested on the host.
