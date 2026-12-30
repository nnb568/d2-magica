# Upgrades and Progression System — Magicka × Diablo II

Design specification for character progression in `d2-magica`. The primary goal is to combine **Magicka 1's freedom of improvisation** with **Diablo II: LoD's long-term ARPG progression and balance (Normal → Nightmare → Hell)**.

---

## 1. Design Pillars and Red Lines

### Magicka Philosophy (Must Not Be Violated)
1. **All 8 basic elements (`Q W E R A S D F`), composite elements (`Steam`, `Ice`), and all 4 cast types (`Force`, `Area`, `Self`, `Weapon`) are unlocked from Level 1.** From the very first minute, the player can compose any elemental combo, dry themselves with Fire, erect a dome, or freeze a wet enemy.
2. **Zero mana lockout and no hard mana gating.** At 0 mana, all elemental spells work freely as in Magicka 1; mana automatically powers `V`-toggled Overcharge and Mana Shield (OFF by default — 0 mana spent while OFF), while short canonical Magicka 1 cast-recovery cooldowns scale with FCR and never block queuing elements.
3. **Combinations are always stronger and more rewarding than mono-spam.** Upgrading a single element must not turn the game into `FFFFF` spam or make status effects (`Wet`, `Frozen`, `Greased`) and multi-element recipes obsolete.
4. **Friendly Fire and self-hits remain intact.** Upgrades do not disable self-damage or remove penalties for `Wet + Lightning` or `Greased + Fire`.

### Diablo II Balance (Must Be Respected)
1. **Tangible power growth from Level 1 → 85+.** Investing points should noticeably enhance the chosen playstyle so Nightmare and Hell feel rewarding and clearable.
2. **D2 point economy.** Uses native skill points (`STAT_NEWSKILLS`): up to **110 points** (98 from levels + 12 from Den of Evil, Radament, and Izual quests across three difficulties; realistically ~35 by the end of Normal, ~69 by the end of Nightmare, ~93 at Hell Baal).
3. **"1-point wonders" principle.** Utility Magicks (`Teleport`, `Rain`, `Nullify`, `Haste`) must work at full strength immediately upon unlocking for 1 point.
4. **Anti-cheese protections for bosses and arenas.** Act bosses cannot be one-shot via `Vortex` / `Summon Death`, and multiple weather cataclysms cannot be stacked simultaneously.
5. **Meaningful D2 loot and stats.** `+Skills`, `FCR`, `+Elemental Damage`, `-Enemy Resist`, `Vitality`, and `Energy` must provide clear value without adding mana costs to base casts: `Energy`/mana fuels `V`-toggled Mana Overcharge and Mana Shield (OFF by default — when OFF, 0 mana is spent on casts, shield sustain, or Mana Shield, letting mana regenerate freely for burst windows against elites/bosses; boosts pure damage/healing/shield HP only, not combat Magicks) with zero OOM lockout.

---

## 2. Point Economy and Auto-Scaling Rebalance

### Adjusting `enemy_damage_scale`
Previously in `src/server/spell_world.cpp`, all level-based damage growth lived inside auto-scaling:
- Previous formula: `0.028 × 1.073^(lvl − 1)` (`10.4×` at lvl 85).

Simply multiplying upgrades (`2.5×–3.3×`) on top of `1.073` would break Nightmare and Hell. Therefore, part of the growth moves from passive auto-scaling into the **upgrade system**:
- **Target baseline:** `enemy_damage_scale(lvl) = 0.028 × 1.058^(lvl − 1)`.

| Level | Old Baseline (`1.073`) | New Baseline (`1.058`, Rank 0) | Specialized Build (with upgrades) | Uninvested Element Share |
|---:|---:|---:|---:|---:|
| 1 | 0.028 | 0.028 | 0.028 (`1.0×`) | 100% |
| 20 | 0.107 | 0.082 | ~0.123 (`1.5×`) | 67% |
| 30 (Normal) | 0.216 | 0.144 | ~0.245 (`1.7×`) | 59% |
| 60 (Nightmare) | 1.790 | 0.779 | ~1.950 (`2.5×`) | 40% |
| 80 (Hell) | 7.330 | 2.407 | ~7.700 (`3.2×`) | 31% |
| 85 (Endgame) | 10.400 | 3.191 | ~10.530 (`3.3×`) | 30% |

