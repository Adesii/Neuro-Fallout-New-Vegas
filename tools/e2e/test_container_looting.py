"""Tier 3 deterministic E2E tests for container looting (dynamically spawned in one empty box save)."""

from __future__ import annotations

from tools.e2e.bridge_client import SpawnResponse
from tools.e2e.config import FixtureItem
from tools.e2e.harness import E2ECase, E2EHarness
from tools.e2e.neuro_server import ListedItemEntry, NearbyEntry, parse_item_listing, parse_nearby_objects
from tools.e2e.scene import catalog_item


GAMEPLAY_ACTIONS = {"query_nearby", "interact_with_object"}
CONTAINER_ACTIONS = {
    "loot_item",
    "loot_all",
    "stow_away_item",
    "query_items",
    "query_own_items",
    "close_container",
}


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
    harness: E2EHarness,
    items: list[tuple[FixtureItem, int]],
    *,
    player_items: list[tuple[FixtureItem, int]] = (),
) -> tuple[SpawnResponse, str]:
    """Reset to the empty box save, populate optional player items, spawn a fresh container with `items`, and open it."""
    cfg = harness.config.looting
    await harness.reset_to_empty_box(
        clear_player_inventory=True,
        extra_commands=cfg.extra_setup_commands,
        expected_actions=GAMEPLAY_ACTIONS,
    )
    if player_items:
        cmds = [f"player.additem {item.form_id} {count}" for item, count in player_items if count > 0]
        if cmds:
            await harness.bridge.console(cmds)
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


async def test_stow_item_full_and_partial(harness: E2EHarness) -> None:
    """Give player a stack of 10+, stow part via QuantityMenu, then stow the rest into an empty chest."""
    cfg = harness.config.looting
    total = max(10, cfg.stacked_count)
    first_stow = 4
    remainder = total - first_stow

    # Populate player inventory BEFORE opening ContainerMenu (FNV snapshots leftItems on open).
    _, opened_msg = await _setup_and_open_spawned_chest(harness, [], player_items=[(cfg.primary_item, total)])
    if "It is empty." not in opened_msg:
        raise AssertionError(f"Expected empty chest on open, got: {opened_msg!r}")

    # Query player's own inventory before stowing.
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
    _assert_items_match(own_items, [(cfg.primary_item, total)])

    # Partial stow (triggers QuantityMenu since stack > 5).
    idx = _find_item_index(own_items, cfg.primary_item)
    before_stow = harness.neuro.cursor()
    stow_res = await harness.neuro.call_action("stow_away_item", {"index": idx, "quantity": first_stow})
    if not stow_res.success:
        raise AssertionError(f"stow_away_item(index={idx}, quantity={first_stow}) failed: {stow_res.message}")
    transfer_ev = await harness.neuro.wait_for_context(
        contains="## Container transfer",
        silent=True,
        after_cursor=before_stow,
        timeout=25.0,
    )
    expected_partial = f"Stowed {cfg.primary_item.display_name} x{first_stow}."
    transfer_msg = str(transfer_ev.payload["data"]["message"])
    if expected_partial.lower() not in transfer_msg.lower():
        raise AssertionError(f"Expected {expected_partial!r} in stow transfer context, got: {transfer_msg!r}")

    # Verify chest now holds first_stow and player holds remainder.
    before_q = harness.neuro.cursor()
    q_chest = await harness.neuro.call_action("query_items", {"index": 0})
    if not q_chest.success:
        raise AssertionError(f"query_items failed: {q_chest.message}")
    chest_ctx = await harness.neuro.wait_for_context(
        contains="## Container contents",
        silent=True,
        after_cursor=before_q,
        timeout=10.0,
    )
    _assert_items_match(parse_item_listing(str(chest_ctx.payload["data"]["message"])), [(cfg.primary_item, first_stow)])

    before_own2 = harness.neuro.cursor()
    q_own2 = await harness.neuro.call_action("query_own_items", {"index": 0})
    if not q_own2.success:
        raise AssertionError(f"query_own_items (2) failed: {q_own2.message}")
    own_ctx2 = await harness.neuro.wait_for_context(
        contains="## Your inventory",
        silent=True,
        after_cursor=before_own2,
        timeout=10.0,
    )
    own_items2 = parse_item_listing(str(own_ctx2.payload["data"]["message"]))
    _assert_items_match(own_items2, [(cfg.primary_item, remainder)])

    # Stow remaining stack without quantity (moves full remainder).
    idx2 = _find_item_index(own_items2, cfg.primary_item)
    before_stow2 = harness.neuro.cursor()
    stow_res2 = await harness.neuro.call_action("stow_away_item", {"index": idx2})
    if not stow_res2.success:
        raise AssertionError(f"stow_away_item(index={idx2}) for remainder failed: {stow_res2.message}")
    transfer_ev2 = await harness.neuro.wait_for_context(
        contains="## Container transfer",
        silent=True,
        after_cursor=before_stow2,
        timeout=25.0,
    )
    expected_full = f"Stowed {cfg.primary_item.display_name} x{remainder}."
    transfer_msg2 = str(transfer_ev2.payload["data"]["message"])
    if expected_full.lower() not in transfer_msg2.lower():
        raise AssertionError(f"Expected {expected_full!r} in second stow context, got: {transfer_msg2!r}")

    before_q2 = harness.neuro.cursor()
    q_chest2 = await harness.neuro.call_action("query_items", {"index": 0})
    if not q_chest2.success:
        raise AssertionError(f"query_items (2) failed: {q_chest2.message}")
    chest_ctx2 = await harness.neuro.wait_for_context(
        contains="## Container contents",
        silent=True,
        after_cursor=before_q2,
        timeout=10.0,
    )
    _assert_items_match(parse_item_listing(str(chest_ctx2.payload["data"]["message"])), [(cfg.primary_item, total)])

    await _close_container_and_verify(harness)
    await harness.assert_clean_input()


