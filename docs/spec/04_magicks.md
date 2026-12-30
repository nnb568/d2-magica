# Магики Magicka 1: справочник и статус порта

Магик вызывается `Space` при точном совпадении очереди (порядок важен; префиксное дерево `MagickTree`). Названия, индексы и комбинации сверены с `SpellManager.cs` / `Magick.cs`; классы/методы оригинала приведены в примечаниях. Клавиши QWERTY: `Q=Water`, `W=Life`, `E=Shield`, `R=Cold`, `A=Lightning`, `S=Arcane`, `D=Earth`, `F=Fire`; `QF=Steam`, `QR=Ice`.

Статус: **[x]** исполнение в `src/server/spell_executor.cpp`; **[~]** очередь совпадает в `src/core/magicka_core.cpp`, исполнение ещё не реализовано там.

## Базовые Магики (индексы 1–23)

| # | Магик | Последовательность элементов | Клавиши | Instant? | Эффект Magicka 1 | Порт |
| :-: | :-- | :-- | :-- | :-: | :-- | :-: |
| 1 | Revive | Life, Lightning | W-A | Да | Воскрешает ближайшего павшего союзника | [~] |
| 2 | Grease | Water, Earth, Life | Q-D-W | Нет | Лужа `GreaseField`, накладывает Greased (`x4` Burn DPS) | [x] |
| 3 | Haste | Lightning, Arcane, Fire | A-S-F | Да | Временно ускоряет кастера | [x] |
| 4 | Invisibility | Arcane, Shield, Steam, Arcane | S-E-QF-S | Да | Невидимость; сбивается уроном/атакой | [x] |
| 5 | Teleport | Lightning, Arcane, Lightning | A-S-A | Да | Телепорт вперёд по направлению взгляда | [x] |
| 6 | Fear | Cold, Arcane, Shield | R-S-E | Нет | PanicState у врагов вокруг | [x] |
| 7 | Charm | Life, Shield, Earth | W-E-D | Нет | Временно переманивает ближайшего врага | [~] |
| 8 | Thunderbolt (`ThunderB`) | Steam, Lightning, Arcane, Lightning | QF-A-S-A | Нет | Удар с неба по самой высокой цели впереди (~5000 урона) | [x] |
| 9 | Rain | Water, Steam | Q-QF | Нет | Дождь мочит всех и тушит огонь | [x] |
| 10 | Tornado | Earth, Steam, Water, Steam | D-QF-Q-QF | Нет | Блуждающий `TornadoEntity`, подбрасывает юнитов | [x] |
| 11 | Blizzard | Cold, Ice, Cold | R-QR-R | Нет | Метель накладывает Cold, замораживает воду и Wet-цели | [x] |
| 12 | Meteor Shower (`MeteorS`)* | Fire, Earth, Steam, Earth, Fire | F-D-QF-D-F | Нет | Град огненных метеоров по арене | [x] |
| 13 | Conflagration | Steam, Fire, Steam, Fire, Steam | QF-F-QF-F-QF | Нет | Мощная стена/волна огня вперёд | [x] |
| 14 | Thunderstorm (`ThunderS`) | Steam, Steam, Lightning, Arcane, Lightning | QF-QF-A-S-A | Нет | Дождь и случайные Thunderbolt по арене | [x] |
| 15 | Time Warp | Cold, Shield | R-E | Нет | Замедляет время объектов на арене | [~] |
| 16 | Vortex | Ice, Arcane, Ice, Shield, Ice | QR-S-QR-E-QR | Нет | Чёрная дыра затягивает и мгновенно убивает вокруг | [x] |
| 17 | Summon Undead (`SUndead`) | Ice, Earth, Arcane, Cold | QR-D-S-R | Нет | Призывает зомби (`SummonZombie`) | [~] |
| 18 | Summon Elemental (`SElemental`) | Arcane, Shield, Earth, Steam, Arcane | S-E-D-QF-S | Нет | Элементаль принимает стихию первого попавшего заклинания | [~] |
| 19 | Summon Death (`SDeath`) | Arcane, Cold, Ice, Cold, Arcane | S-R-QR-R-S | Нет | Смерть убивает одним ударом цель с минимумом HP, включая кастера | [~] |
| 20 | Summon Phoenix (`SPhoenix`) | Life, Lightning, Fire | W-A-F | Нет | Воскрешает всех союзников огненным взрывом | [~] |
| 21 | Nullify | Arcane, Shield | S-E | Нет | Уничтожает щиты, барьеры, мины, погоду, вихри, активные эффекты | [x] |
| 22 | Corporealize | Arcane, Steam, Lightning, Shield, Arcane | S-QF-A-E-S | Нет | Материализует Ethereal-существ | [~] |
| 23 | Crash To Desktop (`CTD`)* | Lightning, Lightning, Fire, Life | A-A-F-W | Нет | Пасхалка: удаляет случайного юнита (не в vanilla campaign) | [~] |

