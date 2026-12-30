# Элементы, очередь и управление — Magicka 1

Сверка с декомпиляцией `assets_raw/bin/Magicka.exe`. Для механик, управления и обратной связи аудит оригинальной игры имеет приоритет над Magickapedia.

## Элементы (`Magicka.Elements`)

8 базовых элементов набираются клавишами; `Ice` и `Steam` составные; `Poison` служебный (NPC/посохи), с клавиатуры не набирается.

| Элемент | QWERTY | Битовая маска | Индекс | Группы масок |
|---|---:|---:|---:|---|
| Earth (`Physical`) | `D` | `0x001` | 0 | `Basic`, `Instant`, `InstantPhysical`, `PhysicalElements` |
| Water | `Q` | `0x002` | 1 | `Basic`, `StatusEffects` |
| Cold | `R` | `0x004` | 2 | `Basic`, `StatusEffects` |
| Fire | `F` | `0x008` | 3 | `Basic`, `StatusEffects` |
| Lightning | `A` | `0x010` | 4 | `Basic`, `Defensive`, `Instant`, `InstantPhysical`, `InstantNonPhysical` |
| Arcane | `S` | `0x020` | 5 | `Basic`, `Defensive`, `Instant`, `InstantPhysical`, `InstantNonPhysical`, `ShieldElements`, `Beams` |
| Life | `W` | `0x040` | 6 | `Basic`, `Instant`, `InstantPhysical`, `InstantNonPhysical`, `StatusEffects`, `ShieldElements`, `Beams` |
| Shield | `E` | `0x080` | 7 | `Basic`, `Defensive`, `ShieldElements` |
| Ice | `Q+R` | `0x100` | 8 | `Instant`, `InstantPhysical`, `PhysicalElements` |
| Steam | `Q+F` | `0x200` | 9 | `Instant`, `InstantNonPhysical`, `StatusEffects` |
| Poison | — | `0x400` | 10 | `StatusEffects` (только NPC/посохи) |

Составные маски: `PhysicalElements = Earth | Ice = 0x101`; `Beams = Arcane | Life = 0x060`; `StatusEffects = Water | Cold | Fire | Life | Steam | Poison = 0x64E`; `Instant = Earth | Lightning | Arcane | Life | Ice | Steam = 0x371`; `InstantNonPhysical = Lightning | Arcane | Life | Steam = 0x270`.

## Аннигиляция и слияние

### Аннигиляция (`SpellManager.Opposites`)

При встрече оба элемента удаляются.

| Пара | Реакция / примечание |
|---|---|
| `Water` ↔ `Lightning` | Аннигиляция; `Steam` и `Ice` с `Lightning` не аннигилируют |
| `Earth` ↔ `Lightning` | Аннигиляция; `Ice` с `Lightning` не аннигилирует |
| `Fire` ↔ `Cold` | Аннигиляция |
| `Life` ↔ `Arcane` | Аннигиляция |
| `Shield` ↔ `Shield` | Аннигиляция; максимум один `Shield` в очереди |

`SpellManager.InclusiveOpposites` (пересечение лучей `Railgun`) дополнительно содержит `Fire` ↔ `Water`.

### Слияние / распад (`SpellManager.Combinable`, `Revertable`, `Spell.operator +`)

| Операция | Пара | Результат | Lightning |
|---|---|---|---|
| Слияние (`Combinable`) | `Water + Fire` | `Steam` (1 слот) | Совместим |
| Слияние (`Combinable`) | `Water + Cold` | `Ice` (1 слот) | Совместим |
| Распад (`Revertable`) | `Ice + Fire` | `Water` (1 слот) | Если уже в очереди, аннигиляция только при следующем проходе |
| Распад (`Revertable`) | `Steam + Cold` | `Water` (1 слот) | Аналогично |

## Пять слотов (`SpellManager.TryAddToQueue`)

`Defines.SPELL_QUECAP = 5`. `FindOpposites`, `FindRevertables`, `FindCombines` ищут справа налево — от `iLastIndex` к `0`. Порядок проходов: **аннигиляция → распад → слияние**.

```text
function TryAddToQueue(queue, maxCount=5, newSpell):
    if queue.Count < maxCount:
        queue.Add(newSpell)
        // FindOppositesAndCombinables(queue)
        // Проход 1: аннигиляция (справа налево)
        for i = queue.Count - 1 downto 0:
            j = FindOpposites(queue, i - 1, queue[i].Element)
            if j >= 0:
                queue.RemoveAt(j)
                i--
                queue.RemoveAt(i)
        // Проход 2: распад (справа налево)
        for i = queue.Count - 1 downto 0:
            j = FindRevertables(queue, i - 1, queue[i].Element)
            if j >= 0:
                queue[j] = queue[i] + queue[j]   // Ice+Fire->Water, Steam+Cold->Water
                queue.RemoveAt(i)
        // Проход 3: слияние (справа налево)
        for i = queue.Count - 1 downto 0:
            j = FindCombines(queue, i - 1, queue[i].Element)
            if j >= 0:
                queue[j] = queue[i] + queue[j]   // Water+Fire->Steam, Water+Cold->Ice
                queue.RemoveAt(i)
    else: // очередь полна (5): новый элемент всё ещё может вступить в реакцию
        if (j = FindOpposites(queue, 4, newSpell.Element)) >= 0:
            queue.RemoveAt(j)                    // размер становится 4
        else if (j = FindRevertables(queue, 4, newSpell.Element)) >= 0:
            queue[j] = newSpell + queue[j]       // замена на месте, размер 5
        else if (j = FindCombines(queue, 4, newSpell.Element)) >= 0:
            queue[j] = newSpell + queue[j]       // замена на месте, размер 5
        // иначе новый элемент игнорируется
```

