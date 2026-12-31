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
    parse_item_listing,
    parse_nearby_objects,
)
from tools.e2e.scene import CATALOG, SceneObject, UNITS_PER_METER, resolve_form
from tools.e2e.test_container_looting import (
    test_basic_loot_single_item,
    test_empty_container,
    test_loot_all,
    test_loot_half_stack,
    test_loot_quantity_exceeds_stack,
    test_loot_stacked_item_quantity_menu,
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

    def __init__(self) -> None:
        self.spawned_containers: dict[str, tuple[str, list[tuple[str, int]]]] = {}
        self.next_ref_id = 0xFF000100
        self.active_container_ref: str | None = None
        self.player_items: list[tuple[str, int]] = []
        self.form_names = {
            "00096D5E": "Metal Box",
            "00015169": "Stimpak",
            "0001519E": "Nuka-Cola",
        }
        self.start_menu_auto = False
        self.tcp_server: asyncio.Server | None = None
        self.tcp_port = 0
        self._ws_task: asyncio.Task[None] | None = None

    async def start_bridge(self) -> None:
        self.tcp_server = await asyncio.start_server(self._handle_bridge, "127.0.0.1", 0)
        assert self.tcp_server.sockets
        self.tcp_port = self.tcp_server.sockets[0].getsockname()[1]

    async def start_neuro_client(self, ws_url: str) -> None:
        self._ws_task = asyncio.create_task(self._run_ws(ws_url))

    async def stop(self) -> None:
        if self._ws_task:
            self._ws_task.cancel()
            try:
                await self._ws_task
            except asyncio.CancelledError:
                pass
        if self.tcp_server:
            self.tcp_server.close()
            await self.tcp_server.wait_closed()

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
                        "player_pos": [0.0, 0.0, 0.0],
                    }
                elif op == "set_start_menu_auto":
                    self.start_menu_auto = bool(req["enabled"])
                    resp = {"ok": True}
                elif op == "load_save":
                    # Reloading the empty box save wipes every dynamically spawned reference.
                    self.spawned_containers.clear()
                    self.active_container_ref = None
                    resp = {"ok": True, "loaded": True}
                elif op == "spawn":
                    form = str(req["form"])
                    ref_hex = f"{self.next_ref_id:08X}"
                    self.next_ref_id += 1
                    name = self.form_names.get(form, "Metal Box")
                    self.spawned_containers[ref_hex] = (name, [])
                    self.last_spawn_req = req
                    pos = [float(req.get("right", 0.0)), float(req.get("forward", req.get("distance", 140))), float(req.get("up", 0.0))]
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
                        if cmd == "player.removeallitems":
                            self.player_items.clear()
                        elif cmd == "removeallitems" and ref in self.spawned_containers:
                            self.spawned_containers[ref][1].clear()
                        elif cmd.startswith("additem ") and ref in self.spawned_containers:
                            _, form_id, count_str = cmd.split()
                            self.spawned_containers[ref][1].append((self.form_names[form_id], int(count_str)))
                        results.append({"ok": True})
                    resp = {"ok": True, "results": results}
                else:
                    resp = {"ok": False, "error": f"unknown {op}"}
                writer.write((json.dumps(resp) + "\n").encode("utf-8"))
                await writer.drain()
        finally:
            writer.close()

    def _format_items(self, items: list[tuple[str, int]]) -> str:
        if not items:
            return "Empty."
        lines = [f"{len(items)} item stacks.\n"]
        for i, (name, count) in enumerate(items, start=1):
            lines.append(f"- `{i}` - {name} x{count}")
        return "\n".join(lines)

    async def _run_ws(self, ws_url: str) -> None:
        async with websockets.connect(ws_url) as ws:
            async def send(msg: dict) -> None:
                await ws.send(json.dumps(msg))

            await send({"command": "startup", "game": "Fallout: New Vegas"})
            await send(
                {
                    "command": "actions/register",
                    "game": "Fallout: New Vegas",
                    "data": {
                        "actions": [
                            {"name": "query_nearby", "description": ""},
                            {"name": "interact_with_object", "description": ""},
                        ]
                    },
                }
            )
            last_nearby_refs: list[str] = []
            async for raw in ws:
                msg = json.loads(raw)
                if msg.get("command") != "action":
                    continue
                data = msg["data"]
                aid = data["id"]
                name = data["name"]
                params = json.loads(data["data"]) if data.get("data") else {}

                if name == "query_nearby":
                    last_nearby_refs = list(self.spawned_containers.keys())
                    lines = ["## Nearby objects"]
                    for idx, ref_hex in enumerate(last_nearby_refs, start=1):
                        cname, _ = self.spawned_containers[ref_hex]
                        lines.append(f"- `{idx}` - **Container** - {cname} - 2 m")
                    await send(
                        {
                            "command": "action/result",
                            "game": "Fallout: New Vegas",
                            "data": {"id": aid, "success": True, "message": "\n".join(lines)},
                        }
                    )
                elif name == "interact_with_object":
                    obj_id = int(params["id"]) - 1
                    self.active_container_ref = last_nearby_refs[obj_id]
                    cname, items = self.spawned_containers[self.active_container_ref]
                    await send(
                        {"command": "action/result", "game": "Fallout: New Vegas", "data": {"id": aid, "success": True, "message": ""}}
                    )
                    await send(
                        {
                            "command": "actions/unregister",
                            "game": "Fallout: New Vegas",
                            "data": {"action_names": ["query_nearby", "interact_with_object"]},
                        }
                    )
                    await send(
                        {
                            "command": "actions/register",
                            "game": "Fallout: New Vegas",
                            "data": {
                                "actions": [
                                    {"name": n, "description": ""}
                                    for n in ("loot_item", "loot_all", "query_items", "query_own_items", "close_container")
                                ]
                            },
                        }
                    )
                    if not items:
                        open_msg = (
                            f"## Container opened\nYou opened {cname} and are now inside its menu, not in gameplay. "
                            "It is empty. Movement and world actions are unavailable until you close it."
                        )
                    else:
                        open_msg = (
                            f"## Container opened\nYou opened {cname} and are now inside its menu, not in gameplay. "
                            f"Movement and world actions are unavailable until you close it.\n\n"
                            f"## Container contents: {cname}\n" + self._format_items(items)
                        )
                    await send(
                        {"command": "context", "game": "Fallout: New Vegas", "data": {"message": open_msg, "silent": False}}
                    )
                elif name == "loot_item":
                    assert self.active_container_ref is not None
                    _, items = self.spawned_containers[self.active_container_ref]
                    idx = int(params["index"]) - 1
                    item_name, stack_count = items[idx]
                    requested = params.get("quantity")
                    move_count = stack_count if requested is None or int(requested) >= stack_count else int(requested)
                    if move_count == stack_count:
                        items.pop(idx)
                    else:
                        items[idx] = (item_name, stack_count - move_count)
                    self.player_items.append((item_name, move_count))
                    await send(
                        {"command": "action/result", "game": "Fallout: New Vegas", "data": {"id": aid, "success": True, "message": ""}}
                    )
                    await send(
                        {
                            "command": "context",
                            "game": "Fallout: New Vegas",
                            "data": {"message": f"## Container transfer\nLooted {item_name} x{move_count}.", "silent": True},
                        }
                    )
                elif name == "loot_all":
                    assert self.active_container_ref is not None
                    _, items = self.spawned_containers[self.active_container_ref]
                    self.player_items.extend(items)
                    items.clear()
                    await send(
                        {"command": "action/result", "game": "Fallout: New Vegas", "data": {"id": aid, "success": True, "message": ""}}
                    )
                    await send(
                        {
                            "command": "context",
                            "game": "Fallout: New Vegas",
                            "data": {"message": "## Container loot\nTake All completed; the container is empty.", "silent": True},
                        }
                    )
                elif name == "query_items":
                    assert self.active_container_ref is not None
                    cname, items = self.spawned_containers[self.active_container_ref]
                    await send(
                        {"command": "action/result", "game": "Fallout: New Vegas", "data": {"id": aid, "success": True, "message": ""}}
                    )
                    await send(
                        {
                            "command": "context",
                            "game": "Fallout: New Vegas",
                            "data": {"message": f"## Container contents: {cname}\n" + self._format_items(items), "silent": True},
                        }
                    )
                elif name == "query_own_items":
                    await send(
                        {"command": "action/result", "game": "Fallout: New Vegas", "data": {"id": aid, "success": True, "message": ""}}
                    )
                    await send(
                        {
                            "command": "context",
                            "game": "Fallout: New Vegas",
                            "data": {"message": "## Your inventory\n" + self._format_items(self.player_items), "silent": True},
                        }
                    )
                elif name == "close_container":
                    self.active_container_ref = None
                    await send(
                        {"command": "action/result", "game": "Fallout: New Vegas", "data": {"id": aid, "success": True, "message": ""}}
                    )
                    await send(
                        {
                            "command": "actions/unregister",
                            "game": "Fallout: New Vegas",
                            "data": {
                                "action_names": [
                                    "loot_item",
                                    "loot_all",
                                    "query_items",
                                    "query_own_items",
                                    "close_container",
                                ]
                            },
                        }
                    )
                    await send(
                        {
                            "command": "context",
                            "game": "Fallout: New Vegas",
                            "data": {
                                "message": "## Container\nYou closed the container. Gameplay controls are available again.",
                                "silent": True,
                            },
                        }
                    )
                    await send(
                        {
                            "command": "actions/register",
                            "game": "Fallout: New Vegas",
                            "data": {
                                "actions": [
                                    {"name": "query_nearby", "description": ""},
                                    {"name": "interact_with_object", "description": ""},
                                ]
                            },
                        }
                    )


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
