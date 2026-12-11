# 40 - Opening a container leaves Neuro idle

Status: to verify
Area: Context / Menus (`src/Menus/ContainerHandler.cpp`), related to todo 24
Source: designer's play-testing, 2026-10-25

## Problem
After a container opens, Neuro sits there idle forever. The listing is sent silent (`PublishItems` ends in
`SendContext(..., true)`), and `.claude/rules/container-inventory.md` says no container action force is issued, so
nothing prompts a response. The "Container actions: loot_item, query_items, ..." line is in a silent message too.
(2026-11-07: that line and all other action how-to text were removed from the listing; it is state only now.)

## Questions to settle with the designer
- Is the right fix a **non-silent opening message** (cheapest, matches the "never leave her with nothing" rule), a
  **force** with a low-priority `ActionWindow` over the six container actions, or a **menu-aware idle poke** from the
  todo 24 poker (container open counts as "waiting on her", not as busy)?
- Todo 24's poker is suppressed while a menu is open (verify in `archive/24-...`); a container is a menu that
  expects a decision, so it probably needs an exception either way.

## Work
1. Read `archive/24-idle-poke-and-wakeup.md` to see how the poker treats open menus; decide the approach above.
2. Make the opening message wake her (or force), keep the listing/binding behaviour as is.
3. Check the same for the other decision-expecting menus that publish silently (Pip-Boy inventory pages, dialogue is
   already forced).
4. Add a host test where the policy lives in an engine-free module.

## Done when
Opening a container in game makes Neuro act within a few seconds without anyone nudging her, with no repeated spam
while she works through the transfers.

## Result (2026-11-08, container part)

The designer reported again that Neuro does not react when a container opens (with Gary, which only answers
non-silent messages). Chosen without a separate design round, as the cheapest fix that also covers the later idle
moments:
- The listing sent when a container opens is now **non-silent**, once per open (`PublishItems(..., silent=false)` in
  `src/Menus/ContainerHandler.cpp`). Query results and transfer notes stay silent.
- While the container waits on her (`ContainerHandler::AwaitsDecision()`: it is the top menu, the listing went out,
  nothing is queued, retried or closing), the idle poker no longer counts the menu as busy (`Context::IsBusy`,
  host-tested in `tests/IdlePokerTests.cpp`). So after a query result or a finished transfer she gets the usual
  idle poke (6-10 s, spacing out to 30-60 s), and the post-action poke 1 s after a busy stretch she started ends. During
  transfers, a quantity prompt or closing it stays busy, so there is no poke while she works through transfers.

Not done: item 3. The Pip-Boy inventory has the same shape (its listings are silent and the Pip-Boy counts as busy),
but its execution state is more involved; it needs its own `AwaitsDecision` and a decision whether its opening should
be non-silent too.

Unverified: everything in game. The poke phrases are wasteland flavoured ("The wasteland waits...") and are not
container specific.

Manual in-game checks:
1. Have Neuro open a container (interact). Expected: the container listing arrives as a non-silent message and she
   acts on it (loot, query, close) without anyone nudging her.
2. Let her query items and then do nothing. Expected: an idle poke after about 6-10 s, later ones spaced out; none
   while a transfer or Take All runs, or while the quantity prompt is open.
3. Close the container. Expected: no poke spam during the close; normal gameplay pokes afterwards.
4. Open a container by hand while she is idle. Expected: the same non-silent listing.

## Follow-up (designer's play-testing, 2026-11-09): she does not realise a container is open

The non-silent opening and the menu-aware poke are in, but a new playtest showed the model still believed it was in
normal gameplay while the container menu was open. Two causes:

1. **The opening context is too slim.** It starts with `## Container contents: <title>` and the item page. It never
   says that a container has been opened or that she is now inside a menu. When she used `interact_with`/`move_to`
   toward the container, the Walker's "Reached X" / interaction messages arrive several seconds before the menu
   actually opens (she has to walk there first), so the two messages are far enough apart that nothing links them.
2. **No poke inside the container screen.** While the container waits on her the idle poker is allowed to fire
   (`AwaitsDecision`), but the generic wasteland phrases ("The wasteland waits...") say nothing about being in a menu.
   Either the poke did not fire at all or it fired and read like a gameplay nudge; the playtest cannot tell which.

