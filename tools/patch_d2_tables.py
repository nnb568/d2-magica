#!/usr/bin/env python3
"""Patch the D2 1.13c tables used by the Magicka mod."""

import argparse
import difflib
import json
import shutil
import sys
import tempfile
from pathlib import Path


ROOT = Path(__file__).resolve().parent.parent
DEFAULT_EXCEL_DIR = ROOT / "assets_d2/data/global/excel"
DEFAULT_HEADER = ROOT / "src/shared/magicka_assets.hpp"
DEFAULT_MONSTER_HEADER = ROOT / "src/shared/monster_flags.hpp"
SFX_DIR = ROOT / "assets_d2/data/global/sfx/magicka"

# (template row, custom row, overrides). The first six names already exist in
# the shipped table and keep ids 685..690; the rest are appended afterwards.
MISSILES = (
    ("fireball", "magicka_firebolt", {}),
    ("infernoflame1", "magicka_spray", {"Vel": "18", "MaxVel": "18", "Range": "42"}),
    ("chainlightning", "magicka_lightning", {}),
    ("bonespirit", "magicka_arcane", {}),
    ("glacialspike", "magicka_ice", {}),
    ("moltenboulder", "magicka_earth", {"Vel": "16", "MaxVel": "16", "Range": "55"}),
    ("arcticblast1", "magicka_spray_cold", {"Vel": "18", "MaxVel": "18", "Range": "36"}),
    ("icebolt", "magicka_spray_water", {"Vel": "16", "MaxVel": "16", "Range": "24"}),
    ("twister", "magicka_spray_steam", {"Vel": "16", "MaxVel": "16", "Range": "32"}),
    ("nova", "magicka_nova_lightning", {"Vel": "18", "MaxVel": "18", "Range": "14"}),
    ("frostnova", "magicka_nova_cold", {"Vel": "18", "MaxVel": "18", "Range": "14"}),
    ("firestorm", "magicka_nova_fire", {"Vel": "14", "MaxVel": "14", "Range": "18"}),
    ("holybolt", "magicka_nova_life", {"Vel": "16", "MaxVel": "16", "Range": "16"}),
    ("firewall", "magicka_wall_fire", {"Range": "120"}),
    ("meteor", "magicka_meteor", {}),
    ("blizzard1", "magicka_blizzard", {}),
    ("tornado", "magicka_tornado", {}),
    ("poisonnova", "magicka_nova_poison", {"Vel": "14", "MaxVel": "14", "Range": "18"}),
    ("chargedbolt", "magicka_spark", {"Vel": "14", "MaxVel": "14", "Range": "16"}),
)

# Missiles that must keep their template's client/server behaviour (wall,
# meteor and blizzard drive their own visuals through sub missiles).
SCRIPTED_MISSILES = {"magicka_wall_fire", "magicka_meteor", "magicka_blizzard"}

DAMAGE_COLUMNS = (
    "MinDamage",
    "MaxDamage",
    "SrcDamage",
    "EMin",
    "Emax",
    "EMinLev1",
    "EMinLev2",
    "EMinLev3",
    "EMinLev4",
    "EMinLev5",
    "EMaxLev1",
    "EMaxLev2",
    "EMaxLev3",
    "EMaxLev4",
    "EMaxLev5",
    "MinELev1",
    "MinELev2",
    "MinELev3",
    "MinELev4",
    "MinELev5",
    "MaxELev1",
    "MaxELev2",
    "MaxELev3",
    "MaxELev4",
    "MaxELev5",
) + tuple(f"MinLevDam{level}" for level in range(1, 6)) + tuple(
    f"MaxLevDam{level}" for level in range(1, 6)
)

LINEAR_CLEAR_COLUMNS = (
    "pCltHitFunc",
    "pSrvHitFunc",
    "pSrvDmgFunc",
    "Skill",
    "EType",
    "ExplosionMissile",
    "ClientCol",
    "CollideType",
    "CollideKill",
    "SubMissile1",
    "SubMissile2",
    "SubMissile3",
    "HitSubMissile1",
    "HitSubMissile2",
    "HitSubMissile3",
    "HitSubMissile4",
    "CltSubMissile1",
    "CltSubMissile2",
    "CltSubMissile3",
    "CltHitSubMissile1",
    "CltHitSubMissile2",
    "CltHitSubMissile3",
    "CltHitSubMissile4",
)

SCRIPTED_CLEAR_COLUMNS = (
    "pSrvHitFunc",
    "pSrvDmgFunc",
    "Skill",
    "EType",
    "ExplosionMissile",
    "ClientCol",
) + tuple(f"HitSubMissile{slot}" for slot in range(1, 5)) + tuple(
    f"CltHitSubMissile{slot}" for slot in range(1, 5)
)

MISSILE_SOUND_COLUMNS = ("TravelSound", "HitSound", "ProgSound")

SOUND_PREFIXES = ("Spells_", "UI_ui_element_", "UI_ui_menu_")

SOUND_SETTINGS = {
    "Volume": "235",
    "Group Size": "0",
    "Loop": "0",
    "Fade In": "0",
    "Fade Out": "0",
    "Stop Inst": "0",
    "Reverb": "0",
    "Falloff": "1",
    "Priority": "180",
    "Cache": "1",
    "Tracking": "0",
}

