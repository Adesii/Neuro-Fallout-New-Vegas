# Combined In-Game Verification Checklist (`to_verify`)

A single, deduplicated playtest guide covering all 22 tasks currently in `todo/to_verify/` (`04, 06, 25, 26, 29, 32, 34, 40, 41, 42, 43, 48, 49, 50, 51, 52, 54, 55, 56, 57, 58, 64`) in **5 short passes (~30 minutes total)** instead of running each task's checklist separately.

- Each step lists the todo numbers it verifies in `[#...]` brackets.
- Skip redundant permutations: if a scenario behaves cleanly once, move on.
- Keep `neuro-fnv.log` open (or check it after each pass) for the few log-only checks.

---

## Before you launch (1 min)

- [ ] *(Manual)* **Push `libneurosdk` fork commits** (`0e1079e`, `0166cea`, `1c547e0` to `Adesii/libneurosdk`) if not already pushed, so fresh clones / Cloud stay in sync. `[#49]`
- [ ] *(Manual)* Pick a save with **2+ active quests** (ideally including a main-story quest plus a side or DLC quest), a nearby container, and enemies nearby (Goodsprings + a Primm save works great).
- [ ] *(Manual — before testing `#58`)* Update/recompile `NeuroMainMenuScript` in `esms/Neuro_FNV.esm` (via GECK) so the legacy `MenuMode 4` script does not race against `StartMenuHandler`. `[#58]`
- [ ] *(Manual — before next Gary QA run)* **Restart Gary** so we get a clean diagnostic baseline and can confirm whether `prot/force/multiple` on interrupted `actions/force` (seen 2026-12-30 when Sunny Smiles dialogue / VATS Tutorial interrupted an active force) was left over from the previous session or reproduces fresh.

---

## Pass 1 — Quests & Context (~5 min)
*Verifies: **04, 41, 50, 51, 52** (`#49` JSON escaping already verified 2026-12-30). **All 6 steps verified via Gary + `neuro-fnv.log` on 2026-12-30** (only the fresh-Gary `prot/force/multiple` sanity re-check on Step 6 remains after restarting Gary).*

1. [x] **Run `query_quests`** with 2+ active quests (ideally main + side/DLC):
   - Main story quest appears **first** tagged `"main story"`, side quests `"side quest"`, DLC `"DLC: <name>"` interleaved by priority; grouped under `### <quest>` headings with consecutive IDs `1..n`. `[#04]`
   - Top line names the selected quest/objective and route state, and the selected quest/entry carries `(selected)`. Markerless objectives (if any) appear without an ID. `[#41, #04]`
   - [x] Quick log check: `Quest ... editor=` and `plugin=` lines in `neuro-fnv.log` verified 2026-12-30 (`VMQ01`/`FalloutNV.esm`, `VCG02`/`FalloutNV.esm`, `NVDLC01..04`/`DeadMoney..LonesomeRoad.esm`). `[#04]`
2. [x] **Follow Quest A (`do_current_quest`)**: *(re-verified 2026-12-30)*
   - A silent `## Quest overview: <Name>` arrives **once** before Walker's start message. `[#52]`
   - Calling `query_quests` while walking says `do_current_quest` is following it. `[#41]`
3. [x] **Course-change confirmation — decline (`select_quest` Quest B while Quest A walks)**: *(verified 2026-12-30 via Gary while `The Reunion` actively walked; zero `prot/invalid_message`)*
   - Forced `confirm_quest_change` opens naming both quests & overviews while Quest A keeps walking. `[#51]`
   - Answer **No** -> Quest A continues unchanged. `[#51]`
4. [x] **Route interrupt (`move_to_object` or `explore` while Quest A walks)**: *(verified 2026-12-30 via Gary with `move_to_object` Easy Pete while `The Reunion` walked)*
   - She walks to the new target and **stays there** (does not turn back onto Quest A). `[#50]`
   - `query_quests` shows Quest A still selected, but route **not** running. `[#41, #50]`
