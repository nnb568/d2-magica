# Damage, Statuses, and Balance

## 1. Original Magicka 1 Formulas (`Magicka.exe`)

### Base Constants (`Magicka.Defines`)

| Element | `SPELL_DAMAGE_*` | `SPELL_DAMAGE_SELF_*` | `SPELL_DAMAGE_BARRIER_*` | `STATUS_*_DAMAGE` |
| :-- | --: | --: | --: | --: |
| Earth | 150 | 100 | — | — |
| Ice (`ICEEARTH`) | 180 (`275`) | 120 | 275 | — |
| Lightning | 250 | 80 | 130 | — |
| Arcane | 225 | 200 | 225 | — |
| Life (healing) | -180 | -180 | -600 (mines) | -80 |
| Fire | 60 | 60 | 225 | 60 |
| Cold | 25 | 25 | — | — |
| Steam | 280 | 80 | 225 | — |
| Water | 0 (push `STRENGTH=70`) | 0 | `75*sqrt(W)` (push) | — |
| Poison | — | 50 | 225 | 50 |

### Scaling

- Standard damage (`Spell.ScaleAmount`), slot count `m∈[1..5]`: `Damage=Base*sqrt(m)`; multipliers: `1.000, 1.414, 1.732, 2.000, 2.236`.
- Earth projectile/boulder (`Spell.CalculateDamage`, `Projectile Force`): `150*m_Earth² + 275*m_Ice²`; Earth for 1–5 slots: `150, 600, 1350, 2400, 3750`.
- Ice shards without Earth: `3*m_Ice` projectiles, each dealing `ScaleAmount(275,Ice)+ScaleAmount(250,Lightning)+ScaleAmount(225,Arcane)+2*ScaleAmount(-180,Life)`; the doubled Life term is a quirk/bug in original `Spell.CalculateDamage`.
- `Beam`: base Arcane/Life do not scale with `sqrt(m)` (`min(1,m)`), packet `225` / `-180`; duration `TTL=1+2*(m_Arcane+m_Life)`. Additive Fire/Cold/Steam/`Lightning*0.5` do scale; `Railgun` ticks every `0.25s`.
- Blast: `BlastSize=sqrt(max(m_i)/5)`, `R_Area=10*BlastSize`; for 1–5: `4.47, 6.32, 7.75, 8.94, 10.0` m.
- Beam crossing: `Spell.ArcaneMultiplier=3*sqrt(m/5)`. Opposite elements (including Arcane/Life) or `|dirA+dirB|<0.2` explode after `0.25s`; otherwise they merge into a child beam (depth up to 6).

## 2. Self-Hits and Status Cleansing (`Avatar.HandleCombo`, `Character.AddStatusEffect`, `Character.InternalDamage`)

- **Wet + Lightning (`A`)**: while `Wet` and without passive `Item.PassiveAbilities.WetLightning`, queuing Lightning is rejected; `CalculateDamage(Lightning, Self)=250`, then `*0.5` and `Wet *2` = **250 damage** before resists/wards, plus `ZapFlash` (`LightningZapRenderData`). `Wet` remains; `player.InputQueue` is cleared, while already queued `mSpellQueue` is preserved. If a caster becomes Wet during a Lightning cast, range is capped to `2` and `mAllAround` is enabled (`LightningSpell.CastUpdate`).
- **Greased + Fire**: attempting to queue Fire immediately ignites the caster; Burning receives `DPS*=4` and clears Greased. A Fire spray also deals self-damage/ignites (`SpraySpell.CastForce/CastArea/CastWeapon`).
- Self-cleansing in `Character.AddStatusEffect`/`InternalDamage` uses `flag=true`: the counter-status is removed without normal self-damage or applying the counter-status; `drying_steam` lasts `0.9s` and plays `STEAM_CUE`.

| Caster Status | Self-Cast to Cleanse | Result |
| :-- | :-- | :-- |
| Wet | Fire (any slot) | Dries off, `drying_steam` `0.9s`, `STEAM_CUE`; no Burning |
| Cold / Chilled | Fire or Steam | Fire removes Cold without damage; Steam applies Steamed, clearing Cold |
| Frozen | Fire | `Frozen.Mag -= Burning.Mag`; at `<=0`, thaws and dries for `0.9s` |
| Burning | Water, Steam, or Cold | Extinguishes instantly without applying Water/Cold, `0.9s` steam |
| Greased | Water | Washes off Greased, leaves Wet |
| Poisoned / Bleeding | Life / Healing | Removes Poisoned and Bleeding; direct Life damage also subtracts `Poisoned.Magnitude` |
| Any negative status | Self Shield | Blocks incoming statuses, does not cleanse existing ones |

