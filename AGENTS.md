# d2-magica

C++ DLL-мод для Diablo II: LoD 1.13c (32-bit Windows PE, `i686-w64-mingw32-g++`) с боевой системой, статусами, Магиками и ассетами оригинальной Magicka 1.

## Ключевые пути и ассеты
- `game/` — симлинк на дев-копию D2 1.13c + PlugY 14.03 (`~/games/Diablo II`, учитывать точный регистр `Patch_D2.mpq`).
- `~/games/Diablo II - Magicka` — чистая автономная игровая сборка (Linux Wine + Windows portable), автоматически создаваемая и обновляемая через `./install.sh` (без дев-логов, дампов и исходников; `cp --reflink=auto` на Btrfs; двусторонняя синхронизация `save/`).
- `scripts/` — лаунчеры (`play.sh` с автоустановкой `~/.local/share/applications/d2-magica.desktop` при первом запуске и `Play.bat` для Windows) и упаковщик релиза для GitHub Releases (`package_release.sh` → `dist/d2-magica-<ver>.zip`) + иконка `assets_d2/icon.png`.
- `installer/` — универсальные пользовательские установщики для релизного ZIP (`Install.bat` + `install.ps1` для Windows, `install.sh` для Linux/Wine/Steam Deck, `README.txt`) с проверкой D2 1.13c, режимами `copy` (по умолчанию) и `in-place` (с бэкапом и деинсталлятором).
- `dist/` — собираемые релизные архивы для GitHub Releases (`d2-magica-<ver>.zip` + `.sha256`, в `.gitignore`).
- `game/magicka_mod.log` — рантайм-лог DLL при запуске под Wine (ошибки хуков, загрузка DC6, касты).
- `wineprefix/` — Wine prefix для запуска игры.
- `assets_raw/bin/Magicka.exe` + `assets_raw/Content/` — декомпилируемый бинарник и ресурсы Magicka 1.
- `assets_d2/data/` — собранные игровые ассеты, синхронизируемые через `./install.sh`:
  - `assets_d2/data/global/ui/magicka/` — `elements.dc6` (иконки очереди HUD), 3 VFX-атласа (`vfx_beams.dc6`, `vfx_particles.dc6`, `vfx_world.dc6`), атлас силуэтов `Haste` (`vfx_haste.dc6`), атлас огня горящего `Grease` (`vfx_ground_fire.dc6`), 4-тировый атлас каменного бастиона врагов (`vfx_enemy_stone.dc6`) и 3D-атласы брони/заморозки игрока (`vfx_armor_stone.dc6`, `vfx_armor_ice.dc6`, `vfx_armor_both.dc6`, `vfx_frozen.dc6`).
  - `assets_d2/data/global/excel/` — патченные таблицы `Missiles.txt` (`ClientSend=1`, ID `685..703`), `Sounds.txt`, `States.txt` (`magicka_stone_armor=185`, `colorshift=73`), `MonStats.txt` и др. (`install.sh` автоматически сносит `.bin`-кэши в `game/data/global/excel/`).
  - `assets_d2/data/global/sfx/` — конвертированные WAV-звуки Magicka (mono 22.05 kHz).
  - `assets_d2/data/global/CHARS/` — упакованные `.dcc`/`.cof` спрайты мага (**НЕ сканировать рекурсивно**).
- `offsets/` — проверенные оффсеты 1.13c (`d2_113c_verified.md`, `D2Ptrs.h`, `D2Structs.h`).
- `build/MagickaMod.dll` — скомпилированная 32-bit DLL мода.

## Жёсткие запреты и инварианты
- **НЕ** сканировать рекурсивно (и не индексировать целиком):
  - `game/`
  - `wineprefix/`
  - `assets_raw/Content/`
  - `assets_d2/data/global/CHARS/`
  - `offsets/ref/`
  - `tools/D2Template/`
  - `tools/unxwb/`
