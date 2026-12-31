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
    "sandbag_wall": "000213F2",  # SandbagStraight (93u tall)
    "sandbag_corner": "000213F4",  # Sandbag90degrees (93u tall)
    "static_crate": "000E50A1",  # HVEnclaveContainerStatic (low crate, 32u tall)
    "pillar": "0006B256",  # PedWalkPillar01
    "hall_pillar": "000B39A8",  # EnclaveHallPillar01 (140x140x327u full-height cover)
    "cover_wall": "00146C19",  # NVHDTowerRmWallOnly01a (256x95x256u full-height wall)
    # Armor / equipment (ARMO)
    "leather_armor": "00020423",  # ArmorLeather ("Leather Armor")
    "metal_armor": "0003307F",  # ArmorMetal ("Metal Armor")
    "combat_armor": "00020420",  # ArmorCombat ("Combat Armor")
    # Aid / consumables (ALCH)
    "stimpak": "00015169",  # Stimpak ("Stimpak")
    "nuka_cola": "0001519E",  # NukaCola ("Nuka-Cola")
    "sunset_sarsaparilla": "00103B1E",  # SSBottleFull ("Sunset Sarsaparilla")
    "purified_water": "000151A3",  # WaterPurified ("Purified Water")
    "radaway": "00015167",  # RadAway ("RadAway")
    "rad_x": "00015168",  # RadX ("Rad-X")
    "jet": "00015164",  # Jet ("Jet")
    "buffout": "00015163",  # Buffout ("Buffout")
    "mentats": "00015165",  # Mentats ("Mentats")
    "beer": "00015197",  # Beer ("Beer")
    "whiskey": "00032C75",  # Whiskey ("Whiskey")
    "gecko_steak": "000E2F65",  # NVGeckoSteak ("Gecko Steak")
    "cram": "0008C552",  # Cram ("Cram")
    "pork_n_beans": "0008C55E",  # PorkNBeans ("Pork N' Beans")
    "fancy_lads": "0008C55A",  # FancyLadsSnackCakes ("Fancy Lads Snacks")
    # Misc items (MISC)
    "bobby_pin": "0000000A",  # Lockpick ("Bobby Pin")
    "bottle_cap": "0000000F",  # Caps001 ("Bottle Cap")
    "tin_can": "00022104",  # TinCan01 ("Tin Can")
    "wonderglue": "0002210A",  # WonderGlue ("Wonderglue")
    "duct_tape": "0013B2B2",  # DuctTape ("Duct Tape")
    "wrench": "0005B6D0",  # Wrench01 ("Wrench")
    "pencil": "0005B63C",  # Pencil01 ("Pencil")
    "coffee_mug": "0003406C",  # CoffeeMug01 ("Coffee Mug")
    "prewar_money": "00034067",  # PrewarMoney ("Pre-war Money")
    # Weapons & ammo (WEAP / AMMO)
    "varmint_rifle": "0007EA24",  # WeapNVVarmintRifle ("Varmint Rifle")
    "9mm_pistol": "000E3778",  # WeapNV9mmPistol ("9mm Pistol")
    "10mm_pistol": "0000434F",  # Weap10mmPistol ("10mm Pistol")
    "caravan_shotgun": "000CD53A",  # WeapNVCaravanShotgun ("Caravan Shotgun")
    "revolver_357": "0008F216",  # WeapNV357Revolver (".357 Magnum Revolver")
    "ammo_556": "00004240",  # Ammo556mm ("5.56mm Round")
    "ammo_9mm": "0008ED03",  # Ammo9mm ("9mm Round")
    "ammo_10mm": "00004241",  # Ammo10mm ("10mm Round")
    # Creatures (CREA)
    "gecko": "00167E79",  # VCrTier2GeckoMedNR ("Gecko")
    "mole_rat": "00167E85",  # VCrTier2MoleRatLargeNR ("Mole Rat")
    "radroach": "00167E61",  # VCrTier1RadroachMedNR ("Radroach")
    # Tutorial messages (MESG)
    "tutorial_sneak": "000ABC58",  # CGTutorialSneak ("Tutorial - Sneak")
    "tutorial_vats": "00098747",  # CGTutorialVATS ("VATS")
}

# Verified FalloutNV.esm FULL display names for catalog items used in assertions.
CATALOG_DISPLAY_NAMES: dict[str, str] = {
    "metal_box": "Metal Box",
    "footlocker": "Footlocker",
    "crate": "Crate",
    "leather_armor": "Leather Armor",
    "metal_armor": "Metal Armor",
    "combat_armor": "Combat Armor",
    "stimpak": "Stimpak",
    "nuka_cola": "Nuka-Cola",
    "sunset_sarsaparilla": "Sunset Sarsaparilla",
    "purified_water": "Purified Water",
    "radaway": "RadAway",
    "rad_x": "Rad-X",
    "jet": "Jet",
    "buffout": "Buffout",
    "mentats": "Mentats",
    "beer": "Beer",
    "whiskey": "Whiskey",
    "gecko_steak": "Gecko Steak",
    "cram": "Cram",
    "pork_n_beans": "Pork N' Beans",
    "fancy_lads": "Fancy Lads Snacks",
    "bobby_pin": "Bobby Pin",
    "bottle_cap": "Bottle Cap",
    "tin_can": "Tin Can",
    "wonderglue": "Wonderglue",
    "duct_tape": "Duct Tape",
    "wrench": "Wrench",
    "pencil": "Pencil",
    "coffee_mug": "Coffee Mug",
    "prewar_money": "Pre-war Money",
    "varmint_rifle": "Varmint Rifle",
    "9mm_pistol": "9mm Pistol",
    "10mm_pistol": "10mm Pistol",
    "caravan_shotgun": "Caravan Shotgun",
    "revolver_357": ".357 Magnum Revolver",
    "ammo_556": "5.56mm Round",
    "ammo_9mm": "9mm Round",
    "ammo_10mm": "10mm Round",
    "gecko": "Gecko",
    "mole_rat": "Mole Rat",
    "radroach": "Radroach",
}


def catalog_item(alias: str) -> FixtureItem:
    """Return a FixtureItem for a verified CATALOG alias."""
    key = alias.lower()
    if key not in CATALOG or key not in CATALOG_DISPLAY_NAMES:
        raise KeyError(f"Unknown catalog item alias: {alias!r}")
    return FixtureItem(form_id=CATALOG[key], display_name=CATALOG_DISPLAY_NAMES[key])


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