## Магики DLC/патчей в `Magicka.exe` (индексы 24–34)

| # | Магик | Последовательность элементов | Клавиши | Эффект Magicka 1 | Порт |
| :-: | :-- | :-- | :-- | :-- | :-: |
| 24 | Napalm | Steam, Earth, Life, Fire, Fire | QF-D-W-F-F | Авиаудар напалмом (Vietnam DLC) | [~] |
| 25 | Portal | Steam, Lightning, Shield | QF-A-E | Парные порталы | [~] |
| 26 | Tractor Pull | Earth, Arcane | D-S | Притягивает цель к кастеру | [~] |
| 27 | Propp's Party Plasma | Fire, Steam, Arcane | F-QF-S | Взрывная плазма | [~] |
| 28 | Levitate | Steam, Arcane, Steam | QF-S-QF | Левитация | [~] |
| 29 | Chain Lightning | Lightning, Lightning, Lightning | A-A-A | Цепная молния (`Zap`) | [~] |
| 30 | Confuse | Arcane, Shield, Lightning | S-E-A | Замешательство врагов | [~] |
| 31 | Wave | Earth, Steam, Earth, Steam, Earth | D-QF-D-QF-D | Волна по земле | [~] |
| 32 | Performance Enchantment | Life, Fire, Lightning, Fire, Life | W-F-A-F-W | Усиление характеристик | [~] |
| 33 | Judgement Spray | Ice, Ice, Arcane, Shield | QR-QR-S-E | Поток возмездия | [~] |
| 34 | Amalgameddon | Arcane, Water, Lightning | S-Q-A | Призывает амальгаму; требуется сосуществование Q и A | [~] |

## Дождь, HUD и расхождения источников

- В оригинале `Rain` длится **17.5s**, каждые **0.25s** накладывает Wet/тушит огонь на целях без защиты (`!IsProtectedByShield`); `LightTargetIntensity=0.333`, дождевые струи и SFX `magick_rain`. В порте `handle_magick` (`spell_executor.cpp`) задаёт 17.5s и звук; `tick_weather` с интервалом статуса обрабатывает магический дождь, Thunderstorm и `d2WeatherRaining`. `is_protected_from_rain` (`spell_world.cpp`) учитывает активный Personal Shield, Water Ward и ShieldSphere.
- HUD: при совпадении очереди с Магиком показывать **`[SPACE] <Magick Name>`**. Оригинальная подсказка — имя Магика и Space над курсором/магом; очередь/сопоставление определяются через `MagickTree` (`SpellManager.cs`, `Magick.cs`).
- `SpellManager.VANILLA_CAMPAIGN_MAGICKS=8384510`: в кампании включены 1–11 и 13–22; Meteor Shower (12) и CTD (23) есть в базовой игре как секретные/challenge Магики.
- Разночтения Magickapedia и кода `Magicka.exe`: `Avatar.HandleCombo:1785–1796` при Wet+Lightning наносит `250*0.5*2=250`, чистит только `player.InputQueue`, а не `mSpellQueue`; `SpellManager.TryAddToQueue:660–705` в полной 5-слотовой очереди сначала проверяет Opposites/Revertables/Combinables; `Spell.GetSpellType:161` исключает Steam из Lightning, поэтому Steam+Lightning — Spray.
- В `Character.AddStatusEffect:6330` Greased даёт `iStatusEffect.DPS*=4f`, не x2. `Spell.CalculateDamage:602–603` дважды добавляет Life к ледяным осколкам без Earth. `ShieldSpell.CastSelf:1183–1282` совмещает броню Earth/Ice с Ward нефизических элементов.