**What this achieves:**
- A specialized build hits the same proven D2 damage curve (`~10.5` at lvl 85), while making every invested point **feel** impactful.
- Any **uninvested (Rank 0)** element still retains **30–50% damage** at level 85 (when cast through an upgraded form) and **100% of its status/defensive utility**, ensuring tactical element switching against Hell immunes always stays viable.

### Friendly Fire and Self-Damage Rule
`self_damage_scale = clamp(maxHp / 1000, 0.04, 3.0)` is **NOT multiplied** by damage bonuses from the "Skills" and "Arcanum" tabs (optionally taking at most `15%` of the bonus, never `100%`). Otherwise, at level 80 a stray tick of your own AoE would guarantee a one-shot. `Wet + Lightning` and a boulder dropped on your own head remain lethal, but scaled proportionally to the wizard's own HP.

---

## 3. Progression Window Architecture (3 Tabs)

Opened with `T` (replaces/extends the standard Sorceress skill tree) or `K`, featuring **2 core tabs + 1 bonus tab**:

1. **Tab 1 — "Skills" (Elements & Forms):** all nodes are **unlocked at Level 1 (Rank 0/10)**; points improve damage, durability, and handling.
2. **Tab 2 — "Magicks" (Grimoire):** initially **sealed (0/1)**, unlocked with skill points as level tiers are reached (6 tiers, just like D2); the tab also serves as an interactive recipe reference.
3. **Tab 3 — "Arcanum" (Combo Mastery & Passives):** *(bonus concept)* 6 compact passives (0/5) that mathematically reward multi-element combos, status reactions, and D2 mechanics integration.

---

## 4. Tab 1 — "Skills" (All Unlocked at Level 1)

Split into two horizontal sections: **8 Elements** and **6 Spell Forms**. Any node accepts up to **10 hard points** (no prerequisites and no level requirements).

### Section A: Element Mastery (8 Nodes, Max 10 Ranks)

| Element | Key | Primary Effect per Rank (1..10) | Secondary Effect / Milestone (Rank 5 & 10) |
|---|:-:|---|---|
| **Fire** | `F` | **+8%** Fire damage (`+80%` max) | **+6%/rank** `Burning` DoT damage; contributes `50%` to `Steam` damage |
| **Cold** | `R` | **+8%** Cold damage (`+80%` max) | **+4%/rank** `Cold/Frozen` duration (boss-capped); contributes `50%` to `Ice` |
| **Lightning** | `A` | **+8%** Lightning damage (`+80%` max) | At **Rank 5 and 10**: **+1 extra bounce** on `LightningBolt` chain arcs |
| **Earth** | `D` | **+8%** physical boulder/wall/spike damage (`+80%`) | **+4%/rank** knockback `Force` and stone wall durability |
| **Arcane** | `S` | **+8%** magic damage on beams/mines/blasts (`+80%`) | **+3%/rank** beam-crossing blast multiplier and mine detonation |
| **Water** | `Q` | **+8%/rank** contribution to **composite elements (`Steam`, `Ice`)** | **+5%/rank** `Water` knockback force and water spray range |
| **Life** | `W` | **+8%** direct healing, `Healing` HoT, and `Life` mines (`+80%`) | At **Rank 5+**: instantly cleanses 2 stacks of `Poisoned`/`Bleeding`; *(D2 concept: direct `Life` can deal `50%` magic damage to Undead — optional)* |
| **Shield** | `E` | **+8%** base HP for `Personal Shield`, `Stone/Ice Armor`, dome, walls, and storms (`+80%`) | **+5%/rank** `Boost` repair amount; **+1 s/rank** `Elemental Ward` TTL (100% Ward immunity itself already works at Rank 0) |

#### How Composite Elements (`Steam` and `Ice`) Scale
To avoid redundant nodes and make investing in `Water` genuinely valuable:
- **`Steam` (`Q+F`)** gets: `1 + 0.5 × bonus(Water) + 0.5 × bonus(Fire)` (at 10 Water and 10 Fire = `+80%`, matching basic elements; at 10 Fire and 0 Water = `+40%`).
- **`Ice` (`Q+R`)** gets: `1 + 0.5 × bonus(Water) + 0.5 × bonus(Cold)`.

### Section B: Form Mastery (6 Nodes, Max 10 Ranks)

