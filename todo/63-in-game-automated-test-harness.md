# 63 - Automated in-game test harness via Gary MCP for to_verify scenarios

Status: open
Area: Tooling / Testing (`tools/playtest/` Python runner via Gary MCP + `neuro-fnv.log`, minimal opt-in C++ telemetry/fixtures in `src/Debug/` only where needed, optional `53-custom-quests.md`)
Source: designer, 2026-12-30
Related: `53-custom-quests.md`, `to_verify/checklist.md`, `to_verify/43-walker-debug-path-overlay.md`

## Problem
Verifying `todo/to_verify/` items in Fallout: New Vegas is currently slow and tedious:
- Either the designer loads an autosave and waits for the live AI to randomly stumble into the scenario being tested,
- Or the designer has to manually steer the game, open menus, and force the AI into each situation by hand.

Because there are ~20+ features in `to_verify/` (and ~20+ more open todos) spanning quests, navigation/detours,
containers, menus, combat, and exploration, manual playtesting becomes the main bottleneck for validating changes,
catching regressions, and archiving completed todos.

## Decisions (designer, 2026-12-30)
1. **Architecture — Hybrid (Python external runner + minimal opt-in C++ only when needed):**
   - Build the test runner in **Python** on the host, driving **Gary's local HTTP MCP server**
     (`POST http://127.0.0.1:8000/mcp`) and tailing `neuro-fnv.log` (which already flushes per write with `_SH_DENYWR`).
   - Do **not** put scenario orchestration, periodic prompt injection, or LLM HTTP calls inside `neuro-fnv.dll`.
     Injecting prompts through `NeuroSDK::SendContext` resets `IdlePoker` and `StatusReminder`
     (`src/NeuroSDK.cpp`) and hits `ContextGate` dedupe, which would taint `#06` and `#40`; injecting goals via Gary's
     `add_context` (`ui/context/input`) goes straight to Gary's LLM as a human-user instruction without touching plugin
     timers, and Gary's MCP also exposes `get_diagnostics`, `send_action`, `send_raw_message`, `disconnect_game`,
     `clear_context`, `get_context`, and cursor-based `wait_for_events`.
   - **Prefer improving real Neuro context over adding C++ test plumbing:** Before adding any C++ debug hook for a
     test, check whether the missing information should actually be sent as normal context to Neuro/Gary anyway. Keep
     opt-in C++ additions (`src/Debug/`) strictly to things that cannot/should not be inferred from Neuro context (e.g.,
     easier structured parsing of internal state like `DIHookControl` held keys, or optional fixture setup / custom
     quests once todo 53 exists).
2. **Phase 0 — Agent-driven MCP pilot first (zero-code validation):**
   - Before building the Python runner, test the workflow directly by connecting a coding agent (using a cheap, fast
     model such as Gemini Helium) to Gary's MCP server (`http://127.0.0.1:8000/mcp`) with `todo/to_verify/checklist.md`
     and `neuro-fnv.log` to drive the passes, verify what context/logs are sufficient, and see how well an agent can
     judge both mechanics and subjective prompt/context quality.
3. **Two test modes + optional advisory 2nd AI reviewer:**
   - **Deterministic (Tony) mode:** Use Gary's `set_paused(true)` + `send_action` / `send_raw_message` /
     `disconnect_game` + `wait_for_events` + `get_diagnostics` + `neuro-fnv.log` assertions for fast, reproducible
     mechanical/protocol checks.
   - **Live-LLM mode:** Use `clear_context` + `set_paused(false)` + `add_context` to test real prompt comprehension,
     action discoverability, and end-to-end tool usage without contaminating plugin timers.
   - **Optional 2nd AI reviewer (`llama.cpp`):** For subjective/open-ended checks (e.g. whether Neuro got confused,
     looped, or genuinely completed a goal), pause Gary (`set_paused(true)` — avoiding KV-cache thrashing / VRAM
     contention on a single `llama-server`), send Gary's `get_context` + scenario events + filtered `neuro-fnv.log`
     lines to `llama.cpp` (`/v1/chat/completions`) with a strict JSON schema verdict. Treat it as **advisory only**; it
     must never override a deterministic code `FAIL`.
4. **Does not wait for todo 53:** Start without custom quests (`53-custom-quests.md`); custom-quest scenarios can plug
   in later once todo 53 exists.
5. **Future agent workflow (`CLAUDE.md` / `AGENTS.md`):** Once the Python harness is proven and stable, update the
   project's agent instructions so that moving a todo to `todo/to_verify/` also includes adding/updating a Gary-MCP test
   case for it wherever practical.

## Plan
### Phase 0 — Zero-code Gary MCP pilot
- Start Gary with `--start-server` and launch FNV on a save with 2+ quests, a nearby container, and nearby enemies.
- Connect a cheap coding-agent model (e.g., Gemini Helium) to Gary's MCP (`http://127.0.0.1:8000/mcp`) and run
  `todo/to_verify/checklist.md` passes against live FNV + `neuro-fnv.log`.
- Record which checks pass cleanly from Gary MCP + existing logs, which reveal gaps in Neuro's normal context (fix in
  plugin context instead of test-only hacks), and which genuinely need a small opt-in C++ telemetry/fixture hook.

### Phase 1 — Python runner (`tools/playtest/`)
- Minimal Python client for Gary's Streamable-HTTP JSON-RPC MCP endpoint (`http://127.0.0.1:8000/mcp`) + live
  `neuro-fnv.log` tailer (configurable log path for Wine / Mod Organizer 2).
