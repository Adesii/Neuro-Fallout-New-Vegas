"""Tier 3 deterministic E2E tests for StubMenuHandler openings and native close_* exit controls (todos #40, #64)."""

from __future__ import annotations

from tools.e2e.harness import E2ECase, E2EHarness
from tools.e2e.neuro_server import SdkEvent, parse_nearby_objects
from tools.e2e.scene import CATALOG, SceneObject


GAMEPLAY_ACTIONS = {"query_nearby", "interact_with_object"}


async def _verify_stub_menu_close(
    harness: E2EHarness,
    *,
    close_action: str,
    title_lower: str,
    opened_heading: str,
    after_cursor: int,
) -> None:
    """Assert a stubbed menu opens state-first, exposes its close_* action, and exits back to gameplay cleanly."""
    await harness.neuro.wait_for_context(
        contains=opened_heading,
        silent=False,
        after_cursor=after_cursor,
        timeout=15.0,
    )
    await harness.neuro.wait_for_actions({close_action}, timeout=10.0)
    await harness.neuro.wait_for_actions_absent(GAMEPLAY_ACTIONS, timeout=10.0)

    before_close = harness.neuro.cursor()
    close_res = await harness.neuro.call_action(close_action)
    if not close_res.success:
        raise AssertionError(f"{close_action} failed: {close_res.message}")

    await harness.neuro.wait_for_context(
        contains=f"## {title_lower} menu\nYou closed the menu.",
        silent=True,
        after_cursor=before_close,
        timeout=12.0,
    )
    await harness.neuro.wait_for_actions_absent({close_action}, timeout=10.0)
    await harness.neuro.wait_for_actions(GAMEPLAY_ACTIONS, timeout=10.0)


async def test_sleep_wait_open_and_close(harness: E2EHarness) -> None:
    """Open SleepWaitMenu via ShowSleepWaitMenu 0 (Wait) and verify close_sleep_wait exits cleanly."""
    await harness.reset_to_empty_box(expected_actions=GAMEPLAY_ACTIONS)

    before_open = harness.neuro.cursor()
    await harness.bridge.console(["ShowSleepWaitMenu 0"])

    await _verify_stub_menu_close(
        harness,
        close_action="close_sleep_wait",
        title_lower="sleep and wait",
        opened_heading="## Sleep and wait menu opened",
        after_cursor=before_open,
    )
    await harness.assert_clean_input()


async def test_tutorial_open_and_close(harness: E2EHarness) -> None:
    """Open TutorialMenu via ShowTutorialMenu and verify close_tutorial closes it cleanly (todo #64)."""
    await harness.reset_to_empty_box(expected_actions=GAMEPLAY_ACTIONS)

    before_open = harness.neuro.cursor()
    await harness.bridge.console([f"ShowTutorialMenu {CATALOG['tutorial_sneak']}"])

    await _verify_stub_menu_close(
        harness,
        close_action="close_tutorial",
        title_lower="tutorial",
        opened_heading="## Tutorial menu opened",
        after_cursor=before_open,
    )
    await harness.assert_clean_input()


async def test_lockpick_open_and_close(harness: E2EHarness) -> None:
    """Interact with a locked container to open LockPickMenu (handling any stacked first-time Tutorial) and close cleanly."""
    await harness.reset_to_empty_box(
        clear_player_inventory=True,
        extra_commands=("player.setav lockpick 100",),
        expected_actions=GAMEPLAY_ACTIONS,
    )
    await harness.build_scene(
        [
            SceneObject(
                form="metal_box",
                forward_m=2.5,
                right_m=0.0,
                alias="locked_box",
                clear_inventory=True,
                commands=("lock 25",),
            )
        ],
        player_items=[("bobby_pin", 5)],
    )

    q_res = await harness.neuro.call_action("query_nearby", {})
    if not q_res.success:
        raise AssertionError(f"query_nearby failed: {q_res.message}")
    nearby = parse_nearby_objects(q_res.message)
    boxes = [e for e in nearby if e.name.lower() == "metal box"]
    if not boxes:
        raise AssertionError(f"Expected Metal Box in query_nearby; got {nearby}")

    before_interact = harness.neuro.cursor()
    interact_res = await harness.neuro.call_action("interact_with_object", {"id": boxes[0].id})
    if not interact_res.success:
        raise AssertionError(f"interact_with_object(locked Metal Box) failed: {interact_res.message}")

    # On a fresh save, LockPickMenu may trigger a stacked first-time TutorialMenu on top (todo #64).
    def lockpick_or_tutorial(ev: SdkEvent) -> bool:
        if ev.direction != "c2s" or ev.command != "actions/register":
            return False
        actions = ev.payload.get("data", {}).get("actions") or []
        names = {a.get("name") for a in actions if isinstance(a, dict)}
        return "close_lockpick" in names or "close_tutorial" in names

    reg_ev = await harness.neuro.wait_for_event(
        lockpick_or_tutorial,
        after_cursor=before_interact,
        timeout=20.0,
        description="close_lockpick or stacked close_tutorial registration",
    )
    reg_names = {
        a.get("name")
        for a in (reg_ev.payload.get("data", {}).get("actions") or [])
        if isinstance(a, dict)
    }
    if "close_tutorial" in reg_names:
        before_tut = harness.neuro.cursor()
        tut_res = await harness.neuro.call_action("close_tutorial")
        if not tut_res.success:
            raise AssertionError(f"close_tutorial over LockPickMenu failed: {tut_res.message}")
        await harness.neuro.wait_for_context(
            contains="## tutorial menu\nYou closed the menu.",
            silent=True,
            after_cursor=before_tut,
            timeout=12.0,
        )
        # Underlying LockPickMenu surfaces immediately on the same frame; scan from before_tut to avoid missing it.
        await _verify_stub_menu_close(
            harness,
            close_action="close_lockpick",
            title_lower="lockpicking",
            opened_heading="## Lockpicking menu opened",
            after_cursor=before_tut,
        )
    else:
        await _verify_stub_menu_close(
            harness,
            close_action="close_lockpick",
            title_lower="lockpicking",
            opened_heading="## Lockpicking menu opened",
            after_cursor=before_interact,
        )

    await harness.assert_clean_input()


CASES: list[E2ECase] = [
    E2ECase("stub_menus.sleep_wait_open_and_close", test_sleep_wait_open_and_close),
    E2ECase("stub_menus.tutorial_open_and_close", test_tutorial_open_and_close),
    E2ECase("stub_menus.lockpick_open_and_close", test_lockpick_open_and_close),
]