Upgrading a Form boosts **any** elements cast through it, letting players build around a casting style without giving up elemental flexibility.

| Form | Cast Type | Primary Effect per Rank (1..10) | Handling / QoL (Hard-Capped) |
|---|---|---|---:|
| **Beam** | `Arcane`/`Life` + RMB | **+7%** beam tick damage/healing (`+70%`) | **+4%/rank** turn speed `oTurnSpeed` (up to `+40%`); `+0.2 s/rank` TTL |
| **Projectile** | `Earth`/`Ice` + RMB | **+7%** boulder and ice shard damage (`+70%`) | **−3%/rank** full `Charge` time (up to `−30%`); `+2%/rank` flight speed |
| **Spray** | `Fire`/`Cold`/`Water`/`Steam` + RMB | **+7%** spray damage and power (`+70%`) | **+3%/rank** cone range (up to `+30%`) |
| **Lightning** | `Lightning` + RMB / `Shift+RMB` | **+7%** lightning arc damage (`+70%`) | **+3%/rank** target acquisition range (up to `+30%`) |
| **Area & Traps (`Area`)** | `Shift+RMB`, mines, storms | **+7%** Area wave, mine, and storm damage (`+70%`) | **+2.5%/rank** blast radius (up to `+25%`); **+5%/rank** mine & storm TTL |
| **Weapon Infusion (`Weapon`)** | `Shift+LMB` (`ArcaneBlade`, `IceBlade`, spikes, arc) | **+8%** damage on all weapon casts (`+80%`) | **+3%/rank** blade/arc reach (up to `+30%`) |

### Damage Formula and Soft Points from D2 Gear
- For each element `e` in a spell of form `f`:
  `Damage(e, f) = BaseMagickaDamage(e) × enemy_damage_scale(lvl) × (1 + ElemBonus(e)) × (1 + FormBonus(f)) × (1 + PassiveAndGearBonus)`
- **Soft Points (`+X to All Skills` / `+X to Fire/Cold/Lightning Skills` on D2 gear):**
  - Apply to Tab 1 nodes on top of hard points (full value up to rank 10; **above rank 10, diminishing returns of `+3%` per soft rank**, with no further radius/speed scaling).
  - **Do NOT unlock** sealed Magicks in Tab 2.

---

## 5. Tab 2 — "Magicks" (Grimoire)

### Should Magicks Have Upgradable Stats? Analysis & Recommendation

Choosing between "unlock only" vs. "also rank up Magick stats" is pivotal for balance:
- Giving Magicks 10–20 ranks either **starves the skill point budget** or creates **broken utilities** (permanent Invisibility, absurd Haste speed, endless Meteor Shower).
- Leaving combat Magicks (`Thunderbolt`, `Conflagration`, `Blizzard`, `Meteor Shower`) completely unscaled would make them fall off in Hell.

#### Recommended Solution: **Pure Grimoire (0/1) + Auto-Synergy with Elements**
1. **Every Magick costs exactly 1 skill point to unlock (`0 → 1`)** once its tier's level requirement is met.
2. While a Magick is sealed (`Rank 0`), pressing `Space` on its sequence fails (`kSfxMagickFail`) and the HUD hides the `[SPACE] <Magick>` prompt (the sequence can still be cast as a normal spell via RMB/MMB).
3. **Utility Magicks** (`Teleport`, `Haste`, `Rain`, `Nullify`, `Grease`, `Invisibility`, `Fear`, `Revive`) work at **100% power immediately for 1 point** — classic Diablo II "1-point wonders".
4. **Combat Magicks automatically inherit Element bonuses from Tab 1** (plus base `enemy_damage_scale`), requiring no separate stat ranks:
   - `Thunderbolt`, `Thunderstorm`, `Chain Lightning` → inherit `100%` of `Lightning` bonus
   - `Conflagration`, `Napalm` → `100%` of `Fire` bonus
   - `Blizzard`, `Judgement Spray` → `100%` of `Cold` (+ `Ice` via `Water`)
   - `Meteor Shower` → `50% Fire + 50% Earth`
   - `Tornado`, `Wave` → `50% Earth + 50% Water`
   - `Vortex`, `Propp's Party Plasma` → `100% Arcane`

