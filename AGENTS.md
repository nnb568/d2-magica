# d2-magica

C++ DLL mod for Diablo II: LoD 1.13c (32-bit Windows PE, `i686-w64-mingw32-g++`) implementing the combat system, status effects, Magicks, and original assets of Magicka 1.

## Key Paths and Assets
- `game/` — symlink to a local dev copy of D2 1.13c + PlugY 14.03 (mind exact casing of `Patch_D2.mpq`).
- Standalone playable game build — clean portable D2 1.13c + mod directory (Linux Wine + Windows portable), created and updated via `./install.sh` (configurable via `--release-dir <path>` or `D2_MAGICKA_RELEASE_DIR`; no dev logs, dumps, or sources; `cp --reflink=auto` on Btrfs; two-way `save/` sync).
- `scripts/` — launchers (`play.sh` with optional Linux `.desktop` entry installation on first run, and `Play.bat` for Windows) and GitHub Releases packager (`package_release.sh` → `dist/d2-magica-<ver>.zip`) + icon `assets_d2/icon.png`.
- `installer/` — universal user installers for the release ZIP (`Install.bat` + `install.ps1` for Windows, `install.sh` for Linux/Wine/Steam Deck, `README.txt`) with D2 1.13c verification, `copy` mode (default), and `in-place` mode (with backup and uninstaller).
- `dist/` — built release archives for GitHub Releases (`d2-magica-<ver>.zip` + `.sha256`, in `.gitignore`).
- `game/magicka_mod.log` — runtime DLL log when running under Wine (hook errors, DC6 loading, spell casts).
- `wineprefix/` — Wine prefix for launching the game.
- `assets_raw/bin/Magicka.exe` + `assets_raw/Content/` — decompilable binary and raw resources of Magicka 1.
- `assets_d2/data/` — built game assets synced via `./install.sh`:
  - `assets_d2/data/global/ui/magicka/` — `elements.dc6` (HUD queue icons), 3 VFX atlases (`vfx_beams.dc6`, `vfx_particles.dc6`, `vfx_world.dc6`), `Haste` silhouette atlas (`vfx_haste.dc6`), burning `Grease` fire atlas (`vfx_ground_fire.dc6`), 4-tier enemy stone bastion atlas (`vfx_enemy_stone.dc6`), and 3D player armor/frozen atlases (`vfx_armor_stone.dc6`, `vfx_armor_ice.dc6`, `vfx_armor_both.dc6`, `vfx_frozen.dc6`).
  - `assets_d2/data/global/excel/` — patched tables `Missiles.txt` (`ClientSend=1`, ID `685..703`), `Sounds.txt`, `States.txt` (`magicka_stone_armor=185`, `colorshift=73`), `MonStats.txt`, etc. (`install.sh` automatically removes `.bin` caches in `game/data/global/excel/`).
  - `assets_d2/data/global/sfx/` — converted Magicka WAV sounds (mono 22.05 kHz).
  - `assets_d2/data/global/CHARS/` — packed `.dcc`/`.cof` wizard sprites (**DO NOT scan recursively**).
- `offsets/` — verified 1.13c offsets (`d2_113c_verified.md`, `D2Ptrs.h`, `D2Structs.h`).
- `build/MagickaMod.dll` — compiled 32-bit mod DLL.

## Hard Prohibitions and Invariants
- **DO NOT** recursively scan (or fully index):
  - `game/`
  - `wineprefix/`
  - `assets_raw/Content/`
  - `assets_d2/data/global/CHARS/`
  - `offsets/ref/`
  - `tools/D2Template/`
  - `tools/unxwb/`
- **DO NOT** read `offsets/*.h` files or C++ files >300 lines in full — navigate using `docs/CODE_INDEX.md` and `grep`.
- **DO NOT** invent 1.13c offsets or signatures (when a symbol is missing, verify against `offsets/d2_113c_verified.md` or stop).
- **DO NOT** directly compile MSVC sources from `tools/D2Template/`.
- **DO NOT** overwrite `game/save/` or `game/PlugY.ini`.
- **Documentation sync (mandatory rule):** after every significant feature, refactoring, or fix, update `AGENTS.md` (the `src/`/`tools/` map when files or line counts change), `docs/CHANGELOG_STATE.md`, and `docs/CODE_INDEX.md`.

