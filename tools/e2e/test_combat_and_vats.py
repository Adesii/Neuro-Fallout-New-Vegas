"""Tier 3 deterministic E2E tests for combat, LOS cover approach, unarmed melee, and VATS."""

from __future__ import annotations

import asyncio

from tools.e2e.harness import E2ECase, E2EHarness
from tools.e2e.neuro_server import EnemyEntry, SdkEvent, parse_enemies
from tools.e2e.scene import CATALOG, SceneObject


COMBAT_ACTIONS = {"query_enemies", "attack", "stop_attack", "open_vats"}


def _find_enemy(enemies: list[EnemyEntry], expected_name: str) -> EnemyEntry:
    exact = [e for e in enemies if e.name.lower() == expected_name.lower()]
    if exact:
        return exact[0]
    partial = [e for e in enemies if expected_name.lower() in e.name.lower()]
    if partial:
        return partial[0]
    raise AssertionError(f"Expected enemy matching {expected_name!r} in query_enemies; got {enemies}")


async def _query_enemies(harness: E2EHarness) -> tuple[str, list[EnemyEntry]]:
    res = await harness.neuro.call_action("query_enemies")
    if not res.success:
        raise AssertionError(f"query_enemies failed: {res.message}")
    return res.message, parse_enemies(res.message)


async def _open_vats_and_wait_for_force(
    harness: E2EHarness,
    enemy_id: int,
    *,
    timeout: float = 15.0,
) -> SdkEvent:
    """Open VATS on enemy_id, dismissing a first-time VATS tutorial popup if the save has not seen it yet."""
    before_open = harness.neuro.cursor()
    res = await harness.neuro.call_action("open_vats", {"enemy_id": enemy_id})
    if not res.success:
        raise AssertionError(f"open_vats(enemy_id={enemy_id}) failed: {res.message}")

    # Wait for either the VATS action force or a first-time TutorialMenu popup.
    def vats_or_tutorial(ev: SdkEvent) -> bool:
        if ev.direction != "c2s":
            return False
        if ev.command == "actions/force":
            names = set(str(n) for n in (ev.payload.get("data", {}).get("action_names") or []))
            return {"vats_queue_shot", "vats_cancel"}.issubset(names)
        if ev.command == "actions/register":
            actions = ev.payload.get("data", {}).get("actions") or []
            return any(isinstance(a, dict) and a.get("name") == "close_tutorial" for a in actions)
        return False

    ev = await harness.neuro.wait_for_event(
        vats_or_tutorial,
        after_cursor=before_open,
        timeout=timeout,
        description="VATS actions/force or first-time close_tutorial",
    )
    if ev.command == "actions/force":
        return ev

    # Dismiss the VATS tutorial popup and then wait for the VATS targeting force.
    after_tut = harness.neuro.cursor()
    close_tut = await harness.neuro.call_action("close_tutorial")
    if not close_tut.success:
        raise AssertionError(f"close_tutorial over VATS failed: {close_tut.message}")
    return await harness.neuro.wait_for_force(
        action_names={"vats_queue_shot", "vats_cancel"},
        state_contains="## VATS",
        after_cursor=after_tut,
        timeout=timeout,
    )


async def _queue_vats_shot_handling_tutorial(
    harness: E2EHarness,
    *,
    target: int = 1,
    body_part: int = 1,
    timeout: float = 20.0,
) -> SdkEvent:
    """Queue a VATS shot, retrying once if FNV's delayed first-time VATS TutorialMenu interrupts the first attempt."""
    for attempt in range(2):
        before_shot = harness.neuro.cursor()
        q_shot = await harness.neuro.call_action("vats_queue_shot", {"target": target, "body_part": body_part})
        if not q_shot.success:
            raise AssertionError(f"vats_queue_shot failed: {q_shot.message}")

        def shot_queued_or_tutorial(ev: SdkEvent) -> bool:
            if ev.direction != "c2s":
                return False
            if ev.command == "actions/force":
                data = ev.payload.get("data", {})
                names = set(str(n) for n in (data.get("action_names") or []))
                state = str(data.get("state") or "")
                return {"vats_execute", "vats_cancel"}.issubset(names) and "Shots queued: 1" in state
            if ev.command == "actions/register":
                actions = ev.payload.get("data", {}).get("actions") or []
                return any(isinstance(a, dict) and a.get("name") == "close_tutorial" for a in actions)
            return False

        ev = await harness.neuro.wait_for_event(
            shot_queued_or_tutorial,
            after_cursor=before_shot,
            timeout=timeout,
            description="VATS force with Shots queued: 1 or delayed close_tutorial",
        )
        if ev.command == "actions/force":
            return ev

        # Delayed first-time VATS tutorial interrupted the shot; dismiss it and wait for VATS to resume.
        before_tut = harness.neuro.cursor()
        close_tut = await harness.neuro.call_action("close_tutorial")
        if not close_tut.success:
            raise AssertionError(f"close_tutorial over VATS failed: {close_tut.message}")
        await harness.neuro.wait_for_force(
            action_names={"vats_queue_shot", "vats_cancel"},
            state_contains="## VATS",
            after_cursor=before_tut,
            timeout=timeout,
        )
        if attempt == 1:
            break
    raise AssertionError("VATS shot could not be queued after dismissing tutorial popup.")


