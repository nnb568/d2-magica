# Code Index (`d2-magica`)

Индекс ключевых секций и функций с номерами строк для крупных C++ файлов (>300 строк).
Используй этот файл для точечного `read_file` / `ds-worker` вместо полного чтения.

## Генератор ресурсов Гримуара

- `tools/build_grimoire_ui.py` — фоновые плитки, сокеты и 34×3 DC6-иконки; `--preview` композитит вкладки.

## `src/shared/net_protocol.cpp` (1023 строки)

- **L206** — `bool parse_envelope(...)` (валидация опкода `0x66`/`0xAE`, длины и магии `'M','G','K',1`)
- **L237 / L285** — `encode_c2s_cast_command` / `decode_c2s_cast_command`
- **L350 / L370** — `encode_c2s_client_input` / `decode_c2s_client_input`
- **L393 / L399** — `encode_c2s_profile_hello` / `decode_c2s_profile_hello`
- **L408 / L474** — `encode_s2c_hud_state` / `decode_s2c_hud_state` (относительные `remaining_ms` таймстемпы)
- **L546 / L580** — `encode_s2c_upgrade_state` / `decode_s2c_upgrade_state`
- **L616 / L653** — `encode_s2c_world_snapshots` / `decode_s2c_world_snapshot_part` (multi-part)
- **L690 / L720** — `encode_s2c_beams_snapshot` / `decode_s2c_beams_snapshot`
- **L759 / L799** — `encode_s2c_arc_events` / `decode_s2c_arc_events` (дельта-дуги, signed `startOffsetMs`)
- **L831 / L869** — `encode_s2c_cast_effect_events` / `decode_s2c_cast_effect_events` (дельта-VFX)
- **L904 / L952** — `encode_s2c_unit_statuses` / `decode_s2c_unit_statuses_part` (multi-part, удалённые игроки `unitType=0` + `hasteActive` + монстры)
- **L994 / L1005** — `encode_s2c_sounds` / `decode_s2c_sounds`

## `src/shared/net_transport.cpp` (795 строк)

- **L132 / L165** — `load_local_profile` / `write_local_profile` (атомарное клиентское сохранение `save/<CharName>.magicka.json`)
- **L263** — `DWORD __fastcall server_c2s_0x66_hook(...)` (`D2Game+0xFA3A8`, приём C2S в `g_server_inboxes[unitId]`, фоллбэк чужих пакетов)
- **L350** — `void __fastcall client_s2c_0xae_hook(...)` (`D2Client+0xDE688`, декодирование S2C в `cast_bridge`, `MultipartAssembler`, автосохранение профиля)
- **L583 / L594** — `install_net_transport` / `uninstall_net_transport` (проверка ожидаемых оригиналов и чистый откат)
- **L652 / L730** — `client_on_frame` / `client_on_exit_game` (`C2S_ProfileHello`, троттлинг `C2S_ClientInput`, сброс `CastCommand`, очистка `cast_bridge`)
- **L750 / L758** — `server_send_packet` (`D2Net #10002`) / `server_drain_player_inbox`

## `src/server/spell_executor.cpp` (6623 строки)

