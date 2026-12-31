"""Offline unit tests for the Python E2E harness (no FNV required)."""

from __future__ import annotations

import asyncio
import json
from pathlib import Path
import tempfile
import unittest

import websockets

from tools.e2e.config import (
    DEFAULT_CONTAINER_FORM,
    DEFAULT_PRIMARY_ITEM,
    DEFAULT_SECONDARY_ITEM,
    E2EConfig,
    FixtureItem,
    LootingFixtureConfig,
    load_config,
)
from tools.e2e.harness import E2EHarness
from tools.e2e.neuro_server import (
    parse_enemies,
    parse_item_listing,
    parse_nearby_objects,
)
from tools.e2e.run import CASES as ALL_CASES, main as run_main
from tools.e2e.scene import CATALOG, CATALOG_DISPLAY_NAMES, SceneObject, UNITS_PER_METER, catalog_item, resolve_form
from tools.e2e.test_combat_and_vats import (
    test_cover_refuses_without_approach_and_walks_around,
    test_open_vats_queue_and_cancel,
    test_open_vats_queue_and_execute,
    test_query_enemies_and_ranged_kill,
    test_stop_attack_mid_engagement,
)
from tools.e2e.test_container_looting import (
    test_basic_loot_single_item,
    test_empty_container,
    test_invalid_index_and_page_rejected,
    test_loot_all,
    test_loot_half_stack,
    test_loot_quantity_exceeds_stack,
    test_loot_stacked_item_quantity_menu,
    test_pagination_and_category_filter,
    test_stow_item_full_and_partial,
)
from tools.e2e.test_navigation_and_stance import (
    test_crouch_toggle_round_trip,
    test_move_to_object_and_stop_move,
    test_move_to_object_reaches_target,
    test_query_and_search_nearby_objects,
)
from tools.e2e.test_pipboy_inventory import (
    test_drop_single_and_stacked_item,
    test_equip_and_unequip_weapon_and_armor,
    test_open_query_and_close,
    test_pagination_over_15_items,
    test_use_consumable_item,
)
from tools.e2e.test_protocol_resilience import (
    test_disconnect_mid_walk_reconnects_cleanly,
    test_utf8_payload_speech_finished_and_unknown_command,
)
from tools.e2e.test_stub_menus import (
    test_lockpick_open_and_close,
    test_sleep_wait_open_and_close,
    test_tutorial_open_and_close,
)