MISSILE_CONSTANTS = (
    ("kMissileFirebolt", "magicka_firebolt"),
    ("kMissileSprayFire", "magicka_spray"),
    ("kMissileLightning", "magicka_lightning"),
    ("kMissileArcane", "magicka_arcane"),
    ("kMissileIce", "magicka_ice"),
    ("kMissileEarth", "magicka_earth"),
    ("kMissileSprayCold", "magicka_spray_cold"),
    ("kMissileSprayWater", "magicka_spray_water"),
    ("kMissileSpraySteam", "magicka_spray_steam"),
    ("kMissileNovaLightning", "magicka_nova_lightning"),
    ("kMissileNovaCold", "magicka_nova_cold"),
    ("kMissileNovaFire", "magicka_nova_fire"),
    ("kMissileNovaLife", "magicka_nova_life"),
    ("kMissileWallFire", "magicka_wall_fire"),
    ("kMissileMeteor", "magicka_meteor"),
    ("kMissileBlizzard", "magicka_blizzard"),
    ("kMissileTornado", "magicka_tornado"),
    ("kMissileNovaPoison", "magicka_nova_poison"),
    ("kMissileSpark", "magicka_spark"),
)

SOUND_CONSTANTS = (
    ("kSfxUiWater", "ui_ui_element_water"),
    ("kSfxUiLife", "ui_ui_element_life"),
    ("kSfxUiShield", "ui_ui_element_shield"),
    ("kSfxUiCold", "ui_ui_element_cold"),
    ("kSfxUiLightning", "ui_ui_element_lightning"),
    ("kSfxUiArcane", "ui_ui_element_arcane"),
    ("kSfxUiEarth", "ui_ui_element_earth"),
    ("kSfxUiFire", "ui_ui_element_fire"),
    ("kSfxWaterDrip", "spells_spell_water_drip"),
    ("kSfxWaterSelf", "spells_spell_water_self"),
    ("kSfxWaterSpray", "spells_spell_water_spray"),
    ("kSfxWaterSprayStart", "spells_spell_water_spray_start"),
    ("kSfxWaterArea", "spells_spell_water_area"),
    ("kSfxSteamSelf", "spells_spell_steam_self"),
    ("kSfxSteamSpray", "spells_spell_steam_spray"),
    ("kSfxSteamSprayStart", "spells_spell_steam_spray_start"),
    ("kSfxSteamArea", "spells_spell_steam_area"),
    ("kSfxFireSelf", "spells_spell_fire_self"),
    ("kSfxFireSpray", "spells_spell_fire_spray"),
    ("kSfxFireSprayStart", "spells_spell_fire_spray_start"),
    ("kSfxFireArea", "spells_spell_fire_area"),
    ("kSfxFireBlast", "spells_spell_fire_blast"),
    ("kSfxFireOnFire", "spells_spell_fire_onfire"),
    ("kSfxColdSelf", "spells_spell_cold_self"),
    ("kSfxColdSpray", "spells_spell_cold_spray"),
    ("kSfxColdSprayStart", "spells_spell_cold_spray_start"),
    ("kSfxColdArea", "spells_spell_cold_area"),
    ("kSfxIceFrozen", "spells_spell_ice_frozen"),
    ("kSfxIceForce", "spells_spell_ice_force"),
    ("kSfxIceArea", "spells_spell_ice_area"),
    ("kSfxIceProjectile", "spells_spell_ice_projectile"),
    ("kSfxEarthForce", "spells_spell_earth_force"),
    ("kSfxEarthArea", "spells_spell_earth_area"),
    ("kSfxEarthBlast", "spells_spell_earth_blast"),
    ("kSfxLightningSelf", "spells_spell_lightning_self"),
    ("kSfxLightningBeam", "spells_spell_lightning_beam"),
    ("kSfxLightningArea", "spells_spell_lightning_area"),
    ("kSfxLightningHit", "spells_spell_lightning_hit"),
    ("kSfxArcaneRay", "spells_spell_arcane_ray_stage1"),
    ("kSfxArcaneRayStart", "spells_spell_arcane_ray_stage1_start"),
    ("kSfxArcaneArea", "spells_spell_arcane_area"),
    ("kSfxArcaneSelf", "spells_spell_arcane_self"),
    ("kSfxLifeRay", "spells_spell_life_ray_stage1"),
    ("kSfxLifeRayStart", "spells_spell_life_ray_stage1_start"),
    ("kSfxLifeArea", "spells_spell_life_area"),
    ("kSfxLifeSelf", "spells_spell_life_self"),
    ("kSfxShield", "spells_spell_shield"),
    ("kSfxShieldSelf", "spells_spell_shield_self"),
    ("kSfxShieldEarth", "spells_spell_shield_self_earth"),
    ("kSfxShieldIce", "spells_spell_shield_self_ice"),
    ("kSfxShieldFire", "spells_spell_shield_self_fire"),
    ("kSfxShieldCold", "spells_spell_shield_self_cold"),
    ("kSfxShieldLightning", "spells_spell_shield_self_lightning"),
    ("kSfxShieldWater", "spells_spell_shield_self_water"),
    ("kSfxShieldSteam", "spells_spell_shield_self_steam"),
    ("kSfxPushForce", "spells_spell_push_force"),
    ("kSfxPushArea", "spells_spell_push_area"),
    ("kSfxPrecharge", "spells_spell_projectile_precharge"),
    ("kSfxChargeLoop", "spells_spell_projectile_charge_loop"),
    ("kSfxMagickRain", "spells_magick_rain"),
    ("kSfxMagickThunderbolt", "spells_magick_thunderbolt"),
    ("kSfxMagickThunderstorm", "spells_magick_thunderstorm"),
    ("kSfxMagickHaste", "spells_magick_haste"),
    ("kSfxMagickTeleport", "spells_magick_teleporta"),
    ("kSfxMagickNullify", "spells_magick_nullify"),
    ("kSfxMagickBlizzard", "spells_magick_blizzard"),
    ("kSfxMagickGrease", "spells_magick_grease"),
    ("kSfxMagickConflagration", "spells_magick_conflagration"),
    ("kSfxMagickMeteor", "spells_magick_meteor_blast"),
    ("kSfxMagickTornado", "spells_magick_tornado"),
    ("kSfxMagickVortex", "spells_magick_vortex"),
    ("kSfxMagickFear", "spells_magick_fear"),
    ("kSfxMagickInvisibility", "spells_magick_invisibility"),
    ("kSfxMagickFail", "spells_magick_fail"),
)