async def test_pagination_and_category_filter(harness: E2EHarness) -> None:
    """Spawn a chest with >15 distinct items across categories and verify pagination + category filters."""
    weapons = [catalog_item("varmint_rifle"), catalog_item("9mm_pistol"), catalog_item("10mm_pistol")]
    equipment = [catalog_item("leather_armor"), catalog_item("metal_armor")]
    aid = [
        catalog_item("stimpak"),
        catalog_item("nuka_cola"),
        catalog_item("sunset_sarsaparilla"),
        catalog_item("purified_water"),
        catalog_item("radaway"),
        catalog_item("rad_x"),
        catalog_item("jet"),
        catalog_item("buffout"),
    ]
    misc = [
        catalog_item("tin_can"),
        catalog_item("wonderglue"),
        catalog_item("duct_tape"),
        catalog_item("wrench"),
    ]
    all_items = [(item, 1) for item in (*weapons, *equipment, *aid, *misc)]
    assert len(all_items) == 17

    _, opened_msg = await _setup_and_open_spawned_chest(harness, all_items)
    if "page 0 shows 1-15" not in opened_msg:
        raise AssertionError(f"Expected 'page 0 shows 1-15' in opening listing, got: {opened_msg!r}")
    page0 = parse_item_listing(opened_msg)
    if len(page0) != 15 or page0[0].index != 1 or page0[-1].index != 15:
        raise AssertionError(f"Expected 15 items indexed 1..15 on page 0, got {len(page0)} rows: {page0}")

    # Page 1 should hold items 16..17.
    before_p1 = harness.neuro.cursor()
    res_p1 = await harness.neuro.call_action("query_items", {"index": 1})
    if not res_p1.success:
        raise AssertionError(f"query_items(index=1) failed: {res_p1.message}")
    p1_ctx = await harness.neuro.wait_for_context(
        contains="## Container contents",
        silent=True,
        after_cursor=before_p1,
        timeout=10.0,
    )
    p1_msg = str(p1_ctx.payload["data"]["message"])
    if "page 1 shows 16-17" not in p1_msg:
        raise AssertionError(f"Expected 'page 1 shows 16-17' in page 1 listing, got: {p1_msg!r}")
    page1 = parse_item_listing(p1_msg)
    if len(page1) != 2 or page1[0].index != 16 or page1[1].index != 17:
        raise AssertionError(f"Expected 2 items indexed 16..17 on page 1, got: {page1}")
    _assert_items_match([*page0, *page1], all_items)

    # Verify category filters.
    for filter_name, expected_group in (
        ("Weapons", weapons),
        ("Equipment", equipment),
        ("Consumerable", aid),
        ("Misc", misc),
    ):
        before_f = harness.neuro.cursor()
        res_f = await harness.neuro.call_action("query_items", {"index": 0, "type": filter_name})
        if not res_f.success:
            raise AssertionError(f"query_items(index=0, type={filter_name!r}) failed: {res_f.message}")
        f_ctx = await harness.neuro.wait_for_context(
            contains=f"Filter: {filter_name}.",
            silent=True,
            after_cursor=before_f,
            timeout=10.0,
        )
        listed = parse_item_listing(str(f_ctx.payload["data"]["message"]))
        _assert_items_match(listed, [(item, 1) for item in expected_group])

    await _close_container_and_verify(harness)
    await harness.assert_clean_input()


async def test_invalid_index_and_page_rejected(harness: E2EHarness) -> None:
    """Out-of-range item indexes and pages return success=False while keeping the container healthy."""
    cfg = harness.config.looting
    await _setup_and_open_spawned_chest(harness, [(cfg.primary_item, 1)])

    bad_loot = await harness.neuro.call_action("loot_item", {"index": 99})
    if bad_loot.success:
        raise AssertionError(f"Expected loot_item(index=99) to fail, but it succeeded: {bad_loot}")

    bad_page = await harness.neuro.call_action("query_items", {"index": 5})
    if bad_page.success:
        raise AssertionError(f"Expected query_items(index=5) to fail, but it succeeded: {bad_page}")

    bad_stow = await harness.neuro.call_action("stow_away_item", {"index": 1})
    if bad_stow.success:
        raise AssertionError(f"Expected stow_away_item before query_own_items to fail, got: {bad_stow}")

    # Container should still be open and close cleanly.
    await _close_container_and_verify(harness)
    await harness.assert_clean_input()


CASES: list[E2ECase] = [
    E2ECase("container_looting.basic_loot_single_item", test_basic_loot_single_item),
    E2ECase("container_looting.empty_container", test_empty_container),
    E2ECase("container_looting.stacked_item_quantity_menu", test_loot_stacked_item_quantity_menu),
    E2ECase("container_looting.loot_half_stack", test_loot_half_stack),
    E2ECase("container_looting.loot_quantity_exceeds_stack", test_loot_quantity_exceeds_stack),
    E2ECase("container_looting.loot_all", test_loot_all),
    E2ECase("container_looting.stow_item_full_and_partial", test_stow_item_full_and_partial),
    E2ECase("container_looting.pagination_and_category_filter", test_pagination_and_category_filter),
    E2ECase("container_looting.invalid_index_and_page_rejected", test_invalid_index_and_page_rejected),
]
