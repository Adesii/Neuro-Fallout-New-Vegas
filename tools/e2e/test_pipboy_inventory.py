"""Tier 3 deterministic E2E tests for Pip-Boy inventory management (PipBoyHandler + InventoryHandler)."""

from __future__ import annotations

from tools.e2e.config import FixtureItem
from tools.e2e.harness import E2ECase, E2EHarness
from tools.e2e.neuro_server import ListedItemEntry, parse_item_listing
from tools.e2e.scene import catalog_item


GAMEPLAY_ACTIONS = {"open_inventory", "query_nearby"}
PIPBOY_INVENTORY_ACTIONS = {
    "query_own_items",
    "equip_item",
    "unequip_item",
    "use_item",
    "drop_item",
    "close_pipboy",
}


# Built-in Pip-Boy items retained by FNV even after player.removeallitems.
BUILTIN_PIPBOY_ITEMS = {"pip-boy 3000", "pip-boy glove"}


def _strip_builtin(items: list[ListedItemEntry]) -> list[ListedItemEntry]:
    return [entry for entry in items if entry.name.lower() not in BUILTIN_PIPBOY_ITEMS]


def _find_entry(items: list[ListedItemEntry], target: FixtureItem) -> ListedItemEntry:
    for entry in items:
        if entry.name.lower() == target.display_name.lower():
            return entry
    raise AssertionError(f"Item {target.display_name!r} not found in Pip-Boy listing: {items}")


def _assert_items_match(actual: list[ListedItemEntry], expected: list[tuple[FixtureItem, int]]) -> None:
    expected_map = {item.display_name.lower(): count for item, count in expected}
    actual_map = {entry.name.lower(): entry.count for entry in _strip_builtin(actual)}
    if actual_map != expected_map:
        raise AssertionError(
            f"Pip-Boy inventory mismatch (excluding built-in Pip-Boy items).\n"
            f"  expected: {expected_map}\n  actual:   {actual_map}\n  rows:     {actual}"
        )


async def _setup_and_open_pipboy(
    harness: E2EHarness,
    player_items: list[tuple[FixtureItem, int]],
    *,
    extra_commands: tuple[str, ...] = (),
) -> str:
    """Reset empty box, populate player inventory, open Pip-Boy Items tab, and return the opening context."""
    await harness.reset_to_empty_box(
        clear_player_inventory=True,
        extra_commands=extra_commands,
        expected_actions=GAMEPLAY_ACTIONS,
    )
    if player_items:
        cmds = [f"player.additem {item.form_id} {count}" for item, count in player_items if count > 0]
        if cmds:
            await harness.bridge.console(cmds)

    before_open = harness.neuro.cursor()
    open_res = await harness.neuro.call_action("open_inventory")
    if not open_res.success:
        raise AssertionError(f"open_inventory failed: {open_res.message}")

    opened_ev = await harness.wait_for_context_handling_tutorials(
        contains="## Pip-Boy inventory opened",
        silent=False,
        after_cursor=before_open,
        timeout=15.0,
    )
    await harness.neuro.wait_for_actions(PIPBOY_INVENTORY_ACTIONS, timeout=10.0)
    await harness.neuro.wait_for_actions_absent(GAMEPLAY_ACTIONS, timeout=10.0)
    return str(opened_ev.payload["data"]["message"])


async def _query_own_items(
    harness: E2EHarness,
    *,
    page: int = 0,
    item_type: str | None = None,
) -> tuple[str, list[ListedItemEntry]]:
    params: dict[str, object] = {"index": page}
    if item_type is not None:
        params["type"] = item_type

    before_q = harness.neuro.cursor()
    res = await harness.neuro.call_action("query_own_items", params)
    if not res.success:
        raise AssertionError(f"query_own_items({params}) failed: {res.message}")

    ctx = await harness.wait_for_context_handling_tutorials(
        contains="## Your inventory: Pip-Boy",
        silent=True,
        after_cursor=before_q,
        timeout=20.0,
    )
    await harness.neuro.wait_for_actions(PIPBOY_INVENTORY_ACTIONS, timeout=10.0)
    msg = str(ctx.payload["data"]["message"])
    return msg, parse_item_listing(msg)


async def _close_pipboy_and_verify(harness: E2EHarness) -> None:
    await harness.neuro.wait_for_actions({"close_pipboy"}, timeout=10.0)
    before_close = harness.neuro.cursor()
    close_res = await harness.neuro.call_action("close_pipboy")
    if not close_res.success:
        raise AssertionError(f"close_pipboy failed: {close_res.message}")

    await harness.wait_for_context_handling_tutorials(
        contains="## Pip-Boy\nClosed.",
        silent=True,
        after_cursor=before_close,
        timeout=15.0,
    )
    await harness.neuro.wait_for_actions_absent(PIPBOY_INVENTORY_ACTIONS, timeout=10.0)
    await harness.neuro.wait_for_actions(GAMEPLAY_ACTIONS, timeout=10.0)


