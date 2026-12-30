# Elements, Queue, and Controls — Magicka 1

Verified against decompilation of `assets_raw/bin/Magicka.exe`. For mechanics, controls, and feedback, the original game audit takes precedence over Magickapedia.

## Elements (`Magicka.Elements`)

8 basic elements are queued via hotkeys; `Ice` and `Steam` are composite elements; `Poison` is internal (NPCs/staves) and cannot be queued from the keyboard.

| Element | QWERTY | Bitmask | Index | Mask Groups |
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
| Poison | — | `0x400` | 10 | `StatusEffects` (NPCs/staves only) |

Composite masks: `PhysicalElements = Earth | Ice = 0x101`; `Beams = Arcane | Life = 0x060`; `StatusEffects = Water | Cold | Fire | Life | Steam | Poison = 0x64E`; `Instant = Earth | Lightning | Arcane | Life | Ice | Steam = 0x371`; `InstantNonPhysical = Lightning | Arcane | Life | Steam = 0x270`.

## Annihilation and Fusion

### Annihilation (`SpellManager.Opposites`)

When paired in the queue, both elements are removed.

| Pair | Reaction / Notes |
|---|---|
| `Water` ↔ `Lightning` | Annihilation; `Steam` and `Ice` do not annihilate with `Lightning` |
| `Earth` ↔ `Lightning` | Annihilation; `Ice` does not annihilate with `Lightning` |
| `Fire` ↔ `Cold` | Annihilation |
| `Life` ↔ `Arcane` | Annihilation |
| `Shield` ↔ `Shield` | Annihilation; at most one `Shield` can exist in the queue |

`SpellManager.InclusiveOpposites` (used for `Railgun` beam crossing) additionally includes `Fire` ↔ `Water`.

### Fusion / Reversion (`SpellManager.Combinable`, `Revertable`, `Spell.operator +`)

| Operation | Pair | Result | Lightning |
|---|---|---|---|
| Fusion (`Combinable`) | `Water + Fire` | `Steam` (1 slot) | Compatible |
| Fusion (`Combinable`) | `Water + Cold` | `Ice` (1 slot) | Compatible |
| Reversion (`Revertable`) | `Ice + Fire` | `Water` (1 slot) | If already in queue, annihilation only occurs on a subsequent pass |
| Reversion (`Revertable`) | `Steam + Cold` | `Water` (1 slot) | Same as above |

## Five-Slot Queue (`SpellManager.TryAddToQueue`)

`Defines.SPELL_QUECAP = 5`. `FindOpposites`, `FindRevertables`, and `FindCombines` scan right-to-left — from `iLastIndex` down to `0`. Pass order: **annihilation → reversion → fusion**.

```text
function TryAddToQueue(queue, maxCount=5, newSpell):
    if queue.Count < maxCount:
        queue.Add(newSpell)
        // FindOppositesAndCombinables(queue)
        // Pass 1: annihilation (right to left)
        for i = queue.Count - 1 downto 0:
            j = FindOpposites(queue, i - 1, queue[i].Element)
            if j >= 0:
                queue.RemoveAt(j)
                i--
                queue.RemoveAt(i)
        // Pass 2: reversion (right to left)
        for i = queue.Count - 1 downto 0:
            j = FindRevertables(queue, i - 1, queue[i].Element)
            if j >= 0:
                queue[j] = queue[i] + queue[j]   // Ice+Fire->Water, Steam+Cold->Water
                queue.RemoveAt(i)
        // Pass 3: fusion (right to left)
        for i = queue.Count - 1 downto 0:
            j = FindCombines(queue, i - 1, queue[i].Element)
            if j >= 0:
                queue[j] = queue[i] + queue[j]   // Water+Fire->Steam, Water+Cold->Ice
                queue.RemoveAt(i)
    else: // queue is full (5): incoming element can still react
        if (j = FindOpposites(queue, 4, newSpell.Element)) >= 0:
            queue.RemoveAt(j)                    // count becomes 4
        else if (j = FindRevertables(queue, 4, newSpell.Element)) >= 0:
            queue[j] = newSpell + queue[j]       // in-place replacement, count remains 5
        else if (j = FindCombines(queue, 4, newSpell.Element)) >= 0:
            queue[j] = newSpell + queue[j]       // in-place replacement, count remains 5
        // otherwise the new element is ignored
```

