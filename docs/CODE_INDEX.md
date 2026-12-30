# Code Index (`d2-magica`)

Index of key sections and functions with line numbers for large C++ files (>300 lines).
Use this file for targeted section lookups instead of reading entire large source files.

## Grimoire Asset Generator

- `tools/build_grimoire_ui.py` — background tiles, sockets, and 34×3 DC6 icons; `--preview` composites the tabs.

## `src/shared/net_protocol.cpp` (1041 lines)

- **L217** — `bool parse_envelope(...)` (validates opcode `0x66`/`0xAE`, length, and magic `'M','G','K',1`)
- **L248 / L303** — `encode_c2s_cast_command` / `decode_c2s_cast_command` (raw cast intent + server-authoritative `EvaluateSpell` reconstruction)
- **L361 / L381** — `encode_c2s_client_input` / `decode_c2s_client_input`
- **L404 / L410** — `encode_c2s_profile_hello` / `decode_c2s_profile_hello`
- **L419 / L485** — `encode_s2c_hud_state` / `decode_s2c_hud_state` (relative `remaining_ms` timestamps)
- **L557 / L591** — `encode_s2c_upgrade_state` / `decode_s2c_upgrade_state` (clamped ranks/mask)
- **L627 / L664** — `encode_s2c_world_snapshots` / `decode_s2c_world_snapshot_part` (multi-part, `partCount <= 8` & record length checks)
- **L704 / L734** — `encode_s2c_beams_snapshot` / `decode_s2c_beams_snapshot`
- **L773 / L813** — `encode_s2c_arc_events` / `decode_s2c_arc_events` (delta arcs, wrap-safe unsigned offset)
- **L845 / L883** — `encode_s2c_cast_effect_events` / `decode_s2c_cast_effect_events` (delta VFX, wrap-safe unsigned offset)
- **L918 / L966** — `encode_s2c_unit_statuses` / `decode_s2c_unit_statuses_part` (multi-part, remote players `unitType=0` + `hasteActive` + monsters)
- **L1011 / L1022** — `encode_s2c_sounds` / `decode_s2c_sounds` (bounded `1..4950`)

## `src/shared/net_transport.cpp` (918 lines)

- **L154 / L193** — `load_local_profile` / `write_local_profile` (16 KiB cap, DOS-device-safe names, serialized unique-temp atomic save `save/<CharName>.magicka.json`)
- **L345** — `DWORD __fastcall server_c2s_0x66_hook(...)` (`D2Game+0xFA3A8`, active-call guard, queues C2S into `g_server_inboxes[unitId]`, falls back on foreign packets)
- **L433** — `void __fastcall client_s2c_0xae_hook(...)` (`D2Client+0xDE688`, active-call guard, decodes S2C into `cast_bridge`, `MultipartAssembler`, mutation-gated local save with `profileGen`)
- **L677 / L688** — `install_net_transport` / `uninstall_net_transport(bool process_terminating)` (restores packet slots before zeroing originals, drains active calls)
- **L763 / L853** — `client_on_frame` / `client_on_exit_game` (`C2S_ProfileHello`, `C2S_ClientInput` throttling, flushes `CastCommand`, tracks `pendingUpgradeRequests`, clears `cast_bridge`)
- **L873 / L881** — `server_send_packet` (`D2Net #10002`) / `server_drain_player_inbox`

## `src/server/spell_executor.cpp` (6786 lines)