Следствия: шестой элемент не отбрасывается сразу — реакции проверяются против всех пяти слотов. Например, `Q,Q,Q,Q,Q + F → Q,Q,Q,Q,QF`. При распаде в `Water`, если в очереди уже есть `Lightning`, оба временно сосуществуют: проход аннигиляции закончился; реакция возможна при следующем добавлении или касте через `SpellManager.Combine`.

За каждый слот `Avatar.Update:1329` применяет множитель скорости:

`SpeedMultiplier *= 1 - (SpellQueue.Count / 5) * 0.6` — `12%` замедления на слот, максимум `-60%`.

## Управление, цикл и обратная связь

Состояния/контроллеры: `IdleState`, `MoveState`, `ChargeState`, `CastState`, `KeyboardMouseController`. Это модель удержания и отпускания, а не «клик и забыл».

| Действие | Ввод и механика в оригинале | Обратная связь |
|---|---|---|
| Набор элемента | Каждое нажатие `Q W E R A S D F` добавляет элемент/выполняет реакцию в очереди до 5 слотов | Уникальный музыкальный/стихийный звук `SOUNDS_UI_ELEMENT`; при совпадении рецепта над курсором/магом подсказка Магика и кнопки `Space` |
| Заряд (`Earth`, `Ice`, пустой `Push`) | Удерживать ПКМ: `Power: 0 → 1`, звуки `precharge` → `charge_loop`, скорость поворота `0.125x`; отпускание стреляет | Earth: дольше держать — дальше, быстрее и мощнее; `Force = 25 + 85*Power`. Ice: `3 * m_Ice` шипов, разброс от `±45°` без заряда до `0°` при полной зарядке |
| Поддерживаемый `Beam` (`Arcane`/`Life` ± примеси) | Держать ПКМ; отпускание мгновенно обрывает луч (`CastUpdate:217`) | Персонаж стоит, поворот за курсором `oTurnSpeed = 0.0325`; многослойный спиральный луч, тик `0.25s`, блокируется первым врагом/щитом/стеной; длительность `1 + 2*(Arcane+Life)` с |
| Поддерживаемый `Spray` (`Water`, `Fire`, `Cold`, `Steam`, `Steam+Lightning`) | Держать ПКМ; отпускание прекращает спрей | Непрерывный конус до `4s`, быстро растущая дальность (`mRangeMultiplier`), поворот `0.6`; вода отталкивает и накладывает `Wet`, огонь — `Burning`, холод — `Cold`/замораживает мокрых (`Frozen`) |
| `Lightning` (`A` без `Steam`) | ПКМ: 8 разрядов за `1.0s` (`0.125s` между ними); `Shift+ПКМ`: 32 разряда по кругу за `1.0s` | `LightningBolt`: дуга ищет цель в `4..8m`, рекурсивно цепляется к следующим врагам; замороженные не проводят цепь, мокрые получают `x2` урона |
| `Shield` (`E` ± примеси) | `E+ПКМ`: барьер спереди; `E+Shift+ПКМ`: купол вокруг (защищает от дождя); `E+СКМ`: личный щит/броня/иммунитет; `E+Arcane/Life`: мины; `E+Earth/Ice`: стены; `E+Fire/Cold/Lightning/Steam`: штормы. `Space` рядом со щитом или личным щитом — Boost | Щиты, мины, стены и штормы — объекты мира с HP, коллизией, визуальными и звуковыми эффектами разрушения; Boost чинит/усиливает щит |
| Оружие | Двухшаговый ввод `Shift+ЛКМ` (`Avatar.cs:2100`): с элементами в очереди первый шаг зачаровывает меч и очищает очередь; следующий удар выпускает заклинание | Меч светится/искрит стихией; взмах выпускает волну |

## Расхождения Magickapedia и `Magicka.exe` (элементы/очередь)

1. `Wet + Lightning`: вопреки вики, `Avatar.HandleCombo:1785–1796` очищает только `player.InputQueue`, не `mSpellQueue`; урон `250 * 0.5 * 2 = 250`.
2. Полная очередь: согласно `SpellManager.TryAddToQueue:660–705`, шестой элемент сначала проверяется на `Opposites`, `Revertables`, `Combinables`.
3. `Steam + Lightning` без `Beam`/`Projectile`/`Shield`: `Spell.GetSpellType:161` исключает Steam из `Lightning`; это `Spray`, не молния.