Implications: a 6th element is not dropped immediately — reactions are checked against all 5 slots. For example, `Q,Q,Q,Q,Q + F → Q,Q,Q,Q,QF`. When reverting to `Water` while `Lightning` is already queued, both temporarily coexist because the annihilation pass has already completed; they can react on the next addition or on cast via `SpellManager.Combine`.

For each occupied slot, `Avatar.Update:1329` applies a movement speed multiplier:

`SpeedMultiplier *= 1 - (SpellQueue.Count / 5) * 0.6` — `12%` slowdown per slot, up to `-60%`.

## Controls, Lifecycle, and Feedback

States/controllers: `IdleState`, `MoveState`, `ChargeState`, `CastState`, `KeyboardMouseController`. This is a hold-and-release model rather than fire-and-forget.

| Action | Original Input & Mechanics | Feedback |
|---|---|---|
| Queue element | Each press of `Q W E R A S D F` appends an element or triggers a reaction in the queue (up to 5 slots) | Distinct musical/elemental cue `SOUNDS_UI_ELEMENT`; when a Magick recipe matches, displays the Magick name and `Space` prompt above the cursor/wizard |
| Charge (`Earth`, `Ice`, empty `Push`) | Hold RMB: `Power: 0 → 1`, sounds `precharge` → `charge_loop`, turn speed `0.125x`; release fires | Earth: longer hold increases range, velocity, and damage; `Force = 25 + 85*Power`. Ice: `3 * m_Ice` shards, spread narrows from `±45°` uncharged to `0°` at full charge |
| Channeled `Beam` (`Arcane`/`Life` ± additives) | Hold RMB; releasing immediately terminates the beam (`CastUpdate:217`) | Character stands still and turns toward the cursor at `oTurnSpeed = 0.0325`; multi-layered spiral beam, `0.25s` tick, blocked by first enemy/shield/wall; duration `1 + 2*(Arcane+Life)` s |
| Channeled `Spray` (`Water`, `Fire`, `Cold`, `Steam`, `Steam+Lightning`) | Hold RMB; releasing stops the spray | Continuous cone up to `4s`, rapidly growing range (`mRangeMultiplier`), turn speed `0.6`; Water pushes and applies `Wet`, Fire applies `Burning`, Cold applies `Cold`/freezes wet targets (`Frozen`) |
| `Lightning` (`A` without `Steam`) | RMB: 8 bolts over `1.0s` (`0.125s` apart); `Shift+RMB`: 32 radial bolts over `1.0s` | `LightningBolt`: arc acquires a target within `4..8m` and chains recursively; frozen targets do not conduct chains, wet targets take `x2` damage |
| `Shield` (`E` ± additives) | `E+RMB`: forward barrier; `E+Shift+RMB`: surrounding dome (blocks rain); `E+MMB`: personal shield/armor/ward; `E+Arcane/Life`: mines; `E+Earth/Ice`: walls; `E+Fire/Cold/Lightning/Steam`: storms. `Space` near a shield or with personal shield active triggers Boost | Shields, mines, walls, and storms are world objects with HP, collision, and destruction visuals/SFX; Boost repairs/reinforces shields |
| Weapon | Two-step `Shift+LMB` (`Avatar.cs:2100`): with elements queued, the first input imbues the weapon and clears the queue; the next swing unleashes the spell | Blade glows/sparks with the element; swinging releases the wave |

## Discrepancies Between Magickapedia and `Magicka.exe` (Elements/Queue)

1. `Wet + Lightning`: contrary to the wiki, `Avatar.HandleCombo:1785–1796` clears only `player.InputQueue`, not `mSpellQueue`; damage is `250 * 0.5 * 2 = 250`.
2. Full queue: per `SpellManager.TryAddToQueue:660–705`, a 6th element is first checked against `Opposites`, `Revertables`, and `Combinables`.
3. `Steam + Lightning` without `Beam`/`Projectile`/`Shield`: `Spell.GetSpellType:161` excludes Steam from `Lightning`; it resolves as `Spray`, not lightning.
