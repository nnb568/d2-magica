#pragma once

#ifndef MAGICKA_CLIENT_VFX_RENDERER_HPP
#define MAGICKA_CLIENT_VFX_RENDERER_HPP

#include <cstdint>

#include "d2/d2_113c.hpp"
#include "shared/cast_bridge.hpp"

namespace magicka {
namespace client {
namespace vfx {

// Draws authentic Magicka 1 style world effects: magick rain, spell world
// objects, multi-layered beams, chained lightning and player status VFX.
void draw_world_vfx(const d2::v113c::Modules& modules,
                    unsigned screen_w,
                    unsigned screen_h,
                    const shared::PlayerHudSnapshot& hud,
                    const shared::ClientInputSnapshot& input,
                    std::uint32_t now_ms);

// Releases the cached Magicka VFX DC6 CellFiles so the next draw triggers a
// fresh load. reason is diagnostic only.
void unload_sprites(const char* reason);

// Draws the Magicka HUD overlays (status pills, shield/charge bars, magick
// prompt and weapon imbue badge) above the element queue.
void draw_magicka_hud(const d2::v113c::Modules& modules,
                      unsigned screen_w,
                      unsigned screen_h,
                      unsigned queue_top_y,
                      const shared::PlayerHudSnapshot& hud,
                      const shared::ClientInputSnapshot& input,
                      std::uint32_t now_ms);

} // namespace vfx
} // namespace client
} // namespace magicka

#endif // MAGICKA_CLIENT_VFX_RENDERER_HPP
