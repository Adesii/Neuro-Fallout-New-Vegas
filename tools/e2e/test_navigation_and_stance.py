"""Tier 3 deterministic E2E tests for navigation, stance, nearby search, and obstacle detours."""

from __future__ import annotations

import asyncio
import math

from tools.e2e.harness import E2ECase, E2EHarness
from tools.e2e.neuro_server import NearbyEntry, parse_nearby_objects
from tools.e2e.scene import SceneObject


NAV_ACTIONS = {"query_nearby", "search_nearby", "move_to_object", "stop_move", "crouch_toggle"}


def _find_nearby(entries: list[NearbyEntry], name: str) -> NearbyEntry:
    exact = [e for e in entries if e.name.lower() == name.lower()]
    if exact:
        return exact[0]
    partial = [e for e in entries if name.lower() in e.name.lower()]
    if partial:
        return partial[0]
    raise AssertionError(f"Expected nearby object matching {name!r}; got {entries}")


def _dist_xy(a: tuple[float, float, float], b: tuple[float, float, float]) -> float:
    return math.hypot(a[0] - b[0], a[1] - b[1])


async def test_crouch_toggle_round_trip(harness: E2EHarness) -> None:
    """Toggle crouch twice and verify both stance transitions complete cleanly with zero stuck keys."""
    await harness.reset_to_empty_box(expected_actions=NAV_ACTIONS)

    before_first = harness.neuro.cursor()
    res1 = await harness.neuro.call_action("crouch_toggle")
    if not res1.success:
        raise AssertionError(f"First crouch_toggle failed: {res1.message}")
    ev1 = await harness.neuro.wait_for_context(
        any_of=("You are now crouching and sneaking.", "You are now standing up."),
        silent=True,
        after_cursor=before_first,
        timeout=8.0,
    )
    msg1 = str(ev1.payload["data"]["message"])
    expected_second = (
        "You are now standing up."
        if "crouching and sneaking" in msg1
        else "You are now crouching and sneaking."
    )

    before_second = harness.neuro.cursor()
    res2 = await harness.neuro.call_action("crouch_toggle")
    if not res2.success:
        raise AssertionError(f"Second crouch_toggle failed: {res2.message}")
    await harness.neuro.wait_for_context(
        contains=expected_second,
        silent=True,
        after_cursor=before_second,
        timeout=8.0,
    )

    await harness.assert_clean_input()


async def test_query_and_search_nearby_objects(harness: E2EHarness) -> None:
    """Spawn multiple distinct containers and verify query_nearby distances (m) and search_nearby ID stability."""
    await harness.reset_to_empty_box(expected_actions=NAV_ACTIONS)
    await harness.build_scene(
        [
            SceneObject(form="metal_box", forward_m=3.0, right_m=0.0, alias="box"),
            SceneObject(form="footlocker", forward_m=5.0, right_m=2.0, alias="locker"),
            SceneObject(form="crate", forward_m=6.5, right_m=-2.0, alias="crate"),
        ]
    )

    q_res = await harness.neuro.call_action("query_nearby", {})
    if not q_res.success:
        raise AssertionError(f"query_nearby failed: {q_res.message}")
    nearby = parse_nearby_objects(q_res.message)

    box = _find_nearby(nearby, "Metal Box")
    locker = _find_nearby(nearby, "Footlocker")
    crate = _find_nearby(nearby, "Crate")
    for entry in (box, locker, crate):
        if "m" not in entry.distance:
            raise AssertionError(f"Expected metre distance for {entry}, got {entry.distance!r}")

    # search_nearby must return the same temporary ID as query_nearby for the matching item.
    s_res = await harness.neuro.call_action("search_nearby", {"search": "footlocker"})
    if not s_res.success:
        raise AssertionError(f"search_nearby('footlocker') failed: {s_res.message}")
    found = parse_nearby_objects(s_res.message)
    if len(found) != 1 or found[0].id != locker.id or found[0].name.lower() != "footlocker":
        raise AssertionError(f"Expected single Footlocker match with id={locker.id}, got: {found} (raw={s_res.message!r})")

    # Unmatched search returns a clear no-match note.
    miss_res = await harness.neuro.call_action("search_nearby", {"search": "zzznonexistentobject"})
    if not miss_res.success:
        raise AssertionError(f"search_nearby(no match) failed unexpectedly: {miss_res.message}")
    if "No nearby object matches" not in miss_res.message:
        raise AssertionError(f"Expected 'No nearby object matches' note, got: {miss_res.message!r}")

    await harness.assert_clean_input()