async def test_query_enemies_and_ranged_kill(harness: E2EHarness) -> None:
    """Spawn a restrained creature in open LOS, equip a rifle, verify query_enemies and ranged kill (todos #34/#56/#57)."""
    await harness.reset_to_empty_box(
        clear_player_inventory=True,
        extra_commands=("player.setav health 1000",),
        expected_actions=COMBAT_ACTIONS,
    )
    await harness.build_scene(
        [
            SceneObject(
                form="radroach",
                forward_m=6.0,
                right_m=0.0,
                alias="target",
                commands=("setav health 25", "setrestrained 1"),
            )
        ],
        player_items=[("varmint_rifle", 1), ("ammo_556", 30)],
    )
    await harness.bridge.console([f"player.equipitem {CATALOG['varmint_rifle']}"])
    await asyncio.sleep(0.25)

    _, enemies = await _query_enemies(harness)
    target = _find_enemy(enemies, "Radroach")
    if not target.line_of_sight:
        raise AssertionError(f"Expected clear LOS to open-room Radroach, got: {target}")

    before_attack = harness.neuro.cursor()
    attack_res = await harness.neuro.call_action("attack", {"enemy_id": target.id})
    if not attack_res.success:
        raise AssertionError(f"attack(enemy_id={target.id}) failed: {attack_res.message}")

    await harness.neuro.wait_for_context(
        contains="## Attacking",
        silent=True,
        after_cursor=before_attack,
        timeout=10.0,
    )
    await harness.neuro.wait_for_context(
        contains="Radroach is dead. You stopped attacking.",
        silent=False,
        after_cursor=before_attack,
        timeout=25.0,
    )

    await harness.assert_clean_input()


async def test_stop_attack_mid_engagement(harness: E2EHarness) -> None:
    """Start attacking a durable target, cancel via stop_attack, and verify idle stop_attack is rejected."""
    await harness.reset_to_empty_box(
        clear_player_inventory=True,
        extra_commands=("player.setav health 1000",),
        expected_actions=COMBAT_ACTIONS,
    )
    await harness.build_scene(
        [
            SceneObject(
                form="gecko",
                forward_m=8.0,
                right_m=0.0,
                alias="target",
                commands=("setav health 800", "setrestrained 1"),
            )
        ],
        player_items=[("9mm_pistol", 1), ("ammo_9mm", 50)],
    )
    await harness.bridge.console([f"player.equipitem {CATALOG['9mm_pistol']}"])
    await asyncio.sleep(0.25)

    # stop_attack while not engaged must fail cleanly.
    idle_stop = await harness.neuro.call_action("stop_attack")
    if idle_stop.success:
        raise AssertionError(f"Expected stop_attack while idle to fail, got: {idle_stop}")

    _, enemies = await _query_enemies(harness)
    target = _find_enemy(enemies, "Gecko")

    before_attack = harness.neuro.cursor()
    attack_res = await harness.neuro.call_action("attack", {"enemy_id": target.id})
    if not attack_res.success:
        raise AssertionError(f"attack(Gecko) failed: {attack_res.message}")
    await harness.neuro.wait_for_context(
        contains="## Attacking",
        silent=True,
        after_cursor=before_attack,
        timeout=10.0,
    )

    await asyncio.sleep(0.4)
    before_stop = harness.neuro.cursor()
    stop_res = await harness.neuro.call_action("stop_attack")
    if not stop_res.success:
        raise AssertionError(f"stop_attack mid-engagement failed: {stop_res.message}")
    await harness.neuro.wait_for_context(
        contains="You stopped attacking Gecko.",
        silent=True,
        after_cursor=before_stop,
        timeout=10.0,
    )

    await harness.assert_clean_input()