> [!TIP]
> **Optional "Deep Grimoire (0/3)" Mode (if players want to invest directly into favorite Magicks):**
> If playtesting shows demand for directly upgrading specific Magicks, allow **2 extra ranks (max 3/3)** strictly on selected Magicks with hard caps:
> - **Strictly 1/1 (unlock only):** `Teleport`, `Nullify`, `Revive`, `Corporealize`, `Portal`, `Crash To Desktop`.
> - **Optional 2/3 and 3/3 (examples):** `Haste` (`10 s → 13 s → 16 s`, no extra FRW cap), `Rain` (`17.5 s → 22 s → 26 s`), `Grease` (`R=4 → 5 → 6`, TTL `12 → 16 → 20 s`), `Invisibility` (`12 s → 16 s` + `+25%` first strike out of stealth), `Thunderbolt` (`+20% / +40%` damage and arc radius `4 → 5 → 6`), `Conflagration`/`Blizzard`/`Meteor Shower` (`+20% / +40%` damage, `+15%` duration).
>
> **Recommendation for launch:** ship the **clean 0/1 + Auto-Synergy model** — simpler, fairer to the point budget, and guaranteed not to break D2 balance.

### Magick Unlock Tiers (Paced to Diablo II Acts)

No prerequisite chains are needed (players should not have to buy an unwanted Magick just to reach `Teleport`) — **character level alone** gates each tier, just like D2 skill tree rows.

| Tier (Lvl) | Act (Target) | Base Magicks (Recipe) | Port Status | Synergy / D2 Adaptation |
|---|---|---|---|---|
| **I (Lvl 1)** | Act I (start) | **Haste** (`A-S-F`) | `[x]` | Speed boost `10 s`; does not stack past FRW cap |
| | | **Grease** (`Q-D-W`) | `[x]` | `Greased` puddle (`×4 Burn DPS`, scales with `Fire`) |
| | | **Rain** (`Q-QF`) | `[x]` | Rain `17.5 s` (`Wet` every `0.25 s`, extinguishes fire); 1 active weather at a time |
| | | **Revive** (`W-A`) | `[~]` | In D2 SP resurrects fallen **Mercenary** right in combat (in MP — fallen ally) |
| **II (Lvl 6)** | Act I (Tower/Catacombs) | **Nullify** (`S-E`) | `[x]` | Clears shields, mines, weather, statuses, `Vortex` |
| | | **Fear** (`R-S-E`) | `[x]` | Knocks back/panics enemies; Champions `50%`, Act bosses immune |
| | | **Invisibility** (`S-E-QF-S`) | `[x]` | Stealth `12 s`; broken on attack/damage |
| | | **Charm** (`W-E-D`) | `[~]` | Charms a normal enemy (does not affect Bosses/Uniques) |
| **III (Lvl 12)** | Act II (early) | **Thunderbolt** (`QF-A-S-A`) | `[x]` | `Lightning` synergy; `1.5 s` micro-cooldown against macro spam |
| | | **Blizzard** (`R-QR-R`) | `[x]` | `Cold`/`Ice` synergy; 1 active weather; slow-only on bosses |
| | | **Tornado** (`D-QF-Q-QF`) | `[x]` | `Earth+Water` synergy; up to 2 active tornadoes at once |
| | | **Summon Undead** (`QR-D-S-R`) | `[~]` | Summons up to 3 zombies (cap 3); HP scales with D2 level |
| **IV (Lvl 18)** | Act II–III (Jungle) | **Teleport** (`A-S-A`) | `[x]` | Exact Level 18 unlock like vanilla D2 Sorceress! Short animation tied to FCR breakpoints |
| | | **Conflagration** (`QF-F-QF-F-QF`) | `[x]` | `Fire` synergy; massive forward wall of flame |
| | | **Time Warp** (`R-E`) | `[~]` | Slows enemies/missiles in zone (does not alter game timers; reduced on bosses) |
| | | **Corporealize** (`S-QF-A-E-S`) | `[~]` | In D2 temporarily **strips Physical Immunity** and ethereal ghost state from Wraith/Ghost/Swarm for `10 s`! |
| **V (Lvl 24)** | Act IV | **Thunderstorm** (`QF-QF-A-S-A`) | `[x]` | `Lightning` synergy; rain + random bolts (`15 s`), FF enabled, 1 active weather |
| | | **Summon Elemental** (`S-E-D-QF-S`) | `[~]` | 1 elemental, adopts the element of the first spell hitting it (element synergy) |
| | | **Summon Phoenix** (`W-A-F`) | `[~]` | Fire nova (`Fire`) + resurrects Mercenary/allies |
| **VI (Lvl 30)** | Act V / Nightmare | **Meteor Shower** (`F-D-QF-D-F`) | `[x]` | `Fire+Earth` synergy; 1 active cataclysm, FF enabled |
| | | **Vortex** (`QR-S-QR-E-QR`) | `[x]` | `Arcane` synergy; 1 active vortex. One-shots normal mobs below HP threshold; deals heavy periodic Arcane damage to **Uniques and Bosses** without one-shotting! |
| | | **Summon Death** (`S-R-QR-R-S`) | `[~]` | Cap 1. Executes normal lowest-HP target; on **Bosses** deals a heavy `15%` current-HP hit (capped); **can target the caster** if they have the lowest HP! |

