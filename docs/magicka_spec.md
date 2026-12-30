# Magicka 1 Specification & Diablo II Port

This modular specification documents Magicka 1 combat mechanics (verified against `Magicka.exe`) and their Diablo II: LoD 1.13c port.

| File | Scope | `src/` Files | Implementation Status |
|---|---|---|---|
| [01 — Elements and Controls](spec/01_elements_queue_controls.md) | Elements, queue, reactions, and input | `src/core/magicka_core.{hpp,cpp}`, `src/client/input_hook.cpp` | [~] 5-slot queue, combos, `SpeedMultiplier` −12%/slot penalty, and hold-to-charge/channel are done; cast animations and cursor facing are pending |
| [02 — Spell Forms and Combos](spec/02_spell_forms_and_combos.md) | `SpellType`, cast types, shields, armor, wards, and world objects | `src/core/magicka_core.cpp`, `src/server/spell_executor.cpp`, `src/server/spell_world.cpp` | [x] All `SpellType` forms, Force/Area/Self/Weapon, shields/armor/wards/mines/walls/storms/Boost, and Friendly Fire are implemented |
| [03 — Damage and Statuses](spec/03_damage_statuses_balance.md) | Formulas, status reactions, rain, and D2 balance | `src/core/magicka_core.cpp`, `src/server/spell_world.cpp`, `src/server/spell_executor.cpp`, `src/server/damage_hook.cpp` | [~] `Defines` formulas, status reactions, Rain, D2 level/HP scaling, and Friendly Fire are done; Burning Panic is pending |
| [04 — Magicks](spec/04_magicks.md) | Recipes and effects of all 34 Magicks | `src/core/magicka_core.cpp`, `src/server/spell_executor.cpp` | [~] All 34 are recognized by `MagickTree`; 14 of 34 are executed on the server |
| [05 — VFX, HUD, and D2 Adaptations](spec/05_vfx_hud_and_d2_adaptations.md) | Graphics, UI, client/server bridge, and adaptations | `src/client/vfx_renderer.cpp`, `src/client/vfx_sprites_atlas.{hpp,cpp}`, `src/client/hud_hook.cpp`, `src/shared/cast_bridge.hpp`, `src/shared/vfx_sprites.hpp` | [~] 10 DC6 VFX/armor/bastion atlases, 17 `CastEffectKinds`, HUD badges/bars, `Missiles.txt` `ClientSend=1`, and SFX hook are done; 2D Beam Crossing is pending |
| [06 — Upgrades and Progression](spec/06_upgrades_and_progression.md) | Progression system: Skills, Magicks Grimoire, Arcanum, D2 balance, and integration | `src/core/upgrades.{hpp,cpp}`, `src/shared/cast_bridge.hpp`, `src/server/upgrade_store.{hpp,cpp}`, `src/server/spell_{world,executor}.cpp`, `src/client/upgrade_ui.{hpp,cpp}` | [x] 3 Grimoire tabs (`T`/`K`), 8 Elements + 6 Forms (0/10), 14 unlockable Magicks (0/1 with tiers), 6 Arcanum passives (0/5), `1.058` curve, D2 stats/gear, `<Char>.magicka.json` sidecar, and Respec are implemented |

**Status legend:** [x] implemented; [~] partially implemented; [ ] not implemented.

See also: [Development Changelog](CHANGELOG_STATE.md) · [Code Index](CODE_INDEX.md).