- **НЕ** читать целиком файлы `offsets/*.h` и C++ файлы >300 строк — ориентироваться по `docs/CODE_INDEX.md` и `grep`.
- **НЕ** выдумывать 1.13c оффсеты и сигнатуры (при нехватке символа сверять с `offsets/d2_113c_verified.md` или останавливаться).
- **НЕ** компилировать MSVC-исходники из `tools/D2Template/` напрямую.
- **НЕ** перезаписывать `game/save/` и `game/PlugY.ini`.
- **Синхронизация документации (обязательное правило):** после каждой значимой фичи, рефакторинга или фикса обновлять `AGENTS.md` (карту `src/`/`tools/` при изменении файлов/строк), `docs/CHANGELOG_STATE.md` и `docs/CODE_INDEX.md`.

## Быстрые команды
- **Конфигурация и сборка DLL (MinGW 32-bit):**
  ```bash
  cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=cmake/mingw32-toolchain.cmake
  cmake --build build -j"$(nproc)"
  ```
- **Нативные юнит-тесты ядра и сетевого протокола (`test_core`, 151 тест, без Wine/D2):**
  ```bash
  g++ -std=c++17 -O2 -Isrc src/core/magicka_core.cpp src/core/upgrades.cpp src/core/monster_tactics.cpp src/shared/net_protocol.cpp src/tests/test_core.cpp -o /tmp/d2_magicka_test_core && /tmp/d2_magicka_test_core && rm -f /tmp/d2_magicka_test_core
  ```
- **Деплой DLL, ассетов и чистой игровой сборки (`~/games/Diablo II - Magicka`) — автосборка DLL при изменении `src/`, синхронизация `game/` и чистой копии, чистка `.bin` кэшей Excel, двусторонняя синхронизация `save/`, без перезаписи `PlugY.ini` и пользовательских конфигов:**
  ```bash
  ./install.sh --dry-run
  ./install.sh                   # опции: --no-build, --dev-only, --release-dir <path>
  ```
- **Запуск чистой сборки (Linux Wine, при первом запуске ставит ярлык в меню приложений; на Windows — `Play.bat` или `PlugY.exe`):**
  ```bash
  "$HOME/games/Diablo II - Magicka/play.sh"
  ```
- **Запуск дев-копии под Wine:**
  ```bash
  cd ~/Projects/d2-magica/game && WINEPREFIX=~/Projects/d2-magica/wineprefix wine PlugY.exe -w -direct -txt
  ```
- **Сборка релизного ZIP для GitHub Releases (тесты + DLL + только файлы мода и 5 патченых Excel-таблиц + универсальные установщики, без файлов самой D2):**
  ```bash
  ./scripts/package_release.sh --version v0.1.0
  ```
- **Пересборка VFX-атласов (при изменении спрайтов):**
  ```bash
  python3 tools/build_magicka_vfx.py
  ```

## Правила `--check` для `ds-worker`
- Только быстрые неинтерактивные smoke-тесты (компиляция `cmake --build build`, `test_core`, 1–3 тестовых файла/кадра, проверка `wc -l`).
- **Никогда** не запускать внутри `--check` полный батч `ffmpeg`, многокадровый рендер Blender или запуск Wine.

## Правила работы с оффсетами и D2-хуками
- Все новые RVA/calling conventions (включая `__fastcall`/`__usercall` обёртки) сначала проверять по `offsets/d2_113c_verified.md` и `src/d2/d2_113c.hpp`.
- Патчинг кода в памяти выполнять только через `src/d2/patcher.cpp` с обязательным откатом в `uninstall_*_hook()` и при выходе из игры (`exit_game_hook`).
- Любые новые DC6-спрайты, загружаемые через `D2CLIENT_LoadUiImage_I`, обязательно освобождать на `exit_game_hook` и при выгрузке DLL.
- Все новые серверные снаряды в `Missiles.txt` должны иметь `ClientSend=1` и согласованные `CelFile` / `NumDirections` / `AnimLen`.
- Изменения в `src/core/` обязаны сохранять независимость от Windows/D2-заголовков и проходить нативный `test_core`.

