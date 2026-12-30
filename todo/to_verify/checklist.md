# Combined In-Game Verification Checklist (`to_verify`)

A single, deduplicated playtest guide covering all 20 tasks currently in `todo/to_verify/` (`04, 06, 25, 26, 29, 32, 34, 40, 41, 42, 43, 48, 49, 50, 51, 52, 54, 55, 56, 57`) in **5 short passes (~30 minutes total)** instead of running each task's checklist separately.

- Each step lists the todo numbers it verifies in `[#...]` brackets.
- Skip redundant permutations: if a scenario behaves cleanly once, move on.
- Keep `neuro-fnv.log` open (or check it after each pass) for the few log-only checks.

---

## Before you launch (1 min)

- [ ] **Push `libneurosdk` fork commits** (`0e1079e`, `0166cea`, `1c547e0` to `Adesii/libneurosdk`) if not already pushed, so fresh clones / Cloud stay in sync. `[#49]`
- [ ] Pick a save with **2+ active quests** (ideally including a main-story quest plus a side or DLC quest), a nearby container, and enemies nearby (Goodsprings + a Primm save works great).

---

## Pass 1 — Quests & Context (~5 min)
*Verifies: **04, 41, 50, 51, 52** (`#49` JSON escaping already verified 2026-12-30).*

1. [x] **Run `query_quests`** with 2+ active quests (ideally main + side/DLC):
   - Main story quest appears **first** tagged `"main story"`, side quests `"side quest"`, DLC `"DLC: <name>"` interleaved by priority; grouped under `### <quest>` headings with consecutive IDs `1..n`. `[#04]`
   - Top line names the selected quest/objective and route state, and the selected quest/entry carries `(selected)`. Markerless objectives (if any) appear without an ID. `[#41, #04]`
   - Quick log check: `Quest ... editor=` and `plugin=` lines show real Editor IDs and `FalloutNV.esm` / DLC filenames (confirms `TESQuest::editorName` and `TESDataHandler::pFileArray`). `[#04]`
2. [x] **Follow Quest A (`do_current_quest`)**:
   - A silent `## Quest overview: <Name>` arrives **once** before Walker's start message. `[#52]`
   - Calling `query_quests` while walking says `do_current_quest` is following it. `[#41]`
3. [ ] **Course-change confirmation — decline (`select_quest` Quest B while Quest A walks)**: *(verified while stopped + `"no"`; still re-check while actively walking and confirm Gary accepts `actions/force` cleanly)*
   - Forced `confirm_quest_change` opens naming both quests & overviews while Quest A keeps walking. `[#51]`
   - Answer **No** -> Quest A continues unchanged. `[#51]`
4. [ ] **Route interrupt (`move_to_object` or `explore` while Quest A walks)**:
   - She walks to the new target and **stays there** (does not turn back onto Quest A). `[#50]`
   - `query_quests` shows Quest A still selected, but route **not** running. `[#41, #50]`
5. [ ] **Course-change confirmation — accept + overview dedupe**: *(confirmed `confirm_quest_change` still triggers after Quest A stops; still test `"yes"` + `do_current_quest` dedupe)*
   - Call `select_quest` Quest B again -> confirmation **still** triggers (because previously followed Quest A is still active). Answer **Yes**. `[#51]`
   - Call `do_current_quest` on Quest B -> **no duplicate** `## Quest overview` (already shown in confirmation). Stop and re-follow Quest B -> still no duplicate. `[#52]`
6. [x] **Menu interruption on pending confirmation**:
   - Trigger `confirm_quest_change` once more and open a menu (e.g., Pip-Boy or dialogue) before answering -> confirmation cancels cleanly as No and the menu's actions/force work normally. `[#51]`

---

## Pass 2 — Menus, Containers, Idle Pokes & Status Reminders (~5 min)
*Verifies: **40, 06, 26** (remaining off-centre/LOS checks).*

