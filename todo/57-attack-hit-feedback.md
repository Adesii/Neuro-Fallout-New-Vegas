# 57 - Fix hit feedback while attacking (hits and misses)

Status: open
Area: Combat (`src/CombatHandler.cpp`, `src/Combat/CombatLogic.*`, `src/Combat/DamageLogic.*`)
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

## Open questions
- When shots *are* landing normally, should Neuro get periodic positive confirmation (e.g. hit count / target health
  progress in the 3 s combat update), or stay mostly quiet on normal hits and focus feedback on misses / low hit rate?
- If shots keep missing for an extended stretch (e.g. 15 s with no hits), should the engagement only warn her in
  context, or also stop with a dedicated "shots keep missing" stop reason?
- If stray bullets from an inaccurate weapon hit an unintended bystander (friendly fire), should that be called out
  too?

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
