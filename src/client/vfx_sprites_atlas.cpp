#include "client/vfx_sprites_atlas.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>

#include "d2/patcher.hpp"
#include "shared/armor_sprites.hpp"
#include "shared/enemy_stone_sprites.hpp"
#include "shared/ground_fire_sprites.hpp"
#include "shared/haste_sprites.hpp"
#include "shared/vfx_sprites.hpp"

namespace magicka::client::vfx::atlas {
namespace {

constexpr unsigned kSheetCount = 3;
constexpr unsigned kHasteSheetIndex = kSheetCount;
constexpr unsigned kArmorStoneSlot = kSheetCount + 1;
constexpr unsigned kArmorIceSlot = kSheetCount + 2;
constexpr unsigned kArmorBothSlot = kSheetCount + 3;
constexpr unsigned kFrozenSlot = kSheetCount + 4;
constexpr unsigned kGroundFireSlot = kSheetCount + 5;
constexpr unsigned kEnemyStoneSlot = kSheetCount + 6;
constexpr unsigned kTotalCellSlots = kSheetCount + 7;

using DrawCellContextFn = void(__stdcall*)(const d2::v113c::CellContext*, DWORD, DWORD,
                                           DWORD, DWORD, const void*);

struct SheetDef {
    const char* path;
    std::int32_t frame_count;
    const vfx_sprites::FrameInfo* frames;
};

constexpr SheetDef kSheets[kSheetCount] = {
    {vfx_sprites::kBeamsPath, vfx_sprites::kBeamsFrameCount, vfx_sprites::kBeamsFrames},
    {vfx_sprites::kParticlesPath, vfx_sprites::kParticlesFrameCount,
     vfx_sprites::kParticlesFrames},
    {vfx_sprites::kWorldPath, vfx_sprites::kWorldFrameCount, vfx_sprites::kWorldFrames},
};

std::atomic<void*> g_cells[kTotalCellSlots] = {};
std::atomic<bool> g_load_attempted[kTotalCellSlots] = {};
std::atomic<std::uintptr_t> g_draw_cell_base{0};
std::atomic<std::uintptr_t> g_draw_cell_fn{0};

// D2CLIENT_LoadUiImage_I custom regcall: eax = filename, [esp+4] = filetype,
// callee cleans the stack argument (ret 4) and returns the CellFile* in eax.
// Same inline asm as hud_hook.cpp (built with -masm=intel).
void* load_ui_image_usercall(std::uintptr_t address, const char* filename,
                             std::uint32_t filetype) {
    void* result = nullptr;
    __asm__ __volatile__("push %[filetype]\n\t"
                         "call %[target]"
                         : "=a"(result), [target] "+c"(address), [filetype] "+d"(filetype)
                         : "0"(filename)
                         : "memory", "cc");
    return result;
}

void delete_cell_file(void* cell) {
    if (cell == nullptr) {
        return;
    }
    const d2::v113c::Modules modules = d2::v113c::resolve_modules();
    const std::uintptr_t fn =
        d2::v113c::ordinal(modules.d2cmp, d2::v113c::d2cmp::DeleteCellFile);
    if (fn == 0) {
        return;
    }
    (void)d2::patcher::call_stdcall<DWORD>(fn, cell);
}

unsigned sheet_index(Sheet sheet) {
    const unsigned index = static_cast<unsigned>(sheet);
    return index < kSheetCount ? index : 0;
}

// D2GFX_DrawCellContext is resolved once per d2gfx base instead of on every
// sprite draw.
std::uintptr_t draw_cell_fn_for(std::uintptr_t d2gfx_base) {
    if (d2gfx_base == 0) {
        return 0;
    }
    std::uintptr_t fn = g_draw_cell_fn.load(std::memory_order_acquire);
    if (fn != 0 && g_draw_cell_base.load(std::memory_order_acquire) == d2gfx_base) {
        return fn;
    }
    fn = d2::v113c::ordinal(d2gfx_base, d2::v113c::d2gfx::DrawCellContext);
    if (fn != 0) {
        g_draw_cell_base.store(d2gfx_base, std::memory_order_release);
        g_draw_cell_fn.store(fn, std::memory_order_release);
    }
    return fn;
}

void load_sheet(const d2::v113c::Modules& modules, unsigned index) {
    if (g_load_attempted[index].load(std::memory_order_acquire)) {
        return;
    }

    // D2Client may not be initialised during early draw calls, so verify the
    // module and export before latching the one-shot attempt flag. Otherwise a
    // pre-init call would permanently block the real load.
    if (modules.d2client == 0) {
        return;
    }
    const std::uintptr_t fn =
        d2::v113c::rva(modules.d2client, d2::v113c::d2client::LoadUiImage_I);
    if (fn == 0) {
        return;
    }

    bool expected = false;
    if (!g_load_attempted[index].compare_exchange_strong(expected, true,
                                                         std::memory_order_acq_rel)) {
        return;
    }

    const char* path = nullptr;
    switch (index) {
        case kHasteSheetIndex:
            path = haste_sprites::kHastePath;
            break;
        case kArmorStoneSlot:
            path = armor_sprites::kArmorStonePath;
            break;
        case kArmorIceSlot:
            path = armor_sprites::kArmorIcePath;
            break;
        case kArmorBothSlot:
            path = armor_sprites::kArmorBothPath;
            break;
        case kFrozenSlot:
            path = armor_sprites::kFrozenPath;
            break;
        case kGroundFireSlot:
            path = ground_fire_sprites::kGroundFirePath;
            break;
        case kEnemyStoneSlot:
            path = enemy_stone_sprites::kEnemyStonePath;
            break;
        default:
            path = kSheets[index].path;
            break;
    }
    void* cell = load_ui_image_usercall(fn, path, 0);
    g_cells[index].store(cell, std::memory_order_release);
}

bool has_element(Elements elements, Elements test) {
    return (static_cast<std::uint16_t>(elements) & static_cast<std::uint16_t>(test)) != 0;
}

}  // namespace

void ensure_loaded(const d2::v113c::Modules& modules) {
    for (unsigned i = 0; i < kTotalCellSlots; ++i) {
        if (g_cells[i].load(std::memory_order_acquire) != nullptr) {
            continue;
        }
        load_sheet(modules, i);
    }
}

void unload(const char* reason) {
    (void)reason;
    for (unsigned i = 0; i < kTotalCellSlots; ++i) {
        void* cell = g_cells[i].exchange(nullptr, std::memory_order_acq_rel);
        g_load_attempted[i].store(false, std::memory_order_release);
        delete_cell_file(cell);
    }
}

bool is_loaded(Sheet sheet) {
    return g_cells[sheet_index(sheet)].load(std::memory_order_acquire) != nullptr;
}

bool draw_centered(const d2::v113c::Modules& modules, unsigned screen_w, unsigned screen_h,
                   Sheet sheet, int frame, int cx, int cy, int draw_mode_override) {
    const unsigned index = sheet_index(sheet);
    const SheetDef& def = kSheets[index];
    if (frame < 0 || frame >= def.frame_count) {
        return false;
    }

    void* cell = g_cells[index].load(std::memory_order_acquire);
    if (cell == nullptr) {
        ensure_loaded(modules);
        cell = g_cells[index].load(std::memory_order_acquire);
        if (cell == nullptr) {
            return false;
        }
    }

    const std::uintptr_t draw_cell_fn = draw_cell_fn_for(modules.d2gfx);
    if (draw_cell_fn == 0) {
        return false;
    }

    const vfx_sprites::FrameInfo& info = def.frames[frame];
    const int width = static_cast<int>(info.width);
    const int height = static_cast<int>(info.height);
    const int draw_x = cx - width / 2;
    const int draw_y = cy + height / 2;

    const int screen_w_i = static_cast<int>(screen_w);
    const int screen_h_i = static_cast<int>(screen_h);
    const bool outside = draw_x + width <= 0 || draw_x >= screen_w_i || draw_y - height >= screen_h_i ||
                         draw_y <= 0;
    if (outside) {
        return false;
    }

    DWORD mode = static_cast<DWORD>(info.draw_mode);
    if (draw_mode_override >= 0) {
        mode = static_cast<DWORD>(draw_mode_override);
    }

    d2::v113c::CellContext ctx;
    std::memset(&ctx, 0, sizeof(ctx));
    ctx.nCellNo = static_cast<std::uint32_t>(frame);
    ctx.pCellFile = cell;

    const auto draw_cell = reinterpret_cast<DrawCellContextFn>(draw_cell_fn);
    draw_cell(&ctx, static_cast<DWORD>(draw_x), static_cast<DWORD>(draw_y), 0xFFFFFFFFu, mode,
              nullptr);
    return true;
}

bool draw_haste_frame(const d2::v113c::Modules& modules, unsigned screen_w, unsigned screen_h,
                      int frame, int feet_x, int feet_y, int draw_mode) {
    if (frame < 0 || frame >= haste_sprites::kFlashBase) {
        return false;
    }

    void* cell = g_cells[kHasteSheetIndex].load(std::memory_order_acquire);
    if (cell == nullptr) {
        ensure_loaded(modules);
        cell = g_cells[kHasteSheetIndex].load(std::memory_order_acquire);
        if (cell == nullptr) {
            return false;
        }
    }

    const std::uintptr_t draw_cell_fn = draw_cell_fn_for(modules.d2gfx);
    if (draw_cell_fn == 0) {
        return false;
    }

    const int draw_x = feet_x - haste_sprites::kPivotX;
    const int draw_y = feet_y + (haste_sprites::kCanvasH - haste_sprites::kPivotY);
    const int screen_w_i = static_cast<int>(screen_w);
    const int screen_h_i = static_cast<int>(screen_h);
    const bool outside = draw_x + haste_sprites::kCanvasW <= 0 || draw_x >= screen_w_i ||
                         draw_y - haste_sprites::kCanvasH >= screen_h_i || draw_y <= 0;
    if (outside) {
        return false;
    }

    d2::v113c::CellContext ctx;
    std::memset(&ctx, 0, sizeof(ctx));
    ctx.nCellNo = static_cast<std::uint32_t>(frame);
    ctx.pCellFile = cell;

    const auto draw_cell = reinterpret_cast<DrawCellContextFn>(draw_cell_fn);
    draw_cell(&ctx, static_cast<DWORD>(draw_x), static_cast<DWORD>(draw_y), 0xFFFFFFFFu,
              static_cast<DWORD>(draw_mode), nullptr);
    return true;
}

bool draw_haste_flash(const d2::v113c::Modules& modules, unsigned screen_w, unsigned screen_h,
                      int flash_idx, int cx, int cy) {
    if (flash_idx < 0 || flash_idx >= haste_sprites::kFlashCount) {
        return false;
    }

    void* cell = g_cells[kHasteSheetIndex].load(std::memory_order_acquire);
    if (cell == nullptr) {
        ensure_loaded(modules);
        cell = g_cells[kHasteSheetIndex].load(std::memory_order_acquire);
        if (cell == nullptr) {
            return false;
        }
    }

    const std::uintptr_t draw_cell_fn = draw_cell_fn_for(modules.d2gfx);
    if (draw_cell_fn == 0) {
        return false;
    }

    const int draw_x = cx - haste_sprites::kFlashW / 2;
    const int draw_y = cy + haste_sprites::kFlashH / 2;
    const int screen_w_i = static_cast<int>(screen_w);
    const int screen_h_i = static_cast<int>(screen_h);
    const bool outside = draw_x + haste_sprites::kFlashW <= 0 || draw_x >= screen_w_i ||
                         draw_y - haste_sprites::kFlashH >= screen_h_i || draw_y <= 0;
    if (outside) {
        return false;
    }

    d2::v113c::CellContext ctx;
    std::memset(&ctx, 0, sizeof(ctx));
    ctx.nCellNo = static_cast<std::uint32_t>(haste_sprites::kFlashBase + flash_idx);
    ctx.pCellFile = cell;

    const auto draw_cell = reinterpret_cast<DrawCellContextFn>(draw_cell_fn);
    draw_cell(&ctx, static_cast<DWORD>(draw_x), static_cast<DWORD>(draw_y), 0xFFFFFFFFu,
              3u, nullptr);
    return true;
}

bool draw_armor_slot_frame(const d2::v113c::Modules& modules, unsigned screen_w,
                           unsigned screen_h, unsigned slot, int frame, int max_frames,
                           int feet_x, int feet_y, int draw_mode) {
    if (frame < 0 || frame >= max_frames) {
        return false;
    }

    void* cell = g_cells[slot].load(std::memory_order_acquire);
    if (cell == nullptr) {
        ensure_loaded(modules);
        cell = g_cells[slot].load(std::memory_order_acquire);
        if (cell == nullptr) {
            return false;
        }
    }

    const std::uintptr_t draw_cell_fn = draw_cell_fn_for(modules.d2gfx);
    if (draw_cell_fn == 0) {
        return false;
    }

    const int draw_x = feet_x - armor_sprites::kPivotX;
    const int draw_y = feet_y + (armor_sprites::kCanvasH - armor_sprites::kPivotY);
    const int screen_w_i = static_cast<int>(screen_w);
    const int screen_h_i = static_cast<int>(screen_h);
    const bool outside = draw_x + armor_sprites::kCanvasW <= 0 || draw_x >= screen_w_i ||
                         draw_y - armor_sprites::kCanvasH >= screen_h_i || draw_y <= 0;
    if (outside) {
        return false;
    }

    d2::v113c::CellContext ctx;
    std::memset(&ctx, 0, sizeof(ctx));
    ctx.nCellNo = static_cast<std::uint32_t>(frame);
    ctx.pCellFile = cell;

    const auto draw_cell = reinterpret_cast<DrawCellContextFn>(draw_cell_fn);
    draw_cell(&ctx, static_cast<DWORD>(draw_x), static_cast<DWORD>(draw_y), 0xFFFFFFFFu,
              static_cast<DWORD>(draw_mode), nullptr);
    return true;
}

bool draw_armor_frame(const d2::v113c::Modules& modules, unsigned screen_w, unsigned screen_h,
                      ArmorSheet armor, int frame, int feet_x, int feet_y, int draw_mode) {
    unsigned slot = kArmorStoneSlot;
    if (armor == ArmorSheet::Ice) {
        slot = kArmorIceSlot;
    } else if (armor == ArmorSheet::Both) {
        slot = kArmorBothSlot;
    }
    return draw_armor_slot_frame(modules, screen_w, screen_h, slot, frame,
                                 armor_sprites::kArmorTotalFrames, feet_x, feet_y, draw_mode);
}

bool draw_frozen_frame(const d2::v113c::Modules& modules, unsigned screen_w, unsigned screen_h,
                       int frame, int feet_x, int feet_y, int draw_mode) {
    return draw_armor_slot_frame(modules, screen_w, screen_h, kFrozenSlot, frame,
                                 armor_sprites::kFrozenTotalFrames, feet_x, feet_y, draw_mode);
}

bool is_ground_fire_loaded() {
    return g_cells[kGroundFireSlot].load(std::memory_order_acquire) != nullptr;
}

bool draw_ground_fire_frame(const d2::v113c::Modules& modules, unsigned screen_w, unsigned screen_h,
                            int tier, int local_frame, int ground_x, int ground_y,
                            int draw_mode) {
    if (tier < 0 || tier >= ground_fire_sprites::kTierCount) {
        return false;
    }
    const ground_fire_sprites::TierMetrics& m = ground_fire_sprites::kTiers[tier];
    if (local_frame < 0 || local_frame >= m.frameCount) {
        return false;
    }

    void* cell = g_cells[kGroundFireSlot].load(std::memory_order_acquire);
    if (cell == nullptr) {
        ensure_loaded(modules);
        cell = g_cells[kGroundFireSlot].load(std::memory_order_acquire);
        if (cell == nullptr) {
            return false;
        }
    }

    const std::uintptr_t draw_cell_fn = draw_cell_fn_for(modules.d2gfx);
    if (draw_cell_fn == 0) {
        return false;
    }

    const int draw_x = ground_x - m.pivotX;
    const int draw_y = ground_y + (m.height - m.pivotY);
    const int screen_w_i = static_cast<int>(screen_w);
    const int screen_h_i = static_cast<int>(screen_h);
    const bool outside = draw_x + m.width <= 0 || draw_x >= screen_w_i ||
                         draw_y - m.height >= screen_h_i || draw_y <= 0;
    if (outside) {
        return false;
    }

    d2::v113c::CellContext ctx;
    std::memset(&ctx, 0, sizeof(ctx));
    ctx.nCellNo = static_cast<std::uint32_t>(m.baseFrame + local_frame);
    ctx.pCellFile = cell;

    const auto draw_cell = reinterpret_cast<DrawCellContextFn>(draw_cell_fn);
    draw_cell(&ctx, static_cast<DWORD>(draw_x), static_cast<DWORD>(draw_y), 0xFFFFFFFFu,
              static_cast<DWORD>(draw_mode), nullptr);
    return true;
}

bool is_enemy_stone_loaded() {
    return g_cells[kEnemyStoneSlot].load(std::memory_order_acquire) != nullptr;
}

bool draw_enemy_stone_piece(const d2::v113c::Modules& modules, unsigned screen_w, unsigned screen_h,
                            int tier, int piece, int anchor_x, int anchor_y,
                            int draw_mode) {
    if (tier < 0 || tier >= enemy_stone_sprites::kTierCount ||
        piece < 0 || piece >= enemy_stone_sprites::kPieceCount) {
        return false;
    }
    const enemy_stone_sprites::PieceMetrics& m =
        enemy_stone_sprites::kPieces[tier][piece];

    void* cell = g_cells[kEnemyStoneSlot].load(std::memory_order_acquire);
    if (cell == nullptr) {
        ensure_loaded(modules);
        cell = g_cells[kEnemyStoneSlot].load(std::memory_order_acquire);
        if (cell == nullptr) {
            return false;
        }
    }

    const std::uintptr_t draw_cell_fn = draw_cell_fn_for(modules.d2gfx);
    if (draw_cell_fn == 0) {
        return false;
    }

    const int draw_x = anchor_x - m.pivotX;
    const int draw_y = anchor_y + (m.height - m.pivotY);
    const int screen_w_i = static_cast<int>(screen_w);
    const int screen_h_i = static_cast<int>(screen_h);
    const bool outside = draw_x + m.width <= 0 || draw_x >= screen_w_i ||
                         draw_y - m.height >= screen_h_i || draw_y <= 0;
    if (outside) {
        return false;
    }

    d2::v113c::CellContext ctx;
    std::memset(&ctx, 0, sizeof(ctx));
    ctx.nCellNo = static_cast<std::uint32_t>(m.frame);
    ctx.pCellFile = cell;

    const auto draw_cell = reinterpret_cast<DrawCellContextFn>(draw_cell_fn);
    draw_cell(&ctx, static_cast<DWORD>(draw_x), static_cast<DWORD>(draw_y), 0xFFFFFFFFu,
              static_cast<DWORD>(draw_mode), nullptr);
    return true;
}

int disc_index_for(Elements elements) {
    if (has_element(elements, Elements::Arcane)) {
        return 4;
    }
    if (has_element(elements, Elements::Life)) {
        return 5;
    }
    if (has_element(elements, Elements::Lightning)) {
        return 3;
    }
    if (has_element(elements, Elements::Fire)) {
        return 2;
    }
    if (has_element(elements, Elements::Earth)) {
        return 2;
    }
    if (has_element(elements, Elements::Cold)) {
        return 1;
    }
    if (has_element(elements, Elements::Ice)) {
        return 1;
    }
    if (has_element(elements, Elements::Shield)) {
        return 2;
    }
    if (has_element(elements, Elements::Steam)) {
        return 6;
    }
    if (has_element(elements, Elements::Poison)) {
        return 7;
    }
    if (has_element(elements, Elements::Water)) {
        return 0;
    }
    return 4;
}

int beam_base_for(Elements elements) {
    // Modifier elements take precedence over the Arcane/Life base so combined
    // beams, weapon waves, and element bolts pick the active synergy strip.
    if (has_element(elements, Elements::Lightning)) {
        return has_element(elements, Elements::Life)
                   ? vfx_sprites::kBeamLightningLifeBase
                   : vfx_sprites::kBeamLightningBase;
    }
    if (has_element(elements, Elements::Steam)) {
        return vfx_sprites::kBeamSteamBase;
    }
    if (has_element(elements, Elements::Fire)) {
        return vfx_sprites::kBeamFireBase;
    }
    if (has_element(elements, Elements::Earth)) {
        return vfx_sprites::kBeamFireBase;
    }
    if (has_element(elements, Elements::Cold)) {
        return vfx_sprites::kBeamColdBase;
    }
    if (has_element(elements, Elements::Ice)) {
        return vfx_sprites::kBeamColdBase;
    }
    if (has_element(elements, Elements::Water)) {
        return vfx_sprites::kBeamWaterBase;
    }
    if (has_element(elements, Elements::Poison)) {
        return vfx_sprites::kBeamPoisonBase;
    }
    if (has_element(elements, Elements::Life)) {
        return vfx_sprites::kBeamLifeBase;
    }
    if (has_element(elements, Elements::Arcane)) {
        return vfx_sprites::kBeamArcaneBase;
    }
    return vfx_sprites::kBeamArcaneBase;
}

int ward_ring_frame_for(Elements elements) {
    if (has_element(elements, Elements::Arcane)) {
        return vfx_sprites::kWardRingArcaneBase;
    }
    if (has_element(elements, Elements::Life)) {
        return vfx_sprites::kWardRingLifeBase;
    }
    if (has_element(elements, Elements::Lightning)) {
        return vfx_sprites::kWardRingLightningBase;
    }
    if (has_element(elements, Elements::Fire)) {
        return vfx_sprites::kWardRingFireBase;
    }
    if (has_element(elements, Elements::Cold)) {
        return vfx_sprites::kWardRingColdBase;
    }
    if (has_element(elements, Elements::Ice) || has_element(elements, Elements::Water)) {
        return vfx_sprites::kWardRingColdBase;
    }
    if (has_element(elements, Elements::Steam)) {
        return vfx_sprites::kWardRingFireBase;
    }
    if (has_element(elements, Elements::Poison)) {
        return vfx_sprites::kWardRingLifeBase;
    }
    return vfx_sprites::kWardRingShieldBase;
}

void element_burst_for(Elements elements, int& base_frame, int& frame_count) {
    struct Burst {
        Elements element;
        int base;
        int count;
    };
    static constexpr Burst kBursts[] = {
        {Elements::Arcane, vfx_sprites::kArcaneExplBase, vfx_sprites::kArcaneExplCount},
        {Elements::Life, vfx_sprites::kLifeHealBase, vfx_sprites::kLifeHealCount},
        {Elements::Lightning, vfx_sprites::kLightningBurstBase,
         vfx_sprites::kLightningBurstCount},
        {Elements::Fire, vfx_sprites::kFireExplBase, vfx_sprites::kFireExplCount},
        {Elements::Cold, vfx_sprites::kColdMistBase, vfx_sprites::kColdMistCount},
        {Elements::Ice, vfx_sprites::kColdMistBase, vfx_sprites::kColdMistCount},
        {Elements::Steam, vfx_sprites::kSteamCloudBase, vfx_sprites::kSteamCloudCount},
        {Elements::Poison, vfx_sprites::kPoisonCloudBase, vfx_sprites::kPoisonCloudCount},
        {Elements::Water, vfx_sprites::kWaterSplashBase, vfx_sprites::kWaterSplashCount},
        {Elements::Earth, vfx_sprites::kEarthDebrisBase, vfx_sprites::kEarthDebrisCount},
        {Elements::Shield, vfx_sprites::kSparklesBase, vfx_sprites::kSparklesCount},
    };

    for (const Burst& burst : kBursts) {
        if (has_element(elements, burst.element)) {
            base_frame = burst.base;
            frame_count = burst.count;
            return;
        }
    }

    base_frame = vfx_sprites::kArcaneExplBase;
    frame_count = vfx_sprites::kArcaneExplCount;
}

}  // namespace magicka::client::vfx::atlas