async def test_open_query_and_close(harness: E2EHarness) -> None:
    """Open Pip-Boy inventory, verify category filtering across tabs, and close cleanly."""
    pistol = catalog_item("9mm_pistol")
    armor = catalog_item("leather_armor")
    stimpak = catalog_item("stimpak")
    tin_can = catalog_item("tin_can")

    opened_msg = await _setup_and_open_pipboy(
        harness,
        [(pistol, 1), (armor, 1), (stimpak, 2), (tin_can, 1)],
    )
    _assert_items_match(
        parse_item_listing(opened_msg),
        [(pistol, 1), (armor, 1), (stimpak, 2), (tin_can, 1)],
    )

    for filter_name, expected in (
        ("Weapons", [(pistol, 1)]),
        ("Equipment", [(armor, 1)]),
        ("Consumerable", [(stimpak, 2)]),
        ("Misc", [(tin_can, 1)]),
    ):
        msg, items = await _query_own_items(harness, page=0, item_type=filter_name)
        if f"Filter: {filter_name}." not in msg:
            raise AssertionError(f"Expected 'Filter: {filter_name}.' in Pip-Boy listing, got: {msg!r}")
        _assert_items_match(items, expected)

    # Attempting use_item on a Misc item (Tin Can from the last Misc listing) must be rejected cleanly.
    bad_use = await harness.neuro.call_action("use_item", {"index": _find_entry(items, tin_can).index})
    if bad_use.success:
        raise AssertionError(f"Expected use_item on non-aid Misc item to fail, got: {bad_use}")

    await _close_pipboy_and_verify(harness)
    await harness.assert_clean_input()


async def test_equip_and_unequip_weapon_and_armor(harness: E2EHarness) -> None:
    """Equip weapon + armor through Pip-Boy, confirm (equipped) state, then unequip weapon."""
    pistol = catalog_item("9mm_pistol")
    armor = catalog_item("leather_armor")
    opened_msg = await _setup_and_open_pipboy(harness, [(pistol, 1), (armor, 1)])
    listed = parse_item_listing(opened_msg)

    # Equip 9mm Pistol.
    pistol_entry = _find_entry(listed, pistol)
    before_eq = harness.neuro.cursor()
    res_eq = await harness.neuro.call_action("equip_item", {"index": pistol_entry.index})
    if not res_eq.success:
        raise AssertionError(f"equip_item(9mm Pistol) failed: {res_eq.message}")
    await harness.wait_for_context_handling_tutorials(
        contains=f"Equipped {pistol.display_name}.",
        silent=True,
        after_cursor=before_eq,
        timeout=20.0,
    )

    # Refresh listing and confirm pistol is marked (equipped), then equip Leather Armor.
    _, refreshed = await _query_own_items(harness, page=0)
    if not _find_entry(refreshed, pistol).equipped:
        raise AssertionError(f"Expected {pistol.display_name} to be marked (equipped), got: {refreshed}")

    armor_entry = _find_entry(refreshed, armor)
    before_eq2 = harness.neuro.cursor()
    res_eq2 = await harness.neuro.call_action("equip_item", {"index": armor_entry.index})
    if not res_eq2.success:
        raise AssertionError(f"equip_item(Leather Armor) failed: {res_eq2.message}")
    await harness.wait_for_context_handling_tutorials(
        contains=f"Equipped {armor.display_name}.",
        silent=True,
        after_cursor=before_eq2,
        timeout=20.0,
    )

    # Refresh listing, confirm both equipped, then unequip 9mm Pistol.
    _, refreshed2 = await _query_own_items(harness, page=0)
    if not _find_entry(refreshed2, armor).equipped:
        raise AssertionError(f"Expected {armor.display_name} to be marked (equipped), got: {refreshed2}")
    pistol_entry2 = _find_entry(refreshed2, pistol)
    if not pistol_entry2.equipped:
        raise AssertionError(f"Expected {pistol.display_name} to remain (equipped), got: {refreshed2}")

    before_uneq = harness.neuro.cursor()
    res_uneq = await harness.neuro.call_action("unequip_item", {"index": pistol_entry2.index})
    if not res_uneq.success:
        raise AssertionError(f"unequip_item(9mm Pistol) failed: {res_uneq.message}")
    await harness.wait_for_context_handling_tutorials(
        contains=f"Unequipped {pistol.display_name}.",
        silent=True,
        after_cursor=before_uneq,
        timeout=20.0,
    )

    _, refreshed3 = await _query_own_items(harness, page=0)
    if _find_entry(refreshed3, pistol).equipped:
        raise AssertionError(f"Expected {pistol.display_name} to be unequipped, got: {refreshed3}")

    await _close_pipboy_and_verify(harness)
    await harness.assert_clean_input()


