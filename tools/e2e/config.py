"""Fixture configuration models for Tier 3 E2E tests.

All default FormIDs below were verified directly from FalloutNV.esm:
- 00096D5E: MetalBox01Empty (CONT, 0 default items, display name "Metal Box")
- 00015169: Stimpak (ALCH, display name "Stimpak")
- 0001519E: NukaCola (ALCH, display name "Nuka-Cola")
"""

from __future__ import annotations

from dataclasses import dataclass, field
import json
from pathlib import Path


@dataclass(frozen=True)
class FixtureItem:
    """An item injected into a dynamically spawned container via additem."""

    form_id: str
    display_name: str


DEFAULT_CONTAINER_FORM = "00096D5E"  # MetalBox01Empty ("Metal Box")
DEFAULT_PRIMARY_ITEM = FixtureItem(form_id="00015169", display_name="Stimpak")
DEFAULT_SECONDARY_ITEM = FixtureItem(form_id="0001519E", display_name="Nuka-Cola")


@dataclass(frozen=True)
class LootingFixtureConfig:
    """Tier 3 looting parameters; tests dynamically spawn the chest inside the shared empty box save."""

    container_form: str = DEFAULT_CONTAINER_FORM
    spawn_distance: int = 140  # ~2 m in front of player (69.99 game units/m)
    spawn_direction: int = 0  # 0=front, 1=back, 2=left, 3=right
    primary_item: FixtureItem = field(default_factory=lambda: DEFAULT_PRIMARY_ITEM)
    secondary_item: FixtureItem = field(default_factory=lambda: DEFAULT_SECONDARY_ITEM)
    # Stack size large enough to trigger FNV's QuantityMenu (default threshold in vanilla FNV is >5).
    stacked_count: int = 10
    extra_setup_commands: tuple[str, ...] = ()


@dataclass(frozen=True)
class E2EConfig:
    base_save: str
    bridge_host: str = "127.0.0.1"
    bridge_port: int = 8765
    neuro_host: str = "127.0.0.1"
    neuro_port: int = 8766
    log_path: Path | None = None
    looting: LootingFixtureConfig = field(default_factory=LootingFixtureConfig)


def load_config(path: Path) -> E2EConfig:
    raw = json.loads(path.read_text(encoding="utf-8"))
    looting_raw = raw.get("looting", {})

    def read_item(key: str, default: FixtureItem) -> FixtureItem:
        if key not in looting_raw:
            return default
        entry = looting_raw[key]
        form_id = str(entry["form_id"]).strip()
        display_name = str(entry["display_name"]).strip()
        if not form_id or not display_name:
            raise ValueError(f"looting.{key} requires non-empty form_id and display_name")
        return FixtureItem(form_id=form_id, display_name=display_name)

    base_save = str(raw.get("base_save") or looting_raw.get("base_save") or "").strip()
    if not base_save:
        raise ValueError("Config requires a non-empty 'base_save' (the empty box save name)")

    log_path_raw = raw.get("log_path")
    return E2EConfig(
        base_save=base_save,
        bridge_host=str(raw.get("bridge_host", "127.0.0.1")),
        bridge_port=int(raw.get("bridge_port", 8765)),
        neuro_host=str(raw.get("neuro_host", "127.0.0.1")),
        neuro_port=int(raw.get("neuro_port", 8766)),
        log_path=Path(log_path_raw) if log_path_raw else None,
        looting=LootingFixtureConfig(
            container_form=str(looting_raw.get("container_form", DEFAULT_CONTAINER_FORM)),
            spawn_distance=int(looting_raw.get("spawn_distance", 140)),
            spawn_direction=int(looting_raw.get("spawn_direction", 0)),
            primary_item=read_item("primary_item", DEFAULT_PRIMARY_ITEM),
            secondary_item=read_item("secondary_item", DEFAULT_SECONDARY_ITEM),
            stacked_count=int(looting_raw.get("stacked_count", 10)),
            extra_setup_commands=tuple(str(c) for c in looting_raw.get("extra_setup_commands", [])),
        ),
    )