STATE_NAME = "magicka_stone_armor"
STATE_FIELDS = (
    ("nosend", "1"),
    ("colorpri", "60"),
    ("colorshift", "73"),
    ("light-r", "255"),
    ("light-g", "255"),
    ("light-b", "255"),
    ("eol", "0"),
)

MONSTAT_SKIP_PREFIXES = (
    "hire", "golem", "necro", "druid", "valkyrie", "dopplezon", "trap",
    "barricade", "prisondoor", "catapult", "evilhut", "turret", "hydra",
    "rat", "bird", "bug", "scorpion", "fish", "snake", "parrot", "larva",
    "act2guard", "act2hire", "act3hire", "act5barb", "act5hire", "act5pow",
    "rogue1", "rogue2", "rogue3", "roguehire", "navi", "shadow", "familiar",
    "spirit", "vine", "wolf", "bear", "eagle", "twolf", "plaguepoppy",
    "cycleoflife", "bonewall", "boneprison", "gargoyletrap", "evilhole",
    "suckernest", "crownest", "sarcophagus", "maggotegg", "minionspawner",
)

FIRE_ARCHETYPE = (
    "fallen", "fallenshaman", "fetishshaman", "megademon", "venomlord", "imp",
    "suicideminion", "skmage_fire", "doomknight1", "firebeast",
    "councilmember", "bloodlord",
)
COLD_ARCHETYPE = (
    "frozenhorror", "snowyeti", "brute", "skmage_cold", "vampire",
    "clawviper", "reanimatedhorde", "succubuswitch", "iceglobe",
)
LIGHTNING_ARCHETYPE = (
    "bighead", "scarab", "willowisp", "skmage_ltng", "doomknight2",
    "deathmauler", "lightningbeast",
)
POISON_ARCHETYPE = (
    "sandmaggot", "maggotqueen", "maggotbaby", "arach", "mosquito",
    "regurgitator", "putriddefiler", "skmage_pois", "mummy", "unraveler",
    "frogdemon", "tentacle", "baaltentacle", "poisonorb",
)
ETHEREAL_ARCHETYPE = ("wraith", "swarm")
ARMORED_ARCHETYPE = (
    "skeleton", "sk_archer", "bonefetish", "goatman", "blunderbore",
    "siegebeast", "doomknight", "ancientbarb",
)

MONSTER_WATER_PREFIXES = ("frogdemon", "tentacle", "baaltentacle", "slime", "swamp")
MONSTER_ARMORED_PREFIXES = (
    "doomknight", "bloodlord", "blunderbore", "siegebeast", "ancientbarb",
    "skeleton", "bonefetish", "goatman",
)
MONSTER_REGEN_PREFIXES = (
    "brute", "thornhulk", "blunderbore", "fallenshaman", "fetishshaman",
    "unraveler", "snowyeti", "regurgitator",
)

MONSTAT_RESIST_COLUMNS = (
    "ResDm", "ResMa", "ResFi", "ResLi", "ResCo", "ResPo",
)


def _starts_with_any(names, prefixes):
    return any(name.startswith(prefix) for name in names for prefix in prefixes)


def _monster_names(row, id_col, base_col):
    names = [row[id_col].lower()]
    if base_col is not None and row[base_col]:
        names.append(row[base_col].lower())
    return names


def _row_int(row, index):
    value = row[index]
    if not value:
        return 0
    try:
        return int(value)
    except ValueError:
        return 0


def _raise_to(row, index, target):
    current = _row_int(row, index)
    if current < target:
        row[index] = str(target)


def _lower_to(row, index, target):
    current = _row_int(row, index)
    if current > target:
        row[index] = str(target)