- **L25** — `namespace magicka::server`
- **L26** — `namespace (anonymous)` (`PlayerSession`, `ActWeatherState`, `ActiveCasterScope`, `g_players`)
- **L330** — `is_overcharge_enabled()` / **L335** — `spend_overcharge_factor(...)` (проверка переключателя Overcharge `[V]` активного кастера, 0 маны при OFF, 0 OOM lockout)
- **L625** — `ensure_enemy_defenses(...)` (инициализация элитных вардов и пробиваемой брони `StoneArmor`/`PersonalShield` по `MonsterData`)
- **L646** — `apply_direct_hit(...)` (урон/лечение с `overchargeBonus`, защита городов от кооп FF-урона, `Steam`-сплит, инверсия Нежити, вражеские варды/броня, Mana Shield)
- **L1223** — `bool trigger_mine(...)` / **L1247** — `trigger_mines_in_radius(...)` / **L1267** — `trigger_mines_in_cone(...)` / **L1295** — `trigger_mines_along_segment(...)` (актово-фильтрованная детонация мин)
- **L1322** — `void interact_grease_puddles(...)` (поджог `greaseIgniteTickMs` + звук `kSfxFireOnFire` / тушение водой)
- **L1346** — `bool is_wall_object(...)` / **L1352** — `trigger_wall_explosion(...)` / **L1566** — `damage_wall(...)` / **L1600..1645** — `damage_walls_in_radius/cone/along_segment(...)`
- **L1907** — `apply_wall_spawn_impact(...)` / **L1942** — `spawn_shield_ring(...)` / **L2004** — `spawn_shield_arc(...)` (`actNo`, `ShieldHpMultiplier`, `WallHpDecayPerSecond`, `1 с × Ice` TTL, Overcharge HP)
- **L2075** — `lightning_d2_range(...)` / **L2092** — `fire_lightning_bolt_step(...)`
- **L2305** — `tick_channel(...)` (`PlayerSession&`, дальнобойные лучи, спреи, молния, Overcharge)
- **L2795** — `bool handle_magick(...)` (пер-игрок пер-Магик кулдауны, пер-актовая погода)
- **L3047** — `apply_self_shield(...)` / **L3287** — `cast_area(...)` / **L3540** — `cast_force(...)` / **L4094** — `unleash_weapon(...)` / **L4378** — `handle_command(...)` (per-player серверные кулдауны, `AllocateUpgrade`/`ResetUpgrades` через `player_id`)
- **L4635** — `tick_unit_states(...)` (per-player сустейн `PersonalShield` маной, `dryTimer`, `BurningDotMultiplier`, `aegisBuffTimerSec`) / **L4900** — `apply_rain_wet(...)` / **L4923** — `tick_weather_all(...)` (пер-актовая погода `g_act_weather[0..4]` для всех игроков)
- **L5119** — `tick_pending_impacts(...)` / **L5202** — `tick_lightning_bursts(...)` (привязка к `ownerPlayerId` и `actNo`)
- **L5238** — `send_reassign_unit_packet(...)` (`S2C 0x15` `ReassignPlayer`, 11 Б) / **L5281** — `sync_server_barrier_collision()` (`Room1->Coll` `0x0009`) / **L5314** — `find_open_radial_point(...)` / **L5336** — `push_unit_back_safe(...)` (`is_tile_open` + `teleport_unit_exact`) / **L5361** — `enforce_shield_barrier_on_player(...)` / **L5431** — `enforce_wall_barrier_on_player(...)` / **L5468** — `tick_world_objects(...)` (нативная `Room1->Coll` коллизия + страховка пересечений, мины, стены, штормы)
- **L5897** — `compute_hud_discrete_hash(...)` / **L5968** — `publish_client_state(...)` (адресная S2C-рассылка: `UpgradeState`, дискретный `HudState` 6 Гц/2 Гц, актово- и дистанционно-отфильтрованные `WorldSnapshot` с мгновенным пушем при изменении барьеров и поджога/тушения `Grease`, `BeamsSnapshot`, дельта `ArcEvents`/`CastEffectEvents`, `UnitStatuses` с союзниками, `Sounds`)
- **L6360** — `on_tick(...)` / **L6574** — `on_reset()` (синхронизация `g_players` с `context.clients`, очистка отключившихся и `g_server_barrier_coll`, 25 Гц симуляция и широковещательная рассылка)

## `src/client/vfx_renderer.cpp` (4781 строка)