## Архитектурный поток (клиент ↔ сеть D2Net ↔ сервер, 1–8 игроков)
1. **Ввод (`client/input_hook.cpp`)**: перехватывает WndProc (`Q..F`, `Space`, `V`, удержание ПКМ для charge/channel, СКМ для Self, `Shift+ЛКМ` для Weapon), обновляет локальную очередь через `core/magicka_core.cpp` и кладёт команды/ввод в клиентский `shared/cast_bridge.hpp`.
2. **Единый сетевой транспорт (`shared/net_protocol.{hpp,cpp}` + `shared/net_transport.{hpp,cpp}`)**: кодирует C2S/S2C-сообщения в нативные пакеты D2 переменной длины (C2S `0x66` через `D2Net #10024` → хук `D2Game+0xFA3A8`; S2C `0xAE` через `D2Net #10002` → хук `D2Client+0xDE688`) с относительными таймстемпами (независимость от рассинхрона `GetTickCount`), multi-part сборкой и клиентской персистентностью `<CharName>.magicka.json` — один и тот же путь для SP и TCP/IP мультиплеера без доп. портов и конфликтов с PlugY 14.03.
3. **Мультиплеерный серверный тик (`server/game_tick_hook.cpp` → `server/spell_executor.cpp`)**: на каждом тике D2 (`25 FPS`) перебирает всех подключённых `D2ClientStrc*` (до 8 игроков), ведёт независимые сессии (`PlayerSession`), пер-актовую погоду и per-player `upgrade_store`, исполняет заклинания, 14 Магиков, статусные реакции и Friendly Fire (с защитой от FF-урона в городах), а затем рассылает каждому клиенту его адресный `S2C_HudState` / `S2C_UpgradeState`, актово- и дистанционно-отфильтрованные мировые объекты/лучи/статусы и одноразовые дельта-события (`S2C_ArcEvents`, `S2C_CastEffectEvents`, `S2C_Sounds`).
4. **Защита и состояние мира (`server/damage_hook.cpp` + `server/spell_world.cpp`)**: перехватывает входящий урон D2 для личных щитов/брони/вардов/Mana Shield каждого игрока, хранит статусы юнитов по составному ключу `(dwType, dwUnitId)`, мировые объекты с привязкой к Акту и формулы масштабирования урона.
5. **Рендер и звук (`client/hud_hook.cpp` → `client/vfx_renderer.cpp` + `client/vfx_sprites_atlas.cpp`)**: чистит истёкшие дельта-VFX, сбрасывает исходящие C2S-пакеты в `net::client_on_frame`, рисует очередь элементов, HUD, мировые VFX, 3D-броню/щиты/варды/кристаллы `Frozen` для локального игрока и всех удалённых союзников (`D2CLIENT_FindClientSideUnit` `0xA5B20`), синхронизирует D2 GFX-состояния и проигрывает `SoundEvent`.

## Навигация по документации (`docs/`)
- `docs/magicka_spec.md` — краткий индекс спецификации, маппинг на `src/` и статус реализации (`[x]` / `[~]` / `[ ]`).
- `docs/spec/01_elements_queue_controls.md` — элементы, битовые маски, матрицы аннигиляции/слияния, 5-слотовая очередь, управление (charge/channel).
- `docs/spec/02_spell_forms_and_combos.md` — иерархия `SpellType`, 4 типа каста (`Force`/`Area`/`Self`/`Weapon`), щиты/броня/варды.
- `docs/spec/03_damage_statuses_balance.md` — формулы `Defines.cs`, статусы и их снятие, дождь, баланс и Friendly Fire порта D2 1.13c.
- `docs/spec/04_magicks.md` — полная таблица всех 34 Магиков (23 базовых + 11 DLC), рецепты, эффекты и статус порта.
- `docs/spec/05_vfx_hud_and_d2_adaptations.md` — 2D-адаптация под D2, DC6 VFX-атласы, `CastBridge`, HUD, `Missiles.txt` (`ClientSend=1`) и SFX.
- `docs/spec/06_upgrades_and_progression.md` — дизайн-спецификация системы апгрейдов (вкладки «Скиллы», «Магики», «Арканум»), перебалансировка кривой D2 и план внедрения.
- `docs/CHANGELOG_STATE.md` — итоги последних сессий, незакрытые пункты аудита и известные баги.
- `docs/CODE_INDEX.md` — оглавление секций и функций с номерами строк для крупных C++ файлов (>300 строк).