def patch_monstats(table):
    id_col = table.column("Id")
    base_col = column_or_none(table, "BaseId")
    hcidx_col = table.column("hcIdx")
    killable_col = table.column("killable")
    align_col = table.column("Align")
    boss_col = column_or_none(table, "boss")
    primeevil_col = column_or_none(table, "primeevil")

    def col(name):
        return table.column(name)

    changed = 0
    for row in table.rows:
        if row[killable_col] != "1":
            continue
        if not row[hcidx_col].isdigit():
            continue
        if row[align_col] == "1":
            continue
        names = _monster_names(row, id_col, base_col)
        if _starts_with_any(names, MONSTAT_SKIP_PREFIXES):
            continue
        before = row[:]

        if _starts_with_any(names, FIRE_ARCHETYPE):
            normal_fi = 35 if _starts_with_any(
                names, ("fallen1", "fallenshaman1")
            ) else 45
            _raise_to(row, col("ResFi"), normal_fi)
            _lower_to(row, col("ResCo"), -40)
            _raise_to(row, col("ResFi(N)"), 60)
            _lower_to(row, col("ResCo(N)"), -35)
            hell_co = col("ResCo(H)")
            if _row_int(row, hell_co) < 50:
                _lower_to(row, hell_co, -25)

        if _starts_with_any(names, COLD_ARCHETYPE):
            normal_co = 35 if _starts_with_any(names, ("brute",)) else 50
            _raise_to(row, col("ResCo"), normal_co)
            _lower_to(row, col("ResFi"), -40)
            _raise_to(row, col("ResCo(N)"), 65)
            _lower_to(row, col("ResFi(N)"), -35)
            hell_fi = col("ResFi(H)")
            if _row_int(row, hell_fi) < 50:
                _lower_to(row, hell_fi, -25)

        if _starts_with_any(names, LIGHTNING_ARCHETYPE):
            _raise_to(row, col("ResLi"), 50)
            _lower_to(row, col("ResDm"), -35)
            _raise_to(row, col("ResLi(N)"), 65)
            _lower_to(row, col("ResDm(N)"), -30)
            hell_dm = col("ResDm(H)")
            if _row_int(row, hell_dm) < 50:
                _lower_to(row, hell_dm, -20)

        if _starts_with_any(names, POISON_ARCHETYPE):
            _raise_to(row, col("ResPo"), 60)
            if _row_int(row, col("ResFi")) <= 0:
                _lower_to(row, col("ResFi"), -35)
            _raise_to(row, col("ResPo(N)"), 75)
            if _row_int(row, col("ResFi(N)")) <= 0:
                _lower_to(row, col("ResFi(N)"), -30)

        if _starts_with_any(names, ETHEREAL_ARCHETYPE):
            _raise_to(row, col("ResDm"), 55)
            _lower_to(row, col("ResMa"), -40)
            _raise_to(row, col("ResDm(N)"), 70)
            _lower_to(row, col("ResMa(N)"), -35)

        if _starts_with_any(names, ARMORED_ARCHETYPE):
            if _row_int(row, col("ResLi")) <= 0:
                _lower_to(row, col("ResLi"), -30)
            if _row_int(row, col("ResLi(N)")) <= 0:
                _lower_to(row, col("ResLi(N)"), -25)

        is_boss = (
            boss_col is not None and row[boss_col] == "1"
        ) or (primeevil_col is not None and row[primeevil_col] == "1")
        if not is_boss:
            for name in MONSTAT_RESIST_COLUMNS:
                index = col(name + "(H)")
                value = row[index]
                if not value:
                    continue
                try:
                    current = int(value)
                except ValueError:
                    continue
                if 100 <= current <= 250:
                    row[index] = "85"

        if row != before:
            changed += 1
    return changed


def _monster_flags_for_row(row, id_col, undead_col, high_undead_col,
                          demon_col, boss_col, primeevil_col, toblock_col,
                          base_col):
    flags = 0
    if undead_col is not None and row[undead_col] == "1":
        flags |= 0x01
    if high_undead_col is not None and row[high_undead_col] == "1":
        flags |= 0x03
    if demon_col is not None and row[demon_col] == "1":
        flags |= 0x04
    if (boss_col is not None and row[boss_col] == "1") or (
        primeevil_col is not None and row[primeevil_col] == "1"
    ):
        flags |= 0x08
    names = _monster_names(row, id_col, base_col)
    if _starts_with_any(names, MONSTER_WATER_PREFIXES):
        flags |= 0x10
    toblock = _row_int(row, toblock_col) if toblock_col is not None else 0
    if toblock >= 20 or _starts_with_any(names, MONSTER_ARMORED_PREFIXES):
        flags |= 0x20
    if _starts_with_any(names, MONSTER_REGEN_PREFIXES):
        flags |= 0x40
    return flags


