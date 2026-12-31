"""Shared E2E harness coordinating TestBridge, NeuroMockServer, and log diagnostics."""

from __future__ import annotations

import asyncio
from dataclasses import dataclass
from typing import Any, Awaitable, Callable

from tools.e2e.bridge_client import PingResponse, SpawnResponse, TestBridgeClient
from tools.e2e.config import E2EConfig, FixtureItem
from tools.e2e.neuro_server import NeuroMockServer
from tools.e2e.scene import SceneObject, build_scene, resolve_form


@dataclass(frozen=True)
class E2ECase:
    name: str
    fn: Callable[[E2EHarness], Awaitable[None]]


class E2EHarness:
    """Manages one attached FNV session across multiple isolated Tier 3 E2E tests."""

    def __init__(self, config: E2EConfig) -> None:
        self.config = config
        self.neuro = NeuroMockServer(host=config.neuro_host, port=config.neuro_port)
        self.bridge = TestBridgeClient(host=config.bridge_host, port=config.bridge_port)
        self._log_offset: int = 0

    async def start(self, connect_timeout: float = 45.0) -> None:
        await self.neuro.start()
        await self.bridge.connect(timeout=connect_timeout)
        await self.bridge.set_start_menu_auto(False)
        await self.neuro.wait_for_connection(timeout=connect_timeout)
        self._snapshot_log_offset()

    async def stop(self) -> None:
        await self.bridge.close()
        await self.neuro.stop()

    def _snapshot_log_offset(self) -> None:
        path = self.config.log_path
        if path and path.is_file():
            self._log_offset = path.stat().st_size
        else:
            self._log_offset = 0

    def read_recent_log(self, max_lines: int = 40) -> str:
        path = self.config.log_path
        if not path or not path.is_file():
            return "  (neuro-fnv.log path not configured or not found)"
        try:
            with path.open("rb") as fh:
                fh.seek(self._log_offset)
                chunk = fh.read().decode("utf-8", errors="replace")
        except OSError as exc:
            return f"  (failed reading {path}: {exc})"
        lines = [ln for ln in chunk.splitlines() if ln.strip()]
        if not lines:
            return "  (no new log lines during this test)"
        return "\n".join(f"  {ln}" for ln in lines[-max_lines:])

    async def reset_to_empty_box(
        self,
        *,
        clear_player_inventory: bool = True,
        extra_commands: tuple[str, ...] = (),
        expected_actions: set[str] | None = None,
        settle_seconds: float = 0.3,
    ) -> int:
        """Reload the shared empty-box save (wiping prior dynamic spawns) and ready the player."""
        self._snapshot_log_offset()
        await self.bridge.load_save(self.config.base_save)
        await self.bridge.wait_ready(require_neuro=True, timeout=30.0)

        setup: list[str | dict[str, Any]] = list(extra_commands)
        if clear_player_inventory:
            setup.append("player.removeallitems")
        if setup:
            await self.bridge.console(setup)

        if settle_seconds > 0:
            await asyncio.sleep(settle_seconds)
        if expected_actions:
            await self.neuro.wait_for_actions(expected_actions, timeout=15.0)
        return self.neuro.cursor()

    async def spawn_container(
        self,
        form: str,
        items: list[tuple[FixtureItem, int]],
        *,
        distance: int = 140,
        direction: int = 0,
        settle_seconds: float = 0.25,
    ) -> SpawnResponse:
        """Dynamically spawn a container in front of the player and populate its exact inventory."""
        spawned = await self.bridge.spawn(form, distance=distance, direction=direction)
        commands: list[str | dict[str, Any]] = [{"cmd": "removeallitems", "ref": spawned.ref}]
        for item, count in items:
            if count > 0:
                commands.append({"cmd": f"additem {item.form_id} {count}", "ref": spawned.ref})
        await self.bridge.console(commands)
        if settle_seconds > 0:
            await asyncio.sleep(settle_seconds)
        return spawned

    async def build_scene(
        self,
        objects: list[SceneObject],
        *,
        player_items: list[tuple[str | FixtureItem, int]] | None = None,
        settle_seconds: float = 0.3,
    ) -> dict[str, SpawnResponse]:
        """Declaratively build a multi-object test scene inside the shared empty box save."""
        if player_items:
            cmds: list[str | dict[str, Any]] = []
            for item_spec, count in player_items:
                if count <= 0:
                    continue
                item_form = item_spec.form_id if isinstance(item_spec, FixtureItem) else resolve_form(item_spec)
                cmds.append(f"player.additem {item_form} {count}")
            if cmds:
                await self.bridge.console(cmds)
        spawned = await build_scene(self.bridge, objects)
        if settle_seconds > 0:
            await asyncio.sleep(settle_seconds)
        return spawned

    async def assert_clean_input(self) -> PingResponse:
        ping = await self.bridge.ping()
        if ping.held_keys != 0:
            raise AssertionError(f"Expected 0 held DirectInput keys after test, found {ping.held_keys} (ping={ping})")
        return ping

    async def format_diagnostics(self, since_cursor: int) -> str:
        parts = ["--- Neuro-SDK transcript ---", self.neuro.format_transcript(since_cursor)]
        try:
            ping = await self.bridge.ping(timeout=2.0)
            parts.append(f"--- Bridge ping ---\n  {ping}")
        except Exception as exc:
            parts.append(f"--- Bridge ping ---\n  (unavailable: {exc})")
        parts.append("--- neuro-fnv.log excerpt ---")
        parts.append(self.read_recent_log())
        return "\n".join(parts)