async def test_use_consumable_item(harness: E2EHarness) -> None:
    """Use a consumable aid item from Pip-Boy and verify stack count decrements by 1."""
    stimpak = catalog_item("stimpak")
    opened_msg = await _setup_and_open_pipboy(
        harness,
        [(stimpak, 2)],
        extra_commands=("player.damageav health 15",),
    )
    listed = parse_item_listing(opened_msg)
    entry = _find_entry(listed, stimpak)

    before_use = harness.neuro.cursor()
    res_use = await harness.neuro.call_action("use_item", {"index": entry.index})
    if not res_use.success:
        raise AssertionError(f"use_item(Stimpak) failed: {res_use.message}")
    await harness.wait_for_context_handling_tutorials(
        contains=f"Used {stimpak.display_name} x1.",
        silent=True,
        after_cursor=before_use,
        timeout=20.0,
    )

    _, after = await _query_own_items(harness, page=0)
    _assert_items_match(after, [(stimpak, 1)])

    await _close_pipboy_and_verify(harness)
    await harness.assert_clean_input()


async def test_drop_single_and_stacked_item(harness: E2EHarness) -> None:
    """Drop a single item and a stacked (>5) item via QuantityMenu from Pip-Boy."""
    tin_can = catalog_item("tin_can")
    stimpak = catalog_item("stimpak")
    stack_count = max(8, harness.config.looting.stacked_count)

    opened_msg = await _setup_and_open_pipboy(harness, [(tin_can, 1), (stimpak, stack_count)])
    listed = parse_item_listing(opened_msg)

    # Drop single item (no QuantityMenu).
    can_entry = _find_entry(listed, tin_can)
    before_drop1 = harness.neuro.cursor()
    res_drop1 = await harness.neuro.call_action("drop_item", {"index": can_entry.index})
    if not res_drop1.success:
        raise AssertionError(f"drop_item(Tin Can) failed: {res_drop1.message}")
    await harness.wait_for_context_handling_tutorials(
        contains=f"Dropped {tin_can.display_name} x1.",
        silent=True,
        after_cursor=before_drop1,
        timeout=20.0,
    )

    # Query again and drop stacked Stimpaks (triggers QuantityMenu).
    _, after_first = await _query_own_items(harness, page=0)
    _assert_items_match(after_first, [(stimpak, stack_count)])

    stim_entry = _find_entry(after_first, stimpak)
    before_drop2 = harness.neuro.cursor()
    res_drop2 = await harness.neuro.call_action("drop_item", {"index": stim_entry.index})
    if not res_drop2.success:
        raise AssertionError(f"drop_item(Stimpak x{stack_count}) failed: {res_drop2.message}")
    await harness.wait_for_context_handling_tutorials(
        contains=f"Dropped {stimpak.display_name} x{stack_count}.",
        silent=True,
        after_cursor=before_drop2,
        timeout=25.0,
    )

    _, after_second = await _query_own_items(harness, page=0)
    _assert_items_match(after_second, [])

    await _close_pipboy_and_verify(harness)
    await harness.assert_clean_input()


async def test_pagination_over_15_items(harness: E2EHarness) -> None:
    """Populate >15 distinct items in player inventory and verify page 0/1 listing in Pip-Boy."""
    aliases = (
        "varmint_rifle",
        "9mm_pistol",
        "10mm_pistol",
        "leather_armor",
        "metal_armor",
        "stimpak",
        "nuka_cola",
        "sunset_sarsaparilla",
        "purified_water",
        "radaway",
        "rad_x",
        "jet",
        "buffout",
        "tin_can",
        "wonderglue",
        "duct_tape",
        "wrench",
    )
    items = [(catalog_item(alias), 1) for alias in aliases]
    opened_msg = await _setup_and_open_pipboy(harness, items)

    if "page 0 shows 1-15" not in opened_msg:
        raise AssertionError(f"Expected 'page 0 shows 1-15' on Pip-Boy open, got: {opened_msg!r}")
    page0 = parse_item_listing(opened_msg)
    if len(page0) != 15 or page0[0].index != 1 or page0[-1].index != 15:
        raise AssertionError(f"Expected 15 items indexed 1..15 on page 0, got: {page0}")

    p1_msg, page1 = await _query_own_items(harness, page=1)
    # Player may retain built-in Pip-Boy 3000 / Pip-Boy Glove (2 items -> 19 total, page 1 shows 16-19).
    if "page 1 shows 16-" not in p1_msg:
        raise AssertionError(f"Expected 'page 1 shows 16-...' on page 1, got: {p1_msg!r}")
    if not page1 or page1[0].index != 16:
        raise AssertionError(f"Expected page 1 items starting at index 16, got: {page1}")

    _assert_items_match([*page0, *page1], items)

    await _close_pipboy_and_verify(harness)
    await harness.assert_clean_input()


CASES: list[E2ECase] = [
    E2ECase("pipboy_inventory.open_query_and_close", test_open_query_and_close),
    E2ECase("pipboy_inventory.equip_and_unequip_weapon_and_armor", test_equip_and_unequip_weapon_and_armor),
    E2ECase("pipboy_inventory.use_consumable_item", test_use_consumable_item),
    E2ECase("pipboy_inventory.drop_single_and_stacked_item", test_drop_single_and_stacked_item),
    E2ECase("pipboy_inventory.pagination_over_15_items", test_pagination_over_15_items),
]