def _monstats2_metrics(row, columns):
    size_x_col, overlay_height_col, pix_height_col, small_col, large_col = columns

    def parse_int(index, default):
        value = row[index]
        if not value:
            return default
        try:
            return int(value)
        except ValueError:
            return default

    sx = parse_int(size_x_col, 2)
    ovh = parse_int(overlay_height_col, 2)
    ph = parse_int(pix_height_col, 80)
    sm = row[small_col] == "1"
    lg = row[large_col] == "1"

    if ovh >= 4 or (sx >= 3 and ph >= 112):
        size_tier = 3
    elif sx >= 3 or lg or ovh == 3:
        size_tier = 2
    elif sm or ovh <= 1 or ph <= 64:
        size_tier = 0
    else:
        size_tier = 1

    if size_tier == 0:
        radius_x = 13 if sx <= 1 else 16
    elif size_tier == 1:
        radius_x = 22
    elif size_tier == 2:
        radius_x = 34 if sx >= 3 else 30
    else:
        radius_x = 42 if ovh >= 4 else 38

    if ovh <= 1:
        body_h = max(44, min(ph, 62))
    elif ovh == 2:
        body_h = max(66, min(ph, 92))
    elif ovh == 3:
        body_h = max(88, min(ph, 118))
    else:
        body_h = max(106, min(ph, 128))

    return (
        size_tier,
        radius_x,
        round(body_h * 0.44),
        round(body_h * 0.82),
    )


DEFAULT_MONSTER_VISUAL_METRICS = (1, 22, 35, 66)


def build_monster_flags_header(monstats_table, monstats2_table):
    id_col = monstats_table.column("Id")
    base_col = column_or_none(monstats_table, "BaseId")
    hcidx_col = monstats_table.column("hcIdx")
    undead_col = column_or_none(monstats_table, "lUndead")
    high_undead_col = column_or_none(monstats_table, "hUndead")
    demon_col = column_or_none(monstats_table, "demon")
    boss_col = column_or_none(monstats_table, "boss")
    primeevil_col = column_or_none(monstats_table, "primeevil")
    toblock_col = column_or_none(monstats_table, "ToBlock")
    ex_col = column_or_none(monstats_table, "MonStatsEx")

    monstats2_by_id = {}
    if monstats2_table is not None:
        m2_id_col = monstats2_table.column("Id")
        m2_size_x_col = column_or_none(monstats2_table, "SizeX")
        m2_overlay_height_col = column_or_none(monstats2_table, "OverlayHeight")
        m2_pix_height_col = column_or_none(monstats2_table, "pixHeight")
        m2_small_col = column_or_none(monstats2_table, "small")
        m2_large_col = column_or_none(monstats2_table, "large")
        if None not in (
            m2_size_x_col,
            m2_overlay_height_col,
            m2_pix_height_col,
            m2_small_col,
            m2_large_col,
        ):
            for m2_row in monstats2_table.rows:
                key = m2_row[m2_id_col].strip().lower()
                if key:
                    monstats2_by_id[key] = _monstats2_metrics(
                        m2_row,
                        (
                            m2_size_x_col,
                            m2_overlay_height_col,
                            m2_pix_height_col,
                            m2_small_col,
                            m2_large_col,
                        ),
                    )

    rows = [
        row for row in monstats_table.rows if row[hcidx_col].isdigit()
    ]
    max_index = max((int(row[hcidx_col]) for row in rows), default=-1)
    size = max_index + 1
    flags = [0] * size
    metrics = [DEFAULT_MONSTER_VISUAL_METRICS] * size
    for row in rows:
        index = int(row[hcidx_col])
        flags[index] |= _monster_flags_for_row(
            row, id_col, undead_col, high_undead_col, demon_col, boss_col,
            primeevil_col, toblock_col, base_col,
        )
        if ex_col is not None:
            key = row[ex_col].strip().lower()
            if key in monstats2_by_id:
                metrics[index] = monstats2_by_id[key]

    lines = [
        "#pragma once",
        "",
        "#ifndef MAGICKA_SHARED_MONSTER_FLAGS_HPP",
        "#define MAGICKA_SHARED_MONSTER_FLAGS_HPP",
        "",
        "#include <array>",
        "#include <cstddef>",
        "#include <cstdint>",
        "",
        "namespace magicka::assets {",
        "",
        f"constexpr std::size_t kMonsterFlagTableSize = {size};",
        "",
        "constexpr std::uint8_t kMonFlagUndead = 0x01;",
        "constexpr std::uint8_t kMonFlagHighUndead = 0x02;",
        "constexpr std::uint8_t kMonFlagDemon = 0x04;",
        "constexpr std::uint8_t kMonFlagBoss = 0x08;",
        "constexpr std::uint8_t kMonFlagWaterDweller = 0x10;",
        "constexpr std::uint8_t kMonFlagArmoredType = 0x20;",
        "constexpr std::uint8_t kMonFlagRegenBrute = 0x40;",
        "",
        "constexpr std::array<std::uint8_t, kMonsterFlagTableSize> "
        "kMonsterFlags = {",
    ]
    for start in range(0, len(flags), 12):
        chunk = ", ".join(f"0x{value:02X}" for value in flags[start:start + 12])
        lines.append(f"    {chunk},")
    lines.extend(
        [
            "};",
            "",
            "struct MonsterVisualMetrics {",
            "    std::uint8_t sizeTier;",
            "    std::uint8_t radiusX;",
            "    std::uint8_t torsoY;",
            "    std::uint8_t headY;",
            "};",
            "",
            "constexpr std::array<MonsterVisualMetrics, kMonsterFlagTableSize> "
            "kMonsterVisualMetrics = {",
        ]
    )
    for start in range(0, len(metrics), 4):
        chunk = ", ".join(
            "MonsterVisualMetrics{" + ", ".join(str(value) for value in entry) + "}"
            for entry in metrics[start:start + 4]
        )
        lines.append(f"    {chunk},")
    lines.extend(
        [
            "};",
            "",
            "inline MonsterVisualMetrics monster_visual_metrics("
            "std::uint32_t txtFileNo) noexcept {",
            "    return txtFileNo < kMonsterVisualMetrics.size()"
            " ? kMonsterVisualMetrics[txtFileNo]"
            " : MonsterVisualMetrics{1, 22, 35, 66};",
            "}",
            "",
            "inline std::uint8_t monster_flags(std::uint32_t txtFileNo) noexcept {",
            "    return txtFileNo < kMonsterFlags.size() ? kMonsterFlags[txtFileNo] : 0;",
            "}",
            "",
            "} // namespace magicka::assets",
            "",
            "#endif // MAGICKA_SHARED_MONSTER_FLAGS_HPP",
        ]
    )
    return "\n".join(lines) + "\n"