5. [x] **Course-change confirmation — accept + overview dedupe**: *(verified 2026-12-30 via Gary: switched `Back in the Saddle` -> `The Reunion`, followed, stopped & re-followed with zero duplicate overview)*
   - Call `select_quest` Quest B again -> confirmation **still** triggers (because previously followed Quest A is still active). Answer **Yes**. `[#51]`
   - Call `do_current_quest` on Quest B -> **no duplicate** `## Quest overview` (already shown in confirmation). Stop and re-follow Quest B -> still no duplicate. `[#52]`
6. [x] **Menu interruption on pending confirmation**: *(re-verified 2026-12-30 when Sunny Smiles dialogue interrupted `confirm_quest_change`; re-check zero `prot/force/multiple` after Gary restart)*
   - Trigger `confirm_quest_change` once more and open a menu (e.g., Pip-Boy or dialogue) before answering -> confirmation cancels cleanly as No and the menu's actions/force work normally. `[#51]`

---

## Pass 2 — Menus, Containers, Idle Pokes & Status Reminders (~5 min)
*Verifies: **40, 06, 26** (remaining off-centre/LOS checks).*

1. [x] **Walk-to container open + idle poke**: *(verified 2026-12-30 via Gary on `Crate` 17 m away + empty `Mailbox`; ~7.3 s container-specific poke, no `## Status`, clean `close_container`)*
   - `interact_with_object` on a container several metres away (also glance at an empty container).
   - One non-silent state-first `## Container opened` message arrives (no redundant 1 s post-action poke right after; Neuro doesn't try world movement). `[#40]`
   - Idle 6-10 s inside the container -> **container-specific** idle poke fires naming the container, and **no** `## Status` reminder fires. `[#40, #06]`
   - Close with `close_container` -> exits cleanly with no poke spam. `[#40]`
2. [ ] **Pip-Boy & Stub menu openings/pokes**: *(verified 2026-12-30: `open_inventory` state-first notice, ~8.6 s Pip-Boy idle poke without `## Status`, `close_pipboy` passed twice cleanly with `ClosePipboySafe` / Stewie Tweaks + zero `/RTCs` failure, and `Tutorial menu` opening notice was state-first; **FAILED:** `close_tutorial` could not find/use its exit control on both the VATS and Ammunition tutorial popups — required manual keyboard dismissal; fix now in [64-fix-tutorial-menu-closing.md](64-fix-tutorial-menu-closing.md))*
   - *(Manual)* Switch manually to Pip-Boy **Stats/Data** tab -> verify non-silent tab notice. `[#40]`
   - *(Next Gary session)* Re-test `close_tutorial` on VATS + Ammunition tutorials, and test another stubbed menu (e.g., Barter or Sleep/Wait, plus a tutorial opening over a stubbed menu) for non-silent state-first notice, idle poke if left open, and `close_*` clean exit. `[#40, #64]`
3. [x] **Busy/forced `StatusReminder` check**: *(also re-confirmed ~7 s silent `## Status` during walk to Mailbox on 2026-12-30)*
   - Wait > 7 s on a **forced** screen (dialogue choices or a forced `MessageMenu` popup) or during a > 7 s walk/load -> silent `## Status` reminder fires at ~7 s and repeats at ~10 s; never fires in plain idle gameplay. `[#06]`
4. [ ] **Remaining Walker interaction checks (2026-11-07 follow-up)**: *(Goodsprings `Mailbox` off-centre `interact_with_object` verified 2026-12-30 via Gary — interacted in <1 s after arrival)*
   - [x] `interact_with_object` on an off-centre object (Goodsprings mailbox) -> interacts within ~1-5 s (never hangs forever). `[#26]`
   - [ ] *(Next Gary session)* `move_to_object` to something on another floor or behind a solid railing -> fails after ~5 s with `"not reachable from here"`. `[#26]`

---

## Pass 3 — Combat, Aim, Approach, Hit Feedback & Damage/Death (~8 min)
*Verifies: **56, 57, 55, 42, 34, 29**, plus no-combat-Started from **26** and attack-interrupt from **50**.*

1. [ ] *(Next Gary session — save near Sunny Smiles' bottles behind Prospector Saloon)* **Goodsprings bottles (draw/reload gating & object hit detection)**:
   - With weapon **holstered**, call `attack` (`object_id`) on a bottle -> waits for draw animation to finish, fires a full 3-shot burst, and `ObjectFinished` accurately reports hit vs miss. `[#57]`
   - With **1 round left** in the magazine, call `attack` on another bottle -> fires 1st shot, waits through reload, and finishes the burst instead of stopping after 1 shot. `[#57]`
2. [ ] *(Next Gary session + Manual visual check)* **Chest aim, immediate first shot & hit/miss feedback on actors**: *(verified 2026-12-30 via Gary + `neuro-fnv.log`: `open_vats` faced & selected `Young Bighorner`, ranged hits produced zero false miss warnings + working stray-shot bystander detection, and `neuro-fnv.log` confirmed `Aim Young Bighorner: ... aim point z+92.2 from the torso target node`)*
   - *(Next Gary session + log)* `attack` a **Gecko** and a **human** (e.g., Powder Ganger) at ~10 m with a gun (confirm `Aim <name>:` shows `from the torso target node` with `z+90..100` for human and lower for gecko in `neuro-fnv.log`), plus fire an inaccurate weapon at a distant enemy -> verify miss feedback and ~15 s miss timeout (stops as missing rather than `"invulnerable/armored"`). `[#34, #56, #57]`
   - *(Manual)* Visually confirm on screen that the first shot fires immediately once lined up and aims at the chest. `[#34, #56]`
   - [x] Call `open_vats` on an enemy -> view turns onto it and selects it in VATS. `[#56]`
3. [ ] *(Next Gary session)* **Cover `approach: true` & unreachable target**: *(cover refusal + `approach: true` verified 2026-12-30 via Gary on `Young Bighorner`)*
   - [x] Enemy behind a rock/wall: `attack` without `approach` is refused and mentions `approach`; `attack` with `approach: true` walks around cover, starts shooting on LOS, and stops walking. `[#55]`
   - [ ] *(Next Gary session — save near a ledge / locked-gate enemy)* Unreachable enemy (on a ledge or behind a locked gate): fight ends cleanly within ~10 s with `"could not get to it"` + reason (no 20 s hang or repeating failure). `[#55, #42]`
4. [x] **Unarmed `attack` during a quest walk**: *(verified 2026-12-30 via Gary: unequipped Varmint Rifle, started `do_current_quest`, punched hostile `Young Bighorner` to death with zero `"Closing in on ..."` spam, route did not resume)*
   - Unequip weapon (fists), start `do_current_quest`, then `attack` a nearby enemy -> interrupts the quest route, walks up and punches, no `"Closing in on ..."` spam, and route does **not** resume afterward. `[#42, #50, #26, #34]`
5. [ ] *(Next Gary session + Manual setup)* **Incoming damage, non-combat damage & death**: *(concise `## Combat started` + batched `## Combat update` naming attacker verified 2026-12-30 via Gary)*
   - [x] Let an enemy hit you -> combat start is concise (no usage paragraph) and batched `## Combat update` names the attacker. `[#29]`
   - [ ] *(Manual — or Gary with a radiation/cliff setup)* Take non-combat damage (small fall or radiation) -> out-of-combat `Status update` fires. `[#29]`
   - [ ] *(Next Gary session — let an enemy kill you)* Let yourself die -> one non-silent death message with cause + short coaching/roast lesson arrives cleanly before save reload. `[#29]`

---

## Pass 4 — Walking, Stuck Recovery, Detours, NavMesh Map & Overlay (~8 min)
*Verifies: **54, 48, 43, 25**.*

1. [ ] *(Manual — requires console commands, visual overlay & log)* **Debug overlay & `NWalkerMap` sanity (`NWalkerDebug`)**:
   - Run `NWalkerDebug 1`: overlay stays steady while turning/scoping and log stays quiet. `[#43]`
   - Run `NWalkerDebug 1 1` and stand on the highway north of the Primm wrecks; run `NWalkerMap` -> logs navmesh `00177B22` and its neighbours (`00177B31` with border triangles). `[#43, #54]`
2. [ ] *(Manual — requires Primm save, log, reload & console `NWalkerDetour`; Gary can drive the walk itself if loaded there)* **Primm wrecks — NavMesh Map chain planning (default)**:
   - Start a quest walk from north of the Primm wrecks to Mojave Express: grid checks (~5 s) -> reroute `no other way` -> `Walker map: ... another way over N navmeshes`, and she walks west and around to the door with **no infinite loop**. `[#54, #48]`
   - Repeat the same walk without reloading -> starts on the alternate chain immediately. Reload save -> `g_blockedLinks` cleared (rediscovers the wrecks). `[#54]`
   - *(Optional fallback check)* From a fresh load, run `NWalkerDetour 5` (disables map only) and start the same quest walk -> confirms `Walker hop:` triggers cleanly; then restore `NWalkerDetour 1`. `[#48, #54]`
3. [ ] *(Next Gary session)* **Normal walking, doors & stuck recovery**: *(normal walking verified 2026-12-30 via Gary across Goodsprings / `explore`)*
   - [x] Walk normally across town, stairs, and slopes -> no false `running into an obstacle` spam or bogus detours. `[#25, #48]`
   - [ ] *(Next Gary session)* Walk toward a target behind a **closed unlocked door** -> Walker opens it and continues; behind a **locked door** -> fails cleanly with `"the door \"X\" is locked"`. `[#25]`
   - [ ] *(Next Gary session)* Walk into a tight corner or across an unreachable gap -> attempts 1-6 (quest 1-8) end in Wander + `"got stuck"` or ~30 s `"never got meaningfully closer"` without looping back to attempt 1. `[#25]`
   - [ ] *(Next Gary session, optional)* Leave a menu open > 30 s during a walk -> one silent `"on hold"` notice, then resumes on close. `[#25]`

---

## Pass 5 — Main Menu, Input Safety, Disconnect/Reconnect & Alt-Tab (~5 min)
*Verifies: **58, 32, 49** (transport resilience), **43** (device reset).*

0. [ ] *(Manual — with legacy ESM `MenuMode 4` script disabled)* **C++ title-screen main menu flow (`StartMenuHandler`)**:
   - Launch with existing saves (and Neuro server running) -> C++ highlights & clicks `Continue`, confirms `Yes`, and loads cleanly (`StartMenuHandler:` lines in `neuro-fnv.log`). `[#58]`
   - Launch with no saves (or saves moved aside) -> falls back to `New`, confirms `Yes`, and starts a new game cleanly. `[#58]`
   - Trigger a startup `MessageMenu` popup (e.g., missing plugin warning) -> dismissed cleanly without deadlocking. `[#58]`
   - In game, press `Esc` to open the Pause menu -> `StartMenuHandler` does **not** click anything and `MenuHandler::DescribeStatus()` reports `"The game is paused in the pause menu."`. `[#58]`
   - Exit to Main Menu from an active game -> `ResetAutomation` cleans up and main menu entry runs again without stale state. `[#58]`
1. [ ] *(Partially verified 2026-12-30 via Gary; Manual visual check still needed)* **Kill/restart Neuro server mid-walk or mid-fight**:
   - Verified via Gary: `disconnect_game` mid-walk stopped walking cleanly and reconnected ~10 s later without crashing on `neurosdk_context_destroy`. `[#49]`
   - *(Manual)* Visually verify **no stuck movement key or held mouse button** during disconnect mid-walk and mid-fight (and test with an actual server restart). `[#32, #49]`
2. [ ] *(Manual)* **Load a save mid-walk or mid-fight**:
   - Character stands still on load (no auto-fire/walking), and debug overlay clears cleanly. `[#32, #43]`
3. [ ] *(Manual)* **Alt-tab & console (`~`) while Neuro walks (with `NWalkerDebug 1`)**:
   - No crash or broken rendering; keyboard, mouse, and Neuro input keep working afterward. `[#32, #43]`
4. [ ] *(Next Gary session)* **UTF-8 payload / `speech_finished` / `actions/reregister_all`**:
   - [x] `actions/reregister_all` stayed connected cleanly (`neuro-fnv.log` confirmed `[parse_s2c_json] Ignoring unknown command 'actions/reregister_all'.`, verified 2026-12-30 via Gary `send_raw_message`). `[#49]`
   - [ ] *(Next Gary session)* Send a UTF-8 action payload and `speech_finished` -> `NeuroSDK::PollMessages` stays connected without forcing a reconnect. `[#49]`

---

## Remaining Work Split: Next Gary QA Session vs Manual Only

### Can be run in another Gary QA session (agent drives via Gary + inspects `neuro-fnv.log`)
- **Fresh Gary restart check:** Re-run Pass 1 step 6 (menu interrupting `confirm_quest_change`) to confirm zero `prot/force/multiple` diagnostics on a clean Gary instance.
- **Pass 2:** Stubbed menu idle poke + `close_*` on Barter/Sleep (and re-test `close_tutorial` once `#64` is fixed); `move_to_object` to another floor / behind a solid railing (`"not reachable from here"`).
- **Pass 3:** Goodsprings bottles (holstered 3-shot burst + 1-round reload burst); Gecko & human ~10 m shots + `neuro-fnv.log` `Aim <name>:` torso-node height check + distant inaccurate miss feedback & ~15 s miss timeout; unreachable enemy (`"could not get to it"`); death message before reload.
- **Pass 4:** Closed unlocked door vs locked door (`"the door \"X\" is locked"`), tight-corner / unreachable-gap stuck recovery, and optional >30 s menu pause notice (`"on hold"`). *(Once you load a save north of the Primm wrecks, Gary + `neuro-fnv.log` can also drive and verify the `Walker map:` chain walk itself; reloading the save and running console `NWalkerDetour 5` remain manual.)*
- **Pass 5:** Raw UTF-8 payload and `speech_finished` message via `send_raw_message` + `neuro-fnv.log` check.

### Must be done manually (Gary cannot observe or trigger these)
- **Repo:** Push `libneurosdk` fork commits (`0e1079e`, `0166cea`, `1c547e0`) to `Adesii/libneurosdk`. `[#49]`
- **Manual UI / gameplay:** Title-screen Continue / New Game / startup popup / Pause-menu safety / Exit-to-Main-Menu (`#58`, after updating `esms/Neuro_FNV.esm`), switch Pip-Boy manually to **Stats/Data** tab (`#40`), trigger non-combat fall/radiation damage (`#29`), visually confirm chest aim + immediate first shot (`#34, #56`), visually confirm zero stuck keys/mouse on disconnect mid-walk/mid-fight (`#32`).
- **Console / Save-load / OS:** `NWalkerDebug 1`, `NWalkerDebug 1 1`, `NWalkerMap`, `NWalkerDetour 5`/`1`, Primm save reload clearing `g_blockedLinks`, loading a save mid-walk/mid-fight, and Alt-Tab + `~` console while walking with overlay on (`#32, #43, #48, #54`).
- **Designer sign-offs:** Below (`#04`, `#06`/`#29`/`#40`, `#55`).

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
| `58` | C++ title-screen main menu handler (`StartMenuHandler`) | Before launch, Pass 5 (step 0) |
| `64` | Fix `TutorialMenu` & stubbed menu closing (`UIUtils::GetMenuByType`, `FindControl`) | Pass 2 (step 2) |
