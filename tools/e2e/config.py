"""Fixture configuration models for Tier 3 E2E tests."""

from __future__ import annotations

from dataclasses import dataclass, field
import json
from pathlib import Path
from typing import Any


@dataclass(frozen=True)
class FixtureItem:
    """An item injected into a container via console additem during Tier 3 setup."""

    form_id: str
    display_name: str


@dataclass(frozen=True)
class LootingFixtureConfig:
    """Config-driven Tier 3 chest looting fixture (works with either a vanilla save or GECK box-room ESP)."""

    base_save: str
    container_name: str
    # Either container_editor_id (e.g. GECK box room "NeuroTestChestRef") OR container_form_id (hex FormID).
    container_editor_id: str | None = None
    container_form_id: str | None = None
    # Single/stackable item used for basic loot + QuantityMenu stack tests.
    primary_item: FixtureItem = field(default_factory=lambda: FixtureItem(form_id="", display_name=""))
    # Second distinct item used for Take All (loot_all) test.
    secondary_item: FixtureItem = field(default_factory=lambda: FixtureItem(form_id="", display_name=""))
    # Stack size large enough to trigger FNV's QuantityMenu (default threshold in vanilla FNV is >5).
    stacked_count: int = 10
    # Optional extra setup console commands run right after load_save (e.g. positioning or clearing nearby clutter).
    extra_setup_commands: tuple[str, ...] = ()

    def build_container_command(self, verb_and_args: str) -> str | dict[str, Any]:
        """Build a TestBridge console command targeting the configured container."""
        if self.container_editor_id:
            return f"{self.container_editor_id}.{verb_and_args}"
        if self.container_form_id:
            return {"cmd": verb_and_args, "ref": self.container_form_id}
        raise ValueError("LootingFixtureConfig requires either container_editor_id or container_form_id")

    def build_setup_commands(self, items: list[tuple[FixtureItem, int]]) -> list[str | dict[str, Any]]:
        """Build isolated Tier 3 setup commands: clear player, clear chest, populate exact items."""
        commands: list[str | dict[str, Any]] = list(self.extra_setup_commands)
        commands.append("player.removeallitems")
        commands.append(self.build_container_command("removeallitems"))
        for item, count in items:
            if count <= 0:
                continue
            commands.append(self.build_container_command(f"additem {item.form_id} {count}"))
        return commands


@dataclass(frozen=True)
class E2EConfig:
    bridge_host: str
    bridge_port: int
    neuro_host: str
    neuro_port: int
    log_path: Path | None
    looting: LootingFixtureConfig


def load_config(path: Path) -> E2EConfig:
    raw = json.loads(path.read_text(encoding="utf-8"))
    looting_raw = raw["looting"]

    def read_item(key: str) -> FixtureItem:
        entry = looting_raw[key]
        form_id = str(entry["form_id"]).strip()
        display_name = str(entry["display_name"]).strip()
        if not form_id or not display_name:
            raise ValueError(f"looting.{key} requires non-empty form_id and display_name")
        return FixtureItem(form_id=form_id, display_name=display_name)

    container_editor_id = looting_raw.get("container_editor_id")
    container_form_id = looting_raw.get("container_form_id")
    if not container_editor_id and not container_form_id:
        raise ValueError("looting config requires either 'container_editor_id' or 'container_form_id'")

    log_path_raw = raw.get("log_path")
    return E2EConfig(
        bridge_host=str(raw.get("bridge_host", "127.0.0.1")),
        bridge_port=int(raw.get("bridge_port", 8765)),
        neuro_host=str(raw.get("neuro_host", "127.0.0.1")),
        neuro_port=int(raw.get("neuro_port", 8766)),
        log_path=Path(log_path_raw) if log_path_raw else None,
        looting=LootingFixtureConfig(
            base_save=str(looting_raw["base_save"]),
            container_name=str(looting_raw["container_name"]),
            container_editor_id=str(container_editor_id) if container_editor_id else None,
            container_form_id=str(container_form_id) if container_form_id else None,
            primary_item=read_item("primary_item"),
            secondary_item=read_item("secondary_item"),
            stacked_count=int(looting_raw.get("stacked_count", 10)),
            extra_setup_commands=tuple(str(c) for c in looting_raw.get("extra_setup_commands", [])),
        ),
    )