class Table:
    def __init__(self, path):
        self.path = path
        self.original = path.read_bytes()
        if b"\n" in self.original.replace(b"\r\n", b"") or b"\r" in self.original.replace(b"\r\n", b""):
            raise ValueError(f"{path}: expected CRLF line endings")
        self.had_final_crlf = self.original.endswith(b"\r\n")
        lines = self.original.split(b"\r\n")
        if self.had_final_crlf:
            lines.pop()
        if not lines or any(not line for line in lines):
            raise ValueError(f"{path}: empty header or blank table row")

        self.header = lines[0].decode("latin1").split("\t")
        self.rows = [line.decode("latin1").split("\t") for line in lines[1:]]
        self.validate_rows()

    def validate_rows(self):
        for number, row in enumerate(self.rows, start=2):
            if len(row) != len(self.header):
                raise ValueError(
                    f"{self.path}: row {number} has {len(row)} columns; "
                    f"expected {len(self.header)}"
                )

    def column(self, name):
        try:
            return self.header.index(name)
        except ValueError as exc:
            raise ValueError(f"{self.path}: missing column {name!r}") from exc

    def encode(self):
        self.validate_rows()
        for label, cells in [("header", self.header)] + [
            (f"row {number}", row) for number, row in enumerate(self.rows, start=2)
        ]:
            for cell in cells:
                if "\t" in cell or "\r" in cell or "\n" in cell:
                    raise ValueError(
                        f"{self.path}: {label} cell {cell!r} contains a tab or newline"
                    )
        lines = ["\t".join(self.header)]
        lines.extend("\t".join(row) for row in self.rows)
        text = "\r\n".join(lines)
        if self.had_final_crlf:
            text += "\r\n"
        encoded = text.encode("latin1")
        if b"\n" in encoded.replace(b"\r\n", b""):
            raise ValueError(f"{self.path}: encoded table contains a bare LF")
        if b"\r" in encoded.replace(b"\r\n", b""):
            raise ValueError(f"{self.path}: encoded table contains a bare CR")
        if not all(len(row) == len(self.header) for row in self.rows):
            raise ValueError(f"{self.path}: row column count mismatch")
        return encoded


def integer_values(table, column_name):
    column = table.column(column_name)
    values = []
    for row in table.rows:
        if row[column]:
            try:
                values.append(int(row[column]))
            except ValueError as exc:
                raise ValueError(
                    f"{table.path}: invalid {column_name} value {row[column]!r}"
                ) from exc
    return values


def column_or_none(table, name):
    try:
        return table.column(name)
    except ValueError:
        return None


def clear_columns(table, row, names):
    for name in names:
        index = column_or_none(table, name)
        if index is not None:
            row[index] = ""