### Work
1. Rewrite the opening context so it states the state change first, before the listing. Draft (designer to adjust):
   "## Container opened\nYou opened <title> and are now inside its menu, not in gameplay. Movement and world
   actions are unavailable until you close it." followed by the existing listing. Keep it state only, no action
   how-to text (see the 2026-11-07 removal in the Problem section). Say which container, and for a container that is
   empty or locked say so in the same message.
2. Give the container screen its own poke text. A poke that fires while `ContainerHandler::AwaitsDecision()` is true
   must name the situation ("You are still inside <title>. Take what you want or close it."), not the generic
   gameplay phrase. Prefer an engine-free hook in `src/Context/` (poke text chosen by a "waiting screen" input to
   the poker, host-tested in `tests/IdlePokerTests.cpp`); `ContainerHandler` supplies the screen name only.
   Draft the phrases and show them to the designer before coding (same rule as todo 24).
3. Find out why no poke was seen: read the poker's busy inputs against `AwaitsDecision()` (announce delay
   `kStepDelay`, `g_announced`, the post-action poke that was started by the walk to the container, the 6-10 s first
   interval) and log when the poker is suppressed by the open menu. Fix the cause, do not just add text.
4. Apply the same state-first opening to the other decision menus that already announce themselves (Pip-Boy
   inventory, stub menus, dialogue) as far as they lack a "you are now in X" line; check each message that opens a
   menu.
5. Remember the Pip-Boy part (item 3 of the original Work list) is still open; solve it together with this.

### Done when
Opening a container (also after a long walk to it) tells Neuro first that she is inside a container menu, and while
she idles in it she gets a poke that names the container screen, not a gameplay phrase.

### Manual in-game checks
1. `interact_with` a container several metres away and wait. Expected: "Reached/interacting" message, then later a
   clearly worded "container opened, you are inside its menu" message; she does not call gameplay actions.
2. Idle inside the container. Expected: a container-specific poke after about 6-10 s, spaced out afterwards.
3. Same for an empty container and for a container opened by hand.

## Result (follow-up & Pip-Boy)

### Root-cause findings
1. **Paused `gameplayActive` suppressed open-menu pokes:** `BusySignals::other` previously combined truly blocking
   states (loading, VATS, force, pending result) with gameplay activity (`Walker`, combat, disabled controls) that
   simply pauses behind an open menu, suppressing pokes even when `menuBlocksGameplay && menuAwaitsNeuro`.
2. **Redundant 1 s post-action poke after opening prompts:** `IdlePoker::NotifyPrompted()` reset `m_idle` and
   `m_postAction`, but left `m_actedSinceBusyEnd` set. When a non-silent opening message (or Walker failure) arrived
   at the end of a busy stretch, the falling edge of `busy` still scheduled a 1 s post-action poke right afterward.
3. **Slim opening text and generic pokes:** Container opening text jumped straight to `## Container contents: <title>`
   without stating that a container opened and gameplay actions are unavailable until closed; generic wasteland poke
   phrases gave no menu cue.
4. **Pip-Boy & stub menu gaps:** Pip-Boy inventory published silently (`SendContext(..., true)`) and had no
   `AwaitsDecision()`, Pip-Boy Stats/Data tabs had no state-first non-silent announcement or `WaitingScreen` mapping,
   and `StubMenuHandler` named its `close_*` action in its opening context.

### What was built
- **Engine-free menu opening formatting (`src/Context/MenuContext.*`, tested in `tests/MenuContextTests.cpp`):**
  Added state-first, state-only formatters with no action how-to instructions: `FormatContainerOpened` (with `"a
  container"` fallback for blank titles and explicit empty-container wording), `FormatPipBoyInventoryOpened`,
  `FormatPipBoyTabOpened`, and `FormatStubMenuOpened`.
