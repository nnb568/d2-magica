# Спецификация Magicka 1 и порт для D2

Модульная спецификация объединяет декомпиляцию `Magicka.exe` и аудит игрового процесса Magicka 1.

| Файл | Область | Файлы `src/` | Статус реализации |
|---|---|---|---|
| [01 — Элементы и управление](spec/01_elements_queue_controls.md) | Элементы, очередь, реакции и ввод | `src/core/magicka_core.{hpp,cpp}`, `src/client/input_hook.cpp` | [~] Очередь из 5 слотов, комбо и удержание для charge/channel готовы; штраф `SpeedMultiplier` −12%/слот и анимации/направление каста ожидают реализации |
| [02 — Формы и комбинации](spec/02_spell_forms_and_combos.md) | `SpellType`, типы каста, щиты, броня, варды и объекты мира | `src/core/magicka_core.cpp`, `src/server/spell_executor.cpp`, `src/server/spell_world.cpp` | [x] Все `SpellType`, Force/Area/Self/Weapon, щиты/броня/варды/мины/стены/штормы/Boost и Friendly Fire реализованы |
| [03 — Урон и статусы](spec/03_damage_statuses_balance.md) | Формулы, реакции статусов, дождь и баланс D2 | `src/core/magicka_core.cpp`, `src/server/spell_world.cpp`, `src/server/spell_executor.cpp`, `src/server/damage_hook.cpp` | [~] Формулы Defines, реакции статусов, Rain, масштабирование по уровню/HP D2 и Friendly Fire готовы; Burning Panic ожидает реализации |
| [04 — Магики](spec/04_magicks.md) | Рецепты и эффекты 34 Магиков | `src/core/magicka_core.cpp`, `src/server/spell_executor.cpp` | [~] Все 34 распознаются `MagickTree`; на сервере исполняются 14 из 34 |
| [05 — VFX, HUD и адаптация D2](spec/05_vfx_hud_and_d2_adaptations.md) | Графика, интерфейс, мост клиента/сервера и адаптации | `src/client/vfx_renderer.cpp`, `src/client/vfx_sprites_atlas.{hpp,cpp}`, `src/client/hud_hook.cpp`, `src/shared/cast_bridge.hpp`, `src/shared/vfx_sprites.hpp` | [~] 3 DC6-атласа VFX, 15 `CastEffectKinds`, HUD-плашки/бары, `Missiles.txt` `ClientSend=1` и SFX-хук готовы; 2D Beam Crossing ожидает реализации |
| [06 — Апгрейды и прогрессия](spec/06_upgrades_and_progression.md) | Система прокачки: Скиллы, Гримуар Магиков, Арканум, баланс D2 и интеграция | `src/core/upgrades.{hpp,cpp}`, `src/shared/cast_bridge.hpp`, `src/server/upgrade_store.{hpp,cpp}`, `src/server/spell_{world,executor}.cpp`, `src/client/upgrade_ui.{hpp,cpp}` | [x] Реализованы 3 вкладки Гримуара (`T`/`K`), 8 Стихий + 6 Форм (0/10), 14 открываемых Магиков (0/1 с тирами), 6 пассивок Арканума (0/5), кривая `1.058`, D2-статы/шмот, сайдкар `<Char>.magicka.json` и Respec |

**Статусы:** [x] реализовано; [~] реализовано частично; [ ] не реализовано.

См. также: [журнал состояния](CHANGELOG_STATE.md) · [индекс кода](CODE_INDEX.md).
