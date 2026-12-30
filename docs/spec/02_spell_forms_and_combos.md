# Формы заклинаний и комбинации — Magicka 1

Классы и поведение сверены с `Magicka.exe`; механики, управление и обратная связь при расхождении определяются аудитом оригинальной игры.

## Приоритет формы (`Spell.GetSpellType()`)

Проверки идут сверху вниз по битовой маске `Spell.Element`:

| Приоритет | Условие | `SpellType` | Реализация |
|---:|---|---|---|
| 1 | `Element == Elements.All` | `Magick` | `Magick` / `SpecialAbility` |
| 2 | `Element == Elements.None` (очередь пуста) | `Push` | `PushSpell` |
| 3 | `(Element & Shield) != 0` | `Shield` | `ShieldSpell` |
| 4 | `(Element & (Earth | Ice)) != 0` | `Projectile` | `ProjectileSpell` |
| 5 | `(Element & (Arcane | Life)) != 0` | `Beam` | `RailGunSpell` / `Railgun` |
| 6 | `(Element & Lightning) != 0 && (Element & Steam) == 0` | `Lightning` | `LightningSpell` |
| 7 | Иначе (`Fire`, `Cold`, `Water`, `Steam`, `Steam+Lightning`, `Poison`) | `Spray` | `SpraySpell` |

Важно: `Steam + Lightning` без `Shield`/`Earth`/`Ice`/`Arcane`/`Life` — именно `Spray`, не `Lightning` (`Spell.GetSpellType:161`).

## Формы по четырём типам каста

Клавиши: `Force` = ПКМ; `Area` = `Shift+ПКМ`; `Self` = СКМ; `Weapon` = `Shift+ЛКМ`.

| Форма | Force | Area | Self | Weapon |
|---|---|---|---|---|
| **Push** (пустая очередь) | Конус отталкивания: `R=10`, угол `π/6`, `t=0.25s`, сила `50 + 500*Power` | Круг: `R=3.5`, угол `π`, `t=0.25s`, сила `50 + 500*Power` | Нет эффекта, анимация `0.4s` | Нет эффекта, анимация `0.4s` |
| **Чистый Shield (`E`)** | `ShieldType.DISC`, полукруглый барьер спереди | `ShieldType.SPHERE`, купол; `500 HP`, до `5000` при бусте | `Personal Shield` (`SelfShieldType.Shield`): `500 HP`, спад `100 HP/s`, поглощает урон и статусы; повторный каст снимает | `ShieldType.WALL`, прямая стена по линии |
| **Shield + Arcane/Life** (без Earth/Ice) | Дуга мин (`SpellMine`) перед магом, взрыв `R=3.0` | Кольцо мин вокруг мага | `Elemental Ward`: аура `Multiplier=0` для `Arcane`/`Life` и примесей; `TTL=15+5*maxMag`, `R=1.5*maxMag` | Линия из `2 + max(TotalMag*0.5, 1)` мин впереди |
| **Shield + Earth/Ice** (± примеси) | Дуга каменных/ледяных стен (`Barrier`, `Solid=true`); примеси взрываются/бьют вокруг | Кольцо каменных/ледяных стен | `Stone Armor` (`1500 HP`) / `Ice Armor` (`900 HP`, шипы `R=3`, `275*mag` piercing) и одновременно Ward на все нефизические примеси | Линия стен по направлению удара |
| **Shield + статусы/Lightning** (без Earth/Ice/Arcane/Life) | Дуга элементальных штормов (`Barrier`, `Solid=false`: огонь/холод/пар/молнии/вода) | Кольцо элементальных штормов | Снимает текущий `SelfShield`, накладывает `Elemental Ward` (`Multiplier=0`) каждому элементу заклинания | Линия штормов |
| **Projectile** (`Earth`/`Ice` ± примеси) | Earth: валун, `Force=(25+85*Power)*(0.5+0.5/Earth)`, `Mass=1+50*Earth`, сплеш примесей `R=BlastSize*10`. Ice без Earth: `3 * Ice` шипов, разброс `±(π/4)*(1-Charge)` | `Blast.GroundBlast`, `R=BlastSize*10`: удар по земле, Earth сбивает с ног, урон примесей | Валун падает с `Y+8` или ледяной дождь с `Y+10`, `R=6` на самого кастера | Ice: `IceBlade`, длина `3.75 + 1.25*Ice`, piercing. Earth: `UnderGroundAttack`, шипы по земле, скорость `40`, дальность `15`, piercing |
| **Beam** (`Arcane`/`Life` ± примеси) | `Railgun`: дальность `15`, ширина `0.75`, `TTL=1+2*(Arcane+Life)`, тик `0.25s`, может скрещиваться с лучами | `Blast.FullBlast`, `R=BlastSize*10`: круговая нова (Arcane — взрыв, Life — лечение) | Мгновенный урон/лечение по себе (`TTL=1s`, 1 тик); Life лечит, Arcane бьёт | `ArcaneBlade`: удар дугой, `R=1.5+0.5*TotalMag`, угол `0.9π` (`162°`) |
| **Lightning** (Lightning без Steam) | 8 разрядов за `1.0s`, `dt=0.125s`, `R=4+(Lightning/5)*4`; каждый наносит `1/8` полного урона | 32 разряда по кругу (шаг `π/4`) за `1.0s`, `R=2+(Lightning/5)*2`; каждый наносит `1/16` урона | Один мгновенный разряд в себя | Как Force, источник — конец оружия (`WeaponSource`) |
| **Spray** (`Fire`, `Cold`, `Water`, `Steam`, `Steam+Lightning`) | Конус `mAngle=π/10`, до `4s`, `R=5+TotalSprayMag`, тик `0.25s` по `0.25x` урона; Water вызывает `Electrocute`, если применимо | `Blast.FullBlast`, `R=BlastSize*10`: мгновенная круговая волна | Спрей и статусы на себя; для Fire/Steam урон снижен | Удар дугой меча `R=6`, угол `π/2` (`Helper.ArcDamage`) |