## Quick Commands
- **Configure and build DLL (MinGW 32-bit):**
  ```bash
  cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=cmake/mingw32-toolchain.cmake
  cmake --build build -j"$(nproc)"
  ```
- **Native unit tests for core and network protocol (`test_core`, 157 tests, no Wine/D2 required):**
  ```bash
  g++ -std=c++17 -O2 -Isrc src/core/magicka_core.cpp src/core/upgrades.cpp src/core/monster_tactics.cpp src/shared/net_protocol.cpp src/tests/test_core.cpp -o /tmp/d2_magicka_test_core && /tmp/d2_magicka_test_core && rm -f /tmp/d2_magicka_test_core
  ```
- **Deploy DLL, assets, and clean standalone game build — auto-builds DLL when `src/` changes, syncs `game/` and standalone copy, clears Excel `.bin` caches, two-way `save/` sync, never overwrites `PlugY.ini` or user configs:**
  ```bash
  ./install.sh --dry-run
  ./install.sh                   # options: --no-build, --dev-only, --release-dir <path>
  ```
- **Launch clean build (Linux Wine, installs desktop entry on first run; on Windows — `Play.bat` or `PlugY.exe`):**
  ```bash
  "<standalone-dir>/play.sh"
  ```
- **Launch dev copy under Wine (from repo root):**
  ```bash
  (cd game && WINEPREFIX="$PWD/../wineprefix" wine PlugY.exe -w -direct -txt)
  ```
- **Build release ZIP for GitHub Releases (tests + DLL + mod-only files and 5 patched Excel tables + universal installers, without vanilla D2 executables/MPQs):**
  ```bash
  ./scripts/package_release.sh --version v0.1.2
  ```
- **Rebuild VFX atlases (when sprites change):**
  ```bash
  python3 tools/build_magicka_vfx.py
  ```

## Automated Smoke Check Guidelines
- Keep automated verification checks fast and non-interactive (compilation `cmake --build build`, `test_core`, 1–3 test files/frames, `wc -l` verification).
- **Never** run a full `ffmpeg` batch, multi-frame Blender render, or Wine launch inside automated smoke checks.

## Rules for Offsets and D2 Hooks
- Always verify any new RVA/calling conventions (including `__fastcall`/`__usercall` wrappers) against `offsets/d2_113c_verified.md` and `src/d2/d2_113c.hpp` first.
- Perform in-memory code patching only through `src/d2/patcher.cpp` with mandatory rollback in `uninstall_*_hook()` and on game exit (`exit_game_hook`).
- Any new DC6 sprites loaded via `D2CLIENT_LoadUiImage_I` must be freed in `exit_game_hook` and on DLL unload.
- All new server-side missiles in `Missiles.txt` must have `ClientSend=1` and consistent `CelFile` / `NumDirections` / `AnimLen`.
- Changes in `src/core/` must stay independent of Windows/D2 headers and pass native `test_core`.

## Architecture Flow (Client ↔ D2Net Network ↔ Server, 1–8 Players)
1. **Input (`client/input_hook.cpp`)**: intercepts WndProc (`Q..F`, `Space`, `V`, hold RMB for charge/channel, MMB for Self, `Shift+LMB` for Weapon), updates the local queue via `core/magicka_core.cpp`, and pushes commands/input into the client-side `shared/cast_bridge.hpp`.
2. **Unified Network Transport (`shared/net_protocol.{hpp,cpp}` + `shared/net_transport.{hpp,cpp}`)**: encodes C2S/S2C messages into native variable-length D2 packets (C2S `0x66` via `D2Net #10024` → hook `D2Game+0xFA3A8`; S2C `0xAE` via `D2Net #10002` → hook `D2Client+0xDE688`) with relative timestamps (independent of `GetTickCount` skew), multi-part reassembly, and client-side persistence `<CharName>.magicka.json` — the exact same path for SP and TCP/IP multiplayer with no extra ports and no conflicts with PlugY 14.03.
3. **Multiplayer Server Tick (`server/game_tick_hook.cpp` → `server/spell_executor.cpp`)**: on every D2 tick (`25 FPS`), iterates over all connected `D2ClientStrc*` (up to 8 players), maintains independent sessions (`PlayerSession`), per-Act weather, and per-player `upgrade_store`, executes spells, 14 Magicks, status reactions, and Friendly Fire (with town FF damage protection), then sends each client its targeted `S2C_HudState` / `S2C_UpgradeState`, Act- and distance-filtered world objects/beams/statuses, and one-shot delta events (`S2C_ArcEvents`, `S2C_CastEffectEvents`, `S2C_Sounds`).
4. **Defense and World State (`server/damage_hook.cpp` + `server/spell_world.cpp`)**: intercepts incoming D2 damage for each player's personal shields/armors/wards/Mana Shield, stores unit statuses keyed by composite `(dwType, dwUnitId)`, Act-scoped world objects, and damage scaling formulas.
5. **Rendering and Audio (`client/hud_hook.cpp` → `client/vfx_renderer.cpp` + `client/vfx_sprites_atlas.cpp`)**: prunes expired delta VFX, flushes outgoing C2S packets in `net::client_on_frame`, renders the element queue, HUD, world VFX, 3D armor/shields/wards/`Frozen` crystals for the local player and all remote allies (`D2CLIENT_FindClientSideUnit` `0xA5B20`), syncs D2 GFX states, and plays `SoundEvent`.