- **L16** — `namespace magicka::client::vfx`
- **L73** — `bool clip_line_to_viewport(...)` / **L121** — `void draw_line(...)` (Liang-Barsky отсечение отрезков по экрану без искажения угла при выходе за границы)
- **L489** — `void draw_spray_plume(...)` (единый объёмный 3D-рендер для всех 5 стихий спреев с соплом, клубами и подъёмом)
- **L760** — `void draw_beam_spirals(...)` (анимированные спиральные ленты чистых `Arcane`/`Life` лучей по `Railgun.RenderData`)
- **L823** — `void draw_jagged_lightning_beam(...)` (ломаная зигзагообразная молния со стак-масштабированием для всех `Arcane`/`Life + Lightning` синергий, без ромбов `<><><>` и паразитных каркасных спиралей)
- **L972** — `void draw_beam_impact(...)` (строго стихийные эффекты попадания луча без паразитных молний)
- **L1046** — `void draw_beam(...)` (многослойный рендер лучей для всех одиночных и мульти-стихийных синергий `Arcane`/`Life`)
- **L1349** — `void draw_lightning_bolt(...)` (плавный fade `sqrt((1-age)*1.45)`, 2-октавное смещение без обратных петель, форк-ветки, стихийный тинт) / **L1811** — `void draw_lightning_arc(...)` (диспетчер по `LightningArcKind`)
- **L1770** — `IsoBasis build_iso_basis(...)`
- **L1878** — `void draw_world_shield_sphere(...)` (золотой 3D-купол + кольцо основания, без горизонтальных полос-зебр при загруженном world-атласе)
- **L1979** — `void draw_world_shield_disc(...)` (изогнутая золотая стена барьера с рёбрами без круглых артефактов)
- **L2083** — `void draw_burning_grease_fire(...)` (многоочаговый рендер горящего `Grease` оригинальными спрайтами огня горящих домов D2 `FX`/`FY`/`FZ` из `vfx_ground_fire.dc6`: волновой розжиг 0..9, асинхронный цикл 10..35 на 25 FPS, плавное затухание и сортировка по Y)
- **L2235** — `void draw_world_object(...)` (вкл. горящий `GreasePuddle`, зубчатые пики `StoneWall`/`IceWall` со стихийными оверлеями, каменные диски мин и отдельный рендер `LightningStorm`)
- **L2699** — `void draw_cast_effects(...)` (объёмные спреи, `IceShard` со скоростным шлейфом без `ColdMist`, 4-тировые валуны, `AreaNova`)
- **L3349** — `void draw_unit_status_effects(...)` (единый аккуратный рендер `Wet`/`Burning`/`Cold`/`Frozen` — 3D полупрозрачный кристалл `vfx_frozen.dc6` из `ice.xnb` с фоллбэком — /`Greased`/`Poisoned`/`Healing`/`drySteam` для врагов и игрока на безопасных индексах палитры `<= 0xDF`)
- **L3612 / L3703** — `find_client_player_unit(...)` (`D2CLIENT_FindClientSideUnit`) / `read_unit_player_pose(...)` / `read_player_render_pose(...)` (субпиксельные координаты ног через `D2Common #10651/#11142 + 8px`, `bDirection -> dir16`, `dwMode` и `dwGfxFrame >> 8`)
- **L3741** — `read_client_monster_pose(...)` (субпиксельные координаты ног и `MonsterVisualMetrics` живого клиентского монстра через `FindClientSideUnit(id, 1)` и `dwTxtFileNo`)
- **L3792** — `void draw_player_status_vfx(...)` (варды, позосинхронная 3D-броня `StoneArmor`/`IceArmor`/`IcedEarthArmor` из `vfx_armor_*.dc6`, личный щит, самокаст/зап + `draw_unit_status_effects(..., is_player=true)`)
- **L4020** — `void draw_haste_trail(...)` (3-тировый аддитивный белый шлейф `vfx_haste.dc6` в масштабе `0.90`, выровненный по ногам `pose.feetY` с 12 px защитой перекрытия и окном Tier 0 `>0.72`, + компактная вспышка каста `84×84` `draw_haste_flash` по центру торса `feet_y - 32`)
- **L4177 / L4299** — `draw_enemy_stone_bastion(...)` / `draw_enemy_defense_vfx(...)` (размерно-адаптивный периметральный каменный бастион `vfx_enemy_stone.dc6` по `MonsterVisualMetrics`: цоколь `RimFull`/`RimChipped` + 2–4 угловые гранитные пластины с разрушением по `shieldHpRatio`, кольца вардов, `PersonalShield` и адаптивный бар прочности над головой)
- **L4378** — `void draw_world_vfx(...)` (субпиксельная привязка локального игрока, удалённых союзников `unitType == 0` и монстров `unitType != 0`, отрисовка `snapshot_unit_statuses()` и `draw_enemy_defense_vfx`)
- **L4524** — `void draw_magicka_hud(...)` (3-состоянийная плашка `OVER OFF [V]` / `OVER +XX%` / `OVER OOM [V]`, 4px циановая полоса кулдауна каста, 144px бар щита с `[M XX%]`, `[CD X.Xs]` Магики)

## `src/client/input_hook.cpp` (1267 строк)