Для поддерживаемых `Beam` и `Spray` удерживается ПКМ, отпускание мгновенно прекращает каст (`CastUpdate:217`); Beam медленно поворачивается за курсором (`oTurnSpeed=0.0325`). LightningBolt цепляется на `4..8m`, замороженные цели не проводят цепь, мокрые получают `x2` урона. Щит-купол защищает от дождя; `Space` рядом со щитом или личным щитом выполняет Boost.

## Личные щиты, броня и Ward (`Character+SelfShield`)

| Тип | Условие Self | HP | Спад HP/s | Скорость бега | Физический урон (`ModifyDamage`) | Свойства |
|---|---|---:|---:|---|---|---|
| Personal Shield | `E` | `500` | `100` | `1.0x` | Поглощает 100% урона и статусов; физические удары становятся Knockback | Можно бустить; повторный Self снимает |
| Stone Armor | `E + D` | `1500` | `0` | `0.9 - 0.075*D` | `(Dmg - 10) * (1 - 0.15*D)` | Масса `1001` (иммунитет к отталкиванию); урон сверх HP проходит в тело |
| Ice Armor | `E + QR` | `900` | `0` | `0.9 - 0.025*QR` | `(Dmg - 70) * (1 - 0.05*QR)` | При касте шипы `R=3`, `275*QR`, piercing; получает `*(1 + QR)` урона от Fire |
| IcedEarth Armor | `E + D + QR` | `1500` | `0` | `0.9 - 0.075*D - 0.025*QR` | `(Dmg - 70) * (1 - 0.15*D - 0.05*QR)` | Броня + шипы при касте + уязвимость к огню |
| Elemental Ward | `E` + элемент(ы) | — | — | — | `Multiplier=0` для защищаемых элементов | Аура 100% иммунитета; броня Earth/Ice совмещается с Ward на нефизические примеси |

`ShieldSpell.CastSelf:1183–1282`: при наличии Earth/Ice и нефизического элемента (например, `E+D+F`) одновременно применяются броня и Ward.

## Магики и рецепты

Полный список рецептов и эффектов 34 Магиков приведён в [спецификации Магиков](04_magicks.md).