async def test_unarmed_attack_closes_in_and_kills(harness: E2EHarness) -> None:
    """With no weapon equipped (fists), attack walks into melee reach and kills the target (todo #42)."""
    await harness.reset_to_empty_box(
        clear_player_inventory=True,
        extra_commands=("player.setav health 1000",),
        expected_actions=COMBAT_ACTIONS,
    )
    await harness.build_scene(
        [
            SceneObject(
                form="radroach",
                forward_m=5.0,
                right_m=0.0,
                alias="target",
                commands=("setav health 15", "setrestrained 1"),
            )
        ]
    )

    _, enemies = await _query_enemies(harness)
    target = _find_enemy(enemies, "Radroach")

    before_attack = harness.neuro.cursor()
    attack_res = await harness.neuro.call_action("attack", {"enemy_id": target.id})
    if not attack_res.success:
        raise AssertionError(f"Unarmed attack(Radroach) failed: {attack_res.message}")
    await harness.neuro.wait_for_context(
        contains="## Attacking",
        silent=True,
        after_cursor=before_attack,
        timeout=10.0,
    )
    await harness.neuro.wait_for_context(
        contains="Radroach is dead. You stopped attacking.",
        silent=False,
        after_cursor=before_attack,
        timeout=25.0,
    )

    # Verify Walker did not emit noisy "Closing in on" / "Moving to" spam for combat approach (todo #26/#42).
    for _, msg in harness.neuro.contexts_since(before_attack):
        if "Moving to Radroach" in msg or "Closing in on" in msg:
            raise AssertionError(f"Unexpected combat-approach movement spam: {msg!r}")

    await harness.assert_clean_input()


async def test_cover_refuses_without_approach_and_walks_around(harness: E2EHarness) -> None:
    """Place a full-height cover pillar between player and target: refuse without approach, walk around and kill with approach: true (todo #55)."""
    await harness.reset_to_empty_box(
        clear_player_inventory=True,
        extra_commands=("player.setav health 1000",),
        expected_actions=COMBAT_ACTIONS,
    )
    await harness.build_scene(
        [
            # EnclaveHallPillar01: 140x140x327 units (~2.0m x 2.0m x 4.6m tall) — blocks eye-to-Gecko LOS cleanly.
            SceneObject(form="hall_pillar", forward_m=3.5, right_m=0.0, alias="cover"),
            SceneObject(
                form="gecko",
                forward_m=7.5,
                right_m=0.0,
                alias="target",
                commands=("setav health 35", "setrestrained 1"),
            ),
        ],
        player_items=[("varmint_rifle", 1), ("ammo_556", 40)],
    )
    await harness.bridge.console([f"player.equipitem {CATALOG['varmint_rifle']}"])
    await asyncio.sleep(0.25)

    _, enemies = await _query_enemies(harness)
    target = _find_enemy(enemies, "Gecko")
    if target.line_of_sight:
        raise AssertionError(f"Expected blocked LOS behind hall_pillar cover, but got clear LOS: {target}")

    # Default attack without approach must be refused and tell Neuro about approach.
    refused = await harness.neuro.call_action("attack", {"enemy_id": target.id})
    if refused.success:
        raise AssertionError(f"Expected attack behind cover without approach to fail, got: {refused}")
    if "approach" not in refused.message.lower():
        raise AssertionError(f"Expected cover refusal to mention 'approach', got: {refused.message!r}")

    # Retrying with approach=True walks around the obstacle, acquires LOS, and kills the target.
    before_approach = harness.neuro.cursor()
    accepted = await harness.neuro.call_action("attack", {"enemy_id": target.id, "approach": True})
    if not accepted.success:
        raise AssertionError(f"attack(approach=True) failed: {accepted.message}")
    await harness.neuro.wait_for_context(
        contains="walking toward it until you have a clear shot",
        silent=True,
        after_cursor=before_approach,
        timeout=10.0,
    )
    await harness.neuro.wait_for_context(
        contains="Gecko is dead. You stopped attacking.",
        silent=False,
        after_cursor=before_approach,
        timeout=35.0,
    )

    await harness.assert_clean_input()