## Documentation Guide (`docs/`)
- `docs/magicka_spec.md` — concise specification index, `src/` mapping, and implementation status (`[x]` / `[~]` / `[ ]`).
- `docs/spec/01_elements_queue_controls.md` — elements, bitmasks, annihilation/fusion matrices, 5-slot queue, controls (charge/channel).
- `docs/spec/02_spell_forms_and_combos.md` — `SpellType` hierarchy, 4 cast types (`Force`/`Area`/`Self`/`Weapon`), shields/armors/wards.
- `docs/spec/03_damage_statuses_balance.md` — `Defines.cs` formulas, statuses and cleansing, rain, balance, and Friendly Fire in the D2 1.13c port.
- `docs/spec/04_magicks.md` — complete table of all 34 Magicks (23 base + 11 DLC), recipes, effects, and port status.
- `docs/spec/05_vfx_hud_and_d2_adaptations.md` — 2D adaptation for D2, DC6 VFX atlases, `CastBridge`, HUD, `Missiles.txt` (`ClientSend=1`), and SFX.
- `docs/spec/06_upgrades_and_progression.md` — design specification for the upgrade system ("Skills", "Magicks", "Arcanum" tabs), D2 progression curve rebalancing, and rollout plan.
- `docs/CHANGELOG_STATE.md` — summaries of recent development sessions, open audit items, and known bugs.
- `docs/CODE_INDEX.md` — section and function table of contents with line numbers for large C++ files (>300 lines).

## Source Map (`src/`)

