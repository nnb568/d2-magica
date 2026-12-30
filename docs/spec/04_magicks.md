# Magicka 1 Magicks: Reference and Port Status

A Magick is invoked with `Space` when the queue matches its exact sequence (order matters; matched via prefix tree `MagickTree`). Names, indices, and combinations are verified against `SpellManager.cs` / `Magick.cs`; original classes/methods are cited in notes. QWERTY keys: `Q=Water`, `W=Life`, `E=Shield`, `R=Cold`, `A=Lightning`, `S=Arcane`, `D=Earth`, `F=Fire`; `QF=Steam`, `QR=Ice`.

Status legend: **[x]** executed in `src/server/spell_executor.cpp`; **[~]** sequence matched in `src/core/magicka_core.cpp`, server execution not yet implemented.

## Base Magicks (Indices 1–23)

| # | Magick | Element Sequence | Hotkeys | Instant? | Magicka 1 Effect | Port |
| :-: | :-- | :-- | :-- | :-: | :-- | :-: |
| 1 | Revive | Life, Lightning | W-A | Yes | Resurrects the nearest fallen ally | [~] |
| 2 | Grease | Water, Earth, Life | Q-D-W | No | Spawns `GreaseField` puddle, applies Greased (`x4` Burn DPS) | [x] |
| 3 | Haste | Lightning, Arcane, Fire | A-S-F | Yes | Temporarily boosts caster movement speed | [x] |
| 4 | Invisibility | Arcane, Shield, Steam, Arcane | S-E-QF-S | Yes | Turns caster invisible; broken by damage/attacks | [x] |
| 5 | Teleport | Lightning, Arcane, Lightning | A-S-A | Yes | Teleports forward along facing direction | [x] |
| 6 | Fear | Cold, Arcane, Shield | R-S-E | No | Inflicts `PanicState` on nearby enemies | [x] |
| 7 | Charm | Life, Shield, Earth | W-E-D | No | Temporarily charms the nearest enemy | [~] |
| 8 | Thunderbolt (`ThunderB`) | Steam, Lightning, Arcane, Lightning | QF-A-S-A | No | Calls lightning from the sky onto the tallest target ahead (~5000 damage) | [x] |
| 9 | Rain | Water, Steam | Q-QF | No | Summons rain that wets everyone and extinguishes fire | [x] |
| 10 | Tornado | Earth, Steam, Water, Steam | D-QF-Q-QF | No | Wandering `TornadoEntity` that flings units | [x] |
| 11 | Blizzard | Cold, Ice, Cold | R-QR-R | No | Snowstorm that applies Cold and freezes water and Wet targets | [x] |
| 12 | Meteor Shower (`MeteorS`)* | Fire, Earth, Steam, Earth, Fire | F-D-QF-D-F | No | Rains fiery meteors across the arena | [x] |
| 13 | Conflagration | Steam, Fire, Steam, Fire, Steam | QF-F-QF-F-QF | No | Massive forward wall/wave of fire | [x] |
| 14 | Thunderstorm (`ThunderS`) | Steam, Steam, Lightning, Arcane, Lightning | QF-QF-A-S-A | No | Rain combined with random Thunderbolts across the arena | [x] |
| 15 | Time Warp | Cold, Shield | R-E | No | Slows down time for objects in the arena | [~] |
| 16 | Vortex | Ice, Arcane, Ice, Shield, Ice | QR-S-QR-E-QR | No | Black hole that pulls in and instantly kills nearby targets | [x] |
| 17 | Summon Undead (`SUndead`) | Ice, Earth, Arcane, Cold | QR-D-S-R | No | Summons zombies (`SummonZombie`) | [~] |
| 18 | Summon Elemental (`SElemental`) | Arcane, Shield, Earth, Steam, Arcane | S-E-D-QF-S | No | Elemental adopts the element of the first spell hitting it | [~] |
| 19 | Summon Death (`SDeath`) | Arcane, Cold, Ice, Cold, Arcane | S-R-QR-R-S | No | Death one-shots the unit with the lowest HP, including the caster | [~] |
| 20 | Summon Phoenix (`SPhoenix`) | Life, Lightning, Fire | W-A-F | No | Resurrects all allies with a fiery explosion | [~] |
| 21 | Nullify | Arcane, Shield | S-E | No | Destroys shields, barriers, mines, weather, vortices, and active effects | [x] |
| 22 | Corporealize | Arcane, Steam, Lightning, Shield, Arcane | S-QF-A-E-S | No | Materializes Ethereal creatures | [~] |
| 23 | Crash To Desktop (`CTD`)* | Lightning, Lightning, Fire, Life | A-A-F-W | No | Easter egg: deletes a random unit (not in vanilla campaign) | [~] |

