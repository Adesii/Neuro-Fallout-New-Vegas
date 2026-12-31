"""Tier 3 deterministic E2E tests for container looting (dynamically spawned in one empty box save)."""

from __future__ import annotations

from dataclasses import dataclass
from typing import Awaitable, Callable

from tools.e2e.bridge_client import SpawnResponse
from tools.e2e.config import FixtureItem
from tools.e2e.harness import E2EHarness
from tools.e2e.neuro_server import ListedItemEntry, NearbyEntry, parse_item_listing, parse_nearby_objects


GAMEPLAY_ACTIONS = {"query_nearby", "interact_with_object"}
CONTAINER_ACTIONS = {"loot_item", "loot_all", "query_items", "query_own_items", "close_container"}


@dataclass(frozen=True)
class E2ECase:
    name: str
    fn: Callable[[E2EHarness], Awaitable[None]]


def _find_container(nearby: list[NearbyEntry], expected_name: str) -> NearbyEntry:
    containers = [entry for entry in nearby if entry.category.lower() == "container"]
    if expected_name:
        exact = [entry for entry in containers if entry.name.lower() == expected_name.lower()]
        if exact:
            return exact[0]
        partial = [entry for entry in containers if expected_name.lower() in entry.name.lower()]
        if partial:
            return partial[0]
    elif len(containers) == 1:
        return containers[0]
    raise AssertionError(
        f"Expected container matching {expected_name!r} in query_nearby; got containers={containers}, all={nearby}"
    )


def _assert_items_match(actual: list[ListedItemEntry], expected: list[tuple[FixtureItem, int]]) -> None:
    expected_map = {item.display_name.lower(): count for item, count in expected}
    actual_map = {entry.name.lower(): entry.count for entry in actual}
    if actual_map != expected_map:
        raise AssertionError(
            f"Container listing mismatch.\n  expected: {expected_map}\n  actual:   {actual_map}\n  rows:     {actual}"
        )


def _find_item_index(actual: list[ListedItemEntry], item: FixtureItem) -> int:
    for entry in actual:
        if entry.name.lower() == item.display_name.lower():
            return entry.index
    raise AssertionError(f"Item {item.display_name!r} not found in listing: {actual}")


async def _setup_and_open_spawned_chest(
    harness: E2EHarness, items: list[tuple[FixtureItem, int]]
) -> tuple[SpawnResponse, str]:
    """Reset to the empty box save, spawn a fresh container with `items`, and open it via Neuro-SDK."""
    cfg = harness.config.looting
    await harness.reset_to_empty_box(
        clear_player_inventory=True,
        extra_commands=cfg.extra_setup_commands,
        expected_actions=GAMEPLAY_ACTIONS,
    )
    spawned = await harness.spawn_container(
        cfg.container_form,
        items,
        distance=cfg.spawn_distance,
        direction=cfg.spawn_direction,
    )

    query_res = await harness.neuro.call_action("query_nearby", {})
    if not query_res.success:
        raise AssertionError(f"query_nearby failed: {query_res.message}")

    nearby = parse_nearby_objects(query_res.message)
    chest = _find_container(nearby, spawned.name)

    before_interact = harness.neuro.cursor()
    interact_res = await harness.neuro.call_action("interact_with_object", {"id": chest.id})
    if not interact_res.success:
        raise AssertionError(f"interact_with_object(id={chest.id}) failed: {interact_res.message}")

    opened_ev = await harness.neuro.wait_for_context(
        contains="## Container opened",
        silent=False,
        after_cursor=before_interact,
        timeout=20.0,
    )
    await harness.neuro.wait_for_actions(CONTAINER_ACTIONS, timeout=10.0)
    await harness.neuro.wait_for_actions_absent(GAMEPLAY_ACTIONS, timeout=10.0)
    return spawned, str(opened_ev.payload["data"]["message"])


async def _close_container_and_verify(harness: E2EHarness) -> None:
    before_close = harness.neuro.cursor()
    close_res = await harness.neuro.call_action("close_container")
    if not close_res.success:
        raise AssertionError(f"close_container failed: {close_res.message}")

    await harness.neuro.wait_for_context(
        contains="You closed the container.",
        silent=True,
        after_cursor=before_close,
        timeout=10.0,
    )
    await harness.neuro.wait_for_actions_absent(CONTAINER_ACTIONS, timeout=10.0)
    await harness.neuro.wait_for_actions(GAMEPLAY_ACTIONS, timeout=10.0)