async def test_move_to_object_and_stop_move(harness: E2EHarness) -> None:
    """Start walking toward a distant object, stop mid-walk via stop_move, and verify idle stop_move is rejected."""
    await harness.reset_to_empty_box(expected_actions=NAV_ACTIONS)
    await harness.build_scene([SceneObject(form="metal_box", forward_m=9.0, alias="box")])

    # Stopping while idle should be refused cleanly.
    idle_stop = await harness.neuro.call_action("stop_move")
    if idle_stop.success:
        raise AssertionError(f"Expected stop_move while idle to fail, got: {idle_stop}")

    q_res = await harness.neuro.call_action("query_nearby", {})
    if not q_res.success:
        raise AssertionError(f"query_nearby failed: {q_res.message}")
    box = _find_nearby(parse_nearby_objects(q_res.message), "Metal Box")

    before_move = harness.neuro.cursor()
    move_res = await harness.neuro.call_action("move_to_object", {"id": box.id})
    if not move_res.success:
        raise AssertionError(f"move_to_object failed: {move_res.message}")
    await harness.neuro.wait_for_context(
        contains="Moving to Metal Box.",
        silent=True,
        after_cursor=before_move,
        timeout=10.0,
    )

    await asyncio.sleep(0.35)
    before_stop = harness.neuro.cursor()
    stop_res = await harness.neuro.call_action("stop_move")
    if not stop_res.success:
        raise AssertionError(f"stop_move mid-walk failed: {stop_res.message}")
    await harness.neuro.wait_for_context(
        contains="You stopped moving toward Metal Box.",
        silent=True,
        after_cursor=before_stop,
        timeout=10.0,
    )

    await harness.assert_clean_input()


async def test_move_to_object_reaches_target(harness: E2EHarness) -> None:
    """Walk to a nearby spawned Metal Box and confirm Walker reaches it cleanly."""
    await harness.reset_to_empty_box(expected_actions=NAV_ACTIONS)
    spawned = await harness.build_scene([SceneObject(form="metal_box", forward_m=4.5, alias="box")])
    start_ping = await harness.bridge.ping()

    q_res = await harness.neuro.call_action("query_nearby", {})
    if not q_res.success:
        raise AssertionError(f"query_nearby failed: {q_res.message}")
    box = _find_nearby(parse_nearby_objects(q_res.message), "Metal Box")

    before_move = harness.neuro.cursor()
    move_res = await harness.neuro.call_action("move_to_object", {"id": box.id})
    if not move_res.success:
        raise AssertionError(f"move_to_object failed: {move_res.message}")

    await harness.neuro.wait_for_context(
        contains="Reached Metal Box.",
        silent=True,
        after_cursor=before_move,
        timeout=20.0,
    )

    end_ping = await harness.assert_clean_input()
    if start_ping.player_pos and end_ping.player_pos:
        moved = _dist_xy(start_ping.player_pos, end_ping.player_pos)
        start_dist = _dist_xy(start_ping.player_pos, spawned["box"].pos)
        end_dist = _dist_xy(end_ping.player_pos, spawned["box"].pos)
        if moved < 120.0 or end_dist >= start_dist - 100.0:
            raise AssertionError(
                f"Expected player to walk significantly closer to Metal Box (moved={moved:.1f}, "
                f"start_dist={start_dist:.1f}, end_dist={end_dist:.1f})"
            )


async def test_obstacle_detour_around_cover(harness: E2EHarness) -> None:
    """Place a Havok static obstacle directly in front of a target and verify Walker detours around it (todos #45/#48)."""
    await harness.reset_to_empty_box(expected_actions=NAV_ACTIONS)
    await harness.build_scene(
        [
            SceneObject(form="static_crate", forward_m=3.2, right_m=0.0, alias="blocker"),
            SceneObject(form="metal_box", forward_m=7.0, right_m=0.0, alias="goal"),
        ]
    )

    q_res = await harness.neuro.call_action("query_nearby", {})
    if not q_res.success:
        raise AssertionError(f"query_nearby failed: {q_res.message}")
    goal = _find_nearby(parse_nearby_objects(q_res.message), "Metal Box")

    before_move = harness.neuro.cursor()
    move_res = await harness.neuro.call_action("move_to_object", {"id": goal.id})
    if not move_res.success:
        raise AssertionError(f"move_to_object(Metal Box behind cover) failed: {move_res.message}")

    await harness.neuro.wait_for_context(
        contains="Reached Metal Box.",
        silent=True,
        after_cursor=before_move,
        timeout=30.0,
    )
    await harness.assert_clean_input()


CASES: list[E2ECase] = [
    E2ECase("navigation.crouch_toggle_round_trip", test_crouch_toggle_round_trip),
    E2ECase("navigation.query_and_search_nearby_objects", test_query_and_search_nearby_objects),
    E2ECase("navigation.move_to_object_and_stop_move", test_move_to_object_and_stop_move),
    E2ECase("navigation.move_to_object_reaches_target", test_move_to_object_reaches_target),
    E2ECase("navigation.obstacle_detour_around_cover", test_obstacle_detour_around_cover),
]