def patch_missiles(table):
    name_col = table.column("Missile")
    id_col = table.column("Id")
    client_send_col = table.column("ClientSend")
    named_rows = {}
    for row in table.rows:
        name = row[name_col]
        if name in named_rows:
            raise ValueError(f"{table.path}: duplicate missile {name!r}")
        named_rows[name] = row

    templates = {row[name_col]: row for row in table.rows}
    custom_names = {name for _, name, _ in MISSILES}
    base_ids = [
        int(row[id_col])
        for row in table.rows
        if row[name_col] not in custom_names and row[id_col]
    ]
    next_id = max(base_ids, default=-1) + 1

    assigned = []
    for template_name, custom_name, overrides in MISSILES:
        if template_name not in templates:
            raise ValueError(f"{table.path}: missing missile template {template_name!r}")

        template = templates[template_name]
        row = named_rows.get(custom_name)
        if row is None:
            row = template.copy()
            table.rows.append(row)
            named_rows[custom_name] = row
        else:
            # Rebuild from the native template so stray edits (for example a
            # bad CelFile pointing at a single-direction DC6) are undone.
            row[:] = template.copy()

        row[name_col] = custom_name
        row[id_col] = str(next_id)
        row[client_send_col] = "1"
        clear_columns(table, row, DAMAGE_COLUMNS)
        clear_columns(table, row, MISSILE_SOUND_COLUMNS)

        if custom_name in SCRIPTED_MISSILES:
            # Keep the template's client/server drivers and sub missiles;
            # only the hit handling (and its damage) is dropped.
            clear_columns(table, row, SCRIPTED_CLEAR_COLUMNS)
        else:
            row[table.column("pCltDoFunc")] = "1"
            row[table.column("pSrvDoFunc")] = "1"
            clear_columns(table, row, LINEAR_CLEAR_COLUMNS)

        for column_name, value in overrides.items():
            row[table.column(column_name)] = value

        if custom_name == "magicka_meteor":
            row[table.column("Vel")] = "0"
            row[table.column("MaxVel")] = "0"
            row[table.column("Size")] = "1"
            row[table.column("CollideType")] = "0"
            row[table.column("CollideKill")] = "0"
        elif custom_name in ("magicka_nova_lightning", "magicka_nova_cold"):
            row[table.column("Accel")] = ""

        assigned.append((custom_name, next_id))
        next_id += 1
    return assigned


def _sound_sort_key(path: Path) -> tuple[str, int]:
    stem = path.stem.lower()
    if len(stem) > 3 and stem[-3:-1] == "_v" and stem[-1].isdigit():
        return (stem[:-3], int(stem[-1]))
    return (stem, 1)


def patch_sounds(table):
    sound_col = table.column("Sound")
    index_col = table.column("Index")
    filename_col = table.column("FileName")
    group_size_col = column_or_none(table, "Group Size")
    source_files = sorted(
        (
            path
            for path in SFX_DIR.iterdir()
            if path.is_file()
            and path.suffix.lower() == ".wav"
            and path.name.startswith(SOUND_PREFIXES)
        ),
        key=_sound_sort_key,
    )
    if not source_files:
        raise ValueError(f"no Magicka wav files found in {SFX_DIR}")

    manifest_path = SFX_DIR / "sound_manifest.json"
    manifest = {}
    if manifest_path.is_file():
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))

    # Strip previous magicka\ rows so stale or misnamed sounds do not linger
    # and variation groups stay strictly contiguous.
    table.rows = [
        row for row in table.rows if not row[filename_col].lower().startswith("magicka\\")
    ]

    template = next((row for row in table.rows if row[sound_col]), None)
    if template is None:
        raise ValueError(f"{table.path}: no populated sound row to use as a template")

    max_index = max(integer_values(table, "Index"), default=-1)
    next_index = max_index + 1
    added = 0
    sound_id_map = {}
    for wav in source_files:
        sound_name = wav.stem.lower()
        row = template.copy()
        row[sound_col] = sound_name
        row[index_col] = str(next_index)
        next_index += 1
        table.rows.append(row)
        added += 1
        # Paths are relative to data\global\sfx, so the magicka folder must
        # not be repeated here.
        row[filename_col] = f"magicka\\{wav.name}"
        for column_name, value in SOUND_SETTINGS.items():
            index = column_or_none(table, column_name)
            if index is not None:
                row[index] = value
        meta = manifest.get(sound_name, {})
        if group_size_col is not None:
            gsize = int(meta.get("group_size", 0))
            row[group_size_col] = str(gsize if gsize > 1 else 0)
        sound_id_map[sound_name] = int(row[index_col])
    return added, 0, sound_id_map


def patch_states(table):
    name_col = table.column("state")
    id_col = table.column("id")
    row = next(
        (row for row in table.rows if row[name_col] == STATE_NAME),
        None,
    )
    if row is None:
        ids = integer_values(table, "id")
        next_id = max(ids, default=-1) + 1
        row = [""] * len(table.header)
        row[name_col] = STATE_NAME
        row[id_col] = str(next_id)
        table.rows.append(row)
    for column_name, value in STATE_FIELDS:
        row[table.column(column_name)] = value
    return {STATE_NAME: int(row[id_col])}


def patch_charstats(table):
    class_col = table.column("class")
    sorceresses = [row for row in table.rows if row[class_col] == "Sorceress"]
    if len(sorceresses) != 1:
        raise ValueError(f"{table.path}: expected exactly one Sorceress row")

    row = sorceresses[0]
    for name, value in (
        ("int", "50"),
        ("ManaRegen", "240"),
        ("ManaPerLevel", "12"),
        ("ManaPerMagic", "12"),
    ):
        row[table.column(name)] = value
    item_col = table.column("item1")
    if not row[item_col].strip():
        row[item_col] = "sst"


def patch_directory(excel_dir):
    tables = {
        name: Table(excel_dir / name)
        for name in (
            "Missiles.txt",
            "Sounds.txt",
            "CharStats.txt",
            "States.txt",
            "MonStats.txt",
            "MonStats2.txt",
        )
    }
    assignments = patch_missiles(tables["Missiles.txt"])
    added, updated, sound_id_map = patch_sounds(tables["Sounds.txt"])
    patch_charstats(tables["CharStats.txt"])
    state_id_map = patch_states(tables["States.txt"])
    monstats_changed = patch_monstats(tables["MonStats.txt"])
    outputs = {
        table.path: table.encode()
        for name, table in tables.items()
        if name != "MonStats2.txt"
    }
    return (
        outputs,
        assignments,
        (added, updated),
        sound_id_map,
        state_id_map,
        tables["MonStats.txt"],
        tables["MonStats2.txt"],
        monstats_changed,
    )