async def test_basic_loot_single_item(harness: E2EHarness) -> None:
    """Spawn chest with 1 item, open, verify contents, loot, confirm inventory transfer, close."""
    cfg = harness.config.looting
    fixture_items = [(cfg.primary_item, 1)]
    _, opened_msg = await _setup_and_open_spawned_chest(harness, fixture_items)

    listed = parse_item_listing(opened_msg)
    _assert_items_match(listed, fixture_items)

    target_index = _find_item_index(listed, cfg.primary_item)
    before_loot = harness.neuro.cursor()
    loot_res = await harness.neuro.call_action("loot_item", {"index": target_index})
    if not loot_res.success:
        raise AssertionError(f"loot_item(index={target_index}) failed: {loot_res.message}")

    transfer_ev = await harness.neuro.wait_for_context(
        contains="## Container transfer",
        silent=True,
        after_cursor=before_loot,
        timeout=15.0,
    )
    transfer_msg = str(transfer_ev.payload["data"]["message"])
    expected_transfer = f"Looted {cfg.primary_item.display_name} x1."
    if expected_transfer.lower() not in transfer_msg.lower():
        raise AssertionError(f"Expected {expected_transfer!r} in transfer context, got: {transfer_msg!r}")

    # Confirm the chest is now empty and the player holds the looted item.
    before_query = harness.neuro.cursor()
    q_chest = await harness.neuro.call_action("query_items", {"index": 0})
    if not q_chest.success:
        raise AssertionError(f"query_items failed: {q_chest.message}")
    chest_ctx = await harness.neuro.wait_for_context(
        contains="## Container contents",
        silent=True,
        after_cursor=before_query,
        timeout=10.0,
    )
    if "Empty." not in str(chest_ctx.payload["data"]["message"]):
        raise AssertionError(f"Expected empty chest after looting, got: {chest_ctx.payload['data']['message']!r}")

    before_own = harness.neuro.cursor()
    q_own = await harness.neuro.call_action("query_own_items", {"index": 0})
    if not q_own.success:
        raise AssertionError(f"query_own_items failed: {q_own.message}")
    own_ctx = await harness.neuro.wait_for_context(
        contains="## Your inventory",
        silent=True,
        after_cursor=before_own,
        timeout=10.0,
    )
    own_items = parse_item_listing(str(own_ctx.payload["data"]["message"]))
    _assert_items_match(own_items, fixture_items)

    await _close_container_and_verify(harness)
    await harness.assert_clean_input()


async def test_empty_container(harness: E2EHarness) -> None:
    """Spawn an empty chest, verify empty announcement, and close cleanly."""
    _, opened_msg = await _setup_and_open_spawned_chest(harness, [])
    if "It is empty." not in opened_msg:
        raise AssertionError(f"Expected 'It is empty.' in container open message, got: {opened_msg!r}")

    await _close_container_and_verify(harness)
    await harness.assert_clean_input()


async def test_loot_stacked_item_quantity_menu(harness: E2EHarness) -> None:
    """Spawn a large stack that triggers FNV's QuantityMenu and verify full stack transfer."""
    cfg = harness.config.looting
    count = max(6, cfg.stacked_count)
    fixture_items = [(cfg.primary_item, count)]
    _, opened_msg = await _setup_and_open_spawned_chest(harness, fixture_items)

    listed = parse_item_listing(opened_msg)
    _assert_items_match(listed, fixture_items)

    target_index = _find_item_index(listed, cfg.primary_item)
    before_loot = harness.neuro.cursor()
    loot_res = await harness.neuro.call_action("loot_item", {"index": target_index})
    if not loot_res.success:
        raise AssertionError(f"loot_item(index={target_index}) for stack x{count} failed: {loot_res.message}")

    transfer_ev = await harness.neuro.wait_for_context(
        contains="## Container transfer",
        silent=True,
        after_cursor=before_loot,
        timeout=25.0,
    )
    transfer_msg = str(transfer_ev.payload["data"]["message"])
    expected_transfer = f"Looted {cfg.primary_item.display_name} x{count}."
    if expected_transfer.lower() not in transfer_msg.lower():
        raise AssertionError(f"Expected {expected_transfer!r} in transfer context, got: {transfer_msg!r}")

    await _close_container_and_verify(harness)
    await harness.assert_clean_input()


async def test_loot_all(harness: E2EHarness) -> None:
    """Spawn chest with multiple distinct items, invoke loot_all, and confirm clean completion and exit."""
    cfg = harness.config.looting
    fixture_items = [(cfg.primary_item, 2), (cfg.secondary_item, 1)]
    _, opened_msg = await _setup_and_open_spawned_chest(harness, fixture_items)

    listed = parse_item_listing(opened_msg)
    _assert_items_match(listed, fixture_items)

    before_all = harness.neuro.cursor()
    all_res = await harness.neuro.call_action("loot_all")
    if not all_res.success:
        raise AssertionError(f"loot_all failed: {all_res.message}")

    all_ev = await harness.neuro.wait_for_context(
        any_of=(
            "Take All completed; the container is empty.",
            "Take All was activated and the container menu closed.",
        ),
        silent=True,
        after_cursor=before_all,
        timeout=15.0,
    )
    all_msg = str(all_ev.payload["data"]["message"])

    # Vanilla FNV may auto-close ContainerMenu on Take All or stay open; handle both cleanly.
    if "Take All was activated and the container menu closed." in all_msg:
        await harness.neuro.wait_for_actions_absent(CONTAINER_ACTIONS, timeout=10.0)
        await harness.neuro.wait_for_actions(GAMEPLAY_ACTIONS, timeout=10.0)
    else:
        await _close_container_and_verify(harness)

    await harness.assert_clean_input()


