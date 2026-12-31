"""Declarative runtime SceneBuilder for constructing test levels inside the shared empty-box save.

All catalog FormIDs below were verified directly from FalloutNV.esm (1.4.0.525).
"""

from __future__ import annotations

from dataclasses import dataclass, field
from typing import Any

from tools.e2e.bridge_client import SpawnResponse, TestBridgeClient
from tools.e2e.config import FixtureItem


# Matches dM2NI in libs/nvse/JG/shared/Defines.hpp (1 meter = 69.99125671386719 game units).
UNITS_PER_METER = 69.99125671386719


# Verified FalloutNV.esm base FormIDs keyed by short human-readable names.
CATALOG: dict[str, str] = {
    # Empty containers (CONT, 0 default CNTO items)
    "metal_box": "00096D5E",  # MetalBox01Empty ("Metal Box")
    "footlocker": "0009874E",  # Footlocker01Empty ("Footlocker")
    "crate": "00179B2C",  # NVGSCrateContainerEmpty ("Crate")
    # Cover / obstacle statics (STAT with Havok collision)
    "sandbag_wall": "000213F2",  # SandbagStraight
    "sandbag_corner": "000213F4",  # Sandbag90degrees
    "static_crate": "000E50A1",  # HVEnclaveContainerStatic
    "pillar": "0006B256",  # PedWalkPillar01
    "hall_pillar": "000B39A8",  # EnclaveHallPillar01
    # Items / consumables (ALCH / MISC)
    "stimpak": "00015169",  # Stimpak
    "nuka_cola": "0001519E",  # NukaCola ("Nuka-Cola")
    "sunset_sarsaparilla": "00103B1E",  # SSBottleFull ("Sunset Sarsaparilla")
    "purified_water": "000151A3",  # WaterPurified ("Purified Water")
    "bobby_pin": "0000000A",  # Lockpick ("Bobby Pin")
    "bottle_cap": "0000000F",  # Caps001 ("Bottle Cap")
    # Weapons & ammo (WEAP / AMMO)
    "varmint_rifle": "0007EA24",  # WeapNVVarmintRifle
    "9mm_pistol": "000E3778",  # WeapNV9mmPistol
    "10mm_pistol": "0000434F",  # Weap10mmPistol
    "ammo_556": "00004240",  # Ammo556mm ("5.56mm Round")
    "ammo_9mm": "0008ED03",  # Ammo9mm ("9mm Round")
    "ammo_10mm": "00004241",  # Ammo10mm ("10mm Round")
    # Creatures (CREA)
    "gecko": "00167E79",  # VCrTier2GeckoMedNR ("Gecko")
    "mole_rat": "00167E85",  # VCrTier2MoleRatLargeNR ("Mole Rat")
    "radroach": "00167E61",  # VCrTier1RadroachMedNR ("Radroach")
}


def resolve_form(form_or_alias: str) -> str:
    """Resolve a CATALOG alias to its verified FalloutNV.esm hex FormID, or pass through a raw FormID / Editor ID."""
    return CATALOG.get(form_or_alias.lower(), form_or_alias)


def meters_to_units(meters: float) -> float:
    return float(meters) * UNITS_PER_METER


@dataclass(frozen=True)
class SceneObject:
    """Declarative specification for one dynamically spawned object in a test scene."""

    form: str  # CATALOG alias, hex FormID, or Editor ID
    forward_m: float = 3.0
    right_m: float = 0.0
    up_m: float = 0.0
    yaw_deg: float | None = None
    scale: float | None = None
    alias: str | None = None
    clear_inventory: bool = False
    items: tuple[tuple[str | FixtureItem, int], ...] = field(default_factory=tuple)
    commands: tuple[str, ...] = field(default_factory=tuple)


async def build_scene(
    bridge: TestBridgeClient,
    objects: list[SceneObject],
) -> dict[str, SpawnResponse]:
    """Spawn a list of SceneObjects relative to the player and run their per-object setup commands."""
    spawned_map: dict[str, SpawnResponse] = {}
    for index, obj in enumerate(objects):
        form_id = resolve_form(obj.form)
        spawned = await bridge.spawn(
            form_id,
            forward=meters_to_units(obj.forward_m),
            right=meters_to_units(obj.right_m),
            up=meters_to_units(obj.up_m),
            yaw_deg=obj.yaw_deg,
            scale=obj.scale,
        )

        setup_cmds: list[str | dict[str, Any]] = []
        if obj.clear_inventory:
            setup_cmds.append({"cmd": "removeallitems", "ref": spawned.ref})
        for item_spec, count in obj.items:
            if count <= 0:
                continue
            item_form = item_spec.form_id if isinstance(item_spec, FixtureItem) else resolve_form(item_spec)
            setup_cmds.append({"cmd": f"additem {item_form} {count}", "ref": spawned.ref})
        for raw_cmd in obj.commands:
            setup_cmds.append({"cmd": raw_cmd, "ref": spawned.ref})

        if setup_cmds:
            await bridge.console(setup_cmds)

        key = obj.alias or f"obj_{index}"
        spawned_map[key] = spawned

    return spawned_map