## 3. Status Effects (`StatusEffect.cs`, `Character.cs`)

Cap `Defines.MAX_STATUS_MAGNITUDE=3.0` (Wet and Steamed: `1.0`). Wet does not decay in `StatusEffect.Update`; `STATUS_WET_TIME=1/30s` is defined but unused for automatic expiration.

| Status | Magnitude Decay/s; Duration at Mag 1/3 | Damage / Effect | Interactions |
| :-- | :-- | :-- | :-- |
| **Wet** | `0`; indefinite until reacted | Lightning vs Wet `x2`; Wet prevents queuing Lightning | Extinguishes Burning, washes off Greased; Cold converts into Frozen |
| **Burning** | `-0.2`; `5s/15s` | DPS ramps `+25%/s`, capped at `500*Mag`; high stack triggers Panic | Clears Cold/Wet, melts Frozen; vs Greased `DPS*=4` and clears Greased |
| **Cold (Chilled)** | `-0.1`; `10s/30s` | Speed `0.001^Mag*0.667+0.333` (~`33.4%` at Mag≥1) | Extinguishes Burning; Wet → Frozen Mag=1, clearing Wet and Cold |
| **Frozen** | `-0.25`; `4s/12s` | Total immobilization; Earth/Ice/Arcane damage `x3` | Burning reduces Mag by `Burning.Mag`; additional Cold resets Mag=1 |
| **Greased** | `0`; until washed/ignited | Burning `x4 DPS` | Water washes off; Wet also washes off |
| **Poisoned** | `0` (or `-1/s` if `mEffectStops`); until Life | `mDPS*Mag` (`50/s`), `0.5x` speed, retching every `3..7s` | Cleansed by Life/Healing; direct Life damage subtracts Mag |
| **Healing** | `-1.0`; `1..3s` | Heals `mDPS` (`-80*sqrt(Life)`), stops when HP≥MaxHP | Instantly cleanses Poisoned and Bleeding |
| **Steamed** | `-1.0`; `1s` | `drying_steam` | Clears Cold |
| **Bleeding** | `0` (or `-1/s`); until Life | Physical DoT `mBleedRate` | Cleansed by Healing |

## 4. Feedback and Rain

- In original `Magicka.exe`, every status uses 4 channels: **model/tint, particles, SFX, and HUD icon** (`Character.cs:4788-4932, 6288-6685`, `StatusEffect.cs`, `BuffHolderWidget`). Wet: blue `WetColor`, `statuseffect_wet`, `spell_water_drip`, HUD. Burning: 3 particle stages, orange glow, `spell_fire_onfire`, HUD/Panic. Cold: frost/particles/HUD; Frozen: ice block and `spell_ice_frozen`; Greased: oil texture and icon.
- `Rain` lasts **17.5s**, applying Wet and extinguishing Burning every **0.25s** on targets where `!IsProtectedByShield`; scene darkens to `LightTargetIntensity=0.333`, with rain streaks and `magick_rain` ambient audio.

## 5. Diablo II 1.13c Port Balance

Implementation: `src/server/spell_world.cpp`, `src/server/spell_executor.cpp`.

- Enemy damage: `enemy_damage_scale=0.028*1.058^(lvl-1)` (`lvl` clamped to 1..99; rebalanced from the earlier `1.073` curve to accommodate the upgrade system — see [06_upgrades_and_progression.md](06_upgrades_and_progression.md)); fallback when level is unavailable: `clamp(maxHp/1500,0.028,15.0)`.
- Self-damage: `self_damage_scale=clamp(maxHp/1000,0.04,3.0)`; used for self-damage and player unit type.
- Elemental damage and direct Life healing in `apply_direct_hit` apply the corresponding scale/multiplier; periodic Healing also scales by `80*interval*self_damage_scale(maxHp)`.
- Self Shield/Stone/Ice/IcedEarth HP scale as `500/1500/900/1500 * self_damage_scale`; Personal Shield decays at `shieldMaxHp*0.2/s` (i.e. `100*scale HP/s`).
- Friendly Fire is enabled for AoE, mines, storms, weather, and self-casts; `apply_direct_hit` sets `kHitFriendlyFire` for friendly-fire and self hits.
- Mines and storms arm after a **`0.35s`** delay (`armDelaySec`) so they do not detonate immediately upon spawning.