async def test_loot_half_stack(harness: E2EHarness) -> None:
    """Spawn a stack of 10+, loot half via optional quantity, and verify exact split between chest and player."""
    cfg = harness.config.looting
    total = max(10, cfg.stacked_count)
    take = total // 2
    remaining = total - take
    fixture_items = [(cfg.primary_item, total)]
    _, opened_msg = await _setup_and_open_spawned_chest(harness, fixture_items)

    listed = parse_item_listing(opened_msg)
    _assert_items_match(listed, fixture_items)

    target_index = _find_item_index(listed, cfg.primary_item)
    before_loot = harness.neuro.cursor()
    loot_res = await harness.neuro.call_action("loot_item", {"index": target_index, "quantity": take})
    if not loot_res.success:
        raise AssertionError(f"loot_item(index={target_index}, quantity={take}) failed: {loot_res.message}")

    transfer_ev = await harness.neuro.wait_for_context(
        contains="## Container transfer",
        silent=True,
        after_cursor=before_loot,
        timeout=25.0,
    )
    transfer_msg = str(transfer_ev.payload["data"]["message"])
    expected_transfer = f"Looted {cfg.primary_item.display_name} x{take}."
    if expected_transfer.lower() not in transfer_msg.lower():
        raise AssertionError(f"Expected {expected_transfer!r} in transfer context, got: {transfer_msg!r}")

    # Confirm the remaining half stayed in the chest and the looted half arrived in player inventory.
    before_query = harness.neuro.cursor()
    q_chest = await harness.neuro.call_action("query_items", {"index": 0})
    if not q_chest.success:
        raise AssertionError(f"query_items failed: {q_chest.message}")
    chest_ctx = await harness.neuro.wait_for_context(
        contains="## Container contents",
        silent=True,
        after_cursor=before_query,
        timeout=10.0,
    )
    chest_items = parse_item_listing(str(chest_ctx.payload["data"]["message"]))
    _assert_items_match(chest_items, [(cfg.primary_item, remaining)])

    before_own = harness.neuro.cursor()
    q_own = await harness.neuro.call_action("query_own_items", {"index": 0})
    if not q_own.success:
        raise AssertionError(f"query_own_items failed: {q_own.message}")
    own_ctx = await harness.neuro.wait_for_context(
        contains="## Your inventory",
        silent=True,
        after_cursor=before_own,
        timeout=10.0,
    )
    own_items = parse_item_listing(str(own_ctx.payload["data"]["message"]))
    _assert_items_match(own_items, [(cfg.primary_item, take)])

    await _close_container_and_verify(harness)
    await harness.assert_clean_input()


async def test_loot_quantity_exceeds_stack(harness: E2EHarness) -> None:
    """Requesting a quantity larger than the stack clamps to the whole stack without error."""
    cfg = harness.config.looting
    total = max(6, cfg.stacked_count)
    requested = total * 5
    fixture_items = [(cfg.primary_item, total)]
    _, opened_msg = await _setup_and_open_spawned_chest(harness, fixture_items)

    listed = parse_item_listing(opened_msg)
    _assert_items_match(listed, fixture_items)

    target_index = _find_item_index(listed, cfg.primary_item)
    before_loot = harness.neuro.cursor()
    loot_res = await harness.neuro.call_action("loot_item", {"index": target_index, "quantity": requested})
    if not loot_res.success:
        raise AssertionError(f"loot_item(index={target_index}, quantity={requested}) failed: {loot_res.message}")

    transfer_ev = await harness.neuro.wait_for_context(
        contains="## Container transfer",
        silent=True,
        after_cursor=before_loot,
        timeout=25.0,
    )
    transfer_msg = str(transfer_ev.payload["data"]["message"])
    expected_transfer = f"Looted {cfg.primary_item.display_name} x{total}."
    if expected_transfer.lower() not in transfer_msg.lower():
        raise AssertionError(f"Expected {expected_transfer!r} in transfer context, got: {transfer_msg!r}")

    before_query = harness.neuro.cursor()
    q_chest = await harness.neuro.call_action("query_items", {"index": 0})
    if not q_chest.success:
        raise AssertionError(f"query_items failed: {q_chest.message}")
    chest_ctx = await harness.neuro.wait_for_context(
        contains="## Container contents",
        silent=True,
        after_cursor=before_query,
        timeout=10.0,
    )
    if "Empty." not in str(chest_ctx.payload["data"]["message"]):
        raise AssertionError(f"Expected empty chest after clamped loot, got: {chest_ctx.payload['data']['message']!r}")

    await _close_container_and_verify(harness)
    await harness.assert_clean_input()


CASES: list[E2ECase] = [
    E2ECase("container_looting.basic_loot_single_item", test_basic_loot_single_item),
    E2ECase("container_looting.empty_container", test_empty_container),
    E2ECase("container_looting.stacked_item_quantity_menu", test_loot_stacked_item_quantity_menu),
    E2ECase("container_looting.loot_half_stack", test_loot_half_stack),
    E2ECase("container_looting.loot_quantity_exceeds_stack", test_loot_quantity_exceeds_stack),
    E2ECase("container_looting.loot_all", test_loot_all),
]