#### DLC Magicks (Indices 24–34, When Implemented) and Secrets
- **Tier II (Lvl 6):** `Tractor Pull` (`D-S`, great tool for Spellblade and trap setups).
- **Tier III (Lvl 12):** `Chain Lightning` (`A-A-A`), `Confuse` (`S-E-A`).
- **Tier IV (Lvl 18):** `Portal` (`QF-A-E`, paired local portals), `Levitate` (`QF-S-QF`, ignore ground puddles/traps), `Propp's Party Plasma` (`F-QF-S`).
- **Tier V (Lvl 24):** `Wave` (`D-QF-D-QF-D`), `Judgement Spray` (`QR-QR-S-E`), `Performance Enchantment` (`W-F-A-F-W`).
- **Tier VI (Lvl 30):** `Napalm` (`QF-D-W-F-F`), `Amalgameddon` (`S-Q-A`).
- **Outside the Tree (Easter Egg):** `Crash To Desktop` (`A-A-F-W`) — unlocked via a secret condition/page; in D2 does NOT crash the client, instead teleports/deletes a random normal mob (with a comedic sound) and does not affect bosses.

> [!NOTE]
> **Bonus Concept — "Magick Tomes" (Magicka 1 Campaign-Style Drops):**
> First kills of Act Bosses (Andariel, Duriel, Mephisto, Diablo, Baal) or completing **Lam Esen's Tome** (Act III) can grant a **"Grimoire Page"** (`+1` free point spendable **only** in the "Magicks" tab). This awards +5..+6 free Magicks per difficulty, preserving the discovery feel of Magicka 1 tomes without forcing players to trade core damage for fun utilities like `Grease` or `Tornado`!

---

## 6. Tab 3 — "Arcanum" (Bonus Concept: Combo Mastery & Passives)

This tab solves the key structural tensions between Magicka and Diablo II: **anti-mono-spam**, **Hell resistances**, **queue movement penalty**, **Friendly Fire survivability**, and **`Energy` relevance**.

All 6 nodes are available early (or with low Lvl 6/12 gates), max **5 ranks** each:

