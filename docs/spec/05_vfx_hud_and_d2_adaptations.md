# VFX, HUD, and Diablo II 1.13c Adaptation

## 1. 2D Engine Constraints and Scale

Diablo II runs on an isometric 2D plane at 25 ticks/s (`dt = 0.04 s`): there is no Magicka 3D physics, vertical ballistics, Z-collision, or dynamic 3D lighting.

| Magicka | D2 Adaptation |
| --- | --- |
| Spray / Railgun: 0.25 s tick | 6 frames (0.24 s) |
| Lightning Force: 8 arcs at 0.125 s | 3 frames |
| Lightning Area: 32 arcs at 0.031 s | 1 frame, ~25–32 arcs |
| 1 m world distance | ~1.5–2 sub-tiles; screen radius ~25 sub-tiles maps to ~15 m Railgun |
| 3D space | D2 world coordinates and collision, no elevation |

### Replacing 3D Mechanics

- Earth boulder — linear missile; speed scales with charge, range is bounded by charge. Impacting a wall or unit detonates with additive splash.
- Ice shards — fan of `3 × m_Ice` 2D projectiles spreading up to `±45° × (1 − Charge)`; piercing is controlled by hit rules.
- Self boulder/ice drop is replaced by an explosion at the caster, either immediately or after an 8–12 frame shadow delay.
- Push / Water / Knockback displace the target across walkable D2 tiles; heavy Stone/Ice Armor grants knockback immunity.
- Sphere — ring of segments with shared HP blocking enemy missiles/movement; Disc and Wall — arc/segment in front of the caster. Elemental Storm — walkable ground zone dealing periodic damage.

## 2. Statuses, Queue, and HUD

The 5-element queue and status effects are stored in mod state keyed by `dwUnitId`, separate from D2 mana. Statuses tick on game frames and sync with matching D2 states and movement speed. D2 resistances map to elements (e.g., Arcane → Magic, Earth → Physical, Ice → Physical + Cold).

In original Magicka, every status reads through four channels: model appearance, particles, audio, and HUD icon. In D2 this means a native GFX state/overlay, VFX, SFX, and a HUD indicator; missing any channel degrades readability.

The current HUD displays the status bar (`WET`, `BURN`, `COLD`, `FROZEN`, `GREASE`, `POISON`, `HASTE`, `INVIS`, `WARD`, `RAIN`), shield/armor HP bar, charge bar, `[SPACE] <Magick>` prompt, and imbued weapon state. The queue renders icons from `elements.dc6`. Native D2 GFX states include FREEZE, COLD, BLAZE, POISON, ENERGYSHIELD, BONEARMOR, SHIVERARMOR, CYCLONEARMOR, FADE, ENCHANT, and STUNNED; Wet is shown via HUD/VFX rather than a dedicated native state.

Rain requires on-screen precipitation and audio; magical rain lasts 17.5 s and applies Wet / extinguishes fire every 0.25 s on unprotected targets. The HUD hook also reads D2 ambient weather rain. SFX play on the client via `D2CLIENT_PlaySound_I` from the `SoundEvent` queue in CastBridge.

Every server-spawned missile must set `ClientSend=1` in `Missiles.txt`. `CelFile`, `NumDirections`, and `AnimLen` must match the actual DC6 animation (direction and frame counts); otherwise the client will fail to render the projectile properly.

## 3. Current VFX Pipeline

- `tools/build_magicka_vfx.py` together with `tools/vfx_dc6_lib.py` extracts/processes Magicka textures, builds DC6 sheets, and generates `src/shared/vfx_sprites.hpp` for the three core atlases (`vfx_beams.dc6`, `vfx_particles.dc6`, `vfx_world.dc6`) in `data\global\ui\magicka\`. Additional specialized pipelines produce `vfx_haste.dc6` (`tools/build_haste_vfx.py`), `vfx_ground_fire.dc6` (`tools/build_ground_fire_vfx.py`), `vfx_enemy_stone.dc6` (`tools/build_enemy_stone_vfx.py`), and 3D armor/frozen atlases `vfx_armor_{stone,ice,both}.dc6` + `vfx_frozen.dc6` (`tools/build_armor_vfx.py`).
- `elements.dc6` is a separate HUD queue icon sheet loaded by `hud_hook.cpp`.
- `src/client/vfx_sprites_atlas.hpp/.cpp` lazily loads all 10 DC6 atlas slots via `D2CLIENT_LoadUiImage_I`, selects frames, and draws DC6 sprites via D2GFX.
- `src/shared/cast_bridge.hpp` carries visual data between server and client: `ActiveBeamVisual`, `LightningArcVisual`, `WorldObjectVisual`, `CastEffectVisual`, `SoundEvent`, player HUD state (`PlayerHudSnapshot`), and `ClientInputSnapshot`.
- `CastEffectVisual` supports 17 kinds: `SprayPuff`, `EarthBoulder`, `MagmaBoulder`, `IceBoulder`, `IceShard`, `ElementBolt`, `AreaNova`, `ImpactBurst`, `FirePillar`, `MeteorFall`, `BlizzardShard`, `TornadoFunnel`, `TeleportFlash`, `LightningImpact`, `WeaponWave`, `PushArea`, `PushForce`.
- `vfx_renderer.cpp` draws beams, lightning arcs, world objects, cast effects, Rain, and statuses with DC6 sprites. If a sprite sheet is unavailable, procedural rendering (lines/geometry) remains as a fallback.
- `unload_sprites()` frees loaded CellFiles on game exit and HUD hook teardown; the HUD separately frees `elements.dc6`.

## 4. Railgun: 2D Beam Crossing

Instead of 3D minimum beam distance, check pairs of 2D line segments up to the first obstacle, shield, or unit. Target beam length is up to 15 m with a 0.75 m width tolerance. On intersection at point X:

1. If elements are opposite, one beam is Arcane, or directions are nearly opposing (`dot < −0.92`), detonate at X after 6 frames dealing combined beam damage × ArcaneMultiplier and terminate both beams.
2. Otherwise clip both beams at X and spawn a child beam along `normalize(dirA + dirB)` with combined damage; maximum chain depth is 6.

This describes target behavior: **2D Beam Crossing is not yet implemented**.