## DLC / Patch Magicks in `Magicka.exe` (Indices 24–34)

| # | Magick | Element Sequence | Hotkeys | Magicka 1 Effect | Port |
| :-: | :-- | :-- | :-- | :-- | :-: |
| 24 | Napalm | Steam, Earth, Life, Fire, Fire | QF-D-W-F-F | Napalm airstrike (Vietnam DLC) | [~] |
| 25 | Portal | Steam, Lightning, Shield | QF-A-E | Paired portals | [~] |
| 26 | Tractor Pull | Earth, Arcane | D-S | Pulls target toward caster | [~] |
| 27 | Propp's Party Plasma | Fire, Steam, Arcane | F-QF-S | Explosive plasma | [~] |
| 28 | Levitate | Steam, Arcane, Steam | QF-S-QF | Levitation | [~] |
| 29 | Chain Lightning | Lightning, Lightning, Lightning | A-A-A | Chain lightning (`Zap`) | [~] |
| 30 | Confuse | Arcane, Shield, Lightning | S-E-A | Confuses enemies | [~] |
| 31 | Wave | Earth, Steam, Earth, Steam, Earth | D-QF-D-QF-D | Ground shockwave | [~] |
| 32 | Performance Enchantment | Life, Fire, Lightning, Fire, Life | W-F-A-F-W | Stat boost buff | [~] |
| 33 | Judgement Spray | Ice, Ice, Arcane, Shield | QR-QR-S-E | Stream of judgement | [~] |
| 34 | Amalgameddon | Arcane, Water, Lightning | S-Q-A | Summons an amalgam; requires Q and A to coexist | [~] |

## Rain, HUD, and Source Discrepancies

- In the original game, `Rain` lasts **17.5s**, applying Wet and extinguishing fire every **0.25s** on unprotected targets (`!IsProtectedByShield`); `LightTargetIntensity=0.333`, rain streaks, and `magick_rain` SFX. In the port, `handle_magick` (`spell_executor.cpp`) sets 17.5s and plays the sound; `tick_weather` ticks statuses for magic rain, Thunderstorm, and `d2WeatherRaining`. `is_protected_from_rain` (`spell_world.cpp`) checks active Personal Shield, Water Ward, and ShieldSphere.
- HUD: when the queue matches a Magick, display **`[SPACE] <Magick Name>`**. Original prompt shows the Magick name and Space above the cursor/wizard; queue matching is driven by `MagickTree` (`SpellManager.cs`, `Magick.cs`).
- `SpellManager.VANILLA_CAMPAIGN_MAGICKS=8384510`: campaign unlocks 1–11 and 13–22; Meteor Shower (12) and CTD (23) exist in the base game as secret/challenge Magicks.
- Discrepancies between Magickapedia and `Magicka.exe`: `Avatar.HandleCombo:1785–1796` deals `250*0.5*2=250` on Wet+Lightning and clears only `player.InputQueue`, not `mSpellQueue`; `SpellManager.TryAddToQueue:660–705` checks Opposites/Revertables/Combinables on a full 5-slot queue; `Spell.GetSpellType:161` excludes Steam from Lightning, making Steam+Lightning a Spray.
- In `Character.AddStatusEffect:6330`, Greased multiplies `iStatusEffect.DPS*=4f`, not x2. `Spell.CalculateDamage:602–603` adds Life twice to Ice shards without Earth. `ShieldSpell.CastSelf:1183–1282` combines Earth/Ice armor with Wards for non-physical elements.