- **L21** — `namespace magicka::client`
- **L22** — `namespace (anonymous)`
- **L49** — *Секция:* Magick scroll-wheel selector state
- **L84** — *Секция:* RMB hold state
- **L94** — *Секция:* Live aim mirror
- **L107** — *Секция:* Diagnostics
- **L109** — `std::string log_path()`
- **L127** — `void log_line(const char* format, ...)`
- **L215** — `std::string queue_text(const ElementQueue& queue)`
- **L229** — `void log_queue(const char* context, const ElementQueue& queue)`
- **L234** — *Секция:* D2 1.13c bindings
- **L236** — `HWND game_hwnd()`
- **L245** — `bool in_game()` / **L255** — `bool player_is_dead()`
- **L272** — `bool ui_var_open(std::uint32_t ui_var)`
- **L282** — `bool keyboard_blocked()`
- **L286** — `bool mouse_cast_blocked()`
- **L296** — `bool resolve_cursor_world_coords(std::int32_t& out_x, std::int32_t& out_y)`
- **L339** — *Секция:* Shared client input mirror
- **L341** — `float clamp01(float value)`
- **L368** — `void publish_client_input()`
- **L390** — `bool sync_live_target(bool force)`
- **L409** — `bool push_cast_command(magicka::shared::CommandKind kind, const SpellBlueprint& spell, const std::optional<...`
- **L433** — `void cancel_active_cast(bool send_stop_channel)`
- **L456** — *Секция:* Input handling
- **L458** — `bool element_for_key(WPARAM vk, Elements& element)`
- **L472** — `void log_spell(const char* source, const SpellBlueprint& spell, CastType cast_type)`
- **L484** — `bool is_shift_down(WPARAM wparam)`
- **L518** — `LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)` (переключатель Overcharge по `V` без сброса `g_queue`/каста, оптимистичный клиентский гейт CD каста/буста/Магик без блокировки `Q..F` и с сохранением `g_queue`)
- **L975** — `bool subclass(HWND hwnd)`
- **L1010** — `DWORD WINAPI poll_thread(LPVOID)`
- **L1025** — `ElementQueue& element_queue()`
- **L1029** — `float current_charge_progress()`
- **L1041** — `void update_live_input_from_hud()`
- **L1180** — `reset_input_state_on_exit()` (вкл. сброс `g_overcharge_enabled=false`)
- **L1181** — `void install_input_hook()`
- **L1202** — `void uninstall_input_hook()`

## `src/client/hud_hook.cpp` (1305 строк)