1. [ ] **Walk-to container open + idle poke**:
   - `interact_with_object` on a container several metres away (also glance at an empty container).
   - One non-silent state-first `## Container opened` message arrives (no redundant 1 s post-action poke right after; Neuro doesn't try world movement). `[#40]`
   - Idle 6-10 s inside the container -> **container-specific** idle poke fires naming the container, and **no** `## Status` reminder fires. `[#40, #06]`
   - Close with `close_container` -> exits cleanly with no poke spam. `[#40]`
2. [ ] **Pip-Boy & Stub menu openings/pokes**: *(verified `open_inventory` state-first notice + 7 s Pip-Boy idle poke without `## Status`; re-verify `close_pipboy` with `ClosePipboySafe`, plus Stats/Data tab & stubbed menu)*
   - Open Pip-Boy (`open_inventory`) -> non-silent state-first `## Pip-Boy inventory opened`, Pip-Boy idle poke after 6-10 s (no `## Status`). Switch manually to Stats/Data tab -> non-silent tab notice. `[#40, #06]`
   - Open any stubbed menu (e.g., Barter or Sleep/Wait) -> non-silent state-first notice (no action names in text), idle poke if left open, `close_*` exits cleanly. `[#40]`
3. [x] **Busy/forced `StatusReminder` check**:
   - Wait > 7 s on a **forced** screen (dialogue choices or a forced `MessageMenu` popup) or during a > 7 s walk/load -> silent `## Status` reminder fires at ~7 s and repeats at ~10 s; never fires in plain idle gameplay. `[#06]`
4. [ ] **Remaining Walker interaction checks (2026-11-07 follow-up)**:
   - `interact_with_object` on an off-centre object (e.g., Goodsprings mailbox from an awkward side angle) -> interacts within ~1-5 s (never hangs forever). `[#26]`
   - `move_to_object` to something on another floor or behind a solid railing -> fails after ~5 s with `"not reachable from here"`. `[#26]`

---

## Pass 3 — Combat, Aim, Approach, Hit Feedback & Damage/Death (~8 min)
*Verifies: **56, 57, 55, 42, 34, 29**, plus no-combat-Started from **26** and attack-interrupt from **50**.*

1. [ ] **Goodsprings bottles (draw/reload gating & object hit detection)**:
   - With weapon **holstered**, call `attack` (`object_id`) on a bottle -> waits for draw animation to finish, fires a full 3-shot burst, and `ObjectFinished` accurately reports hit vs miss. `[#57]`
   - With **1 round left** in the magazine, call `attack` on another bottle -> fires 1st shot, waits through reload, and finishes the burst instead of stopping after 1 shot. `[#57]`
2. [ ] **Chest aim, immediate first shot & hit/miss feedback on actors**:
   - `attack` a **Gecko** and a **human** (e.g., Powder Ganger) at ~10 m with a gun:
     - First shot fires immediately once lined up (no artificial pre-shot pause). `[#34]`
     - Shots aim at the chest; log `Aim <name>:` shows `from the torso target node` (`z+90..100` for human, lower for gecko). `[#56]`
     - Close-range hits produce no false miss warnings; firing an inaccurate weapon at a distant enemy produces miss feedback (and if missing for ~15 s, stops as missing rather than `"invulnerable/armored"`). `[#57]`
   - Call `open_vats` on an enemy -> view turns onto its chest before VATS opens. `[#56]`
3. [ ] **Cover `approach: true` & unreachable target**:
   - Enemy behind a rock/wall: `attack` without `approach` is refused and mentions `approach`; `attack` with `approach: true` walks around cover, starts shooting on LOS, and stops walking. `[#55]`
   - Unreachable enemy (on a ledge or behind a locked gate): fight ends cleanly within ~10 s with `"could not get to it"` + reason (no 20 s hang or repeating failure). `[#55, #42]`
4. [ ] **Unarmed `attack` during a quest walk**:
   - Unequip weapon (fists), start `do_current_quest`, then `attack` a nearby enemy -> interrupts the quest route, walks up and punches, no `"Closing in on ..."` spam, and route does **not** resume afterward. `[#42, #50, #26, #34]`
5. [ ] **Incoming damage, non-combat damage & death**:
   - Let an enemy hit you -> combat start is concise (no usage paragraph) and batched `## Combat update` names the attacker. `[#29]`
   - Take non-combat damage (small fall or radiation) -> out-of-combat `Status update` fires. `[#29]`
   - Let yourself die -> one non-silent death message with cause + short coaching/roast lesson arrives cleanly before save reload. `[#29]`

---

## Pass 4 — Walking, Stuck Recovery, Detours, NavMesh Map & Overlay (~8 min)
*Verifies: **54, 48, 43, 25**.*

1. [ ] **Debug overlay & `NWalkerMap` sanity (`NWalkerDebug`)**:
   - Run `NWalkerDebug 1`: overlay stays steady while turning/scoping and log stays quiet. `[#43]`
   - Run `NWalkerDebug 1 1` and stand on the highway north of the Primm wrecks; run `NWalkerMap` -> logs navmesh `00177B22` and its neighbours (`00177B31` with border triangles). `[#43, #54]`
2. [ ] **Primm wrecks — NavMesh Map chain planning (default)**:
   - Start a quest walk from north of the Primm wrecks to Mojave Express: grid checks (~5 s) -> reroute `no other way` -> `Walker map: ... another way over N navmeshes`, and she walks west and around to the door with **no infinite loop**. `[#54, #48]`
   - Repeat the same walk without reloading -> starts on the alternate chain immediately. Reload save -> `g_blockedLinks` cleared (rediscovers the wrecks). `[#54]`
   - *(Optional fallback check)* From a fresh load, run `NWalkerDetour 5` (disables map only) and start the same quest walk -> confirms `Walker hop:` triggers cleanly; then restore `NWalkerDetour 1`. `[#48, #54]`
3. [ ] **Normal walking, doors & stuck recovery**:
   - Walk normally across town, stairs, and slopes -> no false `running into an obstacle` spam or bogus detours. `[#25, #48]`
   - Walk toward a target behind a **closed unlocked door** -> Walker opens it and continues; behind a **locked door** -> fails cleanly with `"the door \"X\" is locked"`. `[#25]`
   - Walk into a tight corner or across an unreachable gap -> attempts 1-6 (quest 1-8) end in Wander + `"got stuck"` or ~30 s `"never got meaningfully closer"` without looping back to attempt 1. `[#25]`
   - *(Optional)* Leave a menu open > 30 s during a walk -> one silent `"on hold"` notice, then resumes on close. `[#25]`

---

## Pass 5 — Input Safety, Disconnect/Reconnect & Alt-Tab (~3 min)
*Verifies: **32, 49** (transport resilience), **43** (device reset).*

1. [ ] **Kill/restart Neuro server mid-walk or mid-fight**:
   - Character stops immediately with **no stuck movement key or held mouse button**; plugin resets cleanly without crashing on `neurosdk_context_destroy` and reconnects cleanly. `[#32, #49]`
2. [ ] **Load a save mid-walk or mid-fight**:
   - Character stands still on load (no auto-fire/walking), and debug overlay clears cleanly. `[#32, #43]`
3. [ ] **Alt-tab & console (`~`) while Neuro walks (with `NWalkerDebug 1`)**:
   - No crash or broken rendering; keyboard, mouse, and Neuro input keep working afterward. `[#32, #43]`
4. [ ] *(If testable with your server)* Send a UTF-8 action payload or `speech_finished` / `actions/reregister_all` -> `NeuroSDK::PollMessages` stays connected without forcing a reconnect. `[#49]`

---

## Quick Designer Sign-Offs (No Extra Playtest Needed)

A few `to_verify` items also note wording/policy defaults to eyeball during the passes above:
- **`#04`**: Confirm whether NCR/Legion Act II lead-ins (`VMS23`, `VMS29`, `VMS35`) should stay tagged `"main story"`.
- **`#06` / `#29` / `#40`**: Confirm draft wording/tone for status reminders, death coaching/roast lines, and screen-specific idle pokes.
- **`#55`**: Confirm `attack`'s `approach` parameter should stay default `false` (opt-in) rather than default `true`.

---

## Todo-to-Pass Lookup (for Archiving)

Once a pass succeeds, you can move the corresponding tasks from `todo/to_verify/` to `todo/archive/`:

| Todo | Task | Covered In |
| ---- | ---- | ---------- |
| `04` | Quest categories & grouped listing | Pass 1 (steps 1) |
| `06` | Periodic status reminders | Pass 2 (steps 1-3) |
| `25` | Walker stuck recovery, doors, 30 s stall | Pass 4 (step 3) |
| `26` | Walker interaction LOS, mailbox fix, reminders | Pass 2 (step 4), Pass 3 (step 4) |
| `29` | Damage, death & combat-start messages | Pass 3 (step 5) |
| `32` | Input injection safety | Pass 5 (steps 1-3) |
| `34` | Combat engagement timing fixes | Pass 3 (steps 2, 4) |
| `40` | Container/Pip-Boy/Stub state-first openings & pokes | Pass 2 (steps 1-2) |
| `41` | `query_quests` selected line & route state | Pass 1 (steps 1-2, 4) |
| `42` | Unarmed `attack` during quest walk | Pass 3 (steps 3-4) |
| `43` | Walker debug path overlay (`NWalkerDebug`) | Pass 4 (step 1), Pass 5 (steps 2-3) |
| `48` | Raycast path detours, rerouting & hops | Pass 4 (steps 2-3) |
| `49` | `libneurosdk` transport & reconnect fixes *(JSON escaping verified 2026-12-30)* | Before launch, Pass 5 (steps 1, 4) |
| `50` | Actions interrupt `do_current_quest` route | Pass 1 (step 4), Pass 3 (step 4) |
| `51` | Confirm quest course change | Pass 1 (steps 3, 5-6) |
| `52` | Quest overview on first follow | Pass 1 (steps 2, 5) |
| `54` | Long-range navmesh map chain planning | Pass 4 (steps 1-2) |
| `55` | `attack` `approach: true` for LOS | Pass 3 (step 3) |
| `56` | Shoot actors in the chest (torso node) | Pass 3 (step 2) |
| `57` | Attack hit/miss feedback & draw/reload gating | Pass 3 (steps 1-2) |