- **Screen-specific idle poker & busy-signal fix (`src/Context/IdlePoker.*`, tested in `tests/IdlePokerTests.cpp`):**
  - Added `WaitingScreen` (`None`, `Container`, `PipBoyInventory`, `Menu`), `PokeInput::screenKind`, per-screen
    `PhraseCount(kind)`, and `FormatPoke(index, screen)` with draft screen-specific phrase tables (marked in
    `IdlePoker.cpp` as drafts for designer review; state + nudge only, no action names, IDs, or backticks).
  - Updated `IdlePoker::Update()`, `Reset()`, and `Fire(kind)` so phrase indexes wrap per screen and never repeat
    back-to-back within a screen, clearing `m_hasLastPhrase` when `screenKind` changes.
  - Split `BusySignals::gameplayActive` out of `BusySignals::other` so `IsBusy()` ignores paused gameplay while
    `menuBlocksGameplay && menuAwaitsNeuro`, while `other` always suppresses pokes.
  - Fixed `IdlePoker::NotifyPrompted()` to clear `m_actedSinceBusyEnd = false` so non-silent opening messages (or
    Walker failures) at the end of a busy stretch do not trigger a redundant 1 s post-action poke.
- **Container, Pip-Boy, Inventory & Stub menu handlers (`src/Menus/*`):**
  - `ContainerHandler`: non-silent state-first opening via `Context::FormatContainerOpened`, `ContainerTitle()` fallback
    to `containerRef->GetFullName()`, `ActiveTitle()`, and `DescribeStatus()`.
  - `InventoryHandler` & `PipBoyHandler`: non-silent state-first opening for Pip-Boy inventory (`FormatPipBoyInventoryOpened`)
    and ready Stats/Data tabs (`FormatPipBoyTabOpened`, resetting `g_announcedTab` on close, Items tab, transition, or
    popup coverage), `AwaitsDecision()`, `GetWaitingScreen()`, and `DescribeStatus()`.
  - `StubMenuHandler`: non-silent state-first opening via `Context::FormatStubMenuOpened` (without naming `close_*`
    in context), `AwaitsDecision()`, `ActiveTitle()`, and `DescribeStatus()`.
- **Integration & rules:** `NeuroSDK` idle-poke wiring (`gameplayActive`, `WaitingScreen` lookup, suppression status
  logging), forced-menu state-first opening lines, and updated `.claude/rules/container-inventory.md` and
  `.claude/rules/pipboy-inventory.md`.

### What stays unverified
- Host unit tests (`bash tools/test.sh`) and 32-bit Windows x86 MSVC compilation (`just debug`) pass; all in-game FNV 1.4.0.525 runtime behavior remains unverified.
- Runtime verification of `ContainerTitle()` tile text vs `containerRef->GetFullName()` fallback, actual prompt
  timing after long `interact_with` walks, Pip-Boy tab switching and `PipboyRepair`/`ItemModMenu` popup transitions,
  and stub menu exit/idle behavior.
- Designer review/approval of the draft screen-specific idle poke phrases in `src/Context/IdlePoker.cpp`.

### Manual in-game checks
1. **Container walk-to open:** Call `interact_with` on a container several metres away. Expected: "Reached/interacting"
   context first, then after opening a single non-silent `## Container opened` message stating menu state before
   contents, with no redundant 1 s post-action poke right after and no world-movement calls.
2. **Empty container:** Open an empty container (by Neuro and by hand). Expected: `## Container opened` explicitly
   states it is empty and inside a menu, not in gameplay.
3. **Idle inside container:** Idle inside an open container for 6-10 s and across subsequent backed-off intervals.
   Expected: container-specific `WaitingScreen::Kind::Container` pokes naming the container; no pokes during transfers,
   queries, quantity prompts, or closing; normal wasteland pokes resume after closing.
4. **Pip-Boy inventory & Stats/Data tabs:** Open Pip-Boy to Items (via `open_inventory` and manually) and wait 6-10 s.
   Expected: non-silent `## Pip-Boy inventory opened` state-first message followed by `PipBoyInventory` idle pokes;
   switch to Stats and Data tabs and expect non-silent `## Pip-Boy opened (Stats/Data tab)` messages and `Menu` pokes;
   open repair/weapon-mod over Pip-Boy and verify `PipBoyHandler` yields to `StubMenuHandler`.
5. **Stub menu:** Open a stubbed menu (e.g. barter or lockpicking). Expected: non-silent state-first opening message
   without action how-to text, followed by menu-specific idle pokes until closed.
