# Spell Forms and Combinations — Magicka 1

Classes and behavior are verified against `Magicka.exe`; where sources diverge, mechanics, controls, and feedback follow observed original game behavior.

## Form Priority (`Spell.GetSpellType()`)

Evaluated top-to-bottom on the `Spell.Element` bitmask:

| Priority | Condition | `SpellType` | Implementation |
|---:|---|---|---|
| 1 | `Element == Elements.All` | `Magick` | `Magick` / `SpecialAbility` |
| 2 | `Element == Elements.None` (empty queue) | `Push` | `PushSpell` |
| 3 | `(Element & Shield) != 0` | `Shield` | `ShieldSpell` |
| 4 | `(Element & (Earth | Ice)) != 0` | `Projectile` | `ProjectileSpell` |
| 5 | `(Element & (Arcane | Life)) != 0` | `Beam` | `RailGunSpell` / `Railgun` |
| 6 | `(Element & Lightning) != 0 && (Element & Steam) == 0` | `Lightning` | `LightningSpell` |
| 7 | Otherwise (`Fire`, `Cold`, `Water`, `Steam`, `Steam+Lightning`, `Poison`) | `Spray` | `SpraySpell` |

Note: `Steam + Lightning` without `Shield`/`Earth`/`Ice`/`Arcane`/`Life` is specifically `Spray`, not `Lightning` (`Spell.GetSpellType:161`).

## Forms Across All Four Cast Types

Controls: `Force` = RMB; `Area` = `Shift+RMB`; `Self` = MMB; `Weapon` = `Shift+LMB`.

| Form | Force | Area | Self | Weapon |
|---|---|---|---|---|
| **Push** (empty queue) | Knockback cone: `R=10`, angle `π/6`, `t=0.25s`, force `50 + 500*Power` | Circle: `R=3.5`, angle `π`, `t=0.25s`, force `50 + 500*Power` | No effect, `0.4s` animation | No effect, `0.4s` animation |
| **Pure Shield (`E`)** | `ShieldType.DISC`, semicircular front barrier | `ShieldType.SPHERE`, dome; `500 HP`, up to `5000` with Boost | `Personal Shield` (`SelfShieldType.Shield`): `500 HP`, `100 HP/s` decay, absorbs damage and statuses; recasting dismisses it | `ShieldType.WALL`, straight line wall |
| **Shield + Arcane/Life** (no Earth/Ice) | Arc of mines (`SpellMine`) in front, blast `R=3.0` | Ring of mines around the caster | `Elemental Ward`: aura with `Multiplier=0` for `Arcane`/`Life` and additives; `TTL=15+5*maxMag`, `R=1.5*maxMag` | Line of `2 + max(TotalMag*0.5, 1)` mines ahead |
| **Shield + Earth/Ice** (± additives) | Arc of stone/ice walls (`Barrier`, `Solid=true`); additives explode/strike nearby | Ring of stone/ice walls | `Stone Armor` (`1500 HP`) / `Ice Armor` (`900 HP`, spikes `R=3`, `275*mag` piercing) plus simultaneous Ward for all non-physical additives | Line of walls along the strike direction |
| **Shield + status/Lightning** (no Earth/Ice/Arcane/Life) | Arc of elemental storms (`Barrier`, `Solid=false`: fire/cold/steam/lightning/water) | Ring of elemental storms | Removes current `SelfShield` and applies `Elemental Ward` (`Multiplier=0`) for every element in the spell | Line of storms |
| **Projectile** (`Earth`/`Ice` ± additives) | Earth: boulder, `Force=(25+85*Power)*(0.5+0.5/Earth)`, `Mass=1+50*Earth`, additive splash `R=BlastSize*10`. Ice without Earth: `3 * Ice` shards, spread `±(π/4)*(1-Charge)` | `Blast.GroundBlast`, `R=BlastSize*10`: ground slam, Earth knocks down, additive damage | Boulder drops from `Y+8` or ice hail from `Y+10`, `R=6` onto the caster | Ice: `IceBlade`, length `3.75 + 1.25*Ice`, piercing. Earth: `UnderGroundAttack`, ground spikes, speed `40`, range `15`, piercing |
| **Beam** (`Arcane`/`Life` ± additives) | `Railgun`: range `15`, width `0.75`, `TTL=1+2*(Arcane+Life)`, `0.25s` tick, can cross other beams | `Blast.FullBlast`, `R=BlastSize*10`: radial nova (Arcane blasts, Life heals) | Instant damage/healing on self (`TTL=1s`, 1 tick); Life heals, Arcane damages | `ArcaneBlade`: arc slash, `R=1.5+0.5*TotalMag`, angle `0.9π` (`162°`) |
| **Lightning** (Lightning without Steam) | 8 bolts over `1.0s`, `dt=0.125s`, `R=4+(Lightning/5)*4`; each deals `1/8` total damage | 32 radial bolts (`π/4` step) over `1.0s`, `R=2+(Lightning/5)*2`; each deals `1/16` damage | Single instant bolt onto self | Same as Force, originating from weapon tip (`WeaponSource`) |
| **Spray** (`Fire`, `Cold`, `Water`, `Steam`, `Steam+Lightning`) | Cone `mAngle=π/10`, up to `4s`, `R=5+TotalSprayMag`, `0.25s` tick at `0.25x` damage; Water triggers `Electrocute` if applicable | `Blast.FullBlast`, `R=BlastSize*10`: instant radial wave | Spray and statuses on self; reduced damage for Fire/Steam | Sword arc sweep `R=6`, angle `π/2` (`Helper.ArcDamage`) |

Channeled `Beam` and `Spray` require holding RMB, and releasing stops the cast immediately (`CastUpdate:217`); Beam rotates slowly toward the cursor (`oTurnSpeed=0.0325`). `LightningBolt` chains at `4..8m`; frozen targets do not conduct chains, while wet targets take `x2` damage. Dome shields block rain; pressing `Space` near a shield or with a personal shield active performs Boost.

## Personal Shields, Armor, and Wards (`Character+SelfShield`)

| Type | Self Condition | HP | HP/s Decay | Run Speed | Physical Damage (`ModifyDamage`) | Properties |
|---|---|---:|---:|---|---|---|
| Personal Shield | `E` | `500` | `100` | `1.0x` | Absorbs 100% of damage and statuses; physical hits become Knockback | Boostable; recasting Self dismisses it |
| Stone Armor | `E + D` | `1500` | `0` | `0.9 - 0.075*D` | `(Dmg - 10) * (1 - 0.15*D)` | Mass `1001` (knockback immunity); overflow damage passes to health |
| Ice Armor | `E + QR` | `900` | `0` | `0.9 - 0.025*QR` | `(Dmg - 70) * (1 - 0.05*QR)` | Emits spikes on cast (`R=3`, `275*QR`, piercing); takes `*(1 + QR)` Fire damage |
| IcedEarth Armor | `E + D + QR` | `1500` | `0` | `0.9 - 0.075*D - 0.025*QR` | `(Dmg - 70) * (1 - 0.15*D - 0.05*QR)` | Armor + cast spikes + Fire vulnerability |
| Elemental Ward | `E` + element(s) | — | — | — | `Multiplier=0` for warded elements | 100% immunity aura; Earth/Ice armor stacks with Wards for non-physical additives |

`ShieldSpell.CastSelf:1183–1282`: when combining Earth/Ice with a non-physical element (e.g., `E+D+F`), both armor and the Ward are applied simultaneously.

## Magicks and Recipes

For the complete list of recipes and effects of all 34 Magicks, see the [Magicks specification](04_magicks.md).