## Карта исходников (`src/`)

| Файл | Строк | Ответственность |
| :--- | ---: | :--- |
| `src/dllmain.cpp` | 112 | Точка входа DLL, установка/снятие хуков (вкл. `net::install_net_transport`), лог `magicka_mod.log` |
| `src/core/magicka_core.hpp` | 197 | Типы элементов, очереди, статусов, 34 Магиков, `MagickSequence`, константы барьеров (`WallHpDecayPerSecond`, `IceWallLifetimePerStack`) и `SpellBlueprint` |
| `src/core/magicka_core.cpp` | 657 | Чистая логика Magicka 1: очередь, комбо, статусы (`dryTimer`, `Greased` 2× Fire), расчёт урона (синхронизированный `damageByElement[]`), длительность/HP стен (`Barrier.cs`), `GetMagickSequence` и `MagickTree` |
| `src/core/upgrades.hpp` | 109 | Типы апгрейдов (`UpgradeProfile`, `GearCombatStats`, `ManaSpendKind`, Overcharge, Mana Shield, канонические кулдауны Magicka 1 + FCR) |
| `src/core/upgrades.cpp` | 696 | Чистая математика апгрейдов (`OverchargeBonus`/`ManaCost`/`SpendFraction`, `ManaShieldAbsorbRatio`/`CostPerHp`, `CastCooldownScale` FCR, `SpellCastCooldownMs`, `MagickCastCooldownMs`, `ShieldBoostCooldownMs`, `ChargeTimeScale`, `Poison` mastery, Form soft-skills, JSON) |
| `src/core/monster_tactics.hpp` | 126 | Чистые типы и API тактики врагов (инверсия Нежити, `Steam`-сплит, варды/броня Элиток, двусторонние статусы, анти-реген `Burning`) |
| `src/core/monster_tactics.cpp` | 271 | Чистая логика тактических мобов (`EvaluateSteamSplit`, `EvaluateUndeadModifiers`, `ComputeEliteInitialDefenses`, `ApplyEnemyWardAndArmor`, `DetermineIncomingPlayerStatus`, `EvaluateMonsterRegenPerSec`) |
| `src/d2/d2_113c.hpp` | 168 | Проверенные RVA-оффсеты и ординалы D2 1.13c (вкл. `D2Net #10002/#10024`, `C2S0x66Slot`/`S2C0xAESlot`, `FindClientSideUnit`, `GetLevelIdFromRoom #10826`, `Set/Check/ResetCollisionMask #10468/#10482/#10870`, `CheckUnitLineCollision #10686`, `DrawSkillTreeCall`, `SetUiVar`, `#10819`, `#10651/#11142`, `EnvParticlePool`/`IsSnowing`) |
| `src/d2/patcher.hpp` | 93 | Интерфейс inline/CALL патчера памяти |
| `src/d2/patcher.cpp` | 129 | Реализация безопасного потокозащищённого патчера памяти с `FlushInstructionCache` и откатом |
| `src/shared/barrier_collision.hpp` | 459 | Чистая 4-связная растеризация твёрдых барьеров (`ShieldSphere`, `ShieldDisc`, `StoneWall`/`IceWall`), `BarrierCollisionTracker` с побитовым сохранением карт-стен и отложенной очисткой, и D2 1.13c адаптер `D2RoomCollisionOps` (`Room1->Coll` `0x0009` на сервере и клиенте) |
| `src/shared/cast_bridge.hpp` | 616 | Потокобезопасный клиентский буфер состояния (атомарный `clear_all()`, гарантированный `StopChannel`, `append_lightning_arcs`/`append_cast_effects`/`prune_expired_vfx`, `worldObjectsStampMs` для плавной анимации объектов, `UnitStatusVisual` с `unitType`/`hasteActive`, Overcharge/ManaShield/Cooldown снапшоты, лучи, дуги `kArcCapacity=128`, VFX, звуки) |
| `src/shared/net_protocol.hpp` | 195 | Чистый C++17 бинарный мультиплеерный протокол (конверты `0x66`/`0xAE` с магией `'M','G','K',1`, кап `472` Б, `MultipartAssembler<T>`, все C2S/S2C кодеки без Windows/D2) |
| `src/shared/net_protocol.cpp` | 1023 | Кодирование/декодирование C2S (`CastCommand`/`ClientInput`/`ProfileHello`) и S2C (`HudState`/`UpgradeState`/`WorldSnapshot`/`BeamsSnapshot`/`ArcEvents`/`CastEffectEvents`/`UnitStatuses`/`Sounds`) с относительными таймстемпами |
| `src/shared/net_transport.hpp` | 61 | API сетевого транспорта D2Net (`install/uninstall_net_transport`, `client_on_frame`, `client_on_exit_game`, `server_send_packet`, `server_drain_player_inbox`) |
| `src/shared/net_transport.cpp` | 795 | Хуки таблиц `D2Game C2S[0x66]` (`0xFA3A8`) и `D2Client S2C[0xAE]` (`0xDE688`), отправка через `D2Net #10002/#10024`, клиентский `C2S_ClientInput` троттлинг (0 Б/с в простое, `<=25 Гц` в канале/зарядке), per-player inbox, локальное сохранение `<CharName>.magicka.json` на клиенте |
| `src/shared/magicka_assets.hpp` | 113 | Константы ID кастомных снарядов (`685..703`), звуков (`Sounds.txt`, вкл. `kSfxIceProjectile`) и стейта каменной петрификации врагов (`kStateEnemyStoneArmor=185`) |
| `src/shared/monster_flags.hpp` | 291 | Автогенерируемая из `MonStats.txt` + `MonStats2.txt` таблица флагов (`hcIdx 0..733`) и габаритов монстров (`MonsterVisualMetrics`: `sizeTier` S/M/L/XL, `radiusX`, `torsoY`, `headY`) |
| `src/shared/armor_sprites.hpp` | 54 | Автогенерируемые константы Blender-атласов `vfx_armor_{stone,ice,both}.dc6` (16×34 кадров, `96×112`, pivot `48,91`) и `vfx_frozen.dc6` (4+4 кристалла `Frozen`) |
| `src/shared/enemy_stone_sprites.hpp` | 70 | Автогенерируемые константы 4-тирового Blender-атласа `vfx_enemy_stone.dc6` (24 кадра: `S/M/L/XL` × 6 модульных 3D гранитных элементов каменного бастиона с точными размерами и пивотами) |
| `src/shared/ground_fire_sprites.hpp` | 41 | Автогенерируемые константы атласа `vfx_ground_fire.dc6` (оригинальные спрайты огня горящих домов D2 `FX`/`FY`/`FZ`: 3 тира × 37 кадров, 25 FPS, точные пивоты основания) |
| `src/shared/haste_sprites.hpp` | 24 | Автогенерируемые константы атласа `vfx_haste.dc6` (3 аддитивных тира × 16×8 `RN` + 4 кадра вспышки каста) |
| `src/shared/vfx_sprites.hpp` | 671 | Автогенерируемые индексы кадров для `vfx_beams` (240 кадров: ряды `Beams.xnb`, ореолы, 4×16 полос молний)/`particles` (182 кадра, вкл. `LightningSourceGlow`)/`world.dc6` (60 кадров) |
| `src/client/input_hook.hpp` | 47 | API установки/снятия WndProc-хука, `reset_input_state_on_exit` и `MagickWheelSnapshot` |
| `src/client/input_hook.cpp` | 1267 | Перехват ввода (`SetCapture`/`ReleaseCapture`, переключатель Overcharge по `V` без сброса `g_queue`/каста, неблокирующий набор `Q..F` и сохранение `g_queue` во время кулдауна каста, оптимистичный CD каста/буста/Магик, блокировка `g_queue` во время зарядки, синхронизация `g_channeling`, `mouse_cast_blocked()`, `WM_MOUSEWHEEL`, `UI_SKILL`, `Shift+ЛКМ`) |
| `src/client/hud_hook.hpp` | 16 | API установки/снятия HUD-хука |
| `src/client/hud_hook.cpp` | 1305 | Хук рендера D2: синхронизация клиентской `Room1->Coll` (`sync_client_barrier_collision`), очистка дельта-VFX (`prune_expired_vfx`), сброс сетевых кадров (`net::client_on_frame` вкл. смерть/Esc, `client_on_exit_game`), очередь, колесо Магик с таймером CD, `DrawSkillTreeCall`, `sync_player_velocity`, GFX-статусы игрока и каменная петрификация врагов (`sync_enemy_stone_states`), детекция дождя D2, SFX |
| `src/client/upgrade_ui.hpp` | 24 | Интерфейс нативной замены дерева навыков D2 (`UI_SKILL`, 320×432, 3 вкладки) |
| `src/client/upgrade_ui.cpp` | 1063 | Нативная замена дерева навыков D2 (`grimoire_back.dc6`, `grimoire_icons.dc6`, `buysellbtn.dc6`, тултипы с живым Overcharge `[V:ON/OFF]`/ManaShield/SoftSkill/FCR/STR и защитой от перекрытия Life Orb в 640×480, `0xAC` D2GL) |
| `src/client/vfx_renderer.hpp` | 42 | Интерфейс рендера мировых VFX, HUD-оверлеев и `unload_sprites` |
| `src/client/vfx_renderer.cpp` | 4781 | Рендер HUD (`OVER OFF/ON/OOM`, полоса CD `0xA2`, `[M XX%]`, `[CD X.Xs]`), субпиксельная синхронизация позы локального/удалённых игроков и монстров (`read_client_monster_pose` + `MonsterVisualMetrics`), размерно-адаптивный периметральный каменный бастион врагов (`draw_enemy_stone_bastion`: цоколь + фланговые щитки + наплечники на `L/XL` с разрушением по HP), огонь горящего `Grease` (`draw_burning_grease_fire`), молнии, лучи, `0xAC` D2GL, `int64` Haste trail, `AEGIS`, мины, щиты, стены, валуны, спреи, статусы |
| `src/client/vfx_sprites_atlas.hpp` | 100 | Интерфейс загрузчика/рендера трёх DC6 VFX-атласов, `vfx_haste.dc6`, `vfx_ground_fire.dc6`, `vfx_enemy_stone.dc6` и 3D-атласов брони/заморозки (`draw_armor_frame`, `draw_frozen_frame`, `draw_ground_fire_frame`, `draw_enemy_stone_piece`) |
| `src/client/vfx_sprites_atlas.cpp` | 617 | Ленивая загрузка (с ретраем и автовыгрузкой всех 10 DC6-слотов), кэш `D2GFX_DrawCellContext`, `Ice`/`Earth`/`Water`/`Steam`/`Poison`/`Shield` мапперы, `draw_armor_frame`, `draw_frozen_frame`, `draw_ground_fire_frame` и `draw_enemy_stone_piece` |
| `src/server/d2_server_api.hpp` | 558 | Обёртки серверного API D2 1.13c (`static` naked-переходники, кэш `GetProcAddress`, `get_room`, `has_line_collision` `#10686`, `teleport_unit_exact` с `bSkipWalkCheck=1`, `get_level_id`/`act_from_level_id`/`is_town_level`/`get_unit_act`, `read_monster_tactics`, `heal_unit`, API маны `get_mana`/`set_mana`/`consume_mana_for_overcharge`/`spend_exact_mana`) |
| `src/server/game_tick_hook.hpp` | 35 | Контекст мультиплеерного серверного тика (`ServerClientInfo`, вектор `clients`) и API хука |
| `src/server/game_tick_hook.cpp` | 419 | Хук серверного тика D2 (`25 FPS`) с обходом всех активных `D2ClientStrc*` (1–8 игроков), ленивой установкой серверного net-хука, `SaveGame` и потокобезопасным сбросом |
| `src/server/upgrade_store.hpp` | 36 | Интерфейс мультиплеерного per-player хранилища апгрейдов, `apply_client_hello`, `pop_snapshot_if_dirty`, `profile_for`/`gear_for`, `remove_player` |
| `src/server/upgrade_store.cpp` | 367 | Per-player таблица профилей и D2-шмота по `playerUnitId`, санитизация `C2S_ProfileHello` по рангу/уровню/лимиту очков, ожидание `Hello` перед `loaded=true`, `try_allocate`/`try_respec` с `pendingClientSave` |
| `src/server/damage_hook.hpp` | 22 | API хука входящего урона D2 |
| `src/server/damage_hook.cpp` | 367 | Потокозащищённый хук `SunitDmgApplyDamage` с передачей `bApplyResists`, `try/catch` и безопасным освобождением трамплина |
| `src/server/spell_world.hpp` | 186 | Составной ключ `uint64_t (dwType, dwUnitId)`, per-player колбэк звуков, актовые `actNo`/`lastActNo`, `is_protected_from_rain`, `has_boostable_shield`, `absorb_damage_with_mana`, `UnitMagickaState` (`overchargeEnabled`), `WorldObject` (`greaseIgniteTickMs`) и API мира |
| `src/server/spell_world.cpp` | 1171 | Мультиплеерные статусы юнитов по `uint64_t` ключу, Mana Shield и Overcharge-буст щитов по `playerId`, актовая фильтрация и пространственный куллинг `build_world_object_visuals` (вкл. передачу состояния/возраста горения `GreasePuddle`)/`nullify_all`, входящие статусы моб→игрок, `Nullify`, тик-осведомлённый `prune_stale_unit_states` |
| `src/server/spell_executor.hpp` | 12 | Точки входа серверного исполнителя (`on_tick`, `on_reset`) |
| `src/server/spell_executor.cpp` | 6623 | Мультиплеерное исполнение (1–8 игроков: `g_players`, `ActiveCasterScope`, пер-актовая погода, защита городов от кооп FF-урона, нативная `Room1->Coll` коллизия барьеров + страховка `teleport_unit_exact` + `S2C 0x15`, все формы/тактика мобов/Overcharge/кулдауны/14 Магиков) + адресная S2C-рассылка с актовым/дистанционным куллингом, мгновенной синхронизацией барьеров и поджога `Grease`, дискретным хешем HUD и одноразовыми дельта-VFX |
| `src/tests/test_core.cpp` | 1599 | Нативные юнит-тесты `magicka_core`, `upgrades`, `monster_tactics`, `net_protocol`, `barrier_collision`, `ground_fire_sprites` и `enemy_stone_sprites`/`monster_visual_metrics` (151 кейс, без зависимостей от Windows/D2) |