- Scenario runner with:
  - Deterministic (`send_action` / `send_raw_message` / `disconnect_game`) and live-LLM (`add_context`) primitives.
  - Per-scenario timeout, Gary `get_diagnostics` zero-error check, and structured `PASS` / `FAIL (bug)` /
    `INCONCLUSIVE (AI)` reporting.
  - Optional `--review` hook calling `llama.cpp` while Gary is paused for structured-JSON subjective transcript review.
- Unit tests for the runner's pure parsing/assertion/verdict logic (runnable offline without FNV/Gary).

### Phase 2 — Minimal opt-in C++ hooks (only for confirmed gaps)
- Add small, strictly opt-in `src/Debug/` telemetry or fixture helpers only for gaps confirmed in Phases 0–1 (for
  example, logging `DIHookControl` held-key state on disconnect/load for `#32`, or fixture helpers for combat/save
  setup — verifying any xNVSE console/save-load behavior in game rather than assuming it).
- Keep any non-trivial C++ state logic engine-free with host tests in `tests/`.

### Phase 3 — Workflow integration
- Document how to author and run scenarios, and update `CLAUDE.md` / `AGENTS.md` / `todo/README.md` so new `to_verify`
  todos include a Gary-MCP test case where applicable.

## Candidate starter scenarios (good proofs of concept)
Pick 1–2 small scenarios first to prove reliability before scaling up:
1. **Pass 1 — Quests, interruption & confirmation (`#04`, `#41`, `#50`, `#51`, `#52`):** Mostly deterministic via
   `send_action` (`query_quests`, `do_current_quest`, `select_quest` decline/accept, `move_to_object` interrupt) +
   `neuro-fnv.log` Editor ID / plugin check.
2. **Pass 2 — Container & idle poke / status reminder loop (`#40`, `#06`):** Live-LLM guided via Gary `add_context` to
   find a container, open it, wait 6–10 s (assert container-specific idle poke fires and no `## Status` fires), loot an
   item, and close with `close_container`; plus deterministic forced-screen > 7 s check for `StatusReminder`.
3. **Pass 5 — Disconnect / protocol resilience (`#32`, `#49`):** Deterministic via Gary's `disconnect_game` mid-walk and
   `send_raw_message` (UTF-8 payload, `speech_finished`, `actions/reregister_all`), asserting clean reconnect and zero
   Gary diagnostics.
4. **Pass 3 & 4 — Combat & Primm navigation (`#55`, `#56`, `#57`, `#34`, `#54`, `#48`, `#25`):** Against known
   Goodsprings/Primm saves, asserting torso-node aim logs, `approach` refusal vs walk-around, hit/miss feedback, and
   `Walker map:` chain completion without looping.

## Notes
- **Opt-in debug/test aid only:** Any C++ helper added in Phase 2 must follow `CLAUDE.md` and have zero effect on normal
  play when inactive.
- **No mocked engine:** Scenarios run against real FNV + real `neuro-fnv.dll` + real Gary, so passing runs count toward
  real in-game verification. Visual checks (`NWalkerDebug` overlay stability `#43`, alt-tab rendering `#32`) and wording
  sign-offs remain manual.
- **Gary event buffer limit:** Gary retains the newest 1,000 events in `EventLogStore` (and 10,000 in `actorView`); the
  Python runner must loop `wait_for_events` advancing its `cursor` so long scenarios never drop events.
- **Protect against AI non-determinism:** Live-LLM scenarios should use generous timeouts, clear user-role nudges via
  `add_context`, and honest `PASS` / `FAIL (bug)` / `INCONCLUSIVE (AI)` reporting rather than flaky hard fails.

## Open questions (minor, settle when starting Phase 1)
1. Confirm the exact `neuro-fnv.log` location under Mod Organizer 2's VFS (game root vs MO2 `overwrite/`) so the Python
   runner can auto-discover it or read an env var.
2. Decide which 2–3 reusable test saves to standardize (e.g., Goodsprings multi-quest + containers/bottles, Primm
   wrecks) and whether Phase 2 needs programmatic save-loading or if manual save selection per pass is already fast
   enough.

## Done when
- Phase 0 pilot is run against live FNV + Gary MCP and its findings (context gaps vs needed C++ telemetry) are recorded.
- Phase 1 Python runner executes at least 2 real `to_verify` scenarios (one deterministic, one live-LLM) against FNV +
  Gary MCP, validates Gary diagnostics and `neuro-fnv.log`, optionally runs `--review` against `llama.cpp`, and prints a
  clear `PASS` / `FAIL` / `INCONCLUSIVE` report.
- Any Phase 2 C++ hooks (if needed) are opt-in, formatted with `clang-format -i`, pass `bash tools/test.sh` and
  `just debug`, and pass the manual checks below.
- `CLAUDE.md` / `AGENTS.md` are updated once the runner is proven in game.

## Manual in-game checks
1. Run FNV normally without the runner or any Phase 2 debug toggle: verify zero overhead and zero behavior change.
2. Run the starter deterministic scenario (Pass 1 quests) and live-LLM scenario (Pass 2 container/pokes) against a
   loaded save via Gary MCP: verify `IdlePoker`/`StatusReminder` timings are untainted, assertions catch real results,
   and Gary reports zero protocol diagnostics.
3. Force a failure or timeout (e.g., run the container test with no containers nearby or cancel mid-run): verify the
   runner cleans up Gary state (`set_paused` / `clear_context` as appropriate) and reports a clear `FAIL` or
   `INCONCLUSIVE` reason.