- **L29** — `namespace magicka::client`
- **L30** — `namespace (anonymous)`
- **L32** — *Секция:* Diagnostics
- **L35** — `std::string log_path()`
- **L53** — `void log_line(const char* format, ...)`
- **L69** — *Секция:* Verified 1.13c constants
- **L104** — *Секция:* Hook state
- **L120** — *Секция:* D2 1.13c bindings
- **L122** — `std::uint32_t read_u32(std::uintptr_t addr)`
- **L129** — `void* player_unit(const d2::v113c::Modules& modules)` / **L138** — `bool player_is_dead(void* player)`
- **L148** — `bool ui_var_open(const d2::v113c::Modules& modules, std::uint32_t ui_var)`
- **L159** — `void* load_ui_image_usercall(std::uintptr_t address, const char* filename, std::uint32_t filetype)`
- **L170** — `void delete_cell_file(void* cell)`
- **L184** — `void unload_elements(const char* reason)`
- **L195** — *Секция:* Trampolines
- **L197** — `bool fits_rel32(std::uintptr_t from, std::uintptr_t to)`
- **L202** — `void store_rel32(std::uint8_t* out, std::uintptr_t from, std::uintptr_t to)`
- **L208** — `bool verify_bytes(std::uintptr_t addr, const std::uint8_t* expected, std::size_t len)`
- **L217** — `void* allocate_near(std::uintptr_t target)`
- **L241** — `void* build_trampoline(std::uintptr_t target, std::size_t prologue_size)`
- **L269** — `void release_trampolines()`
- **L280** — *Секция:* Element icon rendering
- **L283** — `int frame_for_element(Elements element)`
- **L299** — `void screen_size(const d2::v113c::Modules& modules, unsigned& width, unsigned& height)`
- **L325** — `void ensure_elements_loaded(const d2::v113c::Modules& modules)`
- **L355** — `void draw_element_queue(const d2::v113c::Modules& modules)`
- **L431** — `void wheel_to_wide(...)` / **L443** — `int wheel_text_width(...)` / **L454** — `bool resolve_player_screen_pos(...)` / **L482** — `void draw_magick_bracket(...)`
- **L499** — `void draw_magick_wheel(...)` (центрированное колесо Магик под ногами игрока, таймер CD Магики `(X.Xs)` красным)
- **L637** — *Секция:* Audio, weather and native gfx state overlays
- **L641** — `void play_sound_usercall(std::uintptr_t fn, std::int32_t sound_id, void* unit)`
- **L659** — `void drain_and_play_sounds(const d2::v113c::Modules& modules, void* player)`
- **L680** — `bool is_d2_raining(const d2::v113c::Modules& modules)` (`EnvParticlePool` `0x11BF68` + `!IsSnowing` `0x11BF78`, счётчик активных частиц по `+0x114`, фоллбэк `RainParticlePool`)
- **L724** — `bool toggle_gfx_state(const d2::v113c::Modules& modules, void* player, int state_id, bool enabled)`
- **L758 / L802** — `sync_player_gfx_states(...)` / `clear_player_gfx_states(...)`
- **L869 / L916** — `sync_enemy_stone_states(...)` / `clear_enemy_stone_states(...)` (нативная гранитная петрификация врагов с `StoneArmor` через `D2Common #10945` `ToggleState` и стейт `185`)
- **L932** — `void sync_player_velocity(const d2::v113c::Modules& modules, void* player, ...)`
- **L981** — `sync_client_barrier_collision(...)` / `clear_client_barrier_tracking()` (синхронизация клиентской `Room1->Coll` `0x0009` из `CastBridge::world_objects`)
- **L1258 / L1276** — `install_hud_hook()` / `uninstall_hud_hook()`

## `src/server/spell_world.cpp` (1171 строка)

- **L47** — `namespace magicka::server::world`
- **L270** — `void prune_stale_unit_states(...)` (мультиплеерная тик-осведомлённая очистка по списку `activePlayerKeys`)
- **L411** — `bool is_protected_from_rain(std::uint64_t unitKey, std::uint8_t actNo, const Point& pos)` (защита внутри купола `ShieldSphere` того же Акта)
- **L447** — `build_world_object_visuals(...)` (актовая фильтрация и дистанционный куллинг для клиента)
- **L511** — `bool has_boostable_shield(std::uint32_t playerId, std::uint8_t actNo, const Point& playerPos)`
- **L522** — `absorb_damage_with_mana(...)` (Mana Shield 20..50% в `STAT_MANA` при `overchargeEnabled` игрока)
- **L555** — `bool boost_shields(std::uint32_t playerId, std::uint8_t actNo, const Point& playerPos)`
- **L583** — `void nullify_all(std::uint8_t actNo)` (актовый сброс вардов/щитов/`aegisBuffTimerSec`)
- **L736** — `void filter_incoming_damage(...)` (мультиплеерный перехват урона: статусы, купол/дуга в Акте, варды, личная броня, Mana Shield, нулевой оверкилл `PersonalShield`, `AegisOverkillMitigation`)

## `src/server/d2_server_api.hpp` (553 строки)

- **L172** — `read_monster_tactics(...)` (чтение `dwTxtFileNo`, `MonsterData+0x16` флагов и `+0x1C` `anEnchants[9]`)
- **L325** — `consume_mana_for_overcharge(...)` (трата маны на Overcharge по `ManaSpendKind`)
- **L338** — `spend_exact_mana(...)` (точное списание маны)
- **L480** — `has_line_collision(...)` (`D2Common #10686`) / `teleport_unit(...)` / `teleport_unit_exact(...)` (`bSkipWalkCheck=1`)
- **L520** — `get_level_id(...)` / `act_from_level_id(...)` / `is_town_level(...)` / `get_unit_act(...)` (`D2Common #10826`)

## `src/core/upgrades.cpp` (696 строк)