| Passive (0/5) | Min Lvl | Effect per Rank (1..5) | Purpose (Balance & Philosophy) |
|---|---:|---|---|
| **Elemental Convergence** | 1 | A spell containing `k ≥ 2` **distinct** elements gains **−2% enemy resistance per rank for each element beyond the first** (at Rank 5: 2 elements = `−10%`, 3 elements = `−20%`, 4 elements = `−30%`). Against full immunes (≥100% res), applies at `1/5` effectiveness (like Conviction/Lower Resist) or does not break immunity (configurable). | **Core anti-mono-spam mechanic!** Mathematically rewards multi-element combos (`QF+A+S`, `QR+D+S`) over `FFFFF` and gives an honest tool against Hell resistances. |
| **Catalyst Mastery** | 1 | **+6%/rank** (`+30%` max) bonus status-reaction damage (`Wet → Lightning`, `Frozen → Earth/Ice/Arcane`, `Greased → Fire`); **+5%/rank** `Cold/Frozen` duration on Champions. | Reinforces Magicka's tactical setup → finisher gameplay. |
| **Swift Invocation** | 6 | Reduces per-slot queue movement penalty by **1%/slot per rank**: from `−12%/slot` (max `−60%`) down to **`−7%/slot` (max `−35%`)** at Rank 5. | Preserves the "weight" of a full Magicka queue while making kiting against Extra Fast Hell packs comfortable. |
| **Aegis Reflex** | 6 | When `Personal Shield` / `Stone Armor` / `Ice Armor` breaks, absorbs **15%/rank** (`75%` max) of overkill damage (anti-one-shot protection). Successfully self-cleansing a status (`Fire` on `Wet`, `Water` on `Burn`, `Life` on `Poison`) grants a `2 s` buff of **+10% FRW and −15% incoming damage**. | Rewards active defense and proper Magicka self-cleansing rather than turning off Friendly Fire. |
| **Grimoire Savant** | 12 | **+4%/rank** (`+20%` max) Magick damage and duration *(without adding cast delay/animations that would hurt Magicka responsiveness)*. | Supports builds centered around `Thunderbolt`, `Conflagration`, `Meteor Shower`, and `Vortex`. |
| **Arcane Channeling** | 12 | `V`-toggled Mana Overcharge + Mana Shield (OFF by default; while OFF, 0 mana is spent on casts, shield sustain, or Mana Shield): Overcharge scaling **+8%/rank** (up to **`+56%`** max), **−6%/rank** mana cost, Mana Shield absorbs **20% → 50%** at `1.00 → 0.70` mana/HP. Active from Rank 0, zero OOM lockout at 0 mana; boosts pure damage/healing/shield HP only, not combat Magicks. | Restores value to `Energy` and `+Mana` gear in D2 **without introducing mana costs** or hard lockouts on Magicka spells! |

---

## 7. Integration with Diablo II Stats and Equipment

