# 57 - Fix hit feedback while attacking (hits and misses)

Status: to verify
Area: Combat (`src/CombatHandler.cpp`, `src/Combat/CombatLogic.*`, `src/Combat/HitFeedback.*`)
Source: designer, 2026-12-21
Related: `to_verify/29-player-status-and-damage-context.md` (incoming `OnHit` hook), `47-auto-aim-down-sights.md`,
`to_verify/56-aim-at-the-chest.md`, `archive/03-attack-object-aim.md`

## Problem
During an `attack` engagement, Neuro receives no feedback on whether her shots are actually hitting or missing the
target. Because some weapons in FNV are fairly inaccurate (high spread, low weapon skill, hip fire, long range),
bullets can repeatedly miss even while the aim is lined up on the target.

Currently:
- `CombatHandler::OnHitEvent` (`src/CombatHandler.cpp`) already hooks NVSE's `OnHit` event, but immediately discards
  every hit where `victim != player`. Outgoing hits (`attacker == player`) are ignored.
- Against an actor, Neuro hears nothing while firing until the target dies, ammo runs out, or the 15 s
  `StopReason::NoEffect` watchdog triggers — and `NoEffect` blames invulnerability, essential status, or heavy armor
  even when the weapon is simply missing due to spread or distance.
- Against a non-actor object (`object_id`, e.g. bottles), combat fires a fixed burst and ends with
  `StopReason::ObjectFinished` without telling her whether any shot actually hit or missed.

## Goal
Give Neuro clear, rate-limited feedback on whether her attacks are hitting or missing during an engagement, so she can
react when an inaccurate weapon is missing shots (move closer, switch to a more accurate weapon, use VATS, or stop
wasting ammo). Distinguish missing shots from hits that land for little or no damage.