class ParserTests(unittest.TestCase):
    def test_parse_nearby_objects(self) -> None:
        text = (
            "## Nearby objects\n"
            "- `1` - **Container** - Metal Box - 2 m\n"
            "- `2` - **Door** - Wooden Door - 5 m - quest target\n"
        )
        entries = parse_nearby_objects(text)
        self.assertEqual(len(entries), 2)
        self.assertEqual(entries[0].id, 1)
        self.assertEqual(entries[0].category, "Container")
        self.assertEqual(entries[0].name, "Metal Box")
        self.assertEqual(entries[0].distance, "2 m")
        self.assertEqual(entries[1].id, 2)
        self.assertEqual(entries[1].name, "Wooden Door")

    def test_parse_item_listing(self) -> None:
        text = (
            "## Container opened\n"
            "You opened Metal Box and are now inside its menu, not in gameplay.\n\n"
            "## Container contents: Metal Box\n"
            "2 item stacks.\n\n"
            "- `1` - Stimpak x10\n"
            "- `2` - 9mm Pistol x1 (equipped)\n"
        )
        items = parse_item_listing(text)
        self.assertEqual(len(items), 2)
        self.assertEqual((items[0].index, items[0].name, items[0].count, items[0].equipped), (1, "Stimpak", 10, False))
        self.assertEqual((items[1].index, items[1].name, items[1].count, items[1].equipped), (2, "9mm Pistol", 1, True))

    def test_parse_enemies(self) -> None:
        text = (
            "## Nearby enemies\n"
            "Hostile actors are listed first.\n"
            "- `1` - **hostile** - Gecko - health 45/45 (100%) - 6 m away - clear line of sight - targeting you\n"
            "- `2` - **neutral** - Powder Ganger - health 80/80 (100%) - 12 m away - "
            "no line of sight (behind cover or a wall) - wielding 9mm Pistol\n"
        )
        enemies = parse_enemies(text)
        self.assertEqual(len(enemies), 2)
        self.assertEqual(enemies[0].id, 1)
        self.assertEqual(enemies[0].disposition, "hostile")
        self.assertEqual(enemies[0].name, "Gecko")
        self.assertTrue(enemies[0].line_of_sight)
        self.assertTrue(enemies[0].targeting_player)
        self.assertEqual(enemies[1].id, 2)
        self.assertEqual(enemies[1].disposition, "neutral")
        self.assertFalse(enemies[1].line_of_sight)
        self.assertEqual(enemies[1].weapon, "9mm Pistol")
        self.assertFalse(enemies[1].targeting_player)

    def test_catalog_and_suite_registry(self) -> None:
        for alias, fid in CATALOG.items():
            self.assertEqual(len(fid), 8, f"Expected 8-char hex FormID for {alias}: {fid}")
            int(fid, 16)
        for alias in CATALOG_DISPLAY_NAMES:
            item = catalog_item(alias)
            self.assertEqual(item.form_id, CATALOG[alias])
            self.assertEqual(item.display_name, CATALOG_DISPLAY_NAMES[alias])

        names = [c.name for c in ALL_CASES]
        self.assertEqual(len(names), len(set(names)), "Duplicate E2E test case names found")
        self.assertGreaterEqual(len(names), 32)
        self.assertEqual(run_main(["--list", "--filter", "combat"]), 0)

    def test_load_config_minimal_defaults(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            cfg_path = Path(tmp) / "minimal.json"
            cfg_path.write_text(json.dumps({"base_save": "e2e_empty_box"}), encoding="utf-8")
            loaded = load_config(cfg_path)
            self.assertEqual(loaded.base_save, "e2e_empty_box")
            self.assertEqual(loaded.looting.container_form, DEFAULT_CONTAINER_FORM)
            self.assertEqual(loaded.looting.primary_item, DEFAULT_PRIMARY_ITEM)
            self.assertEqual(loaded.looting.secondary_item, DEFAULT_SECONDARY_ITEM)

    def test_load_config_overrides(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            cfg_path = Path(tmp) / "cfg.json"
            cfg_path.write_text(
                json.dumps(
                    {
                        "base_save": "box_save",
                        "bridge_port": 9101,
                        "neuro_port": 9102,
                        "looting": {
                            "container_form": "Footlocker01Empty",
                            "spawn_distance": 180,
                            "primary_item": {"form_id": "00001111", "display_name": "Item A"},
                            "secondary_item": {"form_id": "00002222", "display_name": "Item B"},
                            "stacked_count": 8,
                        },
                    }
                ),
                encoding="utf-8",
            )
            loaded = load_config(cfg_path)
            self.assertEqual(loaded.base_save, "box_save")
            self.assertEqual(loaded.bridge_port, 9101)
            self.assertEqual(loaded.neuro_port, 9102)
            self.assertEqual(loaded.looting.container_form, "Footlocker01Empty")
            self.assertEqual(loaded.looting.spawn_distance, 180)
            self.assertEqual(loaded.looting.stacked_count, 8)


class _SimulatedGame:
    """Tiny fake of both TestBridge TCP (with spawn) and NeuroSDK WebSocket to verify the Python harness offline."""

    GAMEPLAY_ACTIONS = [
        "query_nearby",
        "search_nearby",
        "move_to_object",
        "interact_with_object",
        "stop_move",
        "crouch_toggle",
        "open_inventory",
        "query_enemies",
        "attack",
        "stop_attack",
        "open_vats",
    ]
    CONTAINER_ACTIONS = [
        "loot_item",
        "loot_all",
        "stow_away_item",
        "query_items",
        "query_own_items",
        "close_container",
    ]
    PIPBOY_ACTIONS = [
        "query_own_items",
        "equip_item",
        "unequip_item",
        "use_item",
        "drop_item",
        "close_pipboy",
    ]

    ITEM_CATEGORIES = {
        "Varmint Rifle": "Weapons",
        "9mm Pistol": "Weapons",
        "10mm Pistol": "Weapons",
        "Caravan Shotgun": "Weapons",
        ".357 Magnum Revolver": "Weapons",
        "5.56mm Round": "Weapons",
        "9mm Round": "Weapons",
        "10mm Round": "Weapons",
        "Leather Armor": "Equipment",
        "Metal Armor": "Equipment",
        "Combat Armor": "Equipment",
        "Stimpak": "Consumerable",
        "Nuka-Cola": "Consumerable",
        "Sunset Sarsaparilla": "Consumerable",
        "Purified Water": "Consumerable",
        "RadAway": "Consumerable",
        "Rad-X": "Consumerable",
        "Jet": "Consumerable",
        "Buffout": "Consumerable",
        "Mentats": "Consumerable",
        "Beer": "Consumerable",
        "Whiskey": "Consumerable",
        "Gecko Steak": "Consumerable",
        "Cram": "Consumerable",
        "Pork N' Beans": "Consumerable",
        "Fancy Lads Snacks": "Consumerable",
        "Bobby Pin": "Misc",
        "Bottle Cap": "Misc",
        "Tin Can": "Misc",
        "Wonderglue": "Misc",
        "Duct Tape": "Misc",
        "Wrench": "Misc",
        "Pencil": "Misc",
        "Coffee Mug": "Misc",
        "Pre-war Money": "Misc",
    }

    def __init__(self) -> None:
        self.spawned_containers: dict[str, tuple[str, list[tuple[str, int]]]] = {}
        self.spawned_objects: dict[str, dict[str, object]] = {}
        self.next_ref_id = 0xFF000100
        self.active_container_ref: str | None = None
        self.pipboy_open = False
        self.stub_menu: tuple[str, str, str] | None = None  # (close_action, title_lower, opened_heading)
        self.stacked_tutorial_under_lockpick = False
        self.vats_open = False
        self.vats_shots = 0
        self.vats_target_name = ""
        self.player_items: list[list[object]] = []  # [name, count, equipped]
        self.player_pos = [0.0, 0.0, 0.0]
        self.crouching = False
        self.walking_target: str | None = None
        self.attacking_target: str | None = None
        self.last_container_listing: list[tuple[int, str, int]] = []
        self.last_own_listing: list[tuple[int, str, int]] = []
        self.has_connected_once = False
        self.pop_tutorial_on_next_pipboy_equip = False
        self.pop_tutorial_on_next_vats_shot = False
        self.resume_after_tutorial: tuple[str, str] | None = None
        self.pending_stub_events: asyncio.Queue[tuple[str, str, str]] = asyncio.Queue()

        self.form_names = {CATALOG[k]: CATALOG_DISPLAY_NAMES[k] for k in CATALOG_DISPLAY_NAMES}
        self.start_menu_auto = False
        self.tcp_server: asyncio.Server | None = None
        self.tcp_port = 0
        self._ws_task: asyncio.Task[None] | None = None
        self._ws_url: str = ""
        self._stop_ws = False

    async def start_bridge(self) -> None:
        self.tcp_server = await asyncio.start_server(self._handle_bridge, "127.0.0.1", 0)
        assert self.tcp_server.sockets
        self.tcp_port = self.tcp_server.sockets[0].getsockname()[1]

    async def start_neuro_client(self, ws_url: str) -> None:
        self._ws_url = ws_url
        self._stop_ws = False
        self._ws_task = asyncio.create_task(self._run_ws_loop(ws_url))

    async def stop(self) -> None:
        self._stop_ws = True
        if self._ws_task:
            self._ws_task.cancel()
            try:
                await self._ws_task
            except asyncio.CancelledError:
                pass
        if self.tcp_server:
            self.tcp_server.close()
            await self.tcp_server.wait_closed()

    def _add_player_item(self, name: str, count: int) -> None:
        for row in self.player_items:
            if row[0] == name:
                row[1] = int(row[1]) + count
                return
        self.player_items.append([name, count, False])

    async def _handle_bridge(self, reader: asyncio.StreamReader, writer: asyncio.StreamWriter) -> None:
        try:
            while True:
                line = await reader.readline()
                if not line:
                    return
                req = json.loads(line.decode("utf-8"))
                op = req.get("op")
                if op == "ping":
                    resp = {
                        "ok": True,
                        "ready": True,
                        "neuro_connected": True,
                        "start_menu_auto": self.start_menu_auto,
                        "top_menu": 1004,
                        "cell": "TestEmptyBox",
                        "held_keys": 0,
                        "player_pos": list(self.player_pos),
                    }
                elif op == "set_start_menu_auto":
                    self.start_menu_auto = bool(req["enabled"])
                    resp = {"ok": True}
                elif op == "load_save":
                    self.spawned_containers.clear()
                    self.spawned_objects.clear()
                    self.active_container_ref = None
                    self.pipboy_open = False
                    self.stub_menu = None
                    self.vats_open = False
                    self.vats_shots = 0
                    self.walking_target = None
                    self.attacking_target = None
                    self.player_pos = [0.0, 0.0, 0.0]
                    self.crouching = False
                    resp = {"ok": True, "loaded": True}
                elif op == "spawn":
                    form = str(req["form"])
                    ref_hex = f"{self.next_ref_id:08X}"
                    self.next_ref_id += 1
                    name = self.form_names.get(form, form)
                    pos = [
                        float(req.get("right", 0.0)),
                        float(req.get("forward", req.get("distance", 140))),
                        float(req.get("up", 0.0)),
                    ]
                    is_creature = form in {CATALOG["gecko"], CATALOG["mole_rat"], CATALOG["radroach"]}
                    is_static = form in {
                        CATALOG["sandbag_wall"],
                        CATALOG["sandbag_corner"],
                        CATALOG["static_crate"],
                        CATALOG["pillar"],
                        CATALOG["hall_pillar"],
                        CATALOG["cover_wall"],
                    }
                    self.spawned_objects[ref_hex] = {
                        "form": form,
                        "name": name,
                        "pos": pos,
                        "is_creature": is_creature,
                        "is_static": is_static,
                        "locked": False,
                        "alive": True,
                    }
                    if not is_creature and not is_static:
                        self.spawned_containers[ref_hex] = (name, [])
                    self.last_spawn_req = req
                    resp = {"ok": True, "ref": ref_hex, "name": name, "pos": pos}
                elif op == "console":
                    results = []
                    for entry in req["commands"]:
                        if isinstance(entry, dict):
                            cmd = entry["cmd"]
                            ref = entry.get("ref")
                        else:
                            cmd = entry
                            ref = None
                        lower = cmd.lower()
                        if lower == "player.removeallitems":
                            self.player_items.clear()
                        elif lower.startswith("player.additem "):
                            _, form_id, count_str = cmd.split()
                            self._add_player_item(self.form_names[form_id.upper()], int(count_str))
                        elif lower == "removeallitems" and ref in self.spawned_containers:
                            self.spawned_containers[ref][1].clear()
                        elif lower.startswith("additem ") and ref in self.spawned_containers:
                            _, form_id, count_str = cmd.split()
                            self.spawned_containers[ref][1].append((self.form_names[form_id.upper()], int(count_str)))
                        elif lower.startswith("lock ") and ref in self.spawned_objects:
                            self.spawned_objects[ref]["locked"] = True
                        elif lower.startswith("showsleepwaitmenu"):
                            await self.pending_stub_events.put(
                                ("close_sleep_wait", "sleep and wait", "## Sleep and wait menu opened")
                            )
                        elif lower.startswith("showtutorialmenu"):
                            await self.pending_stub_events.put(
                                ("close_tutorial", "tutorial", "## Tutorial menu opened")
                            )
                        results.append({"ok": True})
                    resp = {"ok": True, "results": results}
                else:
                    resp = {"ok": False, "error": f"unknown {op}"}
                writer.write((json.dumps(resp) + "\n").encode("utf-8"))
                await writer.drain()
        finally:
            writer.close()

    def _format_page(
        self,
        raw_items: list[tuple[str, int, bool]],
        *,
        page: int = 0,
        item_type: str = "All",
    ) -> tuple[str, list[tuple[int, str, int]]]:
        filtered = [
            it for it in raw_items if item_type == "All" or self.ITEM_CATEGORIES.get(it[0], "Misc") == item_type
        ]
        prefix = f"Filter: {item_type}. " if item_type != "All" else ""
        total = len(filtered)
        if total == 0:
            return prefix + ("Empty." if item_type == "All" else "No items match this filter."), []
        first = page * 15
        page_slice = filtered[first : first + 15]
        header = f"{prefix}{total} {'item stack' if total == 1 else 'item stacks'}"
        if page > 0 or total > 15:
            header += f"; page {page} shows {first + 1}-{first + len(page_slice)}"
        lines = [header + ".\n"]
        index_map: list[tuple[int, str, int]] = []
        for offset, (name, count, equipped) in enumerate(page_slice):
            idx = first + offset + 1
            eq = " (equipped)" if equipped else ""
            lines.append(f"- `{idx}` - {name} x{count}{eq}")
            index_map.append((idx, name, count))
        return "\n".join(lines), index_map

    def _has_cover_between_player_and(self, target_pos: list[float]) -> bool:
        for obj in self.spawned_objects.values():
            if not obj["is_static"]:
                continue
            pos = obj["pos"]
            if 0.0 < pos[1] < target_pos[1] and abs(pos[0] - target_pos[0]) < 150.0:
                return True
        return False

    async def _run_ws_loop(self, ws_url: str) -> None:
        while not self._stop_ws:
            try:
                await self._run_ws(ws_url)
            except websockets.ConnectionClosed:
                self.walking_target = None
                self.attacking_target = None
            except asyncio.CancelledError:
                raise
            except Exception:
                pass
            if self._stop_ws:
                return
            await asyncio.sleep(0.2)

    async def _run_ws(self, ws_url: str) -> None:
        async with websockets.connect(ws_url) as ws:
            async def send(msg: dict) -> None:
                await ws.send(json.dumps(msg))

            async def reg(names: list[str]) -> None:
                await send(
                    {
                        "command": "actions/register",
                        "game": "Fallout: New Vegas",
                        "data": {"actions": [{"name": n, "description": ""} for n in names]},
                    }
                )

            async def unreg(names: list[str]) -> None:
                await send(
                    {
                        "command": "actions/unregister",
                        "game": "Fallout: New Vegas",
                        "data": {"action_names": names},
                    }
                )

            async def ctx(message: str, silent: bool = True) -> None:
                await send(
                    {"command": "context", "game": "Fallout: New Vegas", "data": {"message": message, "silent": silent}}
                )

            async def res(aid: str, ok: bool = True, message: str = "") -> None:
                await send(
                    {
                        "command": "action/result",
                        "game": "Fallout: New Vegas",
                        "data": {"id": aid, "success": ok, "message": message},
                    }
                )

            await send({"command": "startup", "game": "Fallout: New Vegas"})
            await reg(self.GAMEPLAY_ACTIONS)
            if self.has_connected_once:
                await ctx("## Status after reconnecting\nYour connection to the game was restored.", silent=False)
            self.has_connected_once = True

            async def stub_watcher() -> None:
                while True:
                    close_act, title_lower, heading = await self.pending_stub_events.get()
                    self.stub_menu = (close_act, title_lower, heading)
                    await unreg(self.GAMEPLAY_ACTIONS)
                    await ctx(f"{heading}\nYou are now inside the {title_lower} menu, not in gameplay.", silent=False)
                    await reg([close_act])

            watcher_task = asyncio.create_task(stub_watcher())
            last_nearby_refs: list[str] = []
            last_enemy_refs: list[str] = []
            try:
                async for raw in ws:
                    msg = json.loads(raw)
                    if msg.get("command") != "action":
                        continue
                    data = msg["data"]
                    aid = data["id"]
                    name = data["name"]
                    params = json.loads(data["data"]) if data.get("data") else {}

                    if name in ("query_nearby", "search_nearby"):
                        last_nearby_refs = [
                            ref for ref, obj in self.spawned_objects.items() if not obj["is_static"]
                        ]
                        search = str(params.get("search", "")).strip().lower() if name == "search_nearby" else ""
                        lines = ["## Nearby objects"]
                        matches = 0
                        for idx, ref_hex in enumerate(last_nearby_refs, start=1):
                            obj = self.spawned_objects[ref_hex]
                            cname = str(obj["name"])
                            cat = "Actor" if obj["is_creature"] else "Container"
                            if search and search not in cname.lower() and search not in cat.lower():
                                continue
                            matches += 1
                            lines.append(f"- `{idx}` - **{cat}** - {cname} - 3 m")
                        if search and matches == 0:
                            lines.append(f'- No nearby object matches "{params["search"]}".')
                        await res(aid, True, "\n".join(lines))

                    elif name == "crouch_toggle":
                        self.crouching = not self.crouching
                        await res(aid, True)
                        await ctx(
                            "## Stance\nYou are now crouching and sneaking."
                            if self.crouching
                            else "## Stance\nYou are now standing up.",
                            silent=True,
                        )

                    elif name == "move_to_object":
                        ref_hex = last_nearby_refs[int(params["id"]) - 1]
                        obj = self.spawned_objects[ref_hex]
                        cname = str(obj["name"])
                        self.walking_target = cname
                        await res(aid, True)
                        await ctx(f"Moving to {cname}.", silent=True)
                        # Reach automatically only for short walks (< 6 m); long walks wait for stop_move/disconnect.
                        pos = obj["pos"]
                        if float(pos[1]) < 6.0 * UNITS_PER_METER:
                            self.player_pos = [float(pos[0]), max(0.0, float(pos[1]) - 60.0), float(pos[2])]
                            self.walking_target = None
                            await ctx(f"Reached {cname}.", silent=True)

                    elif name == "stop_move":
                        if not self.walking_target:
                            await res(aid, False, "You are not moving toward anything right now.")
                        else:
                            target_name = self.walking_target
                            self.walking_target = None
                            await res(aid, True)
                            await ctx(f"## Movement\nYou stopped moving toward {target_name}.", silent=True)

                    elif name == "interact_with_object":
                        ref_hex = last_nearby_refs[int(params["id"]) - 1]
                        obj = self.spawned_objects[ref_hex]
                        if obj["locked"]:
                            await res(aid, True)
                            await unreg(self.GAMEPLAY_ACTIONS)
                            self.stub_menu = ("close_lockpick", "lockpicking", "## Lockpicking menu opened")
                            await ctx("## Lockpicking menu opened\nYou are now inside the lockpicking menu.", silent=False)
                            await reg(["close_lockpick"])
                            continue
                        self.active_container_ref = ref_hex
                        cname, items = self.spawned_containers[ref_hex]
                        await res(aid, True)
                        await unreg(self.GAMEPLAY_ACTIONS)
                        await reg(self.CONTAINER_ACTIONS)
                        if not items:
                            self.last_container_listing = []
                            open_msg = (
                                f"## Container opened\nYou opened {cname} and are now inside its menu, not in gameplay. "
                                "It is empty. Movement and world actions are unavailable until you close it."
                            )
                        else:
                            body, self.last_container_listing = self._format_page(
                                [(n, c, False) for n, c in items], page=0, item_type="All"
                            )
                            open_msg = (
                                f"## Container opened\nYou opened {cname} and are now inside its menu, not in gameplay. "
                                f"Movement and world actions are unavailable until you close it.\n\n"
                                f"## Container contents: {cname}\n" + body
                            )
                        await ctx(open_msg, silent=False)

                    elif name == "loot_item":
                        assert self.active_container_ref is not None
                        idx_param = int(params["index"])
                        match = [r for r in self.last_container_listing if r[0] == idx_param]
                        if not match:
                            await res(aid, False, "Index is not in the last container listing.")
                            continue
                        _, item_name, _ = match[0]
                        _, items = self.spawned_containers[self.active_container_ref]
                        pos_i = next(i for i, (n, _) in enumerate(items) if n == item_name)
                        _, stack_count = items[pos_i]
                        requested = params.get("quantity")
                        move_count = stack_count if requested is None or int(requested) >= stack_count else int(requested)
                        if move_count == stack_count:
                            items.pop(pos_i)
                        else:
                            items[pos_i] = (item_name, stack_count - move_count)
                        self._add_player_item(item_name, move_count)
                        await res(aid, True)
                        await ctx(f"## Container transfer\nLooted {item_name} x{move_count}.", silent=True)

                    elif name == "stow_away_item":
                        assert self.active_container_ref is not None
                        idx_param = int(params["index"])
                        match = [r for r in self.last_own_listing if r[0] == idx_param]
                        if not match:
                            await res(aid, False, "Call query_own_items first before using stow_away_item.")
                            continue
                        _, item_name, _ = match[0]
                        row = next(r for r in self.player_items if r[0] == item_name)
                        stack_count = int(row[1])
                        requested = params.get("quantity")
                        move_count = stack_count if requested is None or int(requested) >= stack_count else int(requested)
                        if move_count == stack_count:
                            self.player_items.remove(row)
                        else:
                            row[1] = stack_count - move_count
                        _, citems = self.spawned_containers[self.active_container_ref]
                        merged = False
                        for i, (cn, cc) in enumerate(citems):
                            if cn == item_name:
                                citems[i] = (cn, cc + move_count)
                                merged = True
                                break
                        if not merged:
                            citems.append((item_name, move_count))
                        await res(aid, True)
                        await ctx(f"## Container transfer\nStowed {item_name} x{move_count}.", silent=True)

                    elif name == "loot_all":
                        assert self.active_container_ref is not None
                        _, items = self.spawned_containers[self.active_container_ref]
                        for item_name, count in items:
                            self._add_player_item(item_name, count)
                        items.clear()
                        await res(aid, True)
                        await ctx("## Container loot\nTake All completed; the container is empty.", silent=True)

                    elif name == "query_items":
                        assert self.active_container_ref is not None
                        cname, items = self.spawned_containers[self.active_container_ref]
                        page = int(params.get("index", 0))
                        item_type = str(params.get("type", "All"))
                        filtered_count = sum(
                            1 for n, _ in items if item_type == "All" or self.ITEM_CATEGORIES.get(n, "Misc") == item_type
                        )
                        pages = max(1, (filtered_count + 14) // 15)
                        if page < 0 or page >= pages:
                            await res(aid, False, f"Page index is out of range. Valid pages: 0..{pages - 1}.")
                            continue
                        body, self.last_container_listing = self._format_page(
                            [(n, c, False) for n, c in items], page=page, item_type=item_type
                        )
                        await res(aid, True)
                        await ctx(f"## Container contents: {cname}\n{body}", silent=True)

                    elif name == "query_own_items":
                        page = int(params.get("index", 0))
                        item_type = str(params.get("type", "All"))
                        raw = [(str(r[0]), int(r[1]), bool(r[2])) for r in self.player_items]
                        if self.pipboy_open:
                            raw = [*raw, ("Pip-Boy 3000", 1, True), ("Pip-Boy Glove", 1, True)]
                        body, self.last_own_listing = self._format_page(raw, page=page, item_type=item_type)
                        await res(aid, True)
                        heading = "## Your inventory: Pip-Boy" if self.pipboy_open else "## Your inventory"
                        await ctx(f"{heading}\n{body}", silent=True)

                    elif name == "close_container":
                        self.active_container_ref = None
                        self.last_container_listing = []
                        self.last_own_listing = []
                        await res(aid, True)
                        await unreg(self.CONTAINER_ACTIONS)
                        await ctx(
                            "## Container\nYou closed the container. Gameplay controls are available again.",
                            silent=True,
                        )
                        await reg(self.GAMEPLAY_ACTIONS)

                    elif name == "open_inventory":
                        self.pipboy_open = True
                        raw = [
                            *[(str(r[0]), int(r[1]), bool(r[2])) for r in self.player_items],
                            ("Pip-Boy 3000", 1, True),
                            ("Pip-Boy Glove", 1, True),
                        ]
                        body, self.last_own_listing = self._format_page(raw, page=0, item_type="All")
                        await res(aid, True)
                        await unreg(self.GAMEPLAY_ACTIONS)
                        await reg(self.PIPBOY_ACTIONS)
                        await ctx(
                            "## Pip-Boy inventory opened\nYou opened your Pip-Boy inventory and are now inside its menu, "
                            f"not in gameplay.\n\n## Your inventory: Pip-Boy\n{body}",
                            silent=False,
                        )

                    elif name in ("equip_item", "unequip_item", "use_item", "drop_item"):
                        idx_param = int(params["index"])
                        match = [r for r in self.last_own_listing if r[0] == idx_param]
                        if not match:
                            await res(aid, False, "Index is not in your last inventory listing.")
                            continue
                        _, item_name, _ = match[0]
                        row = next(r for r in self.player_items if r[0] == item_name)
                        cat = self.ITEM_CATEGORIES.get(item_name, "Misc")
                        if name == "use_item" and cat != "Consumerable":
                            await res(aid, False, "use_item requires an aid item.")
                            continue
                        await res(aid, True)
                        if name == "equip_item":
                            row[2] = True
                            if self.pop_tutorial_on_next_pipboy_equip:
                                self.pop_tutorial_on_next_pipboy_equip = False
                                await unreg(self.PIPBOY_ACTIONS)
                                self.stub_menu = ("close_tutorial", "tutorial", "## Tutorial menu opened")
                                self.resume_after_tutorial = ("pipboy", f"## Inventory\nEquipped {item_name}.")
                                await ctx("## Tutorial menu opened\nYou are now inside the tutorial menu.", silent=False)
                                await reg(["close_tutorial"])
                            else:
                                await ctx(f"## Inventory\nEquipped {item_name}.", silent=True)
                        elif name == "unequip_item":
                            row[2] = False
                            await ctx(f"## Inventory\nUnequipped {item_name}.", silent=True)
                        elif name == "use_item":
                            row[1] = int(row[1]) - 1
                            if int(row[1]) <= 0:
                                self.player_items.remove(row)
                            await ctx(f"## Inventory\nUsed {item_name} x1.", silent=True)
                        elif name == "drop_item":
                            dropped = int(row[1])
                            self.player_items.remove(row)
                            await ctx(f"## Inventory\nDropped {item_name} x{dropped}.", silent=True)

                    elif name == "close_pipboy":
                        self.pipboy_open = False
                        await res(aid, True)
                        await unreg(self.PIPBOY_ACTIONS)
                        await ctx("## Pip-Boy\nClosed. Gameplay controls are available again.", silent=True)
                        await reg(self.GAMEPLAY_ACTIONS)

                    elif name == "query_enemies":
                        last_enemy_refs = [
                            ref for ref, obj in self.spawned_objects.items() if obj["is_creature"] and obj["alive"]
                        ]
                        lines = ["## Nearby enemies"]
                        for idx, ref_hex in enumerate(last_enemy_refs, start=1):
                            obj = self.spawned_objects[ref_hex]
                            blocked = self._has_cover_between_player_and(obj["pos"])
                            los_str = "no line of sight (behind cover or a wall)" if blocked else "clear line of sight"
                            lines.append(
                                f"- `{idx}` - **hostile** - {obj['name']} - health 30/30 (100%) - 6 m away - {los_str}"
                            )
                        await res(aid, True, "\n".join(lines))

                    elif name == "attack":
                        ref_hex = last_enemy_refs[int(params["enemy_id"]) - 1]
                        obj = self.spawned_objects[ref_hex]
                        approach = bool(params.get("approach", False))
                        blocked = self._has_cover_between_player_and(obj["pos"])
                        if blocked and not approach:
                            await res(
                                aid,
                                False,
                                f"{obj['name']} is not in your line of sight. Call attack again with approach set to true.",
                            )
                            continue
                        self.attacking_target = str(obj["name"])
                        await res(aid, True)
                        extra = " It is not in view, so you are walking toward it until you have a clear shot." if (blocked and approach) else ""
                        await ctx(f"## Attacking\nYou are attacking {obj['name']}.{extra}", silent=True)
                        # Durable Gecko (>7 m without cover) stays alive for stop_attack test; others die cleanly.
                        if not (obj["name"] == "Gecko" and not blocked):
                            obj["alive"] = False
                            self.attacking_target = None
                            await ctx(f"{obj['name']} is dead. You stopped attacking.", silent=False)

                    elif name == "stop_attack":
                        if not self.attacking_target:
                            await res(aid, False, "You are not attacking anything right now.")
                        else:
                            tname = self.attacking_target
                            self.attacking_target = None
                            await res(aid, True)
                            await ctx(f"You stopped attacking {tname}.", silent=True)

                    elif name == "open_vats":
                        ref_hex = last_enemy_refs[int(params["enemy_id"]) - 1]
                        obj = self.spawned_objects[ref_hex]
                        self.vats_open = True
                        self.vats_shots = 0
                        self.vats_target_name = str(obj["name"])
                        await res(aid, True)
                        await unreg(self.GAMEPLAY_ACTIONS)
                        await reg(["vats_queue_shot", "vats_cancel"])
                        await send(
                            {
                                "command": "actions/force",
                                "game": "Fallout: New Vegas",
                                "data": {
                                    "state": f"## VATS\n- Shots queued: 0\n\n## Targets\n1. **{self.vats_target_name}**",
                                    "query": "You are in VATS.",
                                    "action_names": ["vats_queue_shot", "vats_cancel"],
                                },
                            }
                        )

                    elif name == "vats_queue_shot":
                        if self.pop_tutorial_on_next_vats_shot:
                            self.pop_tutorial_on_next_vats_shot = False
                            await res(aid, True)
                            await unreg(["vats_queue_shot", "vats_cancel"])
                            await ctx("VATS action stopped: VATS closed or changed while the shot was being queued.", silent=False)
                            self.stub_menu = ("close_tutorial", "tutorial", "## Tutorial menu opened")
                            self.resume_after_tutorial = ("vats", "")
                            await ctx("## Tutorial menu opened\nYou are now inside the tutorial menu.", silent=False)
                            await reg(["close_tutorial"])
                            continue
                        self.vats_shots += 1
                        await res(aid, True)
                        await reg(["vats_queue_shot", "vats_execute", "vats_cancel"])
                        await send(
                            {
                                "command": "actions/force",
                                "game": "Fallout: New Vegas",
                                "data": {
                                    "state": f"## VATS\n- Shots queued: {self.vats_shots}\n\n## Targets\n1. **{self.vats_target_name}**",
                                    "query": "You are in VATS.",
                                    "action_names": ["vats_queue_shot", "vats_execute", "vats_cancel"],
                                },
                            }
                        )

                    elif name == "vats_cancel":
                        self.vats_open = False
                        await res(aid, True)
                        await unreg(["vats_queue_shot", "vats_execute", "vats_cancel"])
                        await ctx("You left VATS without attacking.", silent=True)
                        await reg(self.GAMEPLAY_ACTIONS)

                    elif name == "vats_execute":
                        self.vats_open = False
                        await res(aid, True)
                        await unreg(["vats_queue_shot", "vats_execute", "vats_cancel"])
                        await ctx("## VATS finished\nYour VATS attack sequence has ended.", silent=False)
                        await reg(self.GAMEPLAY_ACTIONS)

                    elif self.stub_menu and name == self.stub_menu[0]:
                        close_act, title_lower, _ = self.stub_menu
                        self.stub_menu = None
                        await res(aid, True)
                        await unreg([close_act])
                        await ctx(
                            f"## {title_lower} menu\nYou closed the menu. Gameplay controls are available again.",
                            silent=True,
                        )
                        resume = self.resume_after_tutorial
                        self.resume_after_tutorial = None
                        if resume and resume[0] == "pipboy":
                            await reg(self.PIPBOY_ACTIONS)
                            await ctx(resume[1], silent=True)
                        elif resume and resume[0] == "vats":
                            await reg(["vats_queue_shot", "vats_cancel"])
                            await send(
                                {
                                    "command": "actions/force",
                                    "game": "Fallout: New Vegas",
                                    "data": {
                                        "state": f"## VATS\n- Shots queued: {self.vats_shots}\n\n## Targets\n1. **{self.vats_target_name}**",
                                        "query": "You are in VATS.",
                                        "action_names": ["vats_queue_shot", "vats_cancel"],
                                    },
                                }
                            )
                        else:
                            await reg(self.GAMEPLAY_ACTIONS)
            finally:
                watcher_task.cancel()
                try:
                    await watcher_task
                except asyncio.CancelledError:
                    pass


class HarnessLoopbackTests(unittest.IsolatedAsyncioTestCase):
    async def test_all_four_looting_cases_dynamically_spawned_in_empty_box(self) -> None:
        sim = _SimulatedGame()
        await sim.start_bridge()
        try:
            cfg = E2EConfig(
                base_save="e2e_empty_box",
                bridge_host="127.0.0.1",
                bridge_port=sim.tcp_port,
                neuro_host="127.0.0.1",
                neuro_port=0,
                log_path=None,
                looting=LootingFixtureConfig(
                    container_form=DEFAULT_CONTAINER_FORM,
                    primary_item=DEFAULT_PRIMARY_ITEM,
                    secondary_item=DEFAULT_SECONDARY_ITEM,
                    stacked_count=10,
                ),
            )
            harness = E2EHarness(cfg)
            await harness.neuro.start()
            await sim.start_neuro_client(harness.neuro.url)
            await harness.bridge.connect(timeout=5.0)
            await harness.bridge.set_start_menu_auto(False)
            await harness.neuro.wait_for_connection(timeout=5.0)
            try:
                await test_basic_loot_single_item(harness)
                await test_empty_container(harness)
                await test_loot_stacked_item_quantity_menu(harness)
                await test_loot_half_stack(harness)
                await test_loot_quantity_exceeds_stack(harness)
                await test_loot_all(harness)
                await test_stow_item_full_and_partial(harness)
                await test_pagination_and_category_filter(harness)
                await test_invalid_index_and_page_rejected(harness)
            finally:
                await harness.stop()
        finally:
            await sim.stop()

    async def test_expanded_suites_against_simulated_game(self) -> None:
        sim = _SimulatedGame()
        await sim.start_bridge()
        try:
            cfg = E2EConfig(
                base_save="e2e_empty_box",
                bridge_host="127.0.0.1",
                bridge_port=sim.tcp_port,
                neuro_host="127.0.0.1",
                neuro_port=0,
            )
            harness = E2EHarness(cfg)
            await harness.neuro.start()
            await sim.start_neuro_client(harness.neuro.url)
            await harness.bridge.connect(timeout=5.0)
            await harness.bridge.set_start_menu_auto(False)
            await harness.neuro.wait_for_connection(timeout=5.0)
            try:
                # Pip-Boy inventory (including simulated mid-action TutorialMenu + built-in Pip-Boy items)
                sim.pop_tutorial_on_next_pipboy_equip = True
                await test_open_query_and_close(harness)
                await test_equip_and_unequip_weapon_and_armor(harness)
                await test_use_consumable_item(harness)
                await test_drop_single_and_stacked_item(harness)
                await test_pagination_over_15_items(harness)

                # Navigation & stance
                await test_crouch_toggle_round_trip(harness)
                await test_query_and_search_nearby_objects(harness)
                await test_move_to_object_and_stop_move(harness)
                await test_move_to_object_reaches_target(harness)

                # Combat & VATS (including simulated delayed VATS TutorialMenu interruption)
                await test_query_enemies_and_ranged_kill(harness)
                await test_stop_attack_mid_engagement(harness)
                await test_cover_refuses_without_approach_and_walks_around(harness)
                sim.pop_tutorial_on_next_vats_shot = True
                await test_open_vats_queue_and_cancel(harness)
                await test_open_vats_queue_and_execute(harness)

                # Stubbed menus
                await test_sleep_wait_open_and_close(harness)
                await test_tutorial_open_and_close(harness)
                await test_lockpick_open_and_close(harness)

                # Protocol & transport resilience
                await test_utf8_payload_speech_finished_and_unknown_command(harness)
                await test_disconnect_mid_walk_reconnects_cleanly(harness)
            finally:
                await harness.stop()
        finally:
            await sim.stop()

    async def test_scene_builder_spawns_cover_and_items_with_offsets(self) -> None:
        sim = _SimulatedGame()
        await sim.start_bridge()
        try:
            cfg = E2EConfig(
                base_save="e2e_empty_box",
                bridge_host="127.0.0.1",
                bridge_port=sim.tcp_port,
                neuro_host="127.0.0.1",
                neuro_port=0,
            )
            harness = E2EHarness(cfg)
            await harness.neuro.start()
            await sim.start_neuro_client(harness.neuro.url)
            await harness.bridge.connect(timeout=5.0)
            await harness.neuro.wait_for_connection(timeout=5.0)
            try:
                await harness.reset_to_empty_box()
                spawned = await harness.build_scene(
                    [
                        SceneObject(form="sandbag_wall", forward_m=4.0, right_m=0.0, yaw_deg=90.0, scale=1.2, alias="cover"),
                        SceneObject(
                            form="metal_box",
                            forward_m=6.0,
                            right_m=-1.5,
                            clear_inventory=True,
                            items=(("stimpak", 3),),
                            alias="chest",
                        ),
                    ],
                    player_items=[("varmint_rifle", 1), ("ammo_556", 20)],
                    settle_seconds=0.0,
                )
                self.assertIn("cover", spawned)
                self.assertIn("chest", spawned)
                self.assertAlmostEqual(spawned["cover"].pos[1], 4.0 * UNITS_PER_METER, places=2)
                self.assertAlmostEqual(spawned["chest"].pos[0], -1.5 * UNITS_PER_METER, places=2)
                self.assertAlmostEqual(spawned["chest"].pos[1], 6.0 * UNITS_PER_METER, places=2)
                self.assertEqual(resolve_form("sandbag_wall"), CATALOG["sandbag_wall"])
                self.assertEqual(sim.spawned_containers[spawned["chest"].ref][1], [("Stimpak", 3)])
            finally:
                await harness.stop()
        finally:
            await sim.stop()


if __name__ == "__main__":
    unittest.main()