So classic D2 loot (Shako, Vipermagi, Griffon's Eye, Death's Fathom, Eschuta's Temper, Rainbow Facets, Spirit) works naturally for the Wizard:

| D2 Mechanic | How It Works in `d2-magica` |
|---|---|
| **Vitality** | Raises Max HP → directly increases `Personal Shield`, `Stone/Ice Armor` durability, and `Self-Healing` volume (via `self_damage_scale`). |
| **Strength** | Gear requirements + optional `+0.15%` `Weapon Infusion` (melee) damage per point of STR above base (cap `+25%`). |
| **Dexterity** | Sword/dagger requirements and shield block chance + narrows uncharged ice shard spread (up to `−25%` angle). |
| **Energy / Mana** | `V`-toggled Mana Overcharge on a hyperbolic Max Mana curve (OFF by default; while OFF, 0 mana is spent on casts, shield sustain, or Mana Shield so mana regenerates freely for elite/boss burst windows; while ON, spends proportionally per cast, 0 OOM lockout, damage/healing/shield HP only) + Mana Shield and `PersonalShield` sustain (`−50%` passive decay). |
| **Faster Cast Rate (`FCR`)** | Discrete breakpoints (0 / 10 / 20 / 37 / 63 / 105%): scale canonical Magicka 1 cast-recovery cooldowns via `CastCooldownScale` (`1.00x → 0.75x`), speed up `Charge` buildup (up to `−20%`), shorten Magick cast animation pauses (including `Teleport`), and slightly speed up `Beam` rotation. Does not directly alter the base 25 Hz tick rate to avoid desync. |
| **`+X to All Skills` / `+X to Fire/Cold/Ltng Skills`** | Grant **Soft Points** to matching Tab 1 nodes (`Fire`/`Cold`/`Lightning`, or all Skills for `+All Skills`, with diminishing returns past Rank 10). |
| **`+X% Elem Skill Damage` / `-X% Enemy Resist`** | Read directly on the server via `D2COMMON_GetUnitStat` (`passive_fire/ltng/cold/pois_mastery` = 329..332, `passive_*_pierce` = 333..336) and applied to Magicka elements! |

> [!TIP]
> **Future Idea — "Magicka Staves and Robes" via D2 Unique Items:**
> Selected D2 unique staves/robes could be repurposed for iconic Magicka 1 passives: e.g., a staff with **`WetLightning`** (lets you queue `Lightning` while `Wet` without self-zapping — a classic Magicka trait!), "Robe of Haste" (`+FRW` + reduced queue penalty), or "Staff of War" (`+Weapon Infusion` + `Stone Armor HP`).

---

## 8. Sample Builds and Point Budget Check (Lvl 82, 93 Points)

### 1. "Railgunner" (Classic Combo Beam `QF+A+S`)
- **Tab 1 (Elements, 35):** `Arcane` 10, `Lightning` 10, `Fire` 8, `Water` 7 *(powers up `Steam`!)*.
- **Tab 1 (Forms, 18):** `Beam` 10, `Area & Traps` 8 *(for beam blasts and mines)*.
- **Tab 2 (Magicks, 12):** `Haste`, `Rain`, `Nullify`, `Invisibility`, `Thunderbolt`, `Teleport`, `Time Warp`, `Vortex`, `Conflagration`, `Revive`, `Grease`, `Fear`.
- **Tab 3 (Arcanum, 20):** `Elemental Convergence` 5 (`−20%` res on 3-element `QF+A+S`!), `Catalyst Mastery` 5, `Swift Invocation` 5, `Aegis Reflex` 5.
- **Remainder (8):** `Shield` 8 for Hell survivability. **Total: 93 points.**

### 2. "Stormbringer" (`Rain` → `Lightning` / `Frozen Shatter`)
- **Tab 1 (Elements, 38):** `Lightning` 10 *(+2 chain bounces!)*, `Cold` 10, `Water` 10 *(strong `Ice`)*, `Shield` 8.
- **Tab 1 (Forms, 20):** `Lightning` 10, `Projectile` 10 *(ice shards on `Frozen` deal `×3`!)*.
- **Tab 2 (Magicks, 10):** `Haste`, `Rain`, `Nullify`, `Blizzard`, `Thunderbolt`, `Teleport`, `Thunderstorm`, `Revive`, `Fear`, `Invisibility`.
- **Tab 3 (Arcanum, 25):** `Catalyst Mastery` 5, `Elemental Convergence` 5, `Swift Invocation` 5, `Aegis Reflex` 5, `Grimoire Savant` 5.
- **Total: 93 points.**

### 3. "Cataclysm Artillery" (Boulders `Earth+Fire`, `Grease`, `Meteor Shower`)
- **Tab 1 (Elements, 38):** `Earth` 10, `Fire` 10, `Shield` 10 *(heavy `Stone Armor`)*, `Life` 8.
- **Tab 1 (Forms, 20):** `Projectile` 10 *(fast boulder charge)*, `Area & Traps` 10 *(huge splash and fire storms)*.
- **Tab 2 (Magicks, 12):** `Haste`, `Grease`, `Nullify`, `Tornado`, `Conflagration`, `Teleport`, `Corporealize` *(against Phys-immunes!)*, `Meteor Shower`, `Revive`, `Fear`, `Vortex`, `Summon Phoenix`.
- **Tab 3 (Arcanum, 23):** `Elemental Convergence` 5, `Catalyst Mastery` 5, `Grimoire Savant` 5, `Aegis Reflex` 5, `Arcane Channeling` 3.
- **Total: 93 points.**

### 4. "Battle Mage / Spellblade" (`Stone/Ice Armor` + `Shift+LMB`)
- **Tab 1 (Elements, 40):** `Shield` 10, `Cold` 10, `Water` 10 *(strong `IceBlade` and `Ice Armor`)*, `Arcane` 10 *(`ArcaneBlade`)*.
- **Tab 1 (Forms, 18):** `Weapon Infusion` 10, `Area & Traps` 8.
- **Tab 2 (Magicks, 10):** `Haste`, `Nullify`, `Fear`, `Tractor Pull`, `Teleport`, `Time Warp`, `Corporealize`, `Blizzard`, `Revive`, `Invisibility`.
- **Tab 3 (Arcanum, 25):** `Aegis Reflex` 5, `Elemental Convergence` 5, `Swift Invocation` 5, `Catalyst Mastery` 5, `Arcane Channeling` 5.
- **Total: 93 points.**

---

## 9. Technical Integration in `d2-magica`

To avoid hitting `Skills.txt` binary constraints (rigid 30-skill class grid and risk of conflicting with D2 tables), the system is implemented completely in C++ on top of the existing client ↔ server architecture.

### 1. Pure Core (`src/core/`)
- New `UpgradeProfile` struct (POD, ~64 bytes, no Windows/D2 dependencies):
  - `std::array<std::uint8_t, 8> elementRanks{}` (0..10)
  - `std::array<std::uint8_t, 6> formRanks{}` (0..10)
  - `std::array<std::uint8_t, 6> passiveRanks{}` (0..5)
  - `std::uint64_t unlockedMagicksMask = 0` (bitmask for all 34 Magicks; optionally `std::array<std::uint8_t, 34>` in 0/3 mode)
- Calculation helpers in `src/core/magicka_core.cpp`:
  - `EvaluateUpgradeMultipliers(const UpgradeProfile&, const SpellBlueprint&, SoftSkillBonuses)`
  - `IsMagickUnlocked(const UpgradeProfile&, MagickType)`
  - `MagickRequiredLevel(MagickType)`
  - `QueueSpeedPenaltyPerSlot(const UpgradeProfile&)` (`0.12f - 0.01f * swiftRank`)
- Full unit test coverage in `src/tests/test_core.cpp` (no Wine/D2).

### 2. Synchronization (`src/shared/cast_bridge.hpp`)
- `CastBridge` carries a snapshot of the live `UpgradeProfile` + `unspentSkillPoints` (server to client) and `CommandKind::AllocateUpgrade` / `CommandKind::RespecUpgrades` commands (client to server).
- The client (`input_hook.cpp` + `hud_hook.cpp`) checks `IsMagickUnlocked` before showing the `[SPACE] <Magick>` HUD prompt and on `Space` press. The server (`spell_executor.cpp`) re-validates unlock status and level.

### 3. Server and Persistence (`src/server/`)
- **Skill point currency:** read and deducted directly from native `STAT_NEWSKILLS` (`id = 5`, via `D2COMMON_GetUnitStat` / `D2COMMON_AddUnitStat`). Quest reward points and D2 level-ups are picked up automatically.
- **Progress persistence:** sidecar file `game/save/<CharName>.magicka.json` (schema version + ranks + Magick bitmask). Saved in the `D2GAME_SaveGame` hook (`0x2C830`, already verified in `offsets/d2_113c_verified.md`), loaded on the character's first tick. Leaves the binary `.d2s` format untouched and stays 100% compatible with PlugY.
- **Respec:** reset button inside the Grimoire window (and/or PlugY Respec integration) clears `UpgradeProfile` and refunds spent points to `STAT_NEWSKILLS` with an upper-bound check against character level and quests (anti-dupe safeguard).
- **Combat hooks:**
  - `spell_world.cpp`: updated base `0.028 * pow(1.058, lvl - 1)`, shield HP with `Shield` bonus, `Swift Invocation` inside `update_player_speed`.
  - `spell_executor.cpp`: element/form/passive multipliers in `apply_direct_hit`, element inheritance for combat Magicks in `handle_magick`, reading D2 stats (`passive_*_mastery`, `passive_*_pierce`, `FCR`, `Energy`).
  - `damage_hook.cpp`: overkill damping on shield/armor break (`Aegis Reflex`).

### 4. User Interface (`src/client/`)
- New module `src/client/upgrade_ui.{hpp,cpp}`, invoked from `hud_hook.cpp` (rendering via `D2GFX_DrawRectangle`, `D2GFX_DrawCellContext`, `D2WIN_DrawText`) and `input_hook.cpp` (intercepting mouse clicks and `T`/`K` while the panel is open).
- Reuses existing element icons from `elements.dc6` and VFX atlases; in the "Magicks" tab, displays each recipe directly as a row of mini element icons.
- HUD indicator next to the queue: `[T] +N` whenever the player has unspent skill points.

### 5. Phased Rollout Plan
1. **Phase 1 (Core & Balance):** `UpgradeProfile` in `src/core/`, new `1.058` curve, unit tests in `test_core`, plumbing through `CastBridge`, `.magicka.json` save/load.
2. **Phase 2 (Grimoire UI):** 3-tab panel (`Skills` / `Magicks` / `Arcanum`), `STAT_NEWSKILLS` deduction, Respec, filtering `[SPACE]` by unlocked Magicks.
3. **Phase 3 (Combat Integration):** hook up element/shield/form multipliers, `Elemental Convergence` (pierce), `Catalyst Mastery`, `Swift Invocation`, `Aegis Reflex`, and Magick synergies.
4. **Phase 4 (D2 Depth):** integrate `+Skills` (Soft Points), `FCR`, `Energy`, `passive_*_mastery/pierce`, remaining Magicks (`Revive`, `Corporealize`, `Time Warp`, `Summon*`), and optional "Grimoire Page" drops.
