# Урон, статусы и баланс

## 1. Оригинальные формулы Magicka 1 (`Magicka.exe`)

### Базовые константы `Magicka.Defines`

| Элемент | `SPELL_DAMAGE_*` | `SPELL_DAMAGE_SELF_*` | `SPELL_DAMAGE_BARRIER_*` | `STATUS_*_DAMAGE` |
| :-- | --: | --: | --: | --: |
| Earth | 150 | 100 | — | — |
| Ice (`ICEEARTH`) | 180 (`275`) | 120 | 275 | — |
| Lightning | 250 | 80 | 130 | — |
| Arcane | 225 | 200 | 225 | — |
| Life (лечение) | -180 | -180 | -600 (мины) | -80 |
| Fire | 60 | 60 | 225 | 60 |
| Cold | 25 | 25 | — | — |
| Steam | 280 | 80 | 225 | — |
| Water | 0 (толчок `STRENGTH=70`) | 0 | `75*sqrt(W)` (толчок) | — |
| Poison | — | 50 | 225 | 50 |

### Масштабирование

- Обычный урон (`Spell.ScaleAmount`), число слотов `m∈[1..5]`: `Damage=Base*sqrt(m)`; множители: `1.000, 1.414, 1.732, 2.000, 2.236`.
- Earth-проектайл/валун (`Spell.CalculateDamage`, `Projectile Force`): `150*m_Earth² + 275*m_Ice²`; Earth для 1–5 слотов: `150, 600, 1350, 2400, 3750`.
- Ледяные осколки без Earth: `3*m_Ice` снарядов, урон каждого `ScaleAmount(275,Ice)+ScaleAmount(250,Lightning)+ScaleAmount(225,Arcane)+2*ScaleAmount(-180,Life)`; двойное слагаемое Life — особенность/ошибка исходного `Spell.CalculateDamage`.
- `Beam`: базовые Arcane/Life не растут от `sqrt(m)` (`min(1,m)`), пакет `225` / `-180`; длительность `TTL=1+2*(m_Arcane+m_Life)`. Примеси Fire/Cold/Steam/`Lightning*0.5` масштабируются; `Railgun` тик каждые `0.25s`.
- Взрыв: `BlastSize=sqrt(max(m_i)/5)`, `R_Area=10*BlastSize`; для 1–5: `4.47, 6.32, 7.75, 8.94, 10.0` м.
- Пересечение лучей: `Spell.ArcaneMultiplier=3*sqrt(m/5)`. Противоположные элементы (включая Arcane/Life) или `|dirA+dirB|<0.2` взрываются через `0.25s`; иначе сливаются в дочерний луч (глубина до 6).

## 2. Самоудары и снятие статусов (`Avatar.HandleCombo`, `Character.AddStatusEffect`, `Character.InternalDamage`)

- **Wet + Lightning (`A`)**: при `Wet` и без пассивки `Item.PassiveAbilities.WetLightning` элемент отклоняется; `CalculateDamage(Lightning, Self)=250`, затем `*0.5` и `Wet *2` = **250 урона** до резистов/вардов, `ZapFlash` (`LightningZapRenderData`). `Wet` остаётся; очищается `player.InputQueue`, но уже набранный `mSpellQueue` не стирается. Попавшая во время каста молнии Wet-цель ограничивает дальность до `2` и включает `mAllAround` (`LightningSpell.CastUpdate`).
- **Greased + Fire**: попытка набрать Fire мгновенно поджигает кастера; Burning получает `DPS*=4` и снимает Greased. Спрей с Fire также наносит self-урон/поджигает (`SpraySpell.CastForce/CastArea/CastWeapon`).
- Само-очистка в `Character.AddStatusEffect`/`InternalDamage` использует `flag=true`: контрстатус удаляется без обычного self-урона/наложения ответного статуса; пар `drying_steam` длится `0.9s`, проигрывается `STEAM_CUE`.

| Статус кастера | Self-каст для снятия | Результат |
| :-- | :-- | :-- |
| Wet | Fire (любой слот) | Сушка, `drying_steam` `0.9s`, `STEAM_CUE`; без Burning |
| Cold / Chilled | Fire или Steam | Fire снимает Cold без урона; Steam накладывает Steamed, снимающий Cold |
| Frozen | Fire | `Frozen.Mag -= Burning.Mag`; при `<=0` разморозка и сушка `0.9s` |
| Burning | Water, Steam или Cold | Мгновенно гасит без наложения Water/Cold, сушка `0.9s` |
| Greased | Water | Смывает Greased, оставляет Wet |
| Poisoned / Bleeding | Life / Healing | Снимает Poisoned и Bleeding; прямой Life-урон также вычитает `Poisoned.Magnitude` |
| Любые негативные | Self Shield | Блокирует входящие статусы, не очищает уже наложенные |

