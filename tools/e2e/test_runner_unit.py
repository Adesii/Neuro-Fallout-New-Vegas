"""Offline unit tests for the Python E2E harness (no FNV required)."""

from __future__ import annotations

import asyncio
import json
from pathlib import Path
import tempfile
import unittest

import websockets

from tools.e2e.bridge_client import TestBridgeClient
from tools.e2e.config import E2EConfig, FixtureItem, LootingFixtureConfig, load_config
from tools.e2e.harness import E2EHarness
from tools.e2e.neuro_server import (
    NeuroMockServer,
    parse_item_listing,
    parse_nearby_objects,
)
from tools.e2e.test_container_looting import (
    test_basic_loot_single_item,
    test_empty_container,
    test_loot_all,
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

    def test_config_setup_commands_editor_id_and_form_id(self) -> None:
        item = FixtureItem(form_id="00015169", display_name="Stimpak")
        cfg_edid = LootingFixtureConfig(
            base_save="e2e_base",
            container_name="Metal Box",
            container_editor_id="NeuroTestChestRef",
            primary_item=item,
            secondary_item=item,
        )
        self.assertEqual(
            cfg_edid.build_setup_commands([(item, 3)]),
            [
                "player.removeallitems",
                "NeuroTestChestRef.removeallitems",
                "NeuroTestChestRef.additem 00015169 3",
            ],
        )

        cfg_form = LootingFixtureConfig(
            base_save="e2e_base",
            container_name="Metal Box",
            container_form_id="00123456",
            primary_item=item,
            secondary_item=item,
        )
        self.assertEqual(
            cfg_form.build_setup_commands([(item, 3)]),
            [
                "player.removeallitems",
                {"cmd": "removeallitems", "ref": "00123456"},
                {"cmd": "additem 00015169 3", "ref": "00123456"},
            ],
        )

    def test_load_config_roundtrip(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            cfg_path = Path(tmp) / "cfg.json"
            cfg_path.write_text(
                json.dumps(
                    {
                        "bridge_port": 9101,
                        "neuro_port": 9102,
                        "looting": {
                            "base_save": "box_save",
                            "container_name": "Test Chest",
                            "container_editor_id": "TestChestRef",
                            "primary_item": {"form_id": "00001111", "display_name": "Item A"},
                            "secondary_item": {"form_id": "00002222", "display_name": "Item B"},
                            "stacked_count": 8,
                        },
                    }
                ),
                encoding="utf-8",
            )
            loaded = load_config(cfg_path)
            self.assertEqual(loaded.bridge_port, 9101)
            self.assertEqual(loaded.neuro_port, 9102)
            self.assertEqual(loaded.looting.base_save, "box_save")
            self.assertEqual(loaded.looting.stacked_count, 8)


class _SimulatedGame:
    """Tiny fake of both TestBridge TCP and NeuroSDK WebSocket to verify the Python harness offline."""

    def __init__(self) -> None:
        self.container_items: list[tuple[str, int]] = []
        self.player_items: list[tuple[str, int]] = []
        self.form_names = {"00001111": "Item A", "00002222": "Item B"}
        self.start_menu_auto = False
        self.container_open = False
        self.tcp_server: asyncio.Server | None = None
        self.tcp_port = 0
        self._ws_task: asyncio.Task[None] | None = None
        self._stop = asyncio.Event()

    async def start_bridge(self) -> None:
        self.tcp_server = await asyncio.start_server(self._handle_bridge, "127.0.0.1", 0)
        assert self.tcp_server.sockets
        self.tcp_port = self.tcp_server.sockets[0].getsockname()[1]

    async def start_neuro_client(self, ws_url: str) -> None:
        self._ws_task = asyncio.create_task(self._run_ws(ws_url))

    async def stop(self) -> None:
        self._stop.set()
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
                        "cell": "TestBox",
                        "held_keys": 0,
                        "player_pos": [0.0, 0.0, 0.0],
                    }
                elif op == "set_start_menu_auto":
                    self.start_menu_auto = bool(req["enabled"])
                    resp = {"ok": True}
                elif op == "load_save":
                    self.container_open = False
                    resp = {"ok": True, "loaded": True}
                elif op == "console":
                    results = []
                    for entry in req["commands"]:
                        cmd = entry["cmd"] if isinstance(entry, dict) else entry
                        if cmd == "player.removeallitems":
                            self.player_items.clear()
                        elif cmd.endswith("removeallitems"):
                            self.container_items.clear()
                        elif "additem " in cmd:
                            _, form_id, count_str = cmd.split()[-3:]
                            self.container_items.append((self.form_names[form_id], int(count_str)))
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
            async for raw in ws:
                msg = json.loads(raw)
                if msg.get("command") != "action":
                    continue
                data = msg["data"]
                aid = data["id"]
                name = data["name"]
                params = json.loads(data["data"]) if data.get("data") else {}

                if name == "query_nearby":
                    await send(
                        {
                            "command": "action/result",
                            "game": "Fallout: New Vegas",
                            "data": {
                                "id": aid,
                                "success": True,
                                "message": "## Nearby objects\n- `1` - **Container** - Test Chest - 2 m",
                            },
                        }
                    )
                elif name == "interact_with_object":
                    self.container_open = True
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
                    if not self.container_items:
                        open_msg = (
                            "## Container opened\nYou opened Test Chest and are now inside its menu, not in gameplay. "
                            "It is empty. Movement and world actions are unavailable until you close it."
                        )
                    else:
                        open_msg = (
                            "## Container opened\nYou opened Test Chest and are now inside its menu, not in gameplay. "
                            "Movement and world actions are unavailable until you close it.\n\n"
                            "## Container contents: Test Chest\n" + self._format_items(self.container_items)
                        )
                    await send(
                        {
                            "command": "context",
                            "game": "Fallout: New Vegas",
                            "data": {"message": open_msg, "silent": False},
                        }
                    )
                elif name == "loot_item":
                    idx = int(params["index"]) - 1
                    item_name, count = self.container_items.pop(idx)
                    self.player_items.append((item_name, count))
                    await send(
                        {"command": "action/result", "game": "Fallout: New Vegas", "data": {"id": aid, "success": True, "message": ""}}
                    )
                    await send(
                        {
                            "command": "context",
                            "game": "Fallout: New Vegas",
                            "data": {
                                "message": f"## Container transfer\nLooted {item_name} x{count}.",
                                "silent": True,
                            },
                        }
                    )
                elif name == "loot_all":
                    self.player_items.extend(self.container_items)
                    self.container_items.clear()
                    await send(
                        {"command": "action/result", "game": "Fallout: New Vegas", "data": {"id": aid, "success": True, "message": ""}}
                    )
                    await send(
                        {
                            "command": "context",
                            "game": "Fallout: New Vegas",
                            "data": {
                                "message": "## Container loot\nTake All completed; the container is empty.",
                                "silent": True,
                            },
                        }
                    )
                elif name == "query_items":
                    await send(
                        {"command": "action/result", "game": "Fallout: New Vegas", "data": {"id": aid, "success": True, "message": ""}}
                    )
                    await send(
                        {
                            "command": "context",
                            "game": "Fallout: New Vegas",
                            "data": {
                                "message": "## Container contents: Test Chest\n" + self._format_items(self.container_items),
                                "silent": True,
                            },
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
                            "data": {
                                "message": "## Your inventory\n" + self._format_items(self.player_items),
                                "silent": True,
                            },
                        }
                    )
                elif name == "close_container":
                    self.container_open = False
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
    async def test_all_four_looting_cases_against_simulated_game(self) -> None:
        sim = _SimulatedGame()
        await sim.start_bridge()
        try:
            cfg = E2EConfig(
                bridge_host="127.0.0.1",
                bridge_port=sim.tcp_port,
                neuro_host="127.0.0.1",
                neuro_port=0,
                log_path=None,
                looting=LootingFixtureConfig(
                    base_save="e2e_loot_base",
                    container_name="Test Chest",
                    container_editor_id="TestChestRef",
                    primary_item=FixtureItem(form_id="00001111", display_name="Item A"),
                    secondary_item=FixtureItem(form_id="00002222", display_name="Item B"),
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
                await test_loot_all(harness)
            finally:
                await harness.stop()
        finally:
            await sim.stop()


if __name__ == "__main__":
    unittest.main()