| File | Lines | Responsibility |
| :--- | ---: | :--- |
| `src/dllmain.cpp` | 125 | DLL entry point, loader-lock-safe bootstrap (`_Init`/`_Release`/deferred thread) and `process_terminating`-aware teardown, `magicka_mod.log` logger |
| `src/core/magicka_core.hpp` | 197 | Element types, queue, statuses, 34 Magicks, `MagickSequence`, barrier constants (`WallHpDecayPerSecond`, `IceWallLifetimePerStack`), and `SpellBlueprint` |
| `src/core/magicka_core.cpp` | 664 | Pure Magicka 1 logic: queue, combos, statuses (`dryTimer`, `Greased` 2× Fire), damage math (synchronized `damageByElement[]`, Storm/Barrier elemental damage, Self Beam/Lightning status multipliers), wall duration/HP (`Barrier.cs`), `GetMagickSequence`, and `MagickTree` |
| `src/core/upgrades.hpp` | 109 | Upgrade types (`UpgradeProfile`, `GearCombatStats`, `ManaSpendKind`, Overcharge, Mana Shield, canonical Magicka 1 cooldowns + FCR) |
| `src/core/upgrades.cpp` | 698 | Pure upgrade math (`OverchargeBonus`/`ManaCost`/`SpendFraction`, `ManaShieldAbsorbRatio`/`CostPerHp`, `CastCooldownScale` FCR, `SpellCastCooldownMs`, `MagickCastCooldownMs`, `ShieldBoostCooldownMs`, `ChargeTimeScale`, `Poison` mastery, Form soft-skills, depth-bounded JSON, clamped serialization) |
| `src/core/monster_tactics.hpp` | 126 | Pure enemy tactics types and API (Undead inversion, `Steam` split, Elite wards/armor, bidirectional statuses, `Burning` anti-regen) |
| `src/core/monster_tactics.cpp` | 271 | Pure tactical monster logic (`EvaluateSteamSplit`, `EvaluateUndeadModifiers`, `ComputeEliteInitialDefenses`, `ApplyEnemyWardAndArmor`, `DetermineIncomingPlayerStatus`, `EvaluateMonsterRegenPerSec`) |
| `src/d2/d2_113c.hpp` | 168 | Verified D2 1.13c RVA offsets and ordinals (incl. `D2Net #10002/#10024`, `C2S0x66Slot`/`S2C0xAESlot`, `FindClientSideUnit`, `GetLevelIdFromRoom #10826`, `Set/Check/ResetCollisionMask #10468/#10482/#10870`, `CheckUnitLineCollision #10686`, `DrawSkillTreeCall`, `SetUiVar`, `#10819`, `#10651/#11142`, `EnvParticlePool`/`IsSnowing`) |
| `src/d2/patcher.hpp` | 97 | Inline/CALL memory patcher interface (incl. `abandon()`) |
| `src/d2/patcher.cpp` | 177 | Thread-safe memory patcher with immortal mutex, RAII page protection, atomic 8-byte merged writes, `FlushInstructionCache`, rollback, and `abandon()` |
| `src/shared/barrier_collision.hpp` | 467 | Pure 4-connected rasterization of solid barriers (`ShieldSphere`, `ShieldDisc`, `StoneWall`/`IceWall`, finite/clamped radius), `BarrierCollisionTracker` with bitwise preservation of map walls and deferred cleanup, and thread-safe D2 1.13c adapter `D2RoomCollisionOps` (`Room1->Coll` `0x0009` on server and client) |
| `src/shared/cast_bridge.hpp` | 640 | Thread-safe client state buffer (`queueSlots`/`queueCount` in `CastCommand`, atomic `clear_all()`, saturation-safe `StopChannel`, `append_lightning_arcs`/`append_cast_effects`/`prune_expired_vfx`, `PushArea`/`PushForce` effects, `worldObjectsStampMs`, `UnitStatusVisual` with `unitType`/`hasteActive`, Overcharge/ManaShield/Cooldown snapshots, beams, arcs `kArcCapacity=128`, VFX, sounds) |
| `src/shared/net_protocol.hpp` | 195 | Pure C++17 binary multiplayer protocol (`0x66`/`0xAE` envelopes with `'M','G','K',1` magic, `472` B cap, `MultipartAssembler<T>`, all C2S/S2C codecs with no Windows/D2 dependencies) |
| `src/shared/net_protocol.cpp` | 1041 | Server-authoritative C2S (`CastCommand` raw intent, `ClientInput`, `ProfileHello`) and validated S2C (`HudState`, clamped `UpgradeState`, bounded `WorldSnapshot`/`UnitStatuses`/`Sounds`, `BeamsSnapshot`, wrap-safe `ArcEvents`/`CastEffectEvents`) encoding/decoding with relative timestamps |
| `src/shared/net_transport.hpp` | 61 | D2Net transport API (`install/uninstall_net_transport(bool)`, `client_on_frame`, `client_on_exit_game`, `server_send_packet`, `server_drain_player_inbox`) |
| `src/shared/net_transport.cpp` | 918 | Hooks on `D2Game C2S[0x66]` (`0xFA3A8`) and `D2Client S2C[0xAE]` (`0xDE688`), active-call guards & ordered unpatch, sending via `D2Net #10002/#10024`, client `C2S_ClientInput` throttling, per-player inbox, DOS-device-safe/serialized/size-capped `<CharName>.magicka.json` persistence gated by pending client mutations |
| `src/shared/magicka_assets.hpp` | 113 | Constants for custom missile IDs (`685..703`), sounds (`Sounds.txt`, incl. `kSfxIceProjectile`), and enemy stone petrification state (`kStateEnemyStoneArmor=185`) |
| `src/shared/monster_flags.hpp` | 291 | Auto-generated from `MonStats.txt` + `MonStats2.txt`: monster flag table (`hcIdx 0..733`) and size metrics (`MonsterVisualMetrics`: `sizeTier` S/M/L/XL, `radiusX`, `torsoY`, `headY`) |
| `src/shared/armor_sprites.hpp` | 54 | Auto-generated constants for Blender atlases `vfx_armor_{stone,ice,both}.dc6` (16×34 frames, `96×112`, pivot `48,91`) and `vfx_frozen.dc6` (4+4 `Frozen` crystals) |
| `src/shared/enemy_stone_sprites.hpp` | 70 | Auto-generated constants for the 4-tier Blender atlas `vfx_enemy_stone.dc6` (24 frames: `S/M/L/XL` × 6 modular 3D granite bastion pieces with exact dimensions and pivots) |
| `src/shared/ground_fire_sprites.hpp` | 41 | Auto-generated constants for `vfx_ground_fire.dc6` (original D2 burning-house fire sprites `FX`/`FY`/`FZ`: 3 tiers × 37 frames, 25 FPS, exact base pivots) |
| `src/shared/haste_sprites.hpp` | 24 | Auto-generated constants for `vfx_haste.dc6` (3 additive tiers × 16×8 `RN` + 4 cast flash frames) |
| `src/shared/vfx_sprites.hpp` | 719 | Auto-generated frame indices for `vfx_beams` (240 frames: `Beams.xnb` rows, halos, 4×16 lightning strips)/`particles` (218 frames, incl. `LightningSourceGlow`, `PushDust*`, `PushAirGust`, `PushWindCone`)/`world.dc6` (60 frames, incl. 8 expanding `PushRing` shockwaves) |
| `src/client/input_hook.hpp` | 52 | WndProc hook install/uninstall API, `element_queue_snapshot`, `reset_input_state_on_exit`, and `MagickWheelSnapshot` |
| `src/client/input_hook.cpp` | 1393 | Exception-guarded, mutex-protected input interception (chain-safe WndProc subclass/teardown, world RMB Force/Area Push without walking while preserving bottom D2 HUD/belt clicks, paired `WM_RBUTTONUP` swallow, `queueSlots` capture, guarded `ReleaseCapture`, Overcharge toggle on `V`, non-blocking `Q..F` during CD, `WM_MOUSEWHEEL`, `UI_SKILL`, `Shift+LMB`) |
| `src/client/hud_hook.hpp` | 16 | HUD hook install/uninstall API |
| `src/client/hud_hook.cpp` | 1436 | D2 render hook: W^X trampolines, unified active-hook guards & safe teardown ordering, client-side `Room1->Coll` sync, delta VFX pruning, network frame flush, thread-safe queue snapshot, Magick wheel, `DrawSkillTreeCall`, `sync_player_velocity`, player GFX and enemy stone states, D2 rain detection, SFX |
| `src/client/upgrade_ui.hpp` | 24 | Native D2 skill tree replacement interface (`UI_SKILL`, 320×432, 3 tabs) |
| `src/client/upgrade_ui.cpp` | 1063 | Native D2 skill tree replacement (`grimoire_back.dc6`, `grimoire_icons.dc6`, `buysellbtn.dc6`, tooltips with live Overcharge `[V:ON/OFF]`/ManaShield/SoftSkill/FCR/STR and Life Orb overlap protection in 640×480, `0xAC` D2GL) |
| `src/client/vfx_renderer.hpp` | 42 | World VFX, HUD overlay rendering, and `unload_sprites` interface |
| `src/client/vfx_renderer.cpp` | 5003 | HUD rendering (`OVER OFF/ON/OOM`, CD bar `0xA2`, `[M XX%]`, `[CD X.Xs]`), wrap-safe tick comparisons, sub-pixel pose sync for local/remote players (incl. remote Haste indicator) and monsters (`read_client_monster_pose` + `MonsterVisualMetrics`), authentic `PushArea`/`PushForce` dust+shockwave VFX and soft Push charge wisps, size-adaptive perimeter enemy stone bastion, burning `Grease` fire, lightning, beams, `0xAC` D2GL, `int64` Haste trail, `AEGIS`, mines, shields, walls, boulders, sprays, statuses |
| `src/client/vfx_sprites_atlas.hpp` | 100 | Loader/renderer interface for the three DC6 VFX atlases, `vfx_haste.dc6`, `vfx_ground_fire.dc6`, `vfx_enemy_stone.dc6`, and 3D armor/frozen atlases (`draw_armor_frame`, `draw_frozen_frame`, `draw_ground_fire_frame`, `draw_enemy_stone_piece`) |
| `src/client/vfx_sprites_atlas.cpp` | 617 | Lazy loading (with retry and auto-unload of all 10 DC6 slots), `D2GFX_DrawCellContext` cache, `Ice`/`Earth`/`Water`/`Steam`/`Poison`/`Shield` mappers, `draw_armor_frame`, `draw_frozen_frame`, `draw_ground_fire_frame`, and `draw_enemy_stone_piece` |
| `src/server/d2_server_api.hpp` | 561 | D2 1.13c server API wrappers (`static` naked thunks, `GetProcAddress` cache, NaN-safe `fixed_damage`, `get_room`, `has_line_collision` `#10686`, `teleport_unit_exact`, `get_level_id`/`act_from_level_id`/`is_town_level`/`get_unit_act`, `read_monster_tactics`, `heal_unit`, mana API) |
| `src/server/game_tick_hook.hpp` | 35 | Multiplayer server tick context (`ServerClientInfo`, `clients` vector) and hook API |
| `src/server/game_tick_hook.cpp` | 493 | D2 server tick hook (`25 FPS`) iterating all active `D2ClientStrc*` (1–8 players), W^X trampolines, null-base & same-base reload protection, `SaveGame`, and thread-safe reset |
| `src/server/upgrade_store.hpp` | 36 | Multiplayer per-player upgrade store interface, `apply_client_hello`, `pop_snapshot_if_dirty`, `profile_for`/`gear_for`, `remove_player` |
| `src/server/upgrade_store.cpp` | 387 | Per-player profile and D2 gear table keyed by `playerUnitId`, one-shot `C2S_ProfileHello` sanitization accounting for `unspentPoints` and point budget, `try_allocate`/`try_respec` with `pendingClientSave` |
| `src/server/damage_hook.hpp` | 23 | Incoming D2 damage hook API |
| `src/server/damage_hook.cpp` | 411 | Thread-safe `SunitDmgApplyDamage` hook (`uint32_t bApplyResists` ABI, `MemoryPatcher`, W^X retained trampoline, same-base reload detection, deadlock-free teardown) |
| `src/server/spell_world.hpp` | 187 | Composite key `uint64_t (dwType, dwUnitId)`, per-player sound callback, Act-scoped `actNo`/`lastActNo`, `is_protected_from_rain`, `has_boostable_shield`, `absorb_damage_with_mana`, `clear_player_speed_tracking`, `UnitMagickaState`, `WorldObject`, and world API |
| `src/server/spell_world.cpp` | 1190 | Multiplayer unit statuses strictly keyed by `uint64_t` `(dwType, dwUnitId)`, int64-safe damage interception, per-`playerId` Mana Shield and Overcharge shield boost, Act filtering and spatial culling, incoming mob→player statuses, `Nullify`, tick-aware `prune_stale_unit_states` |
| `src/server/spell_executor.hpp` | 12 | Server executor entry points (`on_tick`, `on_reset`) |
| `src/server/spell_executor.cpp` | 6786 | Server-authoritative multiplayer execution (1–8 players: `g_players`, `ActiveCasterScope`, per-Act weather, comprehensive town co-op FF protection across damage/knockback/Vortex/Grease and true-owner attribution, native `Room1->Coll` barrier collision, safe `on_reset`, all forms/mob tactics/Overcharge/cooldowns/14 Magicks) + targeted S2C broadcasts |
| `src/tests/test_core.cpp` | 1876 | Native unit tests for `magicka_core`, `upgrades`, `monster_tactics`, `net_protocol`, `barrier_collision`, `ground_fire_sprites`, `enemy_stone_sprites`, and security/regression cases (157 cases, ASan+UBSan clean, no Windows/D2 dependencies) |

