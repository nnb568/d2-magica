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

- **L30** — `namespace magicka::server`
- **L31** — `namespace (anonymous)` (`PlayerSession`, `ActWeatherState`, `ActiveCasterScope`, `g_players`)
- **L335** — `is_overcharge_enabled()` / **L340** — `spend_overcharge_factor(...)` (checks active caster's Overcharge `[V]` toggle, 0 mana when OFF, 0 OOM lockout)
- **L623** — `ensure_enemy_defenses(...)` (initializes elite wards and breakable `StoneArmor`/`PersonalShield` from `MonsterData`)
- **L644** — `is_town_protected_ally(...)` / **L652** — `apply_direct_hit(...)` (true-owner `effectiveIsSelf`, `was_greased` capture, town co-op FF protection, `Steam` split, Undead inversion, enemy wards/armor, Mana Shield)
- **L1247** — `bool trigger_mine(...)` / **L1271** — `trigger_mines_in_radius(...)` / **L1291** — `trigger_mines_in_cone(...)` / **L1319** — `trigger_mines_along_segment(...)` (Act-filtered mine detonation)
- **L1341** — `void interact_grease_puddles(...)` (ignition `greaseIgniteTickMs` + `kSfxFireOnFire` / extinguishing with water)
- **L1372** — `bool is_wall_object(...)` / **L1378** — `trigger_wall_explosion(...)` / **L1593** — `damage_wall(...)` / **L1627..1672** — `damage_walls_in_radius/cone/along_segment(...)`
- **L1934** — `apply_wall_spawn_impact(...)` / **L1973** — `spawn_shield_ring(...)` / **L2035** — `spawn_shield_arc(...)` (`actNo`, `ShieldHpMultiplier`, `WallHpDecayPerSecond`, `1 s × Ice` TTL, Overcharge HP)
- **L2106** — `lightning_d2_range(...)` / **L2123** — `fire_lightning_bolt_step(...)`
- **L2338** — `tick_channel(...)` (`PlayerSession&`, long-range beams, sprays, lightning, Overcharge)
- **L2836** — `bool handle_magick(...)` (per-player per-Magick cooldowns, per-Act weather)
- **L3092** — `apply_self_shield(...)` / **L3342** — `cast_area(...)` / **L3599** — `cast_force(...)` / **L4156** — `unleash_weapon(...)` / **L4440** — `handle_command(...)` (server-authoritative `EvaluateSpell` + Magick verification, per-player server cooldowns, `250 ms` self-hazard CD, channel cancellation)
- **L4775** — `tick_unit_states(...)` (`ActiveCasterScope` for Burning DoT, per-player `PersonalShield` mana sustain, `dryTimer`, `BurningDotMultiplier`, `aegisBuffTimerSec`)
- **L5511** — `enforce_shield_barrier_on_player(...)` (with `ShieldSphere` proximity guard) / **L5618** — `tick_world_objects(...)` (native `Room1->Coll` collision + town-FF guards + true-owner hits, mines, walls, storms)
- **L6123** — `publish_client_state(...)` (targeted S2C broadcast: `UpgradeState`, discrete `HudState`, Act/distance-filtered `WorldSnapshot`, `BeamsSnapshot`, delta `ArcEvents`/`CastEffectEvents`, `UnitStatuses`, `Sounds`)
- **L6515** — `on_tick(...)` / **L6742** — `on_reset()` (per-command liveness/pos refresh, disconnect speed/hit-group cleanup, safe UAF-free reset)

## `src/client/vfx_renderer.cpp` (5003 lines)

- **L20** — `namespace magicka::client::vfx`
- **L81** — `bool clip_line_to_viewport(...)` / **L129** — `void draw_line(...)` (Liang-Barsky viewport segment clipping without angle distortion off-screen)
- **L506** — `void draw_spray_plume(...)` (unified volumetric 3D plume renderer for all 5 spray elements with nozzle, puffs, and rise)
- **L777** — `void draw_beam_spirals(...)` (animated spiral ribbons for pure `Arcane`/`Life` beams matching `Railgun.RenderData`)
- **L840** — `void draw_jagged_lightning_beam(...)` (jagged zigzag bolt with stack scaling for all `Arcane`/`Life + Lightning` synergies, without `<><><>` diamonds or parasitic wireframe spirals)
- **L989** — `void draw_beam_impact(...)` (strictly element-appropriate beam impact effects without spurious lightning)
- **L1063** — `void draw_beam(...)` (multi-layered beam renderer for all single- and multi-element `Arcane`/`Life` synergies)
- **L1366** — `void draw_lightning_bolt(...)` (smooth fade `sqrt((1-age)*1.45)`, 2-octave displacement without back-loops, forked branches, elemental tint) / **L1829** — `void draw_lightning_arc(...)` (dispatcher by `LightningArcKind`)
- **L1853** — `IsoBasis build_iso_basis(...)`
- **L1896** — `void draw_world_shield_sphere(...)` (golden 3D dome + base ring, without horizontal zebra banding when the world atlas is loaded)
- **L1997** — `void draw_world_shield_disc(...)` (curved golden barrier wall with ribs and no circular artifacts)
- **L2095** — `void draw_burning_grease_fire(...)` (multi-hearth burning `Grease` renderer using original D2 burning-house fire sprites `FX`/`FY`/`FZ` from `vfx_ground_fire.dc6`: radial ignition frames 0..9, asynchronous loop 10..35 at 25 FPS, smooth fade-out, and Y-sorting)
- **L2247** — `void draw_world_object(...)` (incl. burning `GreasePuddle`, jagged `StoneWall`/`IceWall` spikes with elemental overlays, stone mine discs, and dedicated `LightningStorm` renderer)
- **L2711** — `void draw_cast_effects(...)` (volumetric sprays, `IceShard` with velocity trail without `ColdMist`, 4-tier boulders, `AreaNova`, authentic `PushArea` shockwave+dust ring and `PushForce` wind cone+dust plume)
- **L3533** — `void draw_unit_status_effects(...)` (unified clean renderer for `Wet`/`Burning`/`Cold`/`Frozen` — translucent 3D crystal `vfx_frozen.dc6` from `ice.xnb` with fallback — /`Greased`/`Poisoned`/`Healing`/`drySteam` for enemies and players on safe palette indices `<= 0xDF`)
- **L3783 / L3794 / L3885** — `find_client_player_unit(...)` (`D2CLIENT_FindClientSideUnit`) / `read_unit_player_pose(...)` / `read_player_render_pose(...)` (sub-pixel foot coordinates via `D2Common #10651/#11142 + 8px`, `bDirection -> dir16`, `dwMode`, and `dwGfxFrame >> 8`)
- **L3923** — `read_client_monster_pose(...)` (sub-pixel foot coordinates and `MonsterVisualMetrics` of live client monsters via `FindClientSideUnit(id, 1)` and `dwTxtFileNo`)
- **L3974** — `void draw_player_status_vfx(...)` (wards, pose-synced 3D armor `StoneArmor`/`IceArmor`/`IcedEarthArmor` from `vfx_armor_*.dc6`, personal shield, self-cast/zap + `draw_unit_status_effects(..., is_player=true)`)
- **L4214** — `void draw_haste_trail(...)` (3-tier additive white trail `vfx_haste.dc6` at `0.90` scale aligned to `pose.feetY` with 12 px overlap guard and `>0.72` Tier 0 window, plus compact `84×84` cast flash `draw_haste_flash` centered on torso `feet_y - 32`)
- **L4327** — `void draw_charge_swirl(...)` (inward-gathering soft dust/air wisps for held Push `p >= 0.14` with no blue wireframe polygons, elemental charge arcs for Earth/Ice)
- **L4399 / L4521** — `draw_enemy_stone_bastion(...)` / `draw_enemy_defense_vfx(...)` (size-adaptive perimeter stone bastion `vfx_enemy_stone.dc6` via `MonsterVisualMetrics`: `RimFull`/`RimChipped` plinth + 2–4 angled granite plates breaking down by `shieldHpRatio`, ward rings, `PersonalShield`, and adaptive overhead durability bar)
- **L4600** — `void draw_world_vfx(...)` (sub-pixel anchoring for local player, remote allies `unitType == 0`, and monsters `unitType != 0`, drawing `snapshot_unit_statuses()` and `draw_enemy_defense_vfx`)
- **L4746** — `void draw_magicka_hud(...)` (3-state badge `OVER OFF [V]` / `OVER +XX%` / `OVER OOM [V]`, 4px cyan cast cooldown bar, 144px shield bar with `[M XX%]`, `[CD X.Xs]` Magick cooldown)

## `src/client/input_hook.cpp` (1393 lines)

- **L22** — `namespace magicka::client`
- **L23** — `namespace (anonymous)`
- **L50** — *Section:* Magick scroll-wheel selector state
- **L85** — *Section:* RMB hold state
- **L116** — *Section:* Live aim mirror
- **L136** — *Section:* Diagnostics
- **L138** — `std::string log_path()`
- **L156** — `void log_line(const char* format, ...)`
- **L245** — `std::string queue_text(const ElementQueue& queue)`
- **L259** — `void log_queue(const char* context, const ElementQueue& queue)`
- **L264** — *Section:* D2 1.13c bindings
- **L266** — `HWND game_hwnd()`
- **L275** — `bool in_game()` / **L285** — `bool player_is_dead()`
- **L302** — `bool ui_var_open(std::uint32_t ui_var)`
- **L312** — `bool keyboard_blocked()`
- **L316** — `bool mouse_cast_blocked()` / **L326** — `bool mouse_over_d2_bottom_hud()`
- **L349** — `bool resolve_cursor_world_coords(std::int32_t& out_x, std::int32_t& out_y)`
- **L392** — *Section:* Shared client input mirror
- **L394** — `float clamp01(float value)`
- **L421** — `void publish_client_input()`
- **L444** — `bool sync_live_target(bool force)`
- **L463** — `bool push_cast_command(magicka::shared::CommandKind kind, const SpellBlueprint& spell, const std::optional<...`
- **L512** — `void cancel_active_cast(bool send_stop_channel)`
- **L536** — *Section:* Input handling
- **L538** — `bool element_for_key(WPARAM vk, Elements& element)`
- **L552** — `void log_spell(const char* source, const SpellBlueprint& spell, CastType cast_type)`
- **L564** — `bool is_shift_down(WPARAM wparam)`
- **L578 / L1149** — `wnd_proc_impl(...)` / `LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)` (world RMB empty queue → Force Push, `Shift+RMB` → Area Push, bottom 48px D2 HUD/belt pass-through, paired `WM_RBUTTONUP` swallow, Overcharge toggle on `V`, optimistic client cast/boost/Magick CD gate)
- **L1206** — `bool subclass(HWND hwnd)`
- **L1211** — `DWORD WINAPI poll_thread(LPVOID)`
- **L1226** — `ElementQueue& element_queue()` / **L1230** — `ElementQueue element_queue_snapshot()`
- **L1235** — `float current_charge_progress()`
- **L1248** — `void update_live_input_from_hud()`
- **L1303** — `void install_input_hook()`
- **L1326** — `void uninstall_input_hook(bool process_terminating)`

## `src/client/hud_hook.cpp` (1436 lines)

- **L35** — `namespace magicka::client`
- **L36** — `namespace (anonymous)`
- **L38** — *Section:* Diagnostics
- **L41** — `std::string log_path()`
- **L59** — `void log_line(const char* format, ...)`
- **L77** — *Section:* Verified 1.13c constants
- **L112** — *Section:* Hook state
- **L140** — *Section:* D2 1.13c bindings
- **L142** — `std::uint32_t read_u32(std::uintptr_t addr)`
- **L151** — `void* player_unit(const d2::v113c::Modules& modules)` / **L160** — `bool player_is_dead(void* player)`
- **L170** — `bool ui_var_open(const d2::v113c::Modules& modules, std::uint32_t ui_var)`
- **L181** — `void* load_ui_image_usercall(std::uintptr_t address, const char* filename, std::uint32_t filetype)`
- **L192** — `void delete_cell_file(void* cell)`
- **L206** — `void unload_elements(const char* reason)`
- **L217** — *Section:* Trampolines
- **L219** — `bool fits_rel32(std::uintptr_t from, std::uintptr_t to)`
- **L227** — `void store_rel32(std::uint8_t* out, std::uintptr_t from, std::uintptr_t to)`
- **L233** — `bool verify_bytes(std::uintptr_t addr, const std::uint8_t* expected, std::size_t len)`
- **L242** — `void* allocate_near(std::uintptr_t target)`
- **L266** — `void* build_trampoline(std::uintptr_t target, std::size_t prologue_size)`
- **L302** — `void release_trampolines()`
- **L313** — *Section:* Element icon rendering
- **L316** — `int frame_for_element(Elements element)`
- **L332** — `void screen_size(const d2::v113c::Modules& modules, unsigned& width, unsigned& height)`
- **L358** — `void ensure_elements_loaded(const d2::v113c::Modules& modules)`
- **L393** — `void draw_element_queue(const d2::v113c::Modules& modules)`
- **L469** — `void wheel_to_wide(...)` / **L481** — `int wheel_text_width(...)` / **L492** — `bool resolve_player_screen_pos(...)` / **L520** — `void draw_magick_bracket(...)`
- **L537** — `void draw_magick_wheel(...)` (centered Magick wheel under player's feet, red Magick CD timer `(X.Xs)`)
- **L694** — *Section:* Audio, weather and native gfx state overlays
- **L698** — `void play_sound_usercall(std::uintptr_t fn, std::int32_t sound_id, void* unit)`
- **L716** — `void drain_and_play_sounds(const d2::v113c::Modules& modules, void* player)`
- **L737** — `bool is_d2_raining(const d2::v113c::Modules& modules)` (`EnvParticlePool` `0x11BF68` + `!IsSnowing` `0x11BF78`, active particle count at `+0x114`, fallback `RainParticlePool`)
- **L781** — `bool toggle_gfx_state(const d2::v113c::Modules& modules, void* player, int state_id, bool enabled)`
- **L792 / L836** — `sync_player_gfx_states(...)` / `clear_player_gfx_states(...)`
- **L903 / L950** — `sync_enemy_stone_states(...)` / `clear_enemy_stone_states(...)` (native granite petrification for `StoneArmor` enemies via `D2Common #10945` `ToggleState` and state `185`)
- **L966** — `void sync_player_velocity(const d2::v113c::Modules& modules, void* player, ...)`
- **L1022 / L1081** — `sync_client_barrier_collision(...)` / `clear_client_barrier_tracking()` (syncs and resets client `Room1->Coll` `0x0009` from `CastBridge::world_objects`)
- **L1342 / L1367** — `install_hud_hook()` / `uninstall_hud_hook(bool process_terminating)`

## `src/server/spell_world.cpp` (1190 lines)

- **L49** — `namespace magicka::server::world`
- **L270** — `void prune_stale_unit_states(...)` (multiplayer tick-aware cleanup using `activePlayerKeys` list)
- **L414** — `bool is_protected_from_rain(std::uint64_t unitKey, std::uint8_t actNo, const Point& pos)` (protection inside same-Act `ShieldSphere` dome)
- **L450** — `build_world_object_visuals(...)` (Act filtering and distance culling for client)
- **L531** — `bool has_boostable_shield(std::uint32_t playerId, std::uint8_t actNo, const Point& playerPos)`
- **L542** — `absorb_damage_with_mana(...)` (Mana Shield 20..50% into `STAT_MANA` when player's `overchargeEnabled` is active)
- **L575** — `bool boost_shields(std::uint32_t playerId, std::uint8_t actNo, const Point& playerPos)`
- **L603** — `void nullify_all(std::uint8_t actNo)` (Act-scoped reset of wards/shields/`aegisBuffTimerSec`)
- **L761** — `void filter_incoming_damage(...)` (multiplayer damage interception: statuses, in-Act dome/disc, wards, personal armor, Mana Shield, zero-overkill `PersonalShield`, `AegisOverkillMitigation`)

## `src/server/d2_server_api.hpp` (561 lines)

- **L172** — `read_monster_tactics(...)` (reads `dwTxtFileNo`, `MonsterData+0x16` flags, and `+0x1C` `anEnchants[9]`)
- **L208..L232** — `get_level_id(...)` / `act_from_level_id(...)` / `is_town_level(...)` / `get_unit_act(...)` (`D2Common #10826`)
- **L367** — `consume_mana_for_overcharge(...)` (spends mana for Overcharge per `ManaSpendKind`)
- **L380** — `spend_exact_mana(...)` (exact mana deduction)
- **L489 / L500 / L511** — `has_line_collision(...)` (`D2Common #10686`) / `teleport_unit(...)` / `teleport_unit_exact(...)` (`bSkipWalkCheck=1`)

## `src/core/upgrades.cpp` (698 lines)

- **L233** — `std::uint32_t TotalSpentPoints(const UpgradeProfile& p)`
- **L243** — `bool IsMagickUnlocked(const UpgradeProfile& p, MagickType type)`
- **L248** — `bool IsMagickImplemented(MagickType type)`
- **L259** — `std::uint8_t MagickRequiredLevel(MagickType type)`
- **L277** — `std::uint8_t ArcanumRequiredLevel(ArcanumPassive passive)`
- **L364 / L382** — `bool CanAllocateUpgrade(...)` / `bool ApplyUpgradeAllocation(...)`
- **L394 / L402 / L436** — `float SoftSkillBonus(...)` / `float ElementDamageMultiplier(...)` / `float FormDamageMultiplier(...)`
- **L460 / L475 / L493** — `OverchargeBonus(...)` / `OverchargeManaCost(...)` / `OverchargeSpendFraction(...)`
- **L466 / L469** — `float ArcaneChannelingBonus(...)` / `float ShieldHpMultiplier(...)`
- **L498 / L502** — `ManaShieldAbsorbRatio(...)` / `ManaShieldCostPerHp(...)`
- **L506 / L510 / L536 / L537** — `CastCooldownScale(...)` (FCR) / `SpellCastCooldownMs(...)` / `ShieldBoostCooldownMs(...)` / `MagickCastCooldownMs(...)`
- **L587** — `float ChargeTimeScale(...)`
- **L618 / L621 / L637** — `float QueueSpeedPenaltyPerSlotPct(...)` / `float MultiElementPiercePct(...)` / `float MagickPowerMultiplier(...)`
- **L666 / L680** — `std::string SerializeUpgradeProfile(...)` / `bool DeserializeUpgradeProfile(...)`

## `src/server/upgrade_store.cpp` (387 lines)

- **L108** — `UpgradeProfile sanitize_client_profile(...)` (clamps ranks, level requirements, and point cap from `C2S_ProfileHello`)
- **L194** — `void refresh_stats(void* player, std::uint32_t gameFrame, PlayerStoreState& current)` (reads `STAT_NEWSKILLS`/D2 gear and publishes `castCooldownScale`/`overchargeBonusPct`)
- **L259** — `void apply_client_hello(...)` (applies sanitized client profile and sets `loaded=true`)
- **L279** — `void ensure_loaded_and_sync(...)` (refreshes D2 stats without reading the Host's disk before `C2S_ProfileHello` arrives)
- **L285 / L315** — `try_allocate` / `try_respec` (per-player `STAT_NEWSKILLS` mutation and `pendingClientSave` flag)
- **L344 / L358 / L363** — `pop_snapshot_if_dirty` / `remove_player` / `save_now` (client-side persistence in `net_transport.cpp`)

## `src/client/upgrade_ui.cpp` (1063 lines)

- **L165** — `bool ui_var_open(...)` / **L170** — `void set_ui_var(...)` (`D2CLIENT_SetUiVar` `0xC2790`)
- **L188** — `void ensure_sprites(...)` (`grimoire_back`, `grimoire_icons`, `buysellbtn`)
- **L386 / L427 / L466** — `format_element_value(...)` / `format_form_value(...)` / `format_passive_value(...)` (live Overcharge % / -mana cost / Mana Shield %@M and caps)
- **L536 / L557 / L594** — `void draw_icon(...)` / `void draw_sidebar(...)` / `void draw_buttons(...)`
- **L619 / L684 / L709** — `void draw_skill_icons(...)` / `void draw_magick_icons(...)` / `void draw_arcanum(...)` (incl. `Arcane Ch.` badge, `FCR CD` and `Over [V:ON/OFF] +X.X% (MS Y%)` rows)
- **L777 / L833** — `void append_wrapped(...)` / `void draw_tooltip(...)` (word-wrap without clipping, dynamic frame height, `bottom_margin=108` when `left<120` at 640×480 to prevent overlapping the Life Orb)
- **L905 / L909 / L919 / L930** — `bool is_open()` / `set_open(...)` / `toggle_open()` / `contains_point(...)`
- **L938 / L950** — `bool handle_keydown(WPARAM vk)` / `bool handle_mouse(UINT msg, int mouse_x, int mouse_y)`
- **L1008 / L1036** — `void draw_skill_tree(const d2::v113c::Modules& modules)` / `void unload_sprites(const char* reason)`
