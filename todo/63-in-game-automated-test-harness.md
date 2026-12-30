# 63 - In-game AI-guided automated test harness for to_verify scenarios (experiment)

Status: open
Area: Tooling / Testing (`src/Debug/`, `src/NeuroSDK.cpp`, optional integration with `53-custom-quests.md`)
Source: designer, 2026-12-30
Related: `53-custom-quests.md`, `to_verify/checklist.md`, `to_verify/43-walker-debug-path-overlay.md`

## Problem
Verifying `todo/to_verify/` items in Fallout: New Vegas is currently slow and tedious:
- Either the designer loads an autosave and waits for the live AI to randomly stumble into the scenario being tested,
- Or the designer has to manually steer the game, open menus, and force the AI into each situation by hand.

Because there are ~20+ features in `to_verify/` spanning quests, navigation/detours, containers, menus, combat, and
exploration, manual playtesting becomes the main bottleneck for validating changes and archiving completed todos.

## Idea (experiment)
Build an opt-in **in-game tester / scenario harness** (driven by a console command and/or small test-script runner)
that actively guides the AI model into specific `to_verify` test scenarios and automatically checks what happened:

1. **Scenario setup & periodic context injection:**
   - Start a named test scenario (e.g., via an opt-in plugin console command such as `NTest <scenario>` / `NTest stop`
     registered after `NWalkerMap` so existing opcodes stay unchanged, or an external runner driving `NSendContext` /
     the WebSocket).
   - Periodically inject a clear, goal-focused context prompt (e.g., every ~10 s, suppressed while busy/executing so it
     doesn't fight menus or spam) telling the AI what to try (for example: *"Test goal: find a nearby container, open
     it, loot one item, and close it."*).
2. **Optional custom-quest guidance for multi-step scenarios (synergy with `todo/53-custom-quests.md`):**
   - For multi-step tests where a one-off context nudge isn't enough — or where we specifically want to test the AI's
     exploration, `query_nearby`, `explore`, `select_quest`, and `do_current_quest` tools — pair the scenario with a
     temporary plugin-defined custom quest (todo 53) that gives the AI a structured objective (and optional target or
     phantom hint) to pursue across steps.
   - Example: a *"Find and loot a container"* test scenario registers a temporary custom quest + injects periodic
     guidance every ~10 s, letting the AI use its real exploration/nearby/interact/container tools from start to finish.
3. **Automatic outcome verification & reporting:**
   - Observe real game and plugin events as the scenario runs (actions invoked & their results, menu open/close
     transitions, inventory count changes, Walker start/arrival/reroute/chain events, combat hits/misses/stops,
     `StatusReminder` / `IdlePoker` firings, unexpected errors or timeouts).
   - Evaluate pass/fail assertions automatically with a per-scenario timeout, stop cleanly when passed or failed, and
     emit a concise summary to the console and `neuro-fnv.log` (or a dedicated report file) showing which steps passed,
     which failed, and the key log lines.

## Candidate starter scenarios (good proofs of concept)
Pick 1–2 small scenarios first to prove whether AI-guided in-game testing is fast and reliable before scaling up:
1. **Container & exploration loop (`#40`, `#06`, exploration tools):** Inject guidance (+ optional custom quest) to find
   a container, open it, loot an item, and close it. Assert: container opened with state-first notice, item transferred,
   no `StatusReminder` overlap while waiting, `close_container` closed cleanly, no stuck inputs.
2. **Quest selection, interruption & confirmation (`#04`, `#41`, `#50`, `#51`, `#52`):** Guide the AI to call
   `query_quests`, start `do_current_quest`, interrupt it with `move_to_object`, and switch quests via `select_quest`.
   Assert: overview sent once, route stayed interrupted after move, `confirm_quest_change` fired and resolved cleanly.
3. **Combat / Goodsprings bottles or enemy approach (`#55`, `#56`, `#57`, `#34`):** Guide the AI to attack a nearby
   target (e.g., bottle or hostile behind cover with `approach: true`). Assert: chest torso node used (for actors),
   draw/reload gating held, hit/miss feedback fired, clean stop with no held mouse button.
4. **Navigation / Primm wrecks (`#54`, `#48`, `#25`):** From a known Primm save, guide the AI to follow the quest to
   Mojave Express. Assert: `Walker map:` chain found without looping, arrived at target (or clean failure if testing a
   blocked/locked door).

## Notes
- **Opt-in debug/test aid only:** Per `CLAUDE.md`, debugging/testing aids are opt-in and must have zero effect on normal
  play when inactive.
- **No mocked engine:** This runs inside the real game with the real plugin and real AI (or deterministic test server if
  desired for smoke checks), so passing checks actually count toward real in-game verification — unlike host unit
  tests.
- **Keep orchestration logic engine-free:** Scenario step state machines, periodic prompt timers, timeout rules, and
  assertion evaluators belong in an engine-free module (e.g., `src/Debug/TestHarnessLogic.*`) with host tests in
  `tests/`. The engine side only feeds observations and sends context via `NeuroSDK::SendContext`.
- **Two possible architectures to weigh during the experiment:**
  - **In-plugin C++ harness (`src/Debug/`):** Direct access to internal plugin state (`Walker`, `MenuHandler`,
    `CombatHandler`, `GameplayHandler`, custom quests), triggered by a console command (`NTest`), zero external
    dependencies.
  - **External script (e.g., Python/Node proxy or log-watcher + WebSocket / Randy test server):** Easier to iterate on
    scenarios without rebuilding the DLL, can inspect the exact Neuro WebSocket traffic (validating JSON, `silent`
    flags, action schemas, and force windows from the server side too!), and can inject prompts directly or via
    `NSendContext`.
  - **Hybrid:** A small in-plugin hook/command for game-state assertions & custom quests + a data-driven scenario file
    (or external WebSocket observer) so adding new scenarios doesn't require recompiling every time.
- **Protect against AI non-determinism:** LLMs don't always follow instructions on the first try. Design scenarios with
  generous timeouts, clear periodic nudges, and honest reporting (`PASS` / `FAIL (bug)` / `INCONCLUSIVE (AI didn't
  attempt step X)`), rather than flaky hard fails.

## Open questions (for the designer)
1. Prefer an **in-plugin C++ harness** (console command like `NTest container_loot`), an **external WebSocket/log
   test-runner script** sitting between FNV and the AI model (or alongside Randy/Gary), or a **hybrid**?
2. Should the first experiment run against the **live LLM** (tests real prompt comprehension + exploration tools), or
   also support a **scripted/deterministic mock Neuro client** for instant regression checks of mechanical flows?
3. Should this wait for `todo/53-custom-quests.md` first, or start as a minimal context-injection + state-assertion
   experiment that can plug into custom quests once todo 53 exists?

## Done when
- A minimal prototype runs at least 1–2 real `to_verify` scenarios (e.g., container looting / exploration) in game
  automatically, guiding the AI with periodic context (and optionally a custom quest), checking outcomes, and logging a
  clear PASS/FAIL/INCONCLUSIVE summary.
- Engine-free scenario/timer/assertion logic has host tests (`bash tools/test.sh`), code is formatted, and `just debug`
  passes.

## Manual in-game checks
1. Launch FNV without starting any test: verify zero overhead and zero injected messages in normal play.
2. Start the prototype scenario (e.g., container loot test) in a loaded save: periodic context nudges arrive at the
   configured interval without spamming during active menu/Walker execution, the AI locates and loots a container, and
   the harness detects completion and logs `PASS` automatically.
3. Force a failure or timeout (e.g., run container test in an area with no containers, or cancel mid-run): harness
   stops cleanly on timeout or manual stop, leaves no lingering custom quest or injected state, and reports the reason.