def build_header(missile_ids, sound_ids, state_ids=None):
    state_ids = state_ids or {}
    lines = [
        "#pragma once",
        "",
        "#ifndef MAGICKA_SHARED_MAGICKA_ASSETS_HPP",
        "#define MAGICKA_SHARED_MAGICKA_ASSETS_HPP",
        "",
        "#include <cstdint>",
        "",
        "namespace magicka::assets {",
        "",
        "// Missile rows patched into data/global/excel/Missiles.txt.",
    ]
    for constant, missile_name in MISSILE_CONSTANTS:
        lines.append(f"constexpr std::int32_t {constant} = {missile_ids[missile_name]};")
    lines.extend(
        [
            "",
            "// Sound rows patched into data/global/excel/Sounds.txt. Unknown",
            "// sounds fall back to 0, which D2 treats as no sound.",
        ]
    )
    for constant, sound_name in SOUND_CONSTANTS:
        lines.append(f"constexpr std::int32_t {constant} = {sound_ids.get(sound_name, 0)};")
    lines.extend(
        [
            "",
            "// State row patched into data/global/excel/States.txt.",
            "constexpr std::int32_t kStateEnemyStoneArmor = "
            f"{state_ids.get(STATE_NAME, 0)};",
            "",
            "} // namespace magicka::assets",
            "",
            "#endif // MAGICKA_SHARED_MAGICKA_ASSETS_HPP",
        ]
    )
    return "\n".join(lines) + "\n"


def display_results(outputs, assignments, sound_counts, original_dir,
                    monstats_changed=0):
    print("Missiles: " + ", ".join(f"{name}={value}" for name, value in assignments))
    added, updated = sound_counts
    print(f"Sounds: added {added}, updated {updated}")
    print(f"MonStats: touched {monstats_changed} rows")
    for path, encoded in outputs.items():
        original = (original_dir / path.name).read_bytes()
        if original == encoded:
            continue
        diff = difflib.unified_diff(
            original.decode("latin1").splitlines(keepends=True),
            encoded.decode("latin1").splitlines(keepends=True),
            fromfile=str(path),
            tofile=str(path),
        )
        sys.stdout.writelines(diff)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--excel-dir", type=Path, default=DEFAULT_EXCEL_DIR)
    parser.add_argument("--header", type=Path, default=DEFAULT_HEADER)
    parser.add_argument(
        "--monster-flags-header",
        type=Path,
        default=DEFAULT_MONSTER_HEADER,
    )
    parser.add_argument(
        "--dry-run",
        action="store_true",
        help="patch a temporary copy and print the proposed table changes",
    )
    args = parser.parse_args()
    excel_dir = args.excel_dir.resolve()
    if not excel_dir.is_dir():
        parser.error(f"Excel directory does not exist: {excel_dir}")
    header_path = args.header.resolve()
    monster_header_path = args.monster_flags_header.resolve()

    if args.dry_run:
        with tempfile.TemporaryDirectory(prefix="patch-d2-tables-") as temporary:
            temp_excel = Path(temporary) / "excel"
            shutil.copytree(excel_dir, temp_excel)
            (
                outputs,
                assignments,
                sound_counts,
                sound_id_map,
                state_id_map,
                monstats_table,
                monstats2_table,
                monstats_changed,
            ) = patch_directory(temp_excel)
            display_results(
                outputs, assignments, sound_counts, excel_dir, monstats_changed
            )
        print(f"Header: would write {header_path}")
        print(f"Monster flags header: would write {monster_header_path}")
    else:
        (
            outputs,
            assignments,
            sound_counts,
            sound_id_map,
            state_id_map,
            monstats_table,
            monstats2_table,
            monstats_changed,
        ) = patch_directory(excel_dir)
        display_results(
            outputs, assignments, sound_counts, excel_dir, monstats_changed
        )
        for path, encoded in outputs.items():
            if path.read_bytes() != encoded:
                path.write_bytes(encoded)
        header_text = build_header(dict(assignments), sound_id_map, state_id_map)
        header_path.parent.mkdir(parents=True, exist_ok=True)
        if not header_path.exists() or header_path.read_text(encoding="utf-8") != header_text:
            header_path.write_text(header_text, encoding="utf-8")
        print(f"Header: wrote {header_path}")
        monster_header_text = build_monster_flags_header(
            monstats_table, monstats2_table
        )
        monster_header_path.parent.mkdir(parents=True, exist_ok=True)
        if (
            not monster_header_path.exists()
            or monster_header_path.read_text(encoding="utf-8")
            != monster_header_text
        ):
            monster_header_path.write_text(monster_header_text, encoding="utf-8")
        print(f"Monster flags header: wrote {monster_header_path}")


if __name__ == "__main__":
    main()