- **L231** — `std::uint32_t TotalSpentPoints(const UpgradeProfile& p)`
- **L173** — `bool IsMagickUnlocked(const UpgradeProfile& p, MagickType type)`
- **L178** — `bool IsMagickImplemented(MagickType type)`
- **L189** — `std::uint8_t MagickRequiredLevel(MagickType type)`
- **L207** — `std::uint8_t ArcanumRequiredLevel(ArcanumPassive passive)`
- **L362** — `bool CanAllocateUpgrade(...)` / **L312** — `bool ApplyUpgradeAllocation(...)`
- **L392** — `float SoftSkillBonus(...)` / **L332** — `float ElementDamageMultiplier(...)` / **L361** — `float FormDamageMultiplier(...)`
- **L458** — `OverchargeBonus(...)` / **L473** — `OverchargeManaCost(...)` / **L491** — `OverchargeSpendFraction(...)`
- **L496** — `ManaShieldAbsorbRatio(...)` / **L500** — `ManaShieldCostPerHp(...)`
- **L504** — `CastCooldownScale(...)` (FCR) / **L508** — `SpellCastCooldownMs(...)` / **L534** — `ShieldBoostCooldownMs(...)` / **L535** — `MagickCastCooldownMs(...)`
- **L383** — `float ArcaneChannelingBonus(...)` / **L387** — `float ShieldHpMultiplier(...)` / **L396** — `float ChargeTimeScale(...)`
- **L427** — `float QueueSpeedPenaltyPerSlotPct(...)` / **L430** — `float MultiElementPiercePct(...)` / **L446** — `float MagickPowerMultiplier(...)`
- **L664** — `std::string SerializeUpgradeProfile(...)` / **L486** — `bool DeserializeUpgradeProfile(...)`

## `src/server/upgrade_store.cpp` (367 строк)

- **L107** — `UpgradeProfile sanitize_client_profile(...)` (кламп рангов, требований уровня и лимита очков из `C2S_ProfileHello`)
- **L189** — `void refresh_stats(void* player, std::uint32_t gameFrame, PlayerStoreState& current)` (чтение `STAT_NEWSKILLS`/D2-шмота и публикация `castCooldownScale`/`overchargeBonusPct`)
- **L253** — `void apply_client_hello(...)` (применение санитизированного профиля клиента и выставление `loaded=true`)
- **L266** — `void ensure_loaded_and_sync(...)` (обновление D2-статов без чтения чужого диска Хоста до прихода `C2S_ProfileHello`)
- **L272 / L295** — `try_allocate` / `try_respec` (per-player изменение `STAT_NEWSKILLS` и флаг `pendingClientSave`)
- **L324 / L338 / L343** — `pop_snapshot_if_dirty` / `remove_player` / `save_now` (клиентская персистентность в `net_transport.cpp`)

## `src/client/upgrade_ui.cpp` (1063 строки)

- **L164** — `bool ui_var_open(...)` / **L169** — `void set_ui_var(...)` (`D2CLIENT_SetUiVar` `0xC2790`)
- **L187** — `void ensure_sprites(...)` (`grimoire_back`, `grimoire_icons`, `buysellbtn`)
- **L385** — `format_element_value(...)` / **L426** — `format_form_value(...)` / **L466** — `format_passive_value(...)` (живые Overcharge % / -mana cost / Mana Shield %@M и капы)
- **L530** — `void draw_icon(...)` / **L551** — `void draw_sidebar(...)` / **L588** — `void draw_buttons(...)`
- **L613** — `void draw_skill_icons(...)` / **L678** — `void draw_magick_icons(...)` / **L709** — `void draw_arcanum(...)` (вкл. плашку `Arcane Ch.`, строки `FCR CD` и `Over [V:ON/OFF] +X.X% (MS Y%)`)
- **L765** — `void append_wrapped(...)` / **L830** — `void draw_tooltip(...)` (перенос строк без обрезки, динамическая высота рамки, `bottom_margin=108` при `left<120` в 640×480 — защита от перекрытия шаром HP)
- **L893** — `bool is_open()` / **L897** — `set_open(...)` / **L907** — `toggle_open()` / **L918** — `contains_point(...)`
- **L926** — `bool handle_keydown(WPARAM vk)` / **L938** — `bool handle_mouse(UINT msg, int mouse_x, int mouse_y)`
- **L996** — `void draw_skill_tree(const d2::v113c::Modules& modules)` / **L1024** — `void unload_sprites(const char* reason)`