## 3. Статусы (`StatusEffect.cs`, `Character.cs`)

Максимум `Defines.MAX_STATUS_MAGNITUDE=3.0` (Wet и Steamed: `1.0`). Wet не спадает в `StatusEffect.Update`; `STATUS_WET_TIME=1/30s` задана, но не используется для самостоятельного истечения.

| Статус | Спад Magnitude/с; длительность при Mag 1/3 | Урон/эффект | Взаимодействия |
| :-- | :-- | :-- | :-- |
| **Wet** | `0`; бессрочно до реакции | Lightning по Wet `x2`; Wet запрещает добавить Lightning в очередь | Тушит Burning, смывает Greased; Cold превращает в Frozen |
| **Burning** | `-0.2`; `5s/15s` | DPS разгоняется `+25%/s`, потолок `500*Mag`; высокий стак вызывает Panic | Снимает Cold/Wet, тает Frozen; по Greased `DPS*=4` и снимает Greased |
| **Cold (Chilled)** | `-0.1`; `10s/30s` | Скорость `0.001^Mag*0.667+0.333` (около `33.4%` при Mag≥1) | Тушит Burning; Wet → Frozen Mag=1, снимая Wet и Cold |
| **Frozen** | `-0.25`; `4s/12s` | Полная неподвижность; Earth/Ice/Arcane урон `x3` | Burning уменьшает Mag на `Burning.Mag`; повторный Cold ставит Mag=1 |
| **Greased** | `0`; до смывания/поджога | Burning `x4 DPS` | Water смывает; Wet также смывает |
| **Poisoned** | `0` (либо `-1/s`, если `mEffectStops`); до Life | `mDPS*Mag` (`50/s`), скорость `0.5x`, рвота каждые `3..7s` | Life/Healing снимает; прямой Life-урон вычитает Mag |
| **Healing** | `-1.0`; `1..3s` | лечит `mDPS` (`-80*sqrt(Life)`), прекращается при HP≥MaxHP | Мгновенно снимает Poisoned и Bleeding |
| **Steamed** | `-1.0`; `1s` | `drying_steam` | Снимает Cold |
| **Bleeding** | `0` (либо `-1/s`); до Life | физический DoT `mBleedRate` | Снимается Healing |

## 4. Обратная связь и дождь

- В оригинальной `Magicka.exe` каждый статус имеет 4 канала: **модель/цвет, частицы, SFX, HUD-иконка** (`Character.cs:4788-4932, 6288-6685`, `StatusEffect.cs`, `BuffHolderWidget`). Wet: синий `WetColor`, `statuseffect_wet`, `spell_water_drip`, HUD. Burning: 3 стадии частиц, оранжевый свет, `spell_fire_onfire`, HUD/Panic. Cold: иней/частицы/HUD; Frozen: ледяная глыба и `spell_ice_frozen`; Greased: масляная текстура и иконка.
- `Rain` длится **17.5s**, каждые **0.25s** накладывает Wet и тушит Burning на целях, где `!IsProtectedByShield`; сцена затемняется до `LightTargetIntensity=0.333`, идут струи дождя и амбиент `magick_rain`.

## 5. Баланс порта Diablo II 1.13c

Реализация: `src/server/spell_world.cpp`, `src/server/spell_executor.cpp`.

- Урон врагам: `enemy_damage_scale=0.028*1.073^(lvl-1)` (`lvl` ограничивается 1..99); если уровень недоступен — fallback `clamp(maxHp/1500,0.028,15.0)`.
- Self-урон: `self_damage_scale=clamp(maxHp/1000,0.04,3.0)`; для self-урона и типа юнита player.
- Урон стихиями и прямое Life-лечение в `apply_direct_hit` используют соответствующие scale/multiplier; периодический Healing также масштабируется `80*interval*self_damage_scale(maxHp)`.
- Self Shield/Stone/Ice/IcedEarth HP масштабируются как `500/1500/900/1500 * self_damage_scale`; Personal Shield теряет `shieldMaxHp*0.2/s` (то есть `100*scale HP/s`).
- Friendly Fire включён для AoE, мин, штормов, погоды и self-cast; `apply_direct_hit` ставит `kHitFriendlyFire` для friendly-fire и self попаданий.
- Мины и штормы вооружаются с задержкой **`0.35s`** (`armDelaySec`), чтобы не срабатывали сразу при создании.