## Карта инструментов (`tools/`)

| Скрипт / каталог | Строк | Назначение |
| :--- | ---: | :--- |
| `tools/build_armor_vfx.py` | 893 | Экспорт оригинальных 3D-мешей `combined_armor.xnb` (28-костный скелет мага) и `ice.xnb`, headless Blender Cycles Holdout рендер (16 напр. × 6 режимов × 3 брони + кристаллы `Frozen`) и упаковка `vfx_armor_{stone,ice,both}.dc6`, `vfx_frozen.dc6`, `src/shared/armor_sprites.hpp` |
| `tools/build_enemy_stone_vfx.py` | 814 | Headless Blender Cycles рендер 24 модульных 3D гранитных элементов (4 тира `S/M/L/XL` × цоколь/треснутый цоколь/фланговые щитки/наплечники-осколки) из текстур Magicka 1 (`rock01_0`/`rock_0`), автокроп с точными пивотами, упаковка `vfx_enemy_stone.dc6`, генерация `src/shared/enemy_stone_sprites.hpp` и композитный `--preview` |
| `tools/build_ground_fire_vfx.py` | 405 | Бит-точное декодирование оригинальных Blizzard DCC (`groundFireSmall`/`Medium`/`Big.dcc` == `FX`/`FY`/`FZ` из горящих домов Акта 1) и лосслесс-упаковка индексов палитры (`0..173`) в `vfx_ground_fire.dc6` + `src/shared/ground_fire_sprites.hpp` |
| `tools/build_haste_vfx.py` | 390 | Декодирование `SOTRLITRNHTH.DCC` мага в 3 аддитивных тира (384 силуэта, масштаб `0.90`, чистая нейтральная палитра) + 4 кадра компактной радиальной вспышки каста `84×84` с Bayer-дизерингом (`vfx_haste.dc6`, `src/shared/haste_sprites.hpp`) |
| `tools/build_magicka_vfx.py` | 982 | Сборка `vfx_beams` (240 кадров: ряды `Beams.xnb`, ореолы, `LightningBoltA/B/Fire/Cold` из `Beams.xnb` row 3)/`particles` (182 кадра, вкл. `LightningSourceGlow`)/`world.dc6` (60 кадров) и `src/shared/vfx_sprites.hpp` |
| `tools/build_grimoire_ui.py` | 287 | Сборка `grimoire_back.dc6` и 102 `grimoire_icons.dc6` из ванильных MPQ DC6 и `elements.dc6` |
| `tools/vfx_dc6_lib.py` | 278 | Быстрая квантизация кросс-актовой палитры (`1..224`), упаковка DC6 и декодирование XNB для VFX-пайплайна |
| `tools/patch_d2_tables.py` | 1050 | Идемпотентный патчинг `Missiles.txt` (`ClientSend=1`, ID 685–703), `Sounds.txt` (`Group Size`, `kSfxIceProjectile`), `CharStats.txt`, `States.txt` (`magicka_stone_armor=185`, `colorshift=73`), `MonStats.txt` (архетипы уязвимостей/резистов и кап Hell-иммунов `85%`) и генерация `magicka_assets.hpp` + `monster_flags.hpp` (с `MonsterVisualMetrics` из `MonStats2.txt`) |
| `tools/convert_sounds.py` | 496 | Парсер XACT `.xsb` (`UI`/`Spells`) + распаковка `.xwb` по индексам и сведение слоёв/вариаций в mono 22.05 kHz WAV |
| `tools/xnb_tex_extract.py` | 502 | Извлечение `Texture2D` из XNA 3.1/4.0 `.xnb` |
| `tools/png_to_dc6.py` | 327 | Кодирование PNG-спрайтов в D2 `.dc6` по 256-цветной палитре |
| `tools/dc6_verify.py` | 392 | Валидация структуры `.dc6` и обратное декодирование кадров в PNG |
| `tools/export_wizard_model.py` | 1090 | Экспорт XNB-модели мага Magicka (меш + анимации + текстуры) в `wizard.glb` |
| `tools/render_wizard_d2.py` | 445 | Headless Blender-рендер 16 направлений модели мага в спрайт-листы |
| `tools/pack_wizard_d2.py` | 448 | Упаковка кадров мага в D2 `.dcc`, `.cof` и `AnimData.d2` |
| `tools/dcc_codec.py` | 804 | Кодек D2 DCC v6 для пайплайна спрайтов персонажей |
| `tools/extract_d2_base.py` | 157 | Извлечение палитр и базовых таблиц из MPQ по `tools/d2_listfile.txt` |
| `tools/D2Template/`, `tools/unxwb/` | — | Справочные шаблоны / внешний распаковщик XWB (**НЕ сканировать и НЕ компилировать**) |