async def test_open_vats_queue_and_cancel(harness: E2EHarness) -> None:
    """Open VATS on an enemy, queue a body-part shot, confirm vats_execute is offered, then cancel cleanly."""
    await harness.reset_to_empty_box(
        clear_player_inventory=True,
        extra_commands=("player.setav health 1000",),
        expected_actions=COMBAT_ACTIONS,
    )
    await harness.build_scene(
        [
            SceneObject(
                form="gecko",
                forward_m=6.0,
                right_m=0.0,
                alias="target",
                commands=("setav health 200", "setrestrained 1"),
            )
        ],
        player_items=[("varmint_rifle", 1), ("ammo_556", 20)],
    )
    await harness.bridge.console([f"player.equipitem {CATALOG['varmint_rifle']}"])
    await asyncio.sleep(0.25)

    _, enemies = await _query_enemies(harness)
    target = _find_enemy(enemies, "Gecko")

    force1 = await _open_vats_and_wait_for_force(harness, target.id)
    state1 = str(force1.payload["data"].get("state", ""))
    if "Gecko" not in state1:
        raise AssertionError(f"Expected Gecko in VATS target state, got: {state1!r}")

    # Queue 1 shot on target 1, body part 1 (handling any delayed first-time VATS tutorial popup).
    await _queue_vats_shot_handling_tutorial(harness, target=1, body_part=1)

    before_cancel = harness.neuro.cursor()
    cancel_res = await harness.neuro.call_action("vats_cancel")
    if not cancel_res.success:
        raise AssertionError(f"vats_cancel failed: {cancel_res.message}")
    await harness.neuro.wait_for_context(
        contains="You left VATS without attacking.",
        silent=True,
        after_cursor=before_cancel,
        timeout=12.0,
    )
    await harness.neuro.wait_for_actions(COMBAT_ACTIONS, timeout=10.0)
    await harness.assert_clean_input()


async def test_open_vats_queue_and_execute(harness: E2EHarness) -> None:
    """Open VATS on an enemy, queue a shot, execute playback, and verify gameplay resumes cleanly."""
    await harness.reset_to_empty_box(
        clear_player_inventory=True,
        extra_commands=("player.setav health 1000",),
        expected_actions=COMBAT_ACTIONS,
    )
    await harness.build_scene(
        [
            SceneObject(
                form="radroach",
                forward_m=5.5,
                right_m=0.0,
                alias="target",
                commands=("setav health 20", "setrestrained 1"),
            )
        ],
        player_items=[("varmint_rifle", 1), ("ammo_556", 20)],
    )
    await harness.bridge.console([f"player.equipitem {CATALOG['varmint_rifle']}"])
    await asyncio.sleep(0.25)

    _, enemies = await _query_enemies(harness)
    target = _find_enemy(enemies, "Radroach")

    await _open_vats_and_wait_for_force(harness, target.id)
    await _queue_vats_shot_handling_tutorial(harness, target=1, body_part=1)

    before_exec = harness.neuro.cursor()
    exec_res = await harness.neuro.call_action("vats_execute")
    if not exec_res.success:
        raise AssertionError(f"vats_execute failed: {exec_res.message}")
    await harness.neuro.wait_for_context(
        contains="## VATS finished",
        silent=False,
        after_cursor=before_exec,
        timeout=25.0,
    )
    await harness.neuro.wait_for_actions(COMBAT_ACTIONS, timeout=10.0)
    await harness.assert_clean_input()


CASES: list[E2ECase] = [
    E2ECase("combat.query_enemies_and_ranged_kill", test_query_enemies_and_ranged_kill),
    E2ECase("combat.stop_attack_mid_engagement", test_stop_attack_mid_engagement),
    E2ECase("combat.unarmed_attack_closes_in_and_kills", test_unarmed_attack_closes_in_and_kills),
    E2ECase("combat.cover_refuses_without_approach_and_walks_around", test_cover_refuses_without_approach_and_walks_around),
    E2ECase("combat.open_vats_queue_and_cancel", test_open_vats_queue_and_cancel),
    E2ECase("combat.open_vats_queue_and_execute", test_open_vats_queue_and_execute),
]