## Notes
- **Engine hit signal (unverified for outgoing hits):** `CombatHandler::InstallHitEvent()` already registers a native
  xNVSE `OnHit` handler whose arguments are `{victim, attacker}` (`docs/combat.md`). Extending it to also queue events
  where `attacker == player` (capturing `victim` form ID) may provide direct hit detection without a new hook. Check
  against reference plugins (`docs/reference-research.md`) and verify in game:
  - whether `OnHit` fires reliably with `attacker == player` for ranged/ballistic, energy/projectile, melee/unarmed,
    and thrown attacks;
  - whether multi-pellet weapons (shotguns) fire `OnHit` once per pellet or once per shot;
  - whether `OnHit` fires for 0-damage hits on invulnerable/heavily armored actors (to separate "hitting for no
    damage" from "missing");
  - whether `OnHit` fires at all for non-actor object targets (`object_id`, e.g. bottles/clutter).
- **Detecting misses:** Compare shots fired (magazine `clip` decrements when known, or trigger pulses / swings when
  unavailable) against recorded hits on the target (and target health changes for actors). Account for projectile
  travel time so slower projectiles (plasma, launchers, thrown weapons) at range are not reported as misses before
  impact.
- **Engine-free logic:** Keep the hit/miss tracking, miss-streak / accuracy window, rate-limiting, and message wording
  in an engine-free module (`src/Combat/CombatLogic.*` or `src/Combat/DamageLogic.*`) with host tests in `tests/`.
  `CombatHandler.cpp` should only feed observations (`OnHit` events, shots fired, target health) and send the output.
- **Context pacing:** Batch hit/miss notes into the existing combat update cadence (`kNoteInterval = 3 s`) rather than
  sending a message per bullet. Avoid noisy play-by-play when shots are landing normally, while surfacing sustained
  misses (with actionable hints like moving closer, switching weapons, or trying VATS) and meaningful hit/damage
  progress.
- **Interaction with `StopReason::NoEffect`:** `Engagement` currently triggers `NoEffect` after 15 s without target
  health dropping. With hit tracking, distinguish "your shots keep missing" from "your hits are not hurting it".

## Decisions (designer, 2026-12-21)
- Normal hits: stay quiet on short normal fights; report misses, low hit rates, and zero-damage hits, plus brief
  recovery confirmation after missing and periodic damage progress (~8 s) on long fights.
- Extended misses (~15 s with zero hits): warn early in combat updates, and stop with a dedicated `StopReason::Missing`
  message instead of `StopReason::NoEffect`.
- Stray hits on unintended bystanders: call them out in the combat update, flagging friendly and neutral fire.

## Result
- Added engine-free `src/Combat/HitFeedback.{hpp,cpp}` (`EstimateImpactWindow`, `ShotTracker`, `HitFeedback`) and
  registered it in `tests/CMakeLists.txt` with `tests/HitFeedbackTests.cpp`:
  - `EstimateImpactWindow` computes per-shot flight/latency windows from `WeaponKind`, distance, hitscan flag, and
    `BGSProjectile::speed` (clamped up to 4.5 s) so slow projectiles (plasma, launchers, thrown weapons) and melee
    swing wind-ups are not reported as misses before impact.
  - `ShotTracker` counts shots from magazine `clip` decrements scaled by `TESObjectWEAP::ammoUse` (ignoring reloads and
    weapon swaps), with trigger rising-edge / `fireRate` fallback for melee, unarmed, thrown, and unreadable-clip
    weapons.
  - `HitFeedback` matches outgoing hits against in-flight shots (with an early-`OnHit` credit and a 0.15 s multi-pellet
    merge window, plus a target-health-drop fallback), tracks consecutive misses (`3` semi-auto/melee, `5` automatic,
    `2` thrown), low rolling hit rate (`<= 35%`), zero-damage hits (distinct from misses), recovery after missing,
    periodic long-fight damage progress (8 s), per-bystander stray-hit callouts (8 s cooldown per actor), and honest
    `ObjectFinished` summaries for non-actor targets.
- Added `Combat::StopReason::Missing` and `EngagementInput::{hitTrackingAvailable, targetHits, shotsFired}` in
  `src/Combat/CombatLogic.{hpp,cpp}` so the 15 s ineffective watchdog stops as `Missing` when shots fired with zero
  hits (since the last health drop) and as `NoEffect` when hits are landing without reducing health (or when `OnHit`
  tracking is unavailable).
- Extended `CombatHandler::OnHitEvent` in `src/CombatHandler.cpp` to queue outgoing hits (`attacker == player`,
  `victim != player`) without affecting self-hits or incoming damage; wired `ShotTracker` and `HitFeedback` into
  `ProcessEngagement`, `StartAttack`, `FinishEngagement`, `Reset`, and `FlushNotes` (using `## Combat update` while an
  engagement is active even before `pcInCombat` flips).
- Follow-up after 2026-12-21 Goodsprings bottle test: confirmed `OnHit` does not fire for Havok clutter objects
  (Sunset Sarsaparilla Bottles) even when shots hit them and trigger Sunny Smiles's tutorial progression. Added
  non-actor `HitFeedback::ObserveObject` (`SampleObject` in `src/CombatHandler.cpp`) to detect hits on objects via
  Havok physics displacement (`>= 6` units from pre-shot anchor, keeping bound vs origin consistent),
  `ExtraObjectHealth` (`0x56`, `float` at `+0x0C`) creation/drops, and `TESForm::GetDestroyed()`, plus logging
  `Combat object result` and treating a bottle knocked behind cover as hit-and-knocked-out-of-view rather than a
  line-of-sight failure.
- Updated `docs/combat.md` and `.claude/rules/combat.md`.

### Checks run
- `clang-format -i` on all changed C++ files.
- `bash tools/test.sh`: 467/467 host unit tests passed (including 13 tests in `tests/HitFeedbackTests.cpp` and 2 new
  tests in `tests/CombatTests.cpp`).
- `just debug`: 32-bit Windows MSVC Debug build (`neuro-fnv.dll`) succeeded cleanly.

### Unverified (needs in-game check)
- Whether xNVSE `OnHit` fires reliably with `attacker == player` for ballistic, energy/plasma, melee/unarmed, and
  thrown weapons, and for 0-damage hits on essential/invulnerable/high-DT actors.
- Whether `ObserveObject` displacement (`>= 6` units), `ExtraObjectHealth`, and `GetDestroyed()` cleanly detect hits
  on Goodsprings bottles and destructible props (`Combat object result` in `neuro-fnv.log`).
- Impact-window, miss-streak, and accuracy-window tuning against real FNV weapon feel and reload/draw cadence.
- Friendly-fire disposition timing on the hit that flips a friendly/neutral NPC hostile.

## Done when
- Outgoing hits and misses during `attack` are tracked in engine-free, host-tested logic fed by `CombatHandler`.
- Neuro receives concise, rate-limited hit/miss feedback when attacking (especially when inaccurate weapons miss), and
  missing shots are not misreported as an invulnerable/armored target.
- `docs/combat.md` records the verified/unverified `OnHit` behavior for player-as-attacker and adds manual in-game
  checks.

## Manual in-game checks
1. Attack a distant enemy with an inaccurate weapon (e.g. shotgun, SMG, or low-skill pistol/rifle at range) so shots
   miss: Neuro receives miss feedback rather than silence or a misleading "invulnerable/armored" message.
2. Attack an enemy at close range where shots land reliably: feedback reflects hits without false miss warnings.
3. Attack at medium range with a slower projectile (e.g. plasma or thrown weapon): projectiles in flight do not trigger
   false miss reports.
4. Attack with a melee weapon (both landing swings and whiffing): hit/miss tracking works sensibly without ammo/clip
   counters.
5. Attack a non-actor object (`object_id`, e.g. bottles): verify whether `OnHit` fires for objects and that feedback
   reflects hits/misses accurately (or explicitly notes when object hit detection is unavailable).