- **L25** — `namespace magicka::server`
- **L26** — `namespace (anonymous)` (`PlayerSession`, `ActWeatherState`, `ActiveCasterScope`, `g_players`)
- **L330** — `is_overcharge_enabled()` / **L335** — `spend_overcharge_factor(...)` (checks active caster's Overcharge `[V]` toggle, 0 mana when OFF, 0 OOM lockout)
- **L625** — `ensure_enemy_defenses(...)` (initializes elite wards and breakable `StoneArmor`/`PersonalShield` from `MonsterData`)
- **L644** — `is_town_protected_ally(...)` / **L652** — `apply_direct_hit(...)` (true-owner `effectiveIsSelf`, `was_greased` capture, town co-op FF protection, `Steam` split, Undead inversion, enemy wards/armor, Mana Shield)
- **L1223** — `bool trigger_mine(...)` / **L1247** — `trigger_mines_in_radius(...)` / **L1267** — `trigger_mines_in_cone(...)` / **L1295** — `trigger_mines_along_segment(...)` (Act-filtered mine detonation)
- **L1322** — `void interact_grease_puddles(...)` (ignition `greaseIgniteTickMs` + `kSfxFireOnFire` / extinguishing with water)
- **L1346** — `bool is_wall_object(...)` / **L1352** — `trigger_wall_explosion(...)` / **L1566** — `damage_wall(...)` / **L1600..1645** — `damage_walls_in_radius/cone/along_segment(...)`
- **L1907** — `apply_wall_spawn_impact(...)` / **L1942** — `spawn_shield_ring(...)` / **L2004** — `spawn_shield_arc(...)` (`actNo`, `ShieldHpMultiplier`, `WallHpDecayPerSecond`, `1 s × Ice` TTL, Overcharge HP)
- **L2075** — `lightning_d2_range(...)` / **L2092** — `fire_lightning_bolt_step(...)`
- **L2305** — `tick_channel(...)` (`PlayerSession&`, long-range beams, sprays, lightning, Overcharge)
- **L2795** — `bool handle_magick(...)` (per-player per-Magick cooldowns, per-Act weather)
- **L3047** — `apply_self_shield(...)` / **L3287** — `cast_area(...)` / **L3540** — `cast_force(...)` / **L4094** — `unleash_weapon(...)` / **L4436** — `handle_command(...)` (server-authoritative `EvaluateSpell` + Magick verification, per-player server cooldowns, `250 ms` self-hazard CD, channel cancellation)
- **L4771** — `tick_unit_states(...)` (`ActiveCasterScope` for Burning DoT, per-player `PersonalShield` mana sustain, `dryTimer`, `BurningDotMultiplier`, `aegisBuffTimerSec`)
- **L5507** — `enforce_shield_barrier_on_player(...)` (with `ShieldSphere` proximity guard) / **L5614** — `tick_world_objects(...)` (native `Room1->Coll` collision + town-FF guards + true-owner hits, mines, walls, storms)
- **L6119** — `publish_client_state(...)` (targeted S2C broadcast: `UpgradeState`, discrete `HudState`, Act/distance-filtered `WorldSnapshot`, `BeamsSnapshot`, delta `ArcEvents`/`CastEffectEvents`, `UnitStatuses`, `Sounds`)
- **L6511** — `on_tick(...)` / **L6738** — `on_reset()` (per-command liveness/pos refresh, disconnect speed/hit-group cleanup, safe UAF-free reset)

## `src/client/vfx_renderer.cpp` (5003 lines)

- **L16** — `namespace magicka::client::vfx`
- **L73** — `bool clip_line_to_viewport(...)` / **L121** — `void draw_line(...)` (Liang-Barsky viewport segment clipping without angle distortion off-screen)
- **L489** — `void draw_spray_plume(...)` (unified volumetric 3D plume renderer for all 5 spray elements with nozzle, puffs, and rise)
- **L760** — `void draw_beam_spirals(...)` (animated spiral ribbons for pure `Arcane`/`Life` beams matching `Railgun.RenderData`)
- **L823** — `void draw_jagged_lightning_beam(...)` (jagged zigzag bolt with stack scaling for all `Arcane`/`Life + Lightning` synergies, without `<><><>` diamonds or parasitic wireframe spirals)
- **L972** — `void draw_beam_impact(...)` (strictly element-appropriate beam impact effects without spurious lightning)
- **L1046** — `void draw_beam(...)` (multi-layered beam renderer for all single- and multi-element `Arcane`/`Life` synergies)
- **L1349** — `void draw_lightning_bolt(...)` (smooth fade `sqrt((1-age)*1.45)`, 2-octave displacement without back-loops, forked branches, elemental tint) / **L1811** — `void draw_lightning_arc(...)` (dispatcher by `LightningArcKind`)
- **L1770** — `IsoBasis build_iso_basis(...)`
- **L1878** — `void draw_world_shield_sphere(...)` (golden 3D dome + base ring, without horizontal zebra banding when the world atlas is loaded)
- **L1979** — `void draw_world_shield_disc(...)` (curved golden barrier wall with ribs and no circular artifacts)
- **L2083** — `void draw_burning_grease_fire(...)` (multi-hearth burning `Grease` renderer using original D2 burning-house fire sprites `FX`/`FY`/`FZ` from `vfx_ground_fire.dc6`: radial ignition frames 0..9, asynchronous loop 10..35 at 25 FPS, smooth fade-out, and Y-sorting)
- **L2235** — `void draw_world_object(...)` (incl. burning `GreasePuddle`, jagged `StoneWall`/`IceWall` spikes with elemental overlays, stone mine discs, and dedicated `LightningStorm` renderer)
- **L2711** — `void draw_cast_effects(...)` (volumetric sprays, `IceShard` with velocity trail without `ColdMist`, 4-tier boulders, `AreaNova`, authentic `PushArea` shockwave+dust ring and `PushForce` wind cone+dust plume)
- **L3533** — `void draw_unit_status_effects(...)` (unified clean renderer for `Wet`/`Burning`/`Cold`/`Frozen` — translucent 3D crystal `vfx_frozen.dc6` from `ice.xnb` with fallback — /`Greased`/`Poisoned`/`Healing`/`drySteam` for enemies and players on safe palette indices `<= 0xDF`)
- **L3783 / L3874** — `find_client_player_unit(...)` (`D2CLIENT_FindClientSideUnit`) / `read_unit_player_pose(...)` / `read_player_render_pose(...)` (sub-pixel foot coordinates via `D2Common #10651/#11142 + 8px`, `bDirection -> dir16`, `dwMode`, and `dwGfxFrame >> 8`)
- **L3923** — `read_client_monster_pose(...)` (sub-pixel foot coordinates and `MonsterVisualMetrics` of live client monsters via `FindClientSideUnit(id, 1)` and `dwTxtFileNo`)
- **L3974** — `void draw_player_status_vfx(...)` (wards, pose-synced 3D armor `StoneArmor`/`IceArmor`/`IcedEarthArmor` from `vfx_armor_*.dc6`, personal shield, self-cast/zap + `draw_unit_status_effects(..., is_player=true)`)
- **L4214** — `void draw_haste_trail(...)` (3-tier additive white trail `vfx_haste.dc6` at `0.90` scale aligned to `pose.feetY` with 12 px overlap guard and `>0.72` Tier 0 window, plus compact `84×84` cast flash `draw_haste_flash` centered on torso `feet_y - 32`)
- **L4327** — `void draw_charge_swirl(...)` (inward-gathering soft dust/air wisps for held Push `p >= 0.14` with no blue wireframe polygons, elemental charge arcs for Earth/Ice)
- **L4399 / L4521** — `draw_enemy_stone_bastion(...)` / `draw_enemy_defense_vfx(...)` (size-adaptive perimeter stone bastion `vfx_enemy_stone.dc6` via `MonsterVisualMetrics`: `RimFull`/`RimChipped` plinth + 2–4 angled granite plates breaking down by `shieldHpRatio`, ward rings, `PersonalShield`, and adaptive overhead durability bar)
- **L4600** — `void draw_world_vfx(...)` (sub-pixel anchoring for local player, remote allies `unitType == 0`, and monsters `unitType != 0`, drawing `snapshot_unit_statuses()` and `draw_enemy_defense_vfx`)
- **L4746** — `void draw_magicka_hud(...)` (3-state badge `OVER OFF [V]` / `OVER +XX%` / `OVER OOM [V]`, 4px cyan cast cooldown bar, 144px shield bar with `[M XX%]`, `[CD X.Xs]` Magick cooldown)

## `src/client/input_hook.cpp` (1393 lines)

- **L21** — `namespace magicka::client`
- **L22** — `namespace (anonymous)`
- **L49** — *Section:* Magick scroll-wheel selector state
- **L84** — *Section:* RMB hold state
- **L94** — *Section:* Live aim mirror
- **L107** — *Section:* Diagnostics
- **L109** — `std::string log_path()`
- **L127** — `void log_line(const char* format, ...)`
- **L215** — `std::string queue_text(const ElementQueue& queue)`
- **L229** — `void log_queue(const char* context, const ElementQueue& queue)`
- **L234** — *Section:* D2 1.13c bindings
- **L236** — `HWND game_hwnd()`
- **L245** — `bool in_game()` / **L255** — `bool player_is_dead()`
- **L272** — `bool ui_var_open(std::uint32_t ui_var)`
- **L282** — `bool keyboard_blocked()`
- **L286** — `bool mouse_cast_blocked()` / **L326** — `bool mouse_over_d2_bottom_hud()`
- **L350** — `bool resolve_cursor_world_coords(std::int32_t& out_x, std::int32_t& out_y)`
- **L393** — *Section:* Shared client input mirror
- **L395** — `float clamp01(float value)`
- **L422** — `void publish_client_input()`
- **L444** — `bool sync_live_target(bool force)`
- **L463** — `bool push_cast_command(magicka::shared::CommandKind kind, const SpellBlueprint& spell, const std::optional<...`
- **L487** — `void cancel_active_cast(bool send_stop_channel)`
- **L511** — *Section:* Input handling
- **L513** — `bool element_for_key(WPARAM vk, Elements& element)`
- **L527** — `void log_spell(const char* source, const SpellBlueprint& spell, CastType cast_type)`
- **L539** — `bool is_shift_down(WPARAM wparam)`
- **L576 / L1149** — `LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)` (world RMB empty queue → Force Push, `Shift+RMB` → Area Push, bottom 48px D2 HUD/belt pass-through, paired `WM_RBUTTONUP` swallow, Overcharge toggle on `V`, optimistic client cast/boost/Magick CD gate)
- **L1206** — `bool subclass(HWND hwnd)`
- **L1211** — `DWORD WINAPI poll_thread(LPVOID)`
- **L1226** — `ElementQueue& element_queue()` / **L1230** — `ElementQueue element_queue_snapshot()`
- **L1235** — `float current_charge_progress()`
- **L1248** — `void update_live_input_from_hud()`
- **L1303** — `void install_input_hook()`
- **L1326** — `void uninstall_input_hook(bool process_terminating)`

## `src/client/hud_hook.cpp` (1436 lines)

- **L29** — `namespace magicka::client`
- **L30** — `namespace (anonymous)`
- **L32** — *Section:* Diagnostics
- **L35** — `std::string log_path()`
- **L53** — `void log_line(const char* format, ...)`
- **L69** — *Section:* Verified 1.13c constants
- **L104** — *Section:* Hook state
- **L120** — *Section:* D2 1.13c bindings
- **L122** — `std::uint32_t read_u32(std::uintptr_t addr)`
- **L129** — `void* player_unit(const d2::v113c::Modules& modules)` / **L138** — `bool player_is_dead(void* player)`
- **L148** — `bool ui_var_open(const d2::v113c::Modules& modules, std::uint32_t ui_var)`
- **L159** — `void* load_ui_image_usercall(std::uintptr_t address, const char* filename, std::uint32_t filetype)`
- **L170** — `void delete_cell_file(void* cell)`
- **L184** — `void unload_elements(const char* reason)`
- **L195** — *Section:* Trampolines
- **L197** — `bool fits_rel32(std::uintptr_t from, std::uintptr_t to)`
- **L202** — `void store_rel32(std::uint8_t* out, std::uintptr_t from, std::uintptr_t to)`
- **L208** — `bool verify_bytes(std::uintptr_t addr, const std::uint8_t* expected, std::size_t len)`
- **L217** — `void* allocate_near(std::uintptr_t target)`
- **L241** — `void* build_trampoline(std::uintptr_t target, std::size_t prologue_size)`
- **L269** — `void release_trampolines()`
- **L280** — *Section:* Element icon rendering
- **L283** — `int frame_for_element(Elements element)`
- **L299** — `void screen_size(const d2::v113c::Modules& modules, unsigned& width, unsigned& height)`
- **L325** — `void ensure_elements_loaded(const d2::v113c::Modules& modules)`
- **L355** — `void draw_element_queue(const d2::v113c::Modules& modules)`
- **L431** — `void wheel_to_wide(...)` / **L443** — `int wheel_text_width(...)` / **L454** — `bool resolve_player_screen_pos(...)` / **L482** — `void draw_magick_bracket(...)`
- **L499** — `void draw_magick_wheel(...)` (centered Magick wheel under player's feet, red Magick CD timer `(X.Xs)`)
- **L637** — *Section:* Audio, weather and native gfx state overlays
- **L641** — `void play_sound_usercall(std::uintptr_t fn, std::int32_t sound_id, void* unit)`
- **L659** — `void drain_and_play_sounds(const d2::v113c::Modules& modules, void* player)`
- **L680** — `bool is_d2_raining(const d2::v113c::Modules& modules)` (`EnvParticlePool` `0x11BF68` + `!IsSnowing` `0x11BF78`, active particle count at `+0x114`, fallback `RainParticlePool`)
- **L724** — `bool toggle_gfx_state(const d2::v113c::Modules& modules, void* player, int state_id, bool enabled)`
- **L758 / L802** — `sync_player_gfx_states(...)` / `clear_player_gfx_states(...)`
- **L869 / L916** — `sync_enemy_stone_states(...)` / `clear_enemy_stone_states(...)` (native granite petrification for `StoneArmor` enemies via `D2Common #10945` `ToggleState` and state `185`)
- **L932** — `void sync_player_velocity(const d2::v113c::Modules& modules, void* player, ...)`
- **L981** — `sync_client_barrier_collision(...)` / `clear_client_barrier_tracking()` (syncs client `Room1->Coll` `0x0009` from `CastBridge::world_objects`)
- **L1081** — `clear_client_barrier_tracking()` (resets stamped `Room1->Coll` bits via live player room before clearing tracking)
- **L1342 / L1367** — `install_hud_hook()` / `uninstall_hud_hook(bool process_terminating)`

## `src/server/spell_world.cpp` (1190 lines)

- **L47** — `namespace magicka::server::world`
- **L270** — `void prune_stale_unit_states(...)` (multiplayer tick-aware cleanup using `activePlayerKeys` list)
- **L411** — `bool is_protected_from_rain(std::uint64_t unitKey, std::uint8_t actNo, const Point& pos)` (protection inside same-Act `ShieldSphere` dome)
- **L447** — `build_world_object_visuals(...)` (Act filtering and distance culling for client)
- **L511** — `bool has_boostable_shield(std::uint32_t playerId, std::uint8_t actNo, const Point& playerPos)`
- **L522** — `absorb_damage_with_mana(...)` (Mana Shield 20..50% into `STAT_MANA` when player's `overchargeEnabled` is active)
- **L555** — `bool boost_shields(std::uint32_t playerId, std::uint8_t actNo, const Point& playerPos)`
- **L583** — `void nullify_all(std::uint8_t actNo)` (Act-scoped reset of wards/shields/`aegisBuffTimerSec`)
- **L736** — `void filter_incoming_damage(...)` (multiplayer damage interception: statuses, in-Act dome/disc, wards, personal armor, Mana Shield, zero-overkill `PersonalShield`, `AegisOverkillMitigation`)

## `src/server/d2_server_api.hpp` (561 lines)

- **L172** — `read_monster_tactics(...)` (reads `dwTxtFileNo`, `MonsterData+0x16` flags, and `+0x1C` `anEnchants[9]`)
- **L325** — `consume_mana_for_overcharge(...)` (spends mana for Overcharge per `ManaSpendKind`)
- **L338** — `spend_exact_mana(...)` (exact mana deduction)
- **L480** — `has_line_collision(...)` (`D2Common #10686`) / `teleport_unit(...)` / `teleport_unit_exact(...)` (`bSkipWalkCheck=1`)
- **L520** — `get_level_id(...)` / `act_from_level_id(...)` / `is_town_level(...)` / `get_unit_act(...)` (`D2Common #10826`)

## `src/core/upgrades.cpp` (698 lines)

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

## `src/server/upgrade_store.cpp` (387 lines)

- **L107** — `UpgradeProfile sanitize_client_profile(...)` (clamps ranks, level requirements, and point cap from `C2S_ProfileHello`)
- **L189** — `void refresh_stats(void* player, std::uint32_t gameFrame, PlayerStoreState& current)` (reads `STAT_NEWSKILLS`/D2 gear and publishes `castCooldownScale`/`overchargeBonusPct`)
- **L253** — `void apply_client_hello(...)` (applies sanitized client profile and sets `loaded=true`)
- **L266** — `void ensure_loaded_and_sync(...)` (refreshes D2 stats without reading the Host's disk before `C2S_ProfileHello` arrives)
- **L272 / L295** — `try_allocate` / `try_respec` (per-player `STAT_NEWSKILLS` mutation and `pendingClientSave` flag)
- **L324 / L338 / L343** — `pop_snapshot_if_dirty` / `remove_player` / `save_now` (client-side persistence in `net_transport.cpp`)

## `src/client/upgrade_ui.cpp` (1063 lines)

- **L164** — `bool ui_var_open(...)` / **L169** — `void set_ui_var(...)` (`D2CLIENT_SetUiVar` `0xC2790`)
- **L187** — `void ensure_sprites(...)` (`grimoire_back`, `grimoire_icons`, `buysellbtn`)
- **L385** — `format_element_value(...)` / **L426** — `format_form_value(...)` / **L466** — `format_passive_value(...)` (live Overcharge % / -mana cost / Mana Shield %@M and caps)
- **L530** — `void draw_icon(...)` / **L551** — `void draw_sidebar(...)` / **L588** — `void draw_buttons(...)`
- **L613** — `void draw_skill_icons(...)` / **L678** — `void draw_magick_icons(...)` / **L709** — `void draw_arcanum(...)` (incl. `Arcane Ch.` badge, `FCR CD` and `Over [V:ON/OFF] +X.X% (MS Y%)` rows)
- **L765** — `void append_wrapped(...)` / **L830** — `void draw_tooltip(...)` (word-wrap without clipping, dynamic frame height, `bottom_margin=108` when `left<120` at 640×480 to prevent overlapping the Life Orb)
- **L893** — `bool is_open()` / **L897** — `set_open(...)` / **L907** — `toggle_open()` / **L918** — `contains_point(...)`
- **L926** — `bool handle_keydown(WPARAM vk)` / **L938** — `bool handle_mouse(UINT msg, int mouse_x, int mouse_y)`
- **L996** — `void draw_skill_tree(const d2::v113c::Modules& modules)` / **L1024** — `void unload_sprites(const char* reason)`