## Tools Map (`tools/`)

| Script / Directory | Lines | Purpose |
| :--- | ---: | :--- |
| `tools/build_armor_vfx.py` | 914 | Exports original 3D meshes `combined_armor.xnb` (28-bone wizard rig) and `ice.xnb`, headless Blender Cycles Holdout render (16 dirs × 6 modes × 3 armors + `Frozen` crystals), and packs `vfx_armor_{stone,ice,both}.dc6`, `vfx_frozen.dc6`, `src/shared/armor_sprites.hpp` |
| `tools/build_enemy_stone_vfx.py` | 835 | Headless Blender Cycles render of 24 modular 3D granite pieces (4 tiers `S/M/L/XL` × plinth/cracked plinth/flank shields/shoulder shards) using Magicka 1 textures (`rock01_0`/`rock_0`), auto-crop with exact pivots, packs `vfx_enemy_stone.dc6`, generates `src/shared/enemy_stone_sprites.hpp`, and composite `--preview` |
| `tools/build_ground_fire_vfx.py` | 422 | Bit-exact decoding of original Blizzard DCC (`groundFireSmall`/`Medium`/`Big.dcc` == `FX`/`FY`/`FZ` from Act 1 burning houses) with bounds validation and lossless palette-index packing (`0..173`) into `vfx_ground_fire.dc6` + `src/shared/ground_fire_sprites.hpp` |
| `tools/build_haste_vfx.py` | 390 | Decodes wizard `SOTRLITRNHTH.DCC` into 3 additive tiers (384 silhouettes, scale `0.90`, clean neutral palette) + 4 frames of compact `84×84` radial cast flash with Bayer dithering (`vfx_haste.dc6`, `src/shared/haste_sprites.hpp`) |
| `tools/build_magicka_vfx.py` | 1128 | Builds `vfx_beams` (240 frames: `Beams.xnb` rows, halos, `LightningBoltA/B/Fire/Cold` from `Beams.xnb` row 3)/`particles` (218 frames, incl. `LightningSourceGlow`, `PushDust*`, `PushAirGust`, `PushWindCone`)/`world.dc6` (60 frames, incl. 8 expanding `PushRing` shockwaves) and `src/shared/vfx_sprites.hpp` |
| `tools/build_grimoire_ui.py` | 319 | Builds `grimoire_back.dc6` and 102 `grimoire_icons.dc6` from vanilla MPQ DC6 and `elements.dc6` (with DC6 bounds checks) |
| `tools/vfx_dc6_lib.py` | 282 | Fast cross-Act palette quantization (`1..224`), DC6 packing, and validated XNB decoding for the VFX pipeline |
| `tools/patch_d2_tables.py` | 1061 | Idempotent patching of `Missiles.txt` (`ClientSend=1`, ID 685–703), `Sounds.txt` (`Group Size`, `kSfxIceProjectile`), `CharStats.txt`, `States.txt` (`magicka_stone_armor=185`, `colorshift=73`), `MonStats.txt` (vulnerability/resistance archetypes and `85%` Hell immunity cap) and generation of `magicka_assets.hpp` + `monster_flags.hpp` |
| `tools/convert_sounds.py` | 589 | Hardened XACT `.xsb` parser (`UI`/`Spells`) + `.xwb` unpacking in private temp dirs with staged WAV swaps into mono 22.05 kHz WAV |
| `tools/xnb_tex_extract.py` | 517 | Extracts `Texture2D` from XNA 3.1/4.0 `.xnb` (with sprite path-traversal protection) |
| `tools/png_to_dc6.py` | 332 | Encodes PNG sprites into D2 `.dc6` using a 256-color palette |
| `tools/dc6_verify.py` | 392 | Validates `.dc6` structure and decodes frames back to PNG |
| `tools/export_wizard_model.py` | 1102 | Exports Magicka wizard XNB model (mesh + animations + textures) to `wizard.glb` |
| `tools/render_wizard_d2.py` | 468 | Headless Blender render of 16 wizard directions into sprite sheets |
| `tools/pack_wizard_d2.py` | 450 | Packs wizard frames into D2 `.dcc`, `.cof`, and `AnimData.d2` |
| `tools/dcc_codec.py` | 804 | D2 DCC v6 codec for the character sprite pipeline |
| `tools/extract_d2_base.py` | 164 | Extracts palettes (with 768-byte validation) and base tables from MPQ using `tools/d2_listfile.txt` |
| `tools/D2Template/`, `tools/unxwb/` | — | Reference templates / external XWB unpacker (**DO NOT scan or compile**) |
