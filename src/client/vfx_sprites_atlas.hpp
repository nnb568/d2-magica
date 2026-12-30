#pragma once

#include <cstdint>

#include "core/magicka_core.hpp"
#include "d2/d2_113c.hpp"

namespace magicka::client::vfx::atlas {

// The three Magicka VFX DC6 sheets declared in shared/vfx_sprites.hpp.
enum class Sheet : std::uint8_t {
    Beams = 0,
    Particles = 1,
    World = 2,
};

// Blender-rendered Magicka 1 3D armor overlay sheets declared in
// shared/armor_sprites.hpp.
enum class ArmorSheet : std::uint8_t {
    Stone = 0,
    Ice = 1,
    Both = 2,
};

// Lazily loads all three VFX sheets through D2CLIENT_LoadUiImage_I. Once a load
// has been attempted the result is cached for the current game session.
void ensure_loaded(const d2::v113c::Modules& modules);

// Releases every cached CellFile so the next ensure_loaded triggers a fresh
// load. reason is diagnostic only.
void unload(const char* reason);

bool is_loaded(Sheet sheet);

// Draws one frame of sheet centered on (cx, cy). The DC6 ypos is the bottom
// edge of the frame, so the frame spans [cy - height, cy] vertically. Returns
// false when the sheet is not loaded, the frame is out of range or the frame is
// fully outside the screen.
bool draw_centered(const d2::v113c::Modules& modules, unsigned screen_w, unsigned screen_h,
                   Sheet sheet, int frame, int cx, int cy, int draw_mode_override = -1);

// Draws one white wizard silhouette frame from vfx_haste.dc6 aligned so its
// feet pivot sits at screen (feet_x, feet_y). draw_mode follows D2 DrawCellContext
// (0=25%, 1=50%, 2=75%, 3=additive glow, 5=opaque).
bool draw_haste_frame(const d2::v113c::Modules& modules, unsigned screen_w, unsigned screen_h,
                      int frame, int feet_x, int feet_y, int draw_mode);

// Draws one of the golden-white additive Haste cast-flash bloom frames centered
// at screen (cx, cy).
bool draw_haste_flash(const d2::v113c::Modules& modules, unsigned screen_w, unsigned screen_h,
                      int flash_idx, int cx, int cy);

// Draws one pose-synced Blender armor overlay frame aligned so its feet pivot
// sits at screen (feet_x, feet_y). draw_mode defaults to 5 (opaque).
bool draw_armor_frame(const d2::v113c::Modules& modules, unsigned screen_w, unsigned screen_h,
                      ArmorSheet armor, int frame, int feet_x, int feet_y, int draw_mode = 5);

// Draws one frame from vfx_frozen.dc6 (player/monster 3D frozen crystal or
// standalone elite stone armor shell) aligned to screen feet (feet_x, feet_y).
bool draw_frozen_frame(const d2::v113c::Modules& modules, unsigned screen_w, unsigned screen_h,
                       int frame, int feet_x, int feet_y, int draw_mode);

// Returns true once vfx_ground_fire.dc6 (D2 burning-house FX/FY/FZ flames) is loaded.
bool is_ground_fire_loaded();

// Draws one frame from vfx_ground_fire.dc6 (tier: 0=Small, 1=Medium, 2=Big;
// local_frame: 0..36) anchored with its ground pivot at (ground_x, ground_y).
// Defaults to draw_mode=3 (additive/screen glow matching D2 Trans=1).
bool draw_ground_fire_frame(const d2::v113c::Modules& modules, unsigned screen_w, unsigned screen_h,
                            int tier, int local_frame, int ground_x, int ground_y,
                            int draw_mode = 3);

// Returns true once vfx_enemy_stone.dc6 (4-tier perimeter Stone Bastion) is loaded.
bool is_enemy_stone_loaded();

// Draws one modular 3D granite piece from vfx_enemy_stone.dc6 (tier: 0..3,
// piece: 0..5) anchored with its 3D pivot at screen (anchor_x, anchor_y).
bool draw_enemy_stone_piece(const d2::v113c::Modules& modules, unsigned screen_w, unsigned screen_h,
                            int tier, int piece, int anchor_x, int anchor_y,
                            int draw_mode = 5);

// 0=Water, 1=Cold, 2=Fire, 3=Lightning, 4=Arcane, 5=Life, 6=Steam, 7=Poison.
// Priority: Arcane > Life > Lightning > Fire > Cold > Steam > Poison > Water.
// Defaults to 4 (Arcane).
int disc_index_for(Elements elements);

// kBeam*Base from shared/vfx_sprites.hpp for the dominant element. Defaults to
// the Arcane beam.
int beam_base_for(Elements elements);

// kWardRing*Base from shared/vfx_sprites.hpp for the dominant element.
// Defaults to the personal shield ring.
int ward_ring_frame_for(Elements elements);

// Maps elements to a burst animation on the Particles sheet (FireExpl,
// ArcaneExpl, LifeHeal, LightningBurst, ColdMist, WaterSplash, SteamCloud,
// PoisonCloud, EarthDebris).
void element_burst_for(Elements elements, int& base_frame, int& frame_count);

}  // namespace magicka::client::vfx::atlas
