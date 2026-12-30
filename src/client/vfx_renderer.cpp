#include "client/vfx_renderer.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cwchar>

#include "client/vfx_sprites_atlas.hpp"
#include "core/magicka_core.hpp"
#include "d2/d2_113c.hpp"
#include "d2/patcher.hpp"
#include "shared/armor_sprites.hpp"
#include "shared/enemy_stone_sprites.hpp"
#include "shared/ground_fire_sprites.hpp"
#include "shared/haste_sprites.hpp"
#include "shared/monster_flags.hpp"
#include "shared/vfx_sprites.hpp"

namespace magicka {
namespace client {
namespace vfx {
namespace {

// --- Cached D2 1.13c ordinal lookups (keyed by DLL base address) -----------

struct OrdinalCache {
    std::uintptr_t base = 0;
    std::uintptr_t fn = 0;
};

std::uintptr_t cached_ordinal(OrdinalCache& cache, std::uintptr_t base,
                              std::uint16_t ord) {
    if (!base) {
        return 0;
    }
    if (cache.base == base) {
        return cache.fn;
    }
    cache.base = base;
    cache.fn = d2::v113c::ordinal(base, ord);
    return cache.fn;
}

OrdinalCache g_proc_draw_line;
OrdinalCache g_proc_draw_rectangle;
OrdinalCache g_proc_get_text_size;
OrdinalCache g_proc_draw_text;
OrdinalCache g_proc_map_to_abs_screen;
OrdinalCache g_proc_get_unit_client_x;
OrdinalCache g_proc_get_unit_client_y;

void reset_cached_ordinals() {
    g_proc_draw_line = OrdinalCache{};
    g_proc_draw_rectangle = OrdinalCache{};
    g_proc_get_text_size = OrdinalCache{};
    g_proc_draw_text = OrdinalCache{};
    g_proc_map_to_abs_screen = OrdinalCache{};
    g_proc_get_unit_client_x = OrdinalCache{};
    g_proc_get_unit_client_y = OrdinalCache{};
}

// --- Low level D2 1.13c draw helpers ---------------------------------------

int clamp_axis(long value, unsigned limit) {
    if (limit == 0) {
        return 0;
    }
    const long hi = static_cast<long>(limit) - 1;
    if (value < 0) {
        return 0;
    }
    if (value > hi) {
        return static_cast<int>(hi);
    }
    return static_cast<int>(value);
}

// Liang-Barsky viewport clipping so off-screen endpoints preserve exact slope
// instead of bending toward screen edges when clamped per-axis.
bool clip_line_to_viewport(long& x1, long& y1, long& x2, long& y2,
                           unsigned screen_w, unsigned screen_h) {
    if (screen_w == 0 || screen_h == 0) {
        return false;
    }
    const double xmin = 0.0;
    const double ymin = 0.0;
    const double xmax = static_cast<double>(screen_w - 1u);
    const double ymax = static_cast<double>(screen_h - 1u);

    const double sx = static_cast<double>(x1);
    const double sy = static_cast<double>(y1);
    const double dx = static_cast<double>(x2 - x1);
    const double dy = static_cast<double>(y2 - y1);

    double t0 = 0.0;
    double t1 = 1.0;
    const double p[4] = {-dx, dx, -dy, dy};
    const double q[4] = {sx - xmin, xmax - sx, sy - ymin, ymax - sy};

    for (int i = 0; i < 4; ++i) {
        if (std::abs(p[i]) < 1e-9) {
            if (q[i] < 0.0) {
                return false;
            }
        } else {
            const double r = q[i] / p[i];
            if (p[i] < 0.0) {
                if (r > t1) return false;
                if (r > t0) t0 = r;
            } else {
                if (r < t0) return false;
                if (r < t1) t1 = r;
            }
        }
    }

    const long cx1 = static_cast<long>(std::lround(sx + t0 * dx));
    const long cy1 = static_cast<long>(std::lround(sy + t0 * dy));
    const long cx2 = static_cast<long>(std::lround(sx + t1 * dx));
    const long cy2 = static_cast<long>(std::lround(sy + t1 * dy));
    x1 = clamp_axis(cx1, screen_w);
    y1 = clamp_axis(cy1, screen_h);
    x2 = clamp_axis(cx2, screen_w);
    y2 = clamp_axis(cy2, screen_h);
    return true;
}

void draw_line(const d2::v113c::Modules& modules, unsigned screen_w,
               unsigned screen_h, long x1, long y1, long x2, long y2,
               DWORD color) {
    if (!modules.d2gfx || screen_w == 0 || screen_h == 0) {
        return;
    }
    if (!clip_line_to_viewport(x1, y1, x2, y2, screen_w, screen_h)) {
        return;
    }
    const std::uintptr_t fn = cached_ordinal(
        g_proc_draw_line, modules.d2gfx, d2::v113c::d2gfx::DrawLine);
    if (!fn) {
        return;
    }
    d2::patcher::call_stdcall<void>(fn, static_cast<int>(x1),
                                    static_cast<int>(y1),
                                    static_cast<int>(x2),
                                    static_cast<int>(y2), color,
                                    static_cast<DWORD>(0xFF));
}

void draw_rect(const d2::v113c::Modules& modules, unsigned screen_w,
               unsigned screen_h, long x1, long y1, long x2, long y2,
               DWORD color, DWORD trans) {
    if (!modules.d2gfx || screen_w == 0 || screen_h == 0) {
        return;
    }
    long left = (x1 < x2) ? x1 : x2;
    long right = (x1 < x2) ? x2 : x1;
    long top = (y1 < y2) ? y1 : y2;
    long bottom = (y1 < y2) ? y2 : y1;

    const long max_x = static_cast<long>(screen_w) - 1;
    const long max_y = static_cast<long>(screen_h) - 1;
    if (right < 0 || bottom < 0 || left > max_x || top > max_y) {
        return;
    }
    if (left < 0) {
        left = 0;
    }
    if (top < 0) {
        top = 0;
    }
    if (right > max_x) {
        right = max_x;
    }
    if (bottom > max_y) {
        bottom = max_y;
    }
    // Degenerate rectangles are dropped instead of being handed to the game.
    if (left >= right || top >= bottom) {
        return;
    }

    const std::uintptr_t fn = cached_ordinal(
        g_proc_draw_rectangle, modules.d2gfx, d2::v113c::d2gfx::DrawRectangle);
    if (!fn) {
        return;
    }
    d2::patcher::call_stdcall<void>(fn, static_cast<int>(left),
                                    static_cast<int>(top),
                                    static_cast<int>(right),
                                    static_cast<int>(bottom), color,
                                    trans);
}

constexpr float kPi = 3.14159265f;

void draw_arc(const d2::v113c::Modules& modules, unsigned screen_w,
              unsigned screen_h, float cx, float cy, float rx, float ry,
              float start_angle, float end_angle, int segments, DWORD color) {
    if (segments < 2) {
        segments = 2;
    }
    if (segments > 64) {
        segments = 64;
    }
    const float span = end_angle - start_angle;
    float prev_x = cx + rx * std::cos(start_angle);
    float prev_y = cy + ry * std::sin(start_angle);
    for (int i = 1; i <= segments; ++i) {
        const float a =
            start_angle + span * (static_cast<float>(i) /
                                  static_cast<float>(segments));
        const float x = cx + rx * std::cos(a);
        const float y = cy + ry * std::sin(a);
        draw_line(modules, screen_w, screen_h,
                  static_cast<long>(std::lround(prev_x)),
                  static_cast<long>(std::lround(prev_y)),
                  static_cast<long>(std::lround(x)),
                  static_cast<long>(std::lround(y)), color);
        prev_x = x;
        prev_y = y;
    }
}

void draw_ellipse(const d2::v113c::Modules& modules, unsigned screen_w,
                  unsigned screen_h, float cx, float cy, float rx, float ry,
                  DWORD color, int segments) {
    draw_arc(modules, screen_w, screen_h, cx, cy, rx, ry, 0.0f, kPi * 2.0f,
             segments, color);
}

void fill_ellipse(const d2::v113c::Modules& modules, unsigned screen_w,
                  unsigned screen_h, float cx, float cy, float rx, float ry,
                  DWORD color, DWORD trans) {
    if (rx <= 0.0f || ry <= 0.0f) {
        return;
    }
    int rows = static_cast<int>(std::ceil(ry * 2.0f));
    if (rows < 1) {
        rows = 1;
    }
    if (rows > 48) {
        rows = 48;
    }
    for (int i = 0; i < rows; ++i) {
        const float t =
            ((static_cast<float>(i) + 0.5f) / static_cast<float>(rows)) *
                2.0f -
            1.0f;
        const float k = std::sqrt(1.0f - t * t);
        const float half = rx * k;
        if (half < 0.5f) {
            continue;
        }
        const float y = cy + t * ry;
        draw_rect(modules, screen_w, screen_h,
                  static_cast<long>(std::lround(cx - half)),
                  static_cast<long>(std::lround(y)),
                  static_cast<long>(std::lround(cx + half)),
                  static_cast<long>(std::lround(y)) + 1, color, trans);
    }
}

// --- D2WIN text helpers ----------------------------------------------------

DWORD text_width(const d2::v113c::Modules& modules, const wchar_t* text) {
    if (!modules.d2win || !text) {
        return 0;
    }
    const std::uintptr_t fn = cached_ordinal(
        g_proc_get_text_size, modules.d2win, d2::v113c::d2win::GetTextSize);
    if (!fn) {
        return 0;
    }
    DWORD width = 0;
    DWORD file_no = 0;
    d2::patcher::call_fastcall<DWORD>(fn, const_cast<wchar_t*>(text), &width,
                                      &file_no);
    return width;
}

void draw_text(const d2::v113c::Modules& modules, const wchar_t* text, int x,
               int y, DWORD color) {
    if (!modules.d2win || !text) {
        return;
    }
    const std::uintptr_t fn = cached_ordinal(
        g_proc_draw_text, modules.d2win, d2::v113c::d2win::DrawText);
    if (!fn) {
        return;
    }
    d2::patcher::call_fastcall<void>(fn, text, x, y, color,
                                     static_cast<DWORD>(0));
}

void to_wide(const char* src, wchar_t* dst, std::size_t capacity) {
    if (!dst || capacity == 0) {
        return;
    }
    std::size_t i = 0;
    while (src && src[i] != '\0' && i + 1 < capacity) {
        dst[i] = static_cast<wchar_t>(static_cast<unsigned char>(src[i]));
        ++i;
    }
    dst[i] = L'\0';
}

void append_text(wchar_t* dst, std::size_t capacity, const wchar_t* src) {
    if (!dst || !src || capacity == 0) {
        return;
    }
    std::size_t len = std::wcslen(dst);
    std::size_t i = 0;
    while (src[i] != L'\0' && len + 1 < capacity) {
        dst[len++] = src[i++];
    }
    dst[len] = L'\0';
}

inline bool tick_before(std::uint32_t a, std::uint32_t b) {
    return static_cast<std::int32_t>(a - b) < 0;
}

inline bool tick_after_or_eq(std::uint32_t a, std::uint32_t b) {
    return static_cast<std::int32_t>(a - b) >= 0;
}

void append_int(wchar_t* dst, std::size_t capacity, int value) {
    wchar_t digits[16];
    std::size_t count = 0;
    std::uint32_t magnitude =
        (value < 0) ? (0u - static_cast<std::uint32_t>(value))
                    : static_cast<std::uint32_t>(value);
    if (magnitude == 0) {
        digits[count++] = L'0';
    }
    while (magnitude > 0 && count < 15) {
        digits[count++] = static_cast<wchar_t>(L'0' + (magnitude % 10u));
        magnitude /= 10u;
    }
    wchar_t buffer[18];
    std::size_t out = 0;
    if (value < 0) {
        buffer[out++] = L'-';
    }
    while (count > 0) {
        buffer[out++] = digits[--count];
    }
    buffer[out] = L'\0';
    append_text(dst, capacity, buffer);
}

// --- Math / palette helpers ------------------------------------------------

std::uint32_t hash_u32(std::uint32_t value) {
    value ^= value >> 16;
    value *= 0x7feb352du;
    value ^= value >> 15;
    value *= 0x846ca68bu;
    value ^= value >> 16;
    return value;
}

float jitter01(std::uint32_t seed) {
    return static_cast<float>(hash_u32(seed) & 0xFFFFu) / 65535.0f;
}

float clamp_ratio(float value) {
    if (value < 0.0f) {
        return 0.0f;
    }
    if (value > 1.0f) {
        return 1.0f;
    }
    return value;
}

DWORD outer_element_color(Elements elements) {
    if (HasElement(elements, Elements::Life)) {
        return 0x84;
    }
    if (HasElement(elements, Elements::Arcane)) {
        return 0x5B; // Rosy pink-red (0x9F is muted teal in D2 palettes!)
    }
    if (HasElement(elements, Elements::Fire)) {
        return 0x68;
    }
    if (HasElement(elements, Elements::Cold)) {
        return 0x97;
    }
    if (HasElement(elements, Elements::Ice)) {
        return 0x97;
    }
    if (HasElement(elements, Elements::Lightning)) {
        return 0x97;
    }
    if (HasElement(elements, Elements::Poison)) {
        return 0x84;
    }
    if (HasElement(elements, Elements::Water)) {
        return 0x97;
    }
    if (HasElement(elements, Elements::Shield)) {
        return 0x97;
    }
    return 0x97;
}

DWORD world_element_color(Elements elements) {
    if (HasElement(elements, Elements::Arcane)) {
        return 0x5B; // Rosy pink-red (0x9F is muted teal in D2 palettes!)
    }
    if (HasElement(elements, Elements::Life)) {
        return 0x84;
    }
    return outer_element_color(elements);
}

// --- Magicka DC6 sprite helpers --------------------------------------------

void stamp_sprite(const d2::v113c::Modules& modules, unsigned screen_w,
                  unsigned screen_h, atlas::Sheet sheet, int frame, int cx,
                  int cy) {
    (void)atlas::draw_centered(modules, screen_w, screen_h, sheet, frame, cx,
                               cy);
}

// Advances a looping animation starting at base, with count frames and
// ms_per_frame. offset shifts the phase so identical effects do not sync up.
int anim_frame(int base, int count, std::uint32_t now_ms,
               std::uint32_t ms_per_frame, std::uint32_t offset = 0) {
    if (count <= 1 || ms_per_frame == 0) {
        return base;
    }
    const std::uint32_t frames = static_cast<std::uint32_t>(count);
    const std::uint32_t step = ((now_ms / ms_per_frame) + offset) % frames;
    return base + static_cast<int>(step);
}

// Picks a non-looping frame from a normalized progress value.
int frame_for_progress(int base, int count, float t) {
    if (count <= 1) {
        return base;
    }
    const float scaled = clamp_ratio(t) * static_cast<float>(count - 1);
    int index = static_cast<int>(scaled + 0.5f);
    if (index < 0) {
        index = 0;
    }
    if (index >= count) {
        index = count - 1;
    }
    return base + index;
}

// Picks the large billowing puff animation matching a spray element.
int spray_frame_for(Elements elements, float t) {
    int base = vfx_sprites::kFireSprayBase;
    int count = vfx_sprites::kFireSprayCount;
    if (HasElement(elements, Elements::Cold) ||
        HasElement(elements, Elements::Ice)) {
        base = vfx_sprites::kColdMistBase;
        count = vfx_sprites::kColdMistCount;
    } else if (HasElement(elements, Elements::Water)) {
        base = vfx_sprites::kWaterSplashBase;
        count = vfx_sprites::kWaterSplashCount;
    } else if (HasElement(elements, Elements::Steam)) {
        base = vfx_sprites::kSteamCloudBase;
        count = vfx_sprites::kSteamCloudCount;
    } else if (HasElement(elements, Elements::Poison)) {
        base = vfx_sprites::kPoisonCloudBase;
        count = vfx_sprites::kPoisonCloudCount;
    }
    return frame_for_progress(base, count, t);
}

// Picks the compact nozzle jet frame for any single spray element.
int spray_nozzle_frame_for(Elements el, float t, std::uint32_t now_ms,
                           std::uint32_t phase) {
    if (el == Elements::Fire) {
        return anim_frame(vfx_sprites::kFireTongueBase,
                          vfx_sprites::kFireTongueCount, now_ms, 55u,
                          phase % 4u);
    }
    if (el == Elements::Cold) {
        return frame_for_progress(vfx_sprites::kColdSmallBase,
                                  vfx_sprites::kColdSmallCount, t);
    }
    if (el == Elements::Water) {
        return frame_for_progress(vfx_sprites::kWaterSmallBase,
                                  vfx_sprites::kWaterSmallCount, t);
    }
    if (el == Elements::Steam) {
        return frame_for_progress(vfx_sprites::kSteamSmallBase,
                                  vfx_sprites::kSteamSmallCount, t);
    }
    if (el == Elements::Poison) {
        return frame_for_progress(vfx_sprites::kPoisonSmallBase,
                                  vfx_sprites::kPoisonSmallCount, t);
    }
    return spray_frame_for(el, t);
}

// Draws one full volumetric spray plume layer (tight nozzle -> wide rolling
// multi-puff cloud with element-specific buoyancy) for a single spray element.
void draw_spray_plume(const d2::v113c::Modules& modules, unsigned screen_w,
                      unsigned screen_h, Elements el, int sx, int sy,
                      float perp_x, float perp_y, float t, float scale,
                      unsigned stacks, std::uint32_t now_ms,
                      std::uint32_t phase, bool secondary) {
    const float billow = (6.0f + 22.0f * t) * scale;
    const float j1 = (jitter01(phase) - 0.5f) * 2.0f;
    const float j2 = (jitter01(phase + 37u) - 0.5f) * 2.0f;
    const float j3 = (jitter01(phase + 71u) - 0.5f) * 2.0f;

    // Thermal rise / buoyancy makes clouds feel 3D above the isometric ground:
    // Steam & Fire rise strongly as they expand; Cold hugs lower; Water dips slightly.
    float rise_px = 6.0f * t;
    if (el == Elements::Steam) {
        rise_px = 18.0f * t + 6.0f * t * t;
    } else if (el == Elements::Fire) {
        rise_px = 12.0f * t + 5.0f * t * t;
    } else if (el == Elements::Poison) {
        rise_px = 10.0f * t;
    } else if (el == Elements::Cold) {
        rise_px = 4.0f * t;
    } else if (el == Elements::Water) {
        rise_px = 5.0f * t - 8.0f * t * t;
    }

    const int core_x =
        sx + static_cast<int>(std::lround(perp_x * j1 * billow * 0.28f));
    const int core_y =
        sy + static_cast<int>(std::lround(perp_y * j1 * billow * 0.28f)) -
        static_cast<int>(std::lround(rise_px));

    // Stage 1: Tight high-velocity nozzle jet near the wizard (SizeStart -> SizeEnd).
    if (t < 0.36f) {
        const float nt = clamp_ratio(t / 0.36f);
        stamp_sprite(modules, screen_w, screen_h, atlas::Sheet::Particles,
                     spray_nozzle_frame_for(el, nt, now_ms, phase), core_x,
                     core_y);
        if (!secondary && t > 0.14f) {
            stamp_sprite(modules, screen_w, screen_h, atlas::Sheet::Particles,
                         spray_frame_for(el, t), core_x, core_y);
        }
        return;
    }

    // Stage 2: Expanding primary billowing plume along the cone.
    const int primary_frame =
        (el == Elements::Fire && t > 0.45f)
            ? frame_for_progress(vfx_sprites::kFireExplBase,
                                 vfx_sprites::kFireExplCount,
                                 clamp_ratio(t * 0.92f))
            : spray_frame_for(el, t);
    stamp_sprite(modules, screen_w, screen_h, atlas::Sheet::Particles,
                 primary_frame, core_x, core_y);

    if (secondary) {
        return;
    }

    // Stage 3: Overlapping turbulent billow lobe for genuine 3D cloud volume
    // on EVERY spray element (even at 1x stacks).
    {
        const float side_k = (el == Elements::Steam || el == Elements::Poison)
                                 ? 0.58f
                                 : 0.50f;
        const int ox =
            static_cast<int>(std::lround(perp_x * j2 * billow * side_k));
        const int oy =
            static_cast<int>(std::lround(perp_y * j2 * billow * side_k)) -
            static_cast<int>(std::lround(rise_px * 1.15f + 3.0f * t));
        const int lobe_frame =
            (el == Elements::Fire)
                ? frame_for_progress(vfx_sprites::kFireSprayBase,
                                     vfx_sprites::kFireSprayCount,
                                     clamp_ratio(t * 0.88f + 0.08f))
                : spray_frame_for(el, clamp_ratio(t * 0.85f + 0.12f));
        stamp_sprite(modules, screen_w, screen_h, atlas::Sheet::Particles,
                     lobe_frame, sx + ox, sy + oy);
    }

    // Stage 4: Extra billowing crest for 3x-5x stacks (tightened to Magicka 18 deg cone).
    if (stacks >= 3u || scale >= 1.25f) {
        const float dir_sign = (j1 >= 0.0f) ? -1.0f : 1.0f;
        const float spread_k = 0.42f + 0.24f * std::fabs(j3);
        const int ox2 = static_cast<int>(
            std::lround(perp_x * dir_sign * spread_k * billow));
        const int oy2 =
            static_cast<int>(
                std::lround(perp_y * dir_sign * spread_k * billow)) -
            static_cast<int>(std::lround(rise_px * 0.85f + 6.0f * t));
        stamp_sprite(modules, screen_w, screen_h, atlas::Sheet::Particles,
                     spray_frame_for(el, clamp_ratio(t * 0.78f)), sx + ox2,
                     sy + oy2);
    }

    // Subtle frosty sparkle glints inside Cold mist (matching Magicka's Spray_Cold1).
    if (el == Elements::Cold && (phase % 3u == 0u) && t > 0.25f && t < 0.85f) {
        stamp_sprite(modules, screen_w, screen_h, atlas::Sheet::Particles,
                     anim_frame(vfx_sprites::kSparklesBase,
                                vfx_sprites::kSparklesCount, now_ms, 70u,
                                phase % 4u),
                     core_x, core_y - 4);
    }
}

// --- World <-> screen ------------------------------------------------------

bool world_to_screen(const d2::v113c::Modules& modules, long world_x,
                     long world_y, int off_x, int off_y, int& out_x,
                     int& out_y) {
    if (!modules.d2common) {
        return false;
    }
    const std::uintptr_t fn = cached_ordinal(
        g_proc_map_to_abs_screen, modules.d2common,
        d2::v113c::d2common::MapToAbsScreen);
    if (!fn) {
        return false;
    }
    long sx = world_x;
    long sy = world_y;
    d2::patcher::call_stdcall<void>(fn, &sx, &sy);
    out_x = static_cast<int>(sx - static_cast<long>(off_x));
    out_y = static_cast<int>(sy - static_cast<long>(off_y));
    return true;
}

void world_point(const d2::v113c::Modules& modules, std::int32_t world_x,
                 std::int32_t world_y, int off_x, int off_y, int& out_x,
                 int& out_y) {
    if (!world_to_screen(modules, static_cast<long>(world_x),
                         static_cast<long>(world_y), off_x, off_y, out_x,
                         out_y)) {
        out_x = static_cast<int>(world_x);
        out_y = static_cast<int>(world_y);
    }
}

struct MouseOffsets {
    int x = 0;
    int y = 0;
};

MouseOffsets mouse_offsets(const d2::v113c::Modules& modules) {
    MouseOffsets offsets;
    if (!modules.d2client) {
        return offsets;
    }
    const std::uintptr_t get_x = d2::v113c::rva(
        modules.d2client, d2::v113c::d2client::GetMouseXOffset);
    const std::uintptr_t get_y = d2::v113c::rva(
        modules.d2client, d2::v113c::d2client::GetMouseYOffset);
    if (get_x) {
        offsets.x = d2::patcher::call_fastcall<int>(get_x);
    }
    if (get_y) {
        offsets.y = d2::patcher::call_fastcall<int>(get_y);
    }
    return offsets;
}

// --- Shared widgets --------------------------------------------------------

void draw_bar(const d2::v113c::Modules& modules, unsigned screen_w,
              unsigned screen_h, int x, int y, int bar_w, int bar_h,
              float ratio, DWORD fill, DWORD border) {
    if (bar_w <= 0 || bar_h <= 0) {
        return;
    }
    draw_rect(modules, screen_w, screen_h, x, y, x + bar_w, y + bar_h, 0xAC,
              1);
    const float clamped = clamp_ratio(ratio);
    const int fill_w = static_cast<int>(std::lround(clamped *
                                                    static_cast<float>(bar_w)));
    if (fill_w > 0) {
        draw_rect(modules, screen_w, screen_h, x, y, x + fill_w, y + bar_h,
                  fill, 0);
    }
    draw_line(modules, screen_w, screen_h, x, y, x + bar_w, y, border);
    draw_line(modules, screen_w, screen_h, x, y + bar_h, x + bar_w, y + bar_h,
              border);
    draw_line(modules, screen_w, screen_h, x, y, x, y + bar_h, border);
    draw_line(modules, screen_w, screen_h, x + bar_w, y, x + bar_w,
              y + bar_h, border);
}

void draw_pill(const d2::v113c::Modules& modules, unsigned screen_w,
               unsigned screen_h, int x, int y, int width,
               const wchar_t* label, DWORD text_color, DWORD border) {
    const int height = 14;
    draw_rect(modules, screen_w, screen_h, x, y, x + width, y + height, 0xAC,
              2);
    draw_line(modules, screen_w, screen_h, x, y, x + width, y, border);
    draw_line(modules, screen_w, screen_h, x, y + height, x + width,
              y + height, border);
    draw_line(modules, screen_w, screen_h, x, y, x, y + height, border);
    draw_line(modules, screen_w, screen_h, x + width, y, x + width,
              y + height, border);
    draw_text(modules, label, x + 4, y + 11, text_color);
}

// --- Magicka sprite helpers ------------------------------------------------

void stamp_beam_layer(const d2::v113c::Modules& modules, unsigned screen_w,
                      unsigned screen_h, int x1, int y1, int x2, int y2,
                      int base_frame, float step_px, int max_stamps,
                      float scroll_px, float perp_offset = 0.0f,
                      int draw_mode_override = -1) {
    const float dx = static_cast<float>(x2 - x1);
    const float dy = static_cast<float>(y2 - y1);
    const float length = std::sqrt(dx * dx + dy * dy);
    if (length < 1.0f) {
        atlas::draw_centered(modules, screen_w, screen_h, atlas::Sheet::Beams,
                             base_frame, x1, y1, draw_mode_override);
        return;
    }
    const float tx = dx / length;
    const float ty = dy / length;
    const float nx = -ty;
    const float ny = tx;
    const int frame = base_frame + vfx_sprites::direction_index(dx, dy);

    const float safe_step = std::max(8.0f, step_px);
    float eff_step = safe_step;
    int count = static_cast<int>(length / eff_step) + 1;
    if (count > max_stamps) {
        count = max_stamps;
        eff_step = length / static_cast<float>(std::max(1, count - 1));
    }

    const float phase =
        std::fmod(std::fmod(scroll_px, eff_step) + eff_step, eff_step);

    // Anchor both endpoints so the beam never detaches from the caster or target.
    const float ox = nx * perp_offset;
    const float oy = ny * perp_offset;
    atlas::draw_centered(
        modules, screen_w, screen_h, atlas::Sheet::Beams, frame,
        static_cast<int>(std::lround(static_cast<float>(x1) + ox)),
        static_cast<int>(std::lround(static_cast<float>(y1) + oy)),
        draw_mode_override);

    for (float dist = phase; dist < length; dist += eff_step) {
        if (dist < eff_step * 0.25f || dist > length - eff_step * 0.25f) {
            continue;
        }
        const int sx = static_cast<int>(
            std::lround(static_cast<float>(x1) + tx * dist + ox));
        const int sy = static_cast<int>(
            std::lround(static_cast<float>(y1) + ty * dist + oy));
        atlas::draw_centered(modules, screen_w, screen_h, atlas::Sheet::Beams,
                             frame, sx, sy, draw_mode_override);
    }

    atlas::draw_centered(
        modules, screen_w, screen_h, atlas::Sheet::Beams, frame,
        static_cast<int>(std::lround(static_cast<float>(x2) + ox)),
        static_cast<int>(std::lround(static_cast<float>(y2) + oy)),
        draw_mode_override);
}

void stamp_beam_sprites(const d2::v113c::Modules& modules, unsigned screen_w,
                        unsigned screen_h, int x1, int y1, int x2, int y2,
                        Elements elements, int max_stamps) {
    stamp_beam_layer(modules, screen_w, screen_h, x1, y1, x2, y2,
                     atlas::beam_base_for(elements), 20.0f, max_stamps, 0.0f);
}

// --- Beam / arc rendering --------------------------------------------------

// Magicka 1 pure Arcane / Life helical ribbons twisting around the core
// (reproduces Railgun.RenderData's Nr=4 swirling strands).
void draw_beam_spirals(const d2::v113c::Modules& modules, unsigned screen_w,
                       unsigned screen_h, int x1, int y1, int x2, int y2,
                       bool is_life, std::uint8_t beam_type,
                       std::uint8_t total_stacks, std::uint32_t now_ms) {
    const float dx = static_cast<float>(x2 - x1);
    const float dy = static_cast<float>(y2 - y1);
    const float length = std::sqrt(dx * dx + dy * dy);
    if (length < 16.0f) {
        return;
    }
    const float tx = dx / length;
    const float ty = dy / length;
    const float nx = -ty;
    const float ny = tx;

    const DWORD strand_hi = is_life ? 0x84u : 0x5Bu;
    const DWORD strand_lo = is_life ? 0x7Cu : 0x0Au;
    const int strands = std::clamp(2 + static_cast<int>(total_stacks), 3, 5);
    const int samples = std::clamp(static_cast<int>(length / 13.0f), 6, 44);
    const float t_sec = static_cast<float>(now_ms) * 0.001f;

    float num = 0.5f;
    for (int s = 0; s < strands; ++s) {
        const float sq = std::sqrt(num);
        const float dir_sign = (s % 2 == 0) ? 1.0f : -1.0f;
        const float min_r = 2.0f * sq;
        const float max_r =
            ((beam_type == 0u) ? 10.5f : 4.5f) * sq *
            (0.92f + 0.08f * static_cast<float>(total_stacks));
        const float wave_freq = 0.055f * sq;
        const float phase =
            (t_sec * 11.5f + num * 10.0f) * sq * dir_sign +
            static_cast<float>(s) * (kPi * 2.0f / static_cast<float>(strands));

        long prev_x = x1;
        long prev_y = y1;
        for (int i = 1; i <= samples; ++i) {
            const float u =
                static_cast<float>(i) / static_cast<float>(samples);
            const float dist = u * length;
            // Taper gently at both endpoints so ribbons emerge from the staff
            // and converge cleanly onto the target.
            const float end_taper =
                std::min(1.0f, std::min(u * 5.0f, (1.0f - u) * 6.0f));
            const float radius = (min_r + (max_r - min_r) * u) * end_taper;
            const float wave = std::sin(dist * wave_freq - phase);
            const float depth = std::cos(dist * wave_freq - phase);
            const float px = static_cast<float>(x1) + tx * dist + nx * (wave * radius);
            const float py = static_cast<float>(y1) + ty * dist + ny * (wave * radius);
            const long cur_x = static_cast<long>(std::lround(px));
            const long cur_y = static_cast<long>(std::lround(py));
            const DWORD col = (depth >= 0.0f) ? strand_hi : strand_lo;
            draw_line(modules, screen_w, screen_h, prev_x, prev_y, cur_x,
                      cur_y, col);
            prev_x = cur_x;
            prev_y = cur_y;
        }
        num += 0.25f;
    }
}

// Magicka 1 jagged zigzag lightning beam (for any Arcane/Life + Lightning
// synergy, including multi-element combos like SQFA, SFA, SRA, SQFFA, W+A).
void draw_jagged_lightning_beam(const d2::v113c::Modules& modules,
                                unsigned screen_w, unsigned screen_h, int x1,
                                int y1, int x2, int y2, bool is_life,
                                std::uint8_t lightning_stacks,
                                DWORD glow_color, bool with_sprites,
                                std::uint32_t now_ms, std::uint32_t seed) {
    const float dx = static_cast<float>(x2 - x1);
    const float dy = static_cast<float>(y2 - y1);
    const float length = std::sqrt(dx * dx + dy * dy);
    if (length < 4.0f) {
        return;
    }
    const float tx = dx / length;
    const float ty = dy / length;
    const float nx = -ty;
    const float ny = tx;

    const std::uint32_t tick = now_ms / 42u;
    const float base_amp = std::clamp(
        7.0f + static_cast<float>(lightning_stacks) * 1.6f, 7.0f, 15.0f);
    const int bolt_a = is_life ? vfx_sprites::kBeamLightningLifeBase
                               : vfx_sprites::kLightningBoltABase;
    const int bolt_b = is_life ? vfx_sprites::kBeamLightningLifeBase
                               : vfx_sprites::kLightningBoltBBase;

    const int strands = (lightning_stacks >= 2u) ? 2 : 1;
    for (int strand = 0; strand < strands; ++strand) {
        const int segments = std::clamp(
            static_cast<int>(length / ((strand == 0) ? 28.0f : 40.0f)), 3,
            22);
        int vx[23]{};
        int vy[23]{};
        vx[0] = x1;
        vy[0] = y1;
        const float strand_amp =
            (strand == 0) ? base_amp : (base_amp * 1.25f);
        const std::uint32_t strand_seed =
            seed + static_cast<std::uint32_t>(strand) * 2654435761u;

        for (int i = 1; i < segments; ++i) {
            const float t =
                static_cast<float>(i) / static_cast<float>(segments);
            const float env = std::sin(kPi * t);
            const std::uint32_t s =
                strand_seed + static_cast<std::uint32_t>(i) * 977u +
                tick * 31u;
            // Irregular random perpendicular offset per kink.
            const float perp =
                (jitter01(s) - 0.5f) * 2.0f * strand_amp *
                (0.35f + 0.65f * env);
            const float along_j = (jitter01(s ^ 0x9e3779b9u) - 0.5f) * 6.0f;
            const float px = static_cast<float>(x1) + dx * t + nx * perp +
                             tx * along_j;
            const float py = static_cast<float>(y1) + dy * t + ny * perp +
                             ty * along_j;
            vx[i] = static_cast<int>(std::lround(px));
            vy[i] = static_cast<int>(std::lround(py));
        }
        vx[segments] = x2;
        vy[segments] = y2;

        for (int i = 0; i < segments; ++i) {
            const float sdx = static_cast<float>(vx[i + 1] - vx[i]);
            const float sdy = static_cast<float>(vy[i + 1] - vy[i]);
            const float seg_len = std::sqrt(sdx * sdx + sdy * sdy);

            if (with_sprites && seg_len > 1.0f) {
                const int dir = vfx_sprites::direction_index(sdx, sdy);
                const float step = (strand == 0) ? 22.0f : 32.0f;
                int stamps = std::clamp(
                    static_cast<int>(seg_len / step) + 1, 1, 5);
                for (int k = 0; k < stamps; ++k) {
                    const float u =
                        (stamps > 1)
                            ? static_cast<float>(k) /
                                  static_cast<float>(stamps - 1)
                            : 0.5f;
                    const int sx = static_cast<int>(
                        std::lround(static_cast<float>(vx[i]) + sdx * u));
                    const int sy = static_cast<int>(
                        std::lround(static_cast<float>(vy[i]) + sdy * u));
                    const int frame =
                        ((((i + k + strand) % 2) == 0) ? bolt_a : bolt_b) + dir;
                    atlas::draw_centered(modules, screen_w, screen_h,
                                         atlas::Sheet::Beams, frame, sx, sy);
                }
            }

            // Crisp outer tinted plasma border + white-hot core along each
            // zigzag segment so the lightning silhouette reads sharply.
            const float snx = (seg_len > 0.5f) ? (-sdy / seg_len) : nx;
            const float sny = (seg_len > 0.5f) ? (sdx / seg_len) : ny;
            const int spread =
                (strand == 0 && lightning_stacks >= 3u) ? 2 : 1;
            for (int off = -spread; off <= spread; ++off) {
                if (off == 0) {
                    continue;
                }
                const long ox = static_cast<long>(
                    std::lround(snx * static_cast<float>(off)));
                const long oy = static_cast<long>(
                    std::lround(sny * static_cast<float>(off)));
                draw_line(modules, screen_w, screen_h, vx[i] + ox, vy[i] + oy,
                          vx[i + 1] + ox, vy[i + 1] + oy, glow_color);
            }
            draw_line(modules, screen_w, screen_h, vx[i], vy[i], vx[i + 1],
                      vy[i + 1], 0xFFu);
        }
    }
}

// Subtle animated elemental particles travelling along synergy beams.
void draw_beam_particles(const d2::v113c::Modules& modules, unsigned screen_w,
                         unsigned screen_h, int x1, int y1, int x2, int y2,
                         int base_frame, int frame_count, int count,
                         float speed_px_per_sec, float spread_px,
                         float lift_y, std::uint32_t now_ms,
                         std::uint32_t seed) {
    if (!atlas::is_loaded(atlas::Sheet::Particles) || count <= 0) {
        return;
    }
    const float dx = static_cast<float>(x2 - x1);
    const float dy = static_cast<float>(y2 - y1);
    const float length = std::sqrt(dx * dx + dy * dy);
    if (length < 24.0f) {
        return;
    }
    const float nx = -dy / length;
    const float ny = dx / length;
    const float t_sec = static_cast<float>(now_ms) * 0.001f;
    const float travel_rate = speed_px_per_sec / std::max(length, 64.0f);

    for (int i = 0; i < count; ++i) {
        const std::uint32_t s = seed + static_cast<std::uint32_t>(i) * 193u;
        float u = jitter01(s) + t_sec * travel_rate;
        u -= std::floor(u);
        const float jitter_n = (jitter01(s ^ 0x517cc1b7u) - 0.5f) * 2.0f;
        const int px = static_cast<int>(
            std::lround(static_cast<float>(x1) + dx * u + nx * jitter_n * spread_px));
        const int py = static_cast<int>(
            std::lround(static_cast<float>(y1) + dy * u + ny * jitter_n * spread_px -
                        lift_y * u));
        const int frame =
            frame_for_progress(base_frame, frame_count, u);
        atlas::draw_centered(modules, screen_w, screen_h,
                             atlas::Sheet::Particles, frame, px, py);
    }
}

void draw_beam_impact(const d2::v113c::Modules& modules, unsigned screen_w,
                      unsigned screen_h, int x2, int y2,
                      const shared::ActiveBeamVisual& beam,
                      std::uint32_t now_ms) {
    if (!atlas::is_loaded(atlas::Sheet::Particles)) {
        return;
    }
    const Elements elements = beam.elements;
    const bool is_life = HasElement(elements, Elements::Life);

    // Base impact glow (Arcane red burst or Life green heal glow).
    const int base_burst =
        is_life ? vfx_sprites::kLifeHealBase : vfx_sprites::kArcaneExplBase;
    const int base_count =
        is_life ? vfx_sprites::kLifeHealCount : vfx_sprites::kArcaneExplCount;
    atlas::draw_centered(modules, screen_w, screen_h, atlas::Sheet::Particles,
                         anim_frame(base_burst, base_count, now_ms, 60u), x2,
                         y2);

    // Strictly element-matched secondary impact effects: Lightning arcs/hits
    // appear ONLY when Lightning is actually in the spell!
    if (HasElement(elements, Elements::Lightning)) {
        const int hit_frame = is_life ? vfx_sprites::kLightningHitVioletBase
                                      : vfx_sprites::kLightningHitArcaneBase;
        atlas::draw_centered(modules, screen_w, screen_h,
                             atlas::Sheet::Particles, hit_frame, x2, y2);
        atlas::draw_centered(
            modules, screen_w, screen_h, atlas::Sheet::Particles,
            anim_frame(vfx_sprites::kLightningBurstBase,
                       vfx_sprites::kLightningBurstCount, now_ms, 55u),
            x2, y2);
    }
    if (HasElement(elements, Elements::Fire)) {
        atlas::draw_centered(
            modules, screen_w, screen_h, atlas::Sheet::Particles,
            anim_frame(vfx_sprites::kFireExplBase,
                       vfx_sprites::kFireExplCount, now_ms, 65u),
            x2, y2);
    }
    if (HasElement(elements, Elements::Steam)) {
        atlas::draw_centered(
            modules, screen_w, screen_h, atlas::Sheet::Particles,
            anim_frame(vfx_sprites::kSteamCloudBase,
                       vfx_sprites::kSteamCloudCount, now_ms, 70u),
            x2, y2);
    }
    if (HasElement(elements, Elements::Cold)) {
        const int cold_base = (beam.coldStacks >= 2u)
                                  ? vfx_sprites::kColdMistBase
                                  : vfx_sprites::kColdSmallBase;
        const int cold_count = (beam.coldStacks >= 2u)
                                   ? vfx_sprites::kColdMistCount
                                   : vfx_sprites::kColdSmallCount;
        atlas::draw_centered(modules, screen_w, screen_h,
                             atlas::Sheet::Particles,
                             anim_frame(cold_base, cold_count, now_ms, 70u),
                             x2, y2);
    }
    if (HasElement(elements, Elements::Water)) {
        atlas::draw_centered(
            modules, screen_w, screen_h, atlas::Sheet::Particles,
            anim_frame(vfx_sprites::kWaterSplashBase,
                       vfx_sprites::kWaterSplashCount, now_ms, 65u),
            x2, y2);
    }
    if (HasElement(elements, Elements::Poison)) {
        atlas::draw_centered(
            modules, screen_w, screen_h, atlas::Sheet::Particles,
            anim_frame(vfx_sprites::kPoisonCloudBase,
                       vfx_sprites::kPoisonCloudCount, now_ms, 70u),
            x2, y2);
    }
}

void draw_beam(const d2::v113c::Modules& modules, unsigned screen_w,
               unsigned screen_h, int x1, int y1, int x2, int y2,
               const shared::ActiveBeamVisual& beam, DWORD outer,
               std::uint32_t now_ms, std::uint32_t seed) {
    const Elements elements = beam.elements;
    const bool is_life = HasElement(elements, Elements::Life);
    const bool has_lightning = HasElement(elements, Elements::Lightning);
    const bool has_fire = HasElement(elements, Elements::Fire);
    const bool has_cold = HasElement(elements, Elements::Cold);
    const bool has_water = HasElement(elements, Elements::Water);
    const bool has_steam = HasElement(elements, Elements::Steam);
    const bool has_poison = HasElement(elements, Elements::Poison);
    const bool has_additional = has_lightning || has_fire || has_cold ||
                                has_water || has_steam || has_poison;
    const std::uint8_t total_stacks =
        std::clamp<std::uint8_t>(beam.totalStacks, 1u, 5u);

    const float dx = static_cast<float>(x2 - x1);
    const float dy = static_cast<float>(y2 - y1);
    const float length = std::sqrt(dx * dx + dy * dy);
    const float scroll_px = static_cast<float>(now_ms) * 0.24f;
    const float nx = (length > 0.5f) ? (-dy / length) : 0.0f;
    const float ny = (length > 0.5f) ? (dx / length) : 1.0f;

    if (atlas::is_loaded(atlas::Sheet::Beams)) {
        const int halo_base = is_life ? vfx_sprites::kBeamHaloLifeBase
                                      : vfx_sprites::kBeamHaloArcaneBase;
        const int base_strip = is_life ? vfx_sprites::kBeamLifeBase
                                       : vfx_sprites::kBeamArcaneBase;

        // 1. Source muzzle glow disc (Arcane red or Life green, matching
        // Magicka 1's Railgun ARCANESOURCEEFFECT / LIFESOURCEEFFECT).
        if (beam.beamType == 0u && atlas::is_loaded(atlas::Sheet::World)) {
            atlas::draw_centered(
                modules, screen_w, screen_h, atlas::Sheet::World,
                vfx_sprites::kDiscSmallBase + (is_life ? 5 : 4), x1, y1);
        }

        if (!has_additional) {
            // Pure Arcane (S) or Pure Life (W):
            // Soft outer halo + bright continuous core + swirling spirals
            // (matches Magicka 1's Railgun.RenderData).
            stamp_beam_layer(modules, screen_w, screen_h, x1, y1, x2, y2,
                             halo_base, 24.0f, 64, scroll_px * 0.5f);
            stamp_beam_layer(modules, screen_w, screen_h, x1, y1, x2, y2,
                             base_strip, 20.0f, 80, scroll_px);
            if (total_stacks >= 3u) {
                stamp_beam_layer(modules, screen_w, screen_h, x1, y1, x2, y2,
                                 base_strip, 26.0f, 56, -scroll_px * 0.7f,
                                 0.0f);
            }
            // Bright white-hot inner core line + animated helical ribbons.
            draw_line(modules, screen_w, screen_h, x1, y1, x2, y2, 0xFFu);
            draw_beam_spirals(modules, screen_w, screen_h, x1, y1, x2, y2,
                              is_life, beam.beamType, total_stacks, now_ms);
        } else {
            // Synergy Beams (ALL single and multi-element combinations for
            // both Arcane and Life, matching Magicka 1's AdditionalRenderData).
            //
            // Layer A: Soft base-element outer halo (red for Arcane, green for
            // Life) so Steam, Cold, Fire, Water, Poison, Lightning combos all
            // retain their Arcane vs Life aura around the beam.
            const float halo_step = has_steam ? 20.0f : 26.0f;
            stamp_beam_layer(modules, screen_w, screen_h, x1, y1, x2, y2,
                             halo_base, halo_step, 64, scroll_px * 0.4f);
            if (has_steam && !has_lightning) {
                // Thick outer red/green rim around the dense white Steam column.
                stamp_beam_layer(modules, screen_w, screen_h, x1, y1, x2, y2,
                                 halo_base, 26.0f, 48, scroll_px * 0.4f, 6.0f);
                stamp_beam_layer(modules, screen_w, screen_h, x1, y1, x2, y2,
                                 halo_base, 26.0f, 48, scroll_px * 0.4f, -6.0f);
            }

            // Base Arcane/Life core beam + helical ribbons remain visible
            // beneath synergy layers (Magicka 1 Railgun.cs draws RenderData
            // together with AdditionalRenderData). Spirals are skipped for
            // Lightning combos so diamonds never clash with the zigzag bolts.
            stamp_beam_layer(modules, screen_w, screen_h, x1, y1, x2, y2,
                             base_strip, 28.0f, 64, scroll_px * 0.8f, 0.0f,
                             1);
            if (!has_lightning) {
                draw_beam_spirals(modules, screen_w, screen_h, x1, y1, x2, y2,
                                  is_life, beam.beamType, total_stacks,
                                  now_ms);
            }

            // Layer B: Steam (QF) - thick billowing white cloud column.
            if (has_steam) {
                const float steam_step =
                    has_lightning
                        ? 26.0f
                        : ((beam.steamStacks >= 2u) ? 16.0f : 20.0f);
                stamp_beam_layer(modules, screen_w, screen_h, x1, y1, x2, y2,
                                 vfx_sprites::kBeamSteamBase, steam_step, 72,
                                 scroll_px * 0.85f);
                if (!has_lightning &&
                    (beam.steamStacks >= 2u || total_stacks >= 3u)) {
                    stamp_beam_layer(modules, screen_w, screen_h, x1, y1, x2,
                                     y2, vfx_sprites::kBeamSteamBase, 24.0f,
                                     48, scroll_px * 1.15f, 4.0f);
                    stamp_beam_layer(modules, screen_w, screen_h, x1, y1, x2,
                                     y2, vfx_sprites::kBeamSteamBase, 24.0f,
                                     48, scroll_px * 1.15f, -4.0f);
                }
                const int puff_n = std::clamp(
                    static_cast<int>(length / 95.0f) + beam.steamStacks, 2, 7);
                draw_beam_particles(modules, screen_w, screen_h, x1, y1, x2, y2,
                                    vfx_sprites::kSteamSmallBase,
                                    vfx_sprites::kSteamSmallCount, puff_n,
                                    135.0f, 5.0f, 10.0f, now_ms, seed + 11u);
            }

            // Layer C: Water (Q) - translucent watery reddish/aquamarine stream
            // with travelling splashes along the line.
            if (has_water) {
                // Soft semi-transparent base tint (mode 1 = 50% alpha blend) +
                // scrolling azure water ribbon.
                if (!has_steam && !has_lightning) {
                    stamp_beam_layer(modules, screen_w, screen_h, x1, y1, x2,
                                     y2, base_strip, 26.0f, 56,
                                     scroll_px * 0.7f, 0.0f, 1);
                }
                stamp_beam_layer(modules, screen_w, screen_h, x1, y1, x2, y2,
                                 vfx_sprites::kBeamWaterBase,
                                 (beam.waterStacks >= 2u) ? 18.0f : 22.0f, 68,
                                 scroll_px * 1.2f);
                const int splash_n = std::clamp(
                    static_cast<int>(length / 85.0f) + beam.waterStacks, 2, 7);
                draw_beam_particles(modules, screen_w, screen_h, x1, y1, x2, y2,
                                    vfx_sprites::kWaterSmallBase,
                                    vfx_sprites::kWaterSmallCount, splash_n,
                                    210.0f, 6.0f, 4.0f, now_ms, seed + 23u);
            }

            // Layer D: Cold (R) - frosted pale-blue/white crystalline beam.
            if (has_cold) {
                const float cold_step =
                    (beam.coldStacks >= 2u) ? 16.0f : 20.0f;
                stamp_beam_layer(modules, screen_w, screen_h, x1, y1, x2, y2,
                                 vfx_sprites::kBeamColdBase, cold_step, 72,
                                 scroll_px * 0.9f);
                if (beam.coldStacks >= 2u) {
                    stamp_beam_layer(modules, screen_w, screen_h, x1, y1, x2,
                                     y2, vfx_sprites::kBeamColdBase, 26.0f, 48,
                                     scroll_px * 1.3f, 3.0f);
                }
                if (!has_lightning) {
                    // Crisp icy cyan + white frosted core.
                    const long ox = static_cast<long>(std::lround(nx));
                    const long oy = static_cast<long>(std::lround(ny));
                    draw_line(modules, screen_w, screen_h, x1 + ox, y1 + oy,
                              x2 + ox, y2 + oy, 0x97u);
                    draw_line(modules, screen_w, screen_h, x1 - ox, y1 - oy,
                              x2 - ox, y2 - oy, 0x97u);
                    draw_line(modules, screen_w, screen_h, x1, y1, x2, y2,
                              0xFFu);
                }
                const int frost_n = std::clamp(
                    static_cast<int>(length / 100.0f) + beam.coldStacks, 2, 6);
                draw_beam_particles(modules, screen_w, screen_h, x1, y1, x2, y2,
                                    vfx_sprites::kColdSmallBase,
                                    vfx_sprites::kColdSmallCount, frost_n,
                                    145.0f, 5.0f, 2.0f, now_ms, seed + 37u);
            }

            // Layer E: Fire (F) - dense fiery orange-gold beam + flame tongues.
            if (has_fire) {
                const float fire_step =
                    (beam.fireStacks >= 2u) ? 15.0f : 19.0f;
                stamp_beam_layer(modules, screen_w, screen_h, x1, y1, x2, y2,
                                 vfx_sprites::kBeamFireBase, fire_step, 76,
                                 scroll_px * 1.15f);
                if (beam.fireStacks >= 2u) {
                    stamp_beam_layer(modules, screen_w, screen_h, x1, y1, x2,
                                     y2, vfx_sprites::kBeamFireBase, 24.0f, 52,
                                     scroll_px * 1.5f, 3.5f);
                    stamp_beam_layer(modules, screen_w, screen_h, x1, y1, x2,
                                     y2, vfx_sprites::kBeamFireBase, 24.0f, 52,
                                     scroll_px * 1.5f, -3.5f);
                }
                if (!has_lightning) {
                    const long ox = static_cast<long>(std::lround(nx));
                    const long oy = static_cast<long>(std::lround(ny));
                    draw_line(modules, screen_w, screen_h, x1 + ox, y1 + oy,
                              x2 + ox, y2 + oy, 0x6Fu);
                    draw_line(modules, screen_w, screen_h, x1 - ox, y1 - oy,
                              x2 - ox, y2 - oy, 0x68u);
                    draw_line(modules, screen_w, screen_h, x1, y1, x2, y2,
                              0xFFu);
                }
                const int flame_n = std::clamp(
                    static_cast<int>(length / 95.0f) + beam.fireStacks, 2, 7);
                draw_beam_particles(modules, screen_w, screen_h, x1, y1, x2, y2,
                                    vfx_sprites::kFireTongueBase,
                                    vfx_sprites::kFireTongueCount, flame_n,
                                    230.0f, 4.5f, 5.0f, now_ms, seed + 53u);
            }

            // Layer F: Poison - venomous emerald-acid beam + acid mist.
            if (has_poison) {
                stamp_beam_layer(modules, screen_w, screen_h, x1, y1, x2, y2,
                                 vfx_sprites::kBeamPoisonBase,
                                 (beam.poisonStacks >= 2u) ? 17.0f : 21.0f, 68,
                                 scroll_px * 0.95f);
                const int acid_n = std::clamp(
                    static_cast<int>(length / 100.0f) + beam.poisonStacks, 2,
                    6);
                draw_beam_particles(modules, screen_w, screen_h, x1, y1, x2, y2,
                                    vfx_sprites::kPoisonSmallBase,
                                    vfx_sprites::kPoisonSmallCount, acid_n,
                                    160.0f, 5.0f, 3.0f, now_ms, seed + 71u);
            }

            // Layer G: Lightning (A) - jagged zigzag plasma lightning core
            // crackling on top of any other layers (S+A, S+AAAA, SQFA, SFA,
            // SRA, SQFFA, W+A, WQFA, etc.).
            if (has_lightning) {
                DWORD bolt_glow = is_life ? 0x84u : 0x9Bu;
                if (has_fire) {
                    bolt_glow = 0x68u;
                } else if (has_cold || has_water) {
                    bolt_glow = 0x97u;
                }
                draw_jagged_lightning_beam(
                    modules, screen_w, screen_h, x1, y1, x2, y2, is_life,
                    std::max<std::uint8_t>(1u, beam.lightningStacks), bolt_glow,
                    true, now_ms, seed);
            }
        }

        // Subtle source sparkle at the caster tip.
        if (atlas::is_loaded(atlas::Sheet::Particles)) {
            const int sparkle_x =
                x1 + static_cast<int>(
                         std::lround((jitter01(seed) - 0.5f) * 10.0f));
            const int sparkle_y =
                y1 + static_cast<int>(
                         std::lround((jitter01(seed + 17u) - 0.5f) * 10.0f));
            atlas::draw_centered(
                modules, screen_w, screen_h, atlas::Sheet::Particles,
                anim_frame(vfx_sprites::kSparklesBase,
                           vfx_sprites::kSparklesCount, now_ms, 90u),
                sparkle_x, sparkle_y);
        }

        if (beam.hasImpact) {
            draw_beam_impact(modules, screen_w, screen_h, x2, y2, beam, now_ms);
        }
        return;
    }

    // Procedural fallback when DC6 sheets are unavailable.
    if (has_lightning) {
        DWORD bolt_glow = is_life ? 0x84u : 0x5Bu;
        if (has_fire) bolt_glow = 0x68u;
        else if (has_cold || has_water) bolt_glow = 0x97u;
        draw_jagged_lightning_beam(
            modules, screen_w, screen_h, x1, y1, x2, y2, is_life,
            std::max<std::uint8_t>(1u, beam.lightningStacks), bolt_glow, false,
            now_ms, seed);
        return;
    }

    DWORD fallback_outer = outer;
    if (has_fire) fallback_outer = 0x68u;
    else if (has_cold || has_water) fallback_outer = 0x97u;
    else if (has_steam) fallback_outer = 0xD0u;
    else if (has_poison) fallback_outer = 0x84u;

    int thickness = std::clamp(static_cast<int>(beam.width), 3, 9);
    const int outer_half = (thickness >= 8) ? 4 : 3;

    for (int offset = -outer_half; offset <= outer_half; ++offset) {
        if (offset >= -1 && offset <= 1) {
            continue;
        }
        const int ox =
            static_cast<int>(std::lround(nx * static_cast<float>(offset)));
        const int oy =
            static_cast<int>(std::lround(ny * static_cast<float>(offset)));
        draw_line(modules, screen_w, screen_h, x1 + ox, y1 + oy, x2 + ox,
                  y2 + oy, fallback_outer);
    }
    for (int offset = -1; offset <= 1; ++offset) {
        const int ox =
            static_cast<int>(std::lround(nx * static_cast<float>(offset)));
        const int oy =
            static_cast<int>(std::lround(ny * static_cast<float>(offset)));
        draw_line(modules, screen_w, screen_h, x1 + ox, y1 + oy, x2 + ox,
                  y2 + oy, 0xD0);
    }
    draw_line(modules, screen_w, screen_h, x1, y1, x2, y2, 0xFF);
    draw_beam_spirals(modules, screen_w, screen_h, x1, y1, x2, y2, is_life,
                      beam.beamType, total_stacks, now_ms);
    if (beam.hasImpact) {
        const float pulse =
            6.0f + 4.0f * std::sin(static_cast<float>(now_ms) * 0.02f);
        draw_ellipse(modules, screen_w, screen_h, static_cast<float>(x2),
                     static_cast<float>(y2), pulse * 0.6f, pulse * 0.6f,
                     fallback_outer, 12);
    }
}

void draw_lightning_bolt(const d2::v113c::Modules& modules, unsigned screen_w,
                         unsigned screen_h,
                         const shared::LightningArcVisual& arc, int x1, int y1,
                         int x2, int y2, std::uint32_t now_ms) {
    const bool tick_unset = (arc.startTickMs == 0u && arc.expiresTickMs == 0u);
    const std::uint32_t duration =
        tick_before(arc.startTickMs, arc.expiresTickMs)
            ? (arc.expiresTickMs - arc.startTickMs)
            : 250u;
    std::uint32_t elapsed = 0u;
    if (!tick_unset && tick_before(arc.startTickMs, now_ms)) {
        elapsed = now_ms - arc.startTickMs;
        if (elapsed > duration) {
            elapsed = duration;
        }
    }
    const float age =
        clamp_ratio(static_cast<float>(elapsed) / static_cast<float>(duration));
    const float fade =
        clamp_ratio(std::sqrt(std::max(0.0f, 1.0f - age) * 1.45f));
    if (fade < 0.08f) {
        return;
    }

    const bool sky_bolt = (arc.kind == shared::LightningArcKind::SkyBolt);
    const bool micro = (arc.kind == shared::LightningArcKind::MicroArc);
    const int stacks =
        sky_bolt ? 5 : std::clamp(static_cast<int>(arc.stackCount), 1, 5);
    const float stack_t = static_cast<float>(stacks - 1) / 4.0f;
    if (sky_bolt) {
        x1 = x2 +
             static_cast<int>((jitter01(arc.seed ^ 0x51a7u) - 0.5f) * 44.0f);
        y1 = 0;
    } else {
        if ((arc.flags & shared::kArcFlagCasterOrigin) != 0u) {
            y1 -= 22;
        }
        if (arc.kind == shared::LightningArcKind::ChainJump) {
            y1 -= 18;
            y2 -= 18;
        } else if ((arc.flags & shared::kArcFlagTargetHit) != 0u) {
            y2 -= 18;
        }
    }

    DWORD col_outer = 0x8Fu;
    DWORD col_mid = 0x9Bu;
    DWORD col_bright = 0xDFu;
    int sprite_base = vfx_sprites::kLightningBoltABase;
    if (HasElement(arc.elements, Elements::Fire)) {
        col_outer = 0x5Bu;
        col_mid = 0x68u;
        col_bright = 0x6Du;
        sprite_base = vfx_sprites::kLightningBoltFireBase;
    } else if (HasElement(arc.elements, Elements::Cold) ||
               HasElement(arc.elements, Elements::Ice)) {
        col_outer = 0x97u;
        col_mid = 0x99u;
        col_bright = 0xA3u;
        sprite_base = vfx_sprites::kLightningBoltColdBase;
    } else if (HasElement(arc.elements, Elements::Life)) {
        col_outer = 0x81u;
        col_mid = 0x84u;
        col_bright = 0xA4u;
        sprite_base = vfx_sprites::kBeamLightningLifeBase;
    } else if (HasElement(arc.elements, Elements::Arcane) &&
               HasElement(arc.elements, Elements::Lightning)) {
        col_outer = 0x5Bu;
        col_mid = 0x9Bu;
        col_bright = 0xDFu;
        sprite_base = vfx_sprites::kLightningBoltABase;
    } else {
        col_outer = 0x8Fu;
        col_mid = 0x9Bu;
        col_bright = 0xDFu;
        sprite_base = (fade > 0.55f) ? vfx_sprites::kLightningBoltABase
                                     : vfx_sprites::kLightningBoltBBase;
    }

    const float dx = static_cast<float>(x2 - x1);
    const float dy = static_cast<float>(y2 - y1);
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1.0f) {
        return;
    }
    const float tx = dx / len;
    const float ty = dy / len;
    const float nx = -ty;
    const float ny = tx;

    int segments = 0;
    if (sky_bolt) {
        segments = std::clamp(static_cast<int>(len / 22.0f), 8, 28);
    } else if (micro) {
        segments = std::clamp(static_cast<int>(len / 14.0f), 3, 10);
    } else {
        segments = std::clamp(static_cast<int>(len / 18.0f), 4, 24);
    }

    float amp = std::clamp(len * (0.042f + 0.022f * stack_t),
                           5.0f + 4.0f * stack_t, 14.0f + 12.0f * stack_t);
    if (sky_bolt) {
        amp = std::clamp(len * 0.06f, 10.0f, 26.0f);
    } else if (micro) {
        amp = std::clamp(len * 0.08f, 4.0f, 10.0f);
    }

    int vx[30] = {};
    int vy[30] = {};
    vx[0] = x1;
    vy[0] = y1;
    const std::uint32_t shimmer_tick = now_ms / 55u;
    float walk = 0.0f;
    for (int i = 1; i < segments; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(segments);
        const float env = std::sin(kPi * t);
        const std::uint32_t s =
            arc.seed + static_cast<std::uint32_t>(i) * 977u;
        // Organic 2-octave random walk plus sharp lightning kinks.
        walk = walk * 0.55f + (jitter01(s ^ 0x9e3779b9u) - 0.5f) * 1.6f;
        const float kink =
            (jitter01(s + 31u) - 0.5f) * 1.3f *
            (0.35f + 0.65f * jitter01(s + 71u));
        const float shimmer =
            (jitter01(arc.seed + static_cast<std::uint32_t>(i) * 113u +
                      shimmer_tick * 7919u) -
             0.5f) *
            3.0f;
        const float perp = (walk + kink) * amp * env + shimmer * env;
        const float px = static_cast<float>(x1) + dx * t + nx * perp;
        const float py = static_cast<float>(y1) + dy * t + ny * perp;
        vx[i] = static_cast<int>(std::lround(px));
        vy[i] = static_cast<int>(std::lround(py));
    }
    vx[segments] = x2;
    vy[segments] = y2;

    // Layer A: additive Beams row 3 halo stamps along the jagged path.
    const float halo_fade_min = sky_bolt ? 0.30f : (0.52f - 0.22f * stack_t);
    if (atlas::is_loaded(atlas::Sheet::Beams) && fade > halo_fade_min &&
        !micro) {
        const float step = sky_bolt ? 18.0f : (38.0f - 20.0f * stack_t);
        float carry = step;
        int stamps = 0;
        for (int i = 0; i < segments && stamps < 48; ++i) {
            const float sdx = static_cast<float>(vx[i + 1] - vx[i]);
            const float sdy = static_cast<float>(vy[i + 1] - vy[i]);
            const float sl = std::sqrt(sdx * sdx + sdy * sdy);
            if (sl < 0.5f) {
                continue;
            }
            const int dir = vfx_sprites::direction_index(sdx, sdy);
            float pos = carry;
            while (pos <= sl && stamps < 48) {
                const float u = pos / sl;
                const int sx = static_cast<int>(std::lround(
                    static_cast<float>(vx[i]) + sdx * u));
                const int sy = static_cast<int>(std::lround(
                    static_cast<float>(vy[i]) + sdy * u));
                atlas::draw_centered(modules, screen_w, screen_h,
                                     atlas::Sheet::Beams,
                                     sprite_base + dir, sx, sy);
                pos += step;
                ++stamps;
            }
            carry = pos - sl;
        }
    }

    auto draw_polyline_offset = [&](float off, DWORD color) {
        for (int i = 0; i < segments; ++i) {
            const float sdx = static_cast<float>(vx[i + 1] - vx[i]);
            const float sdy = static_cast<float>(vy[i + 1] - vy[i]);
            const float sl = std::sqrt(sdx * sdx + sdy * sdy);
            const float snx = (sl > 0.5f) ? (-sdy / sl) : nx;
            const float sny = (sl > 0.5f) ? (sdx / sl) : ny;
            const long ox = static_cast<long>(std::lround(snx * off));
            const long oy = static_cast<long>(std::lround(sny * off));
            draw_line(modules, screen_w, screen_h, vx[i] + ox, vy[i] + oy,
                      vx[i + 1] + ox, vy[i + 1] + oy, color);
        }
    };

    // Layer B: crisp polyline core with lifecycle-weighted layers.
    if (fade > 0.60f) {
        const int half_mid =
            sky_bolt
                ? 3
                : (micro ? 1 : (stacks <= 1 ? 1 : (stacks >= 5 ? 3 : 2)));
        for (int off = -half_mid; off <= half_mid; ++off) {
            if (off != 0) {
                draw_polyline_offset(static_cast<float>(off), col_mid);
            }
        }
        if (micro) {
            draw_polyline_offset(0.0f, (fade > 0.45f) ? 0xFFu : col_bright);
        } else if (stacks == 1 || stacks == 2) {
            draw_polyline_offset(0.0f, 0xFFu);
        } else if (stacks <= 4) {
            draw_polyline_offset(-1.0f, col_bright);
            draw_polyline_offset(1.0f, col_bright);
            draw_polyline_offset(0.0f, 0xFFu);
        } else {
            draw_polyline_offset(-1.0f, 0xFFu);
            draw_polyline_offset(1.0f, 0xFFu);
            draw_polyline_offset(0.0f, 0xFFu);
        }
    } else if (fade >= 0.30f) {
        if (micro) {
            draw_polyline_offset(-1.0f, col_mid);
            draw_polyline_offset(1.0f, col_mid);
            draw_polyline_offset(0.0f, (fade > 0.45f) ? 0xFFu : col_bright);
        } else if (!sky_bolt && stacks == 1) {
            draw_polyline_offset(0.0f, col_bright);
            if (fade > 0.45f) {
                draw_polyline_offset(1.0f, col_mid);
            }
        } else if (!sky_bolt && stacks <= 4) {
            draw_polyline_offset(-1.0f, col_mid);
            draw_polyline_offset(1.0f, col_mid);
            draw_polyline_offset(0.0f, col_bright);
        } else {
            draw_polyline_offset(-2.0f, col_outer);
            draw_polyline_offset(2.0f, col_outer);
            draw_polyline_offset(-1.0f, col_mid);
            draw_polyline_offset(1.0f, col_mid);
            draw_polyline_offset(0.0f, 0xFFu);
        }
    } else {
        draw_polyline_offset(0.0f, col_outer);
        if (stacks >= 5 && fade > 0.18f) {
            draw_polyline_offset(-1.0f, col_outer);
            draw_polyline_offset(1.0f, col_outer);
        }
    }

    // Layer C: tapered forked side branches off interior kinks.
    if (fade > 0.38f && segments >= 5) {
        int branch_count = 1;
        if (sky_bolt) {
            branch_count = 3;
        } else if (!micro) {
            if (stacks == 1) {
                branch_count =
                    static_cast<int>(hash_u32(arc.seed + 991u) % 2u);
            } else if (stacks <= 3) {
                branch_count =
                    1 + static_cast<int>(hash_u32(arc.seed + 991u) % 2u);
            } else if (stacks == 4) {
                branch_count = 2;
            } else {
                branch_count = 3;
            }
        }
        for (int b = 0; b < branch_count; ++b) {
            const std::uint32_t bs =
                arc.seed + static_cast<std::uint32_t>(b) * 257u + 17u;
            const int kink =
                1 + static_cast<int>(
                        hash_u32(bs) %
                        static_cast<std::uint32_t>(segments - 1));
            const float sdx = static_cast<float>(vx[kink + 1] - vx[kink]);
            const float sdy = static_cast<float>(vy[kink + 1] - vy[kink]);
            const float sl = std::sqrt(sdx * sdx + sdy * sdy);
            if (sl < 0.5f) {
                continue;
            }
            const float btx0 = sdx / sl;
            const float bty0 = sdy / sl;
            const bool flip =
                (((b + static_cast<int>(hash_u32(bs ^ 0x5bd1e995u) & 1u)) &
                  1) != 0);
            const float side = flip ? -1.0f : 1.0f;
            const float angle =
                side * (0.55f + 0.75f * jitter01(bs ^ 0x27d4eb2fu));
            const float ca = std::cos(angle);
            const float sa = std::sin(angle);
            const float btx = btx0 * ca - bty0 * sa;
            const float bty = btx0 * sa + bty0 * ca;
            const float blen =
                (12.0f + 18.0f * jitter01(bs ^ 0x165667b1u)) *
                (sky_bolt ? 1.25f : (0.55f + 0.70f * stack_t));
            const int bsegs = std::clamp(static_cast<int>(blen / 9.0f), 2, 4);
            const float brx = -bty;
            const float bry = btx;
            float prev_x = static_cast<float>(vx[kink]);
            float prev_y = static_cast<float>(vy[kink]);
            for (int j = 1; j <= bsegs; ++j) {
                const float u =
                    static_cast<float>(j) / static_cast<float>(bsegs);
                const float joff =
                    (((j & 1) != 0) ? 1.0f : -1.0f) *
                    (1.5f + 3.0f * jitter01(bs + static_cast<std::uint32_t>(j) *
                                                      53u)) *
                    (1.0f - 0.25f * u);
                const float ax =
                    static_cast<float>(vx[kink]) + btx * blen * u + brx * joff;
                const float ay =
                    static_cast<float>(vy[kink]) + bty * blen * u + bry * joff;
                const long lx0 = static_cast<long>(std::lround(prev_x));
                const long ly0 = static_cast<long>(std::lround(prev_y));
                const long lx1 = static_cast<long>(std::lround(ax));
                const long ly1 = static_cast<long>(std::lround(ay));
                if (fade > 0.60f && u < 0.55f) {
                    draw_line(modules, screen_w, screen_h, lx0 - 1, ly0 - 1,
                              lx1 - 1, ly1 - 1, col_outer);
                    draw_line(modules, screen_w, screen_h, lx0 + 1, ly0 + 1,
                              lx1 + 1, ly1 + 1, col_outer);
                }
                DWORD branch_core = col_mid;
                if (j == 1) {
                    if ((sky_bolt || stacks >= 4) && fade > 0.55f) {
                        branch_core = 0xFFu;
                    } else if (stacks >= 2) {
                        branch_core = col_bright;
                    }
                }
                draw_line(modules, screen_w, screen_h, lx0, ly0, lx1, ly1,
                          branch_core);
                prev_x = ax;
                prev_y = ay;
            }
        }
    }

    const bool purple_vfx_ok =
        !HasElement(arc.elements, Elements::Fire) &&
        !HasElement(arc.elements, Elements::Cold) &&
        !HasElement(arc.elements, Elements::Ice);
    auto draw_tip_sparks = [&](int count) {
        for (int s = 0; s < count; ++s) {
            const float sa =
                kPi * 2.0f * (static_cast<float>(s) /
                              static_cast<float>(count)) +
                (jitter01(arc.seed + static_cast<std::uint32_t>(s) * 31u) -
                 0.5f) *
                    0.9f;
            const float r0 = 2.5f;
            const float r1 =
                r0 + 4.0f +
                5.0f * jitter01(arc.seed +
                                static_cast<std::uint32_t>(s) * 71u + 9u);
            const DWORD sc = ((s % 3) == 0)
                                 ? col_mid
                                 : (((s % 3) == 1) ? col_bright : 0xFFu);
            draw_line(
                modules, screen_w, screen_h,
                x2 + static_cast<long>(std::lround(std::cos(sa) * r0)),
                y2 + static_cast<long>(std::lround(std::sin(sa) * r0)),
                x2 + static_cast<long>(std::lround(std::cos(sa) * r1)),
                y2 + static_cast<long>(std::lround(std::sin(sa) * r1)), sc);
        }
    };
    const bool particles_ok = atlas::is_loaded(atlas::Sheet::Particles);
    const float src_fade_min = sky_bolt ? 0.40f : (0.68f - 0.26f * stack_t);
    if ((arc.flags & shared::kArcFlagSourceGlow) != 0u && fade > src_fade_min) {
        if (purple_vfx_ok) {
            if (particles_ok) {
                stamp_sprite(modules, screen_w, screen_h,
                             atlas::Sheet::Particles,
                             vfx_sprites::kLightningSourceGlowBase, x1, y1);
            }
        } else {
            for (int s = 0; s < 3; ++s) {
                const float sa =
                    kPi * 2.0f * (static_cast<float>(s) / 3.0f) +
                    (jitter01(arc.seed +
                              static_cast<std::uint32_t>(s) * 43u) -
                     0.5f) *
                        0.8f;
                const float r0 = 1.5f;
                const float r1 =
                    r0 + 2.5f +
                    2.5f * jitter01(arc.seed +
                                    static_cast<std::uint32_t>(s) * 67u + 5u);
                const DWORD sc = (s == 0) ? col_mid
                                          : ((s == 1) ? col_bright : 0xFFu);
                draw_line(
                    modules, screen_w, screen_h,
                    x1 + static_cast<long>(std::lround(std::cos(sa) * r0)),
                    y1 + static_cast<long>(std::lround(std::sin(sa) * r0)),
                    x1 + static_cast<long>(std::lround(std::cos(sa) * r1)),
                    y1 + static_cast<long>(std::lround(std::sin(sa) * r1)),
                    sc);
            }
        }
    }

    if (sky_bolt) {
        if (age < 0.38f) {
            if (purple_vfx_ok && particles_ok) {
                stamp_sprite(modules, screen_w, screen_h,
                             atlas::Sheet::Particles,
                             vfx_sprites::kLightningHitVioletBase, x2, y2);
                stamp_sprite(modules, screen_w, screen_h,
                             atlas::Sheet::Particles,
                             anim_frame(vfx_sprites::kLightningBurstBase,
                                        vfx_sprites::kLightningBurstCount,
                                        now_ms, 55u, arc.seed),
                             x2, y2);
            }
            const float hit_t = clamp_ratio(age / 0.38f);
            draw_ellipse(modules, screen_w, screen_h, static_cast<float>(x2),
                         static_cast<float>(y2), 8.0f + 28.0f * hit_t,
                         4.0f + 11.0f * hit_t, 0x9Bu, 16);
            draw_ellipse(modules, screen_w, screen_h, static_cast<float>(x2),
                         static_cast<float>(y2), 5.0f + 17.0f * hit_t,
                         2.5f + 6.5f * hit_t, 0xDFu, 14);
            for (int s = 0; s < 6; ++s) {
                const float sa =
                    kPi * 2.0f * (static_cast<float>(s) / 6.0f) +
                    (jitter01(arc.seed + static_cast<std::uint32_t>(s) * 31u) -
                     0.5f) *
                        0.7f;
                const float r0 = 6.0f + 12.0f * hit_t;
                const float r1 =
                    r0 + 10.0f +
                    16.0f * jitter01(arc.seed +
                                     static_cast<std::uint32_t>(s) * 71u + 9u);
                const DWORD sc =
                    purple_vfx_ok
                        ? (((s & 1) != 0) ? 0xDFu : 0xFFu)
                        : (((s % 3) == 0)
                               ? col_mid
                               : (((s % 3) == 1) ? col_bright : 0xFFu));
                draw_line(
                    modules, screen_w, screen_h,
                    x2 + static_cast<long>(std::lround(std::cos(sa) * r0)),
                    y2 + static_cast<long>(std::lround(std::sin(sa) * r0)),
                    x2 + static_cast<long>(std::lround(std::cos(sa) * r1)),
                    y2 + static_cast<long>(std::lround(std::sin(sa) * r1)),
                    sc);
            }
        }
    } else if (!micro) {
        if (stacks <= 1 && (arc.flags & shared::kArcFlagTargetHit) == 0u) {
            if (fade > 0.55f) {
                draw_tip_sparks(3);
            }
        } else if (fade > 0.50f) {
            if (purple_vfx_ok) {
                if (particles_ok) {
                    stamp_sprite(modules, screen_w, screen_h,
                                 atlas::Sheet::Particles,
                                 anim_frame(vfx_sprites::kLightningBurstBase,
                                            vfx_sprites::kLightningBurstCount,
                                            now_ms, 60u, arc.seed),
                                 x2, y2);
                }
            } else {
                draw_tip_sparks(4 + stacks / 2);
            }
            if (stacks >= 4 &&
                (arc.flags & shared::kArcFlagTargetHit) != 0u && age < 0.28f &&
                purple_vfx_ok && particles_ok) {
                stamp_sprite(modules, screen_w, screen_h,
                             atlas::Sheet::Particles,
                             vfx_sprites::kLightningHitVioletBase, x2, y2);
            }
        }
    }
}

void draw_lightning_arc(const d2::v113c::Modules& modules, unsigned screen_w,
                        unsigned screen_h, int x1, int y1, int x2, int y2,
                        std::uint32_t seed, std::uint32_t now_ms) {
    shared::LightningArcVisual arc{};
    arc.kind = shared::LightningArcKind::MicroArc;
    arc.seed = seed;
    arc.startTickMs = now_ms;
    arc.expiresTickMs = now_ms + 250u;
    arc.elements = Elements::Lightning;
    draw_lightning_bolt(modules, screen_w, screen_h, arc, x1, y1, x2, y2,
                        now_ms);
}

// --- World objects ---------------------------------------------------------

struct IsoBasis {
    float cx = 0.0f;
    float cy = 0.0f;
    float ux_x = 16.0f;
    float ux_y = 8.0f;
    float uy_x = -16.0f;
    float uy_y = 8.0f;
};

IsoBasis build_iso_basis(const d2::v113c::Modules& modules,
                         std::int32_t world_x, std::int32_t world_y,
                         int off_x, int off_y) {
    IsoBasis b{};
    int sx = 0, sy = 0;
    world_point(modules, world_x, world_y, off_x, off_y, sx, sy);
    b.cx = static_cast<float>(sx);
    b.cy = static_cast<float>(sy);
    int xx = 0, xy = 0, yx = 0, yy = 0;
    if (world_to_screen(modules, static_cast<long>(world_x) + 10L,
                        static_cast<long>(world_y), off_x, off_y, xx, xy) &&
        world_to_screen(modules, static_cast<long>(world_x),
                        static_cast<long>(world_y) + 10L, off_x, off_y, yx, yy)) {
        b.ux_x = static_cast<float>(xx - sx) * 0.1f;
        b.ux_y = static_cast<float>(xy - sy) * 0.1f;
        b.uy_x = static_cast<float>(yx - sx) * 0.1f;
        b.uy_y = static_cast<float>(yy - sy) * 0.1f;
    }
    return b;
}

void project_iso(const IsoBasis& b, float wx, float wy, float& out_x,
                 float& out_y) {
    out_x = b.cx + wx * b.ux_x + wy * b.uy_x;
    out_y = b.cy + wx * b.ux_y + wy * b.uy_y;
}

void draw_thick_segment(const d2::v113c::Modules& modules, unsigned screen_w,
                        unsigned screen_h, float x1, float y1, float x2,
                        float y2, DWORD outer_col, DWORD mid_col,
                        DWORD core_col) {
    const long ix1 = static_cast<long>(std::lround(x1));
    const long iy1 = static_cast<long>(std::lround(y1));
    const long ix2 = static_cast<long>(std::lround(x2));
    const long iy2 = static_cast<long>(std::lround(y2));
    draw_line(modules, screen_w, screen_h, ix1, iy1 - 2, ix2, iy2 - 2, outer_col);
    draw_line(modules, screen_w, screen_h, ix1, iy1 + 2, ix2, iy2 + 2, outer_col);
    draw_line(modules, screen_w, screen_h, ix1, iy1 - 1, ix2, iy2 - 1, mid_col);
    draw_line(modules, screen_w, screen_h, ix1, iy1 + 1, ix2, iy2 + 1, mid_col);
    draw_line(modules, screen_w, screen_h, ix1, iy1, ix2, iy2, core_col);
}

// Magicka-authentic golden-amber hemispherical dome (Shift+RMB Shield).
void draw_world_shield_sphere(const d2::v113c::Modules& modules,
                              unsigned screen_w, unsigned screen_h,
                              const shared::WorldObjectVisual& obj,
                              const IsoBasis& basis, std::uint32_t now_ms) {
    // Palette indices from units_pal.dat: 0x0B amber, 0x6C gold, 0xA8 bright gold,
    // 0xAB golden-white core.
    const bool low_hp = obj.hpRatio < 0.35f;
    const DWORD col_outer = low_hp ? 0x68 : 0x0B;
    const DWORD col_mid = low_hp ? 0x68 : 0x6C;
    const DWORD col_bright = low_hp ? 0x6F : 0xA8;
    const DWORD col_core = 0xAB;

    const float world_r = (obj.radius > 1.0f) ? obj.radius : 6.5f;
    const float rx = std::sqrt(basis.ux_x * basis.ux_x + basis.uy_x * basis.uy_x) * world_r;
    const float ry = std::sqrt(basis.ux_y * basis.ux_y + basis.uy_y * basis.uy_y) * world_r;
    const float dome_h = rx * 0.72f;
    const int sx = static_cast<int>(std::lround(basis.cx));
    const int sy = static_cast<int>(std::lround(basis.cy));

    // Textured translucent golden dome interior from Magicka's shield.xnb.
    if (atlas::is_loaded(atlas::Sheet::World)) {
        const int slow = static_cast<int>((now_ms / 130u) % 2u);
        atlas::draw_centered(modules, screen_w, screen_h, atlas::Sheet::World,
                             vfx_sprites::kShieldSphereBase + slow, sx,
                             sy - static_cast<int>(std::lround(dome_h * 0.24f)));
    }

    // Subtle translucent golden veil across upper dome hemisphere (fallback
    // only: the textured World sprite already renders the dome cleanly).
    if (!atlas::is_loaded(atlas::Sheet::World)) {
        const int veil_bands = 10;
        for (int i = 1; i < veil_bands; ++i) {
            const float u =
                static_cast<float>(i) / static_cast<float>(veil_bands);
            const float h = u * dome_h;
            const float half_w = rx * std::sqrt(std::max(0.0f, 1.0f - u * u));
            if (half_w < 6.0f) continue;
            const long y = static_cast<long>(std::lround(basis.cy - h));
            draw_rect(modules, screen_w, screen_h,
                      static_cast<long>(std::lround(basis.cx - half_w)), y,
                      static_cast<long>(std::lround(basis.cx + half_w)), y + 2,
                      col_outer, 0);
        }
    }

    // Glowing isometric ground ring matching the exact world blocking radius.
    constexpr int kRingSegs = 32;
    float gx[kRingSegs + 1];
    float gy[kRingSegs + 1];
    for (int i = 0; i <= kRingSegs; ++i) {
        const float a = kPi * 2.0f * (static_cast<float>(i) / static_cast<float>(kRingSegs));
        project_iso(basis, std::cos(a) * world_r, std::sin(a) * world_r, gx[i], gy[i]);
    }
    for (int i = 0; i < kRingSegs; ++i) {
        // Front half of the base ring glows brightest; back half slightly softer.
        const bool front = (gy[i] + gy[i + 1]) * 0.5f >= basis.cy;
        draw_thick_segment(modules, screen_w, screen_h, gx[i], gy[i],
                           gx[i + 1], gy[i + 1], col_outer,
                           front ? col_bright : col_mid,
                           front ? col_core : col_bright);
    }

    // Outer hemispherical dome arch spanning from left rim to right rim.
    constexpr int kArchSegs = 24;
    float prev_ax = basis.cx - rx;
    float prev_ay = basis.cy;
    for (int i = 1; i <= kArchSegs; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kArchSegs);
        const float theta = kPi * t;
        const float ax = basis.cx - rx * std::cos(theta);
        const float ay = basis.cy - dome_h * std::sin(theta);
        draw_thick_segment(modules, screen_w, screen_h, prev_ax, prev_ay, ax, ay,
                           col_outer, col_bright, col_core);
        prev_ax = ax;
        prev_ay = ay;
    }

    // Animated energy shimmer ribs drifting across the dome surface.
    const float drift = static_cast<float>(now_ms % 3600u) / 3600.0f;
    for (int rib = 0; rib < 2; ++rib) {
        float u = drift + static_cast<float>(rib) * 0.5f;
        u -= std::floor(u);
        const float rib_h = dome_h * (0.18f + 0.68f * u);
        const float k =
            (dome_h > 0.001f)
                ? std::sqrt(std::max(
                      0.0f, 1.0f - (rib_h / dome_h) * (rib_h / dome_h)))
                : 0.0f;
        if (k < 0.25f) continue;
        draw_arc(modules, screen_w, screen_h, basis.cx, basis.cy - rib_h,
                 rx * k, ry * k * 0.65f, 0.1f, kPi - 0.1f, 16, col_mid);
    }

    // Shield HP bar hovering cleanly above the dome apex.
    const int bar_w = 42;
    const int bar_y = sy - static_cast<int>(std::lround(dome_h)) - 12;
    draw_bar(modules, screen_w, screen_h, sx - bar_w / 2, bar_y, bar_w, 5,
             obj.hpRatio, low_hp ? 0x68 : 0xA8, 0xAB);
}

// Magicka-authentic curved golden barrier wall (RMB Force Shield).
void draw_world_shield_disc(const d2::v113c::Modules& modules,
                            unsigned screen_w, unsigned screen_h,
                            const shared::WorldObjectVisual& obj,
                            const IsoBasis& basis, std::uint32_t now_ms) {
    const bool low_hp = obj.hpRatio < 0.35f;
    const DWORD col_outer = low_hp ? 0x68 : 0x0B;
    const DWORD col_mid = low_hp ? 0x68 : 0x6C;
    const DWORD col_bright = low_hp ? 0x6F : 0xA8;
    const DWORD col_core = 0xAB;

    const float world_r = (obj.radius > 1.0f) ? obj.radius : 6.5f;
    float disc_angle = std::atan2(static_cast<float>(obj.dirY),
                                  static_cast<float>(obj.dirX));
    if (obj.dirX == 0 && obj.dirY == 0) {
        disc_angle = 0.0f;
    }
    constexpr float kHalfArc = 0.92f; // ~53 deg each side
    constexpr int kSegs = 20;
    const float wall_h = 66.0f;

    float gx[kSegs + 1];
    float gy[kSegs + 1];
    float tx[kSegs + 1];
    float ty[kSegs + 1];
    for (int i = 0; i <= kSegs; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(kSegs);
        const float a = disc_angle + (u * 2.0f - 1.0f) * kHalfArc;
        project_iso(basis, std::cos(a) * world_r, std::sin(a) * world_r,
                    gx[i], gy[i]);
        // Graceful curved sail profile tallest at center, tapering to ground tips.
        // Clamp sin(pi * u) >= 0 because float32 kPi > pi makes sin(kPi) ~ -8.7e-8,
        // and pow(negative, 0.7f) would produce NaN -> clamped to y = 0!
        const float profile = std::max(0.0f, std::sin(kPi * u));
        const float h = wall_h * (0.18f + 0.82f * std::pow(profile, 0.7f));
        tx[i] = gx[i];
        ty[i] = gy[i] - h;
    }

    // Translucent amber-gold energy curtain fill across the arc (no floating
    // circular stamps behind the barrier).
    for (int i = 0; i < kSegs; ++i) {
        const float mid_x = (gx[i] + gx[i + 1]) * 0.5f;
        const float top_y = (ty[i] + ty[i + 1]) * 0.5f;
        const float bot_y = (gy[i] + gy[i + 1]) * 0.5f;
        const float dx = std::fabs(gx[i + 1] - gx[i]);
        const long half_w = static_cast<long>(std::max(1.0f, dx * 0.55f));
        if (top_y < bot_y - 1.0f) {
            draw_rect(modules, screen_w, screen_h,
                      static_cast<long>(std::lround(mid_x)) - half_w,
                      static_cast<long>(std::lround(top_y)),
                      static_cast<long>(std::lround(mid_x)) + half_w + 1,
                      static_cast<long>(std::lround(bot_y)), col_outer, 2);
        }
        // Subtle vertical curved energy ribs every 4 segments.
        if (i > 0 && (i % 4 == 0)) {
            draw_line(modules, screen_w, screen_h,
                      static_cast<long>(std::lround(gx[i])),
                      static_cast<long>(std::lround(gy[i])),
                      static_cast<long>(std::lround(tx[i])),
                      static_cast<long>(std::lround(ty[i])), col_mid);
        }
    }

    // Animated golden shimmer band rising through the wall.
    const float shimmer = static_cast<float>(now_ms % 1400u) / 1400.0f;
    for (int i = 0; i < kSegs; ++i) {
        const float s1y = gy[i] + (ty[i] - gy[i]) * shimmer;
        const float s2y = gy[i + 1] + (ty[i + 1] - gy[i + 1]) * shimmer;
        draw_line(modules, screen_w, screen_h,
                  static_cast<long>(std::lround(gx[i])),
                  static_cast<long>(std::lround(s1y)),
                  static_cast<long>(std::lround(gx[i + 1])),
                  static_cast<long>(std::lround(s2y)), col_bright);
    }

    // Glowing golden-white base rim, top crest, and end pillars.
    for (int i = 0; i < kSegs; ++i) {
        draw_thick_segment(modules, screen_w, screen_h, gx[i], gy[i],
                           gx[i + 1], gy[i + 1], col_outer, col_bright,
                           col_core);
        draw_thick_segment(modules, screen_w, screen_h, tx[i], ty[i],
                           tx[i + 1], ty[i + 1], col_outer, col_bright,
                           col_core);
    }
    draw_thick_segment(modules, screen_w, screen_h, gx[0], gy[0], tx[0], ty[0],
                       col_outer, col_mid, col_bright);
    draw_thick_segment(modules, screen_w, screen_h, gx[kSegs], gy[kSegs],
                       tx[kSegs], ty[kSegs], col_outer, col_mid, col_bright);

    // HP bar above the barrier midpoint crest.
    const int mid = kSegs / 2;
    const int bar_w = 34;
    const int bar_x = static_cast<int>(std::lround(tx[mid])) - bar_w / 2;
    const int bar_y = static_cast<int>(std::lround(ty[mid])) - 10;
    draw_bar(modules, screen_w, screen_h, bar_x, bar_y, bar_w, 4, obj.hpRatio,
             low_hp ? 0x68 : 0xA8, 0xAB);
}

void draw_burning_grease_fire(const d2::v113c::Modules& modules,
                              unsigned screen_w, unsigned screen_h,
                              const shared::WorldObjectVisual& obj, int sx,
                              int sy, float rx, float ry,
                              std::uint32_t now_ms,
                              std::uint32_t world_stamp_ms) {
    if (!atlas::is_ground_fire_loaded()) {
        // Fallback if vfx_ground_fire.dc6 is unavailable.
        const float pulse =
            0.5f + 0.5f * std::sin(static_cast<float>(now_ms) * 0.012f);
        draw_ellipse(modules, screen_w, screen_h, static_cast<float>(sx),
                     static_cast<float>(sy), rx * 0.9f, ry * 0.85f, 0x62, 16);
        for (int i = 0; i < 7; ++i) {
            const float a = static_cast<float>(i) * (2.0f * kPi / 7.0f);
            const int fx =
                sx + static_cast<int>(std::lround(std::cos(a) * rx * 0.55f));
            const int fy =
                sy + static_cast<int>(std::lround(std::sin(a) * ry * 0.55f));
            const int rise = 24 + static_cast<int>(pulse * 14.0f) + (i % 3) * 8;
            draw_line(modules, screen_w, screen_h, fx, fy,
                      fx + ((i & 1) ? 2 : -2), fy - rise, 0x62);
            draw_line(modules, screen_w, screen_h, fx, fy - 2, fx,
                      fy - rise * 2 / 3, 0xA8);
        }
        return;
    }

    const std::uint32_t base_elapsed =
        static_cast<std::uint32_t>(std::max<std::int32_t>(0, obj.dirX)) |
        (static_cast<std::uint32_t>(std::max<std::int32_t>(0, obj.dirY)) << 15);
    const std::int32_t stamp_diff =
        world_stamp_ms != 0u
            ? static_cast<std::int32_t>(now_ms - world_stamp_ms)
            : 0;
    const std::uint32_t since_snap =
        stamp_diff > 0
            ? std::min<std::uint32_t>(static_cast<std::uint32_t>(stamp_diff),
                                      500u)
            : 0u;
    const std::uint32_t ignite_age_ms = base_elapsed + since_snap;

    const std::int32_t rem_signed =
        obj.expiresTickMs != 0u
            ? static_cast<std::int32_t>(obj.expiresTickMs - now_ms)
            : 10000;
    const std::uint32_t remaining_ms =
        rem_signed > 0 ? static_cast<std::uint32_t>(rem_signed) : 0u;

    // Burning-house flame layout modeled on Act 1 cottages / Tristram
    // (Objects.txt FX=Small, FY=Medium, FZ=Big) spread across the oil puddle.
    struct FlameSpec {
        float nx;
        float ny;
        int tier;
        std::uint32_t frameMs;
    };
    static constexpr FlameSpec kFlames[9] = {
        { 0.00f, -0.78f, ground_fire_sprites::kTierMedium, 39u},
        {-0.64f, -0.36f, ground_fire_sprites::kTierMedium, 43u},
        { 0.64f, -0.36f, ground_fire_sprites::kTierMedium, 37u},
        {-0.11f, -0.07f, ground_fire_sprites::kTierBig,    40u},
        {-0.79f,  0.36f, ground_fire_sprites::kTierSmall,  42u},
        { 0.75f,  0.32f, ground_fire_sprites::kTierSmall,  38u},
        { 0.14f,  0.64f, ground_fire_sprites::kTierMedium, 41u},
        // Extra flames for wider radius grease puddles (radius >= 5.0).
        { 0.30f,  0.06f, ground_fire_sprites::kTierBig,    44u},
        {-0.22f,  0.68f, ground_fire_sprites::kTierSmall,  36u},
    };
    const int flame_count = (obj.radius >= 5.0f) ? 9 : 7;

    std::uint32_t seed =
        static_cast<std::uint32_t>(obj.x) * 73856093u ^
        static_cast<std::uint32_t>(obj.y) * 19349663u;
    const float mirror = (seed & 1u) ? -1.0f : 1.0f;

    struct PlacedFlame {
        int gx;
        int gy;
        int tier;
        int frame;
    };
    PlacedFlame placed[9];
    int placed_count = 0;

    for (int i = 0; i < flame_count; ++i) {
        const FlameSpec& sp = kFlames[i];
        seed = seed * 1664525u + 1013904223u;
        const int jx = static_cast<int>((seed >> 16) % 9u) - 4;
        const int jy = static_cast<int>((seed >> 24) % 5u) - 2;

        const float dist =
            std::min(1.0f, std::hypot(sp.nx, sp.ny));
        const std::uint32_t delay_ms =
            static_cast<std::uint32_t>(dist * 150.0f);
        if (ignite_age_ms < delay_ms) {
            continue;
        }
        const std::uint32_t outer_lead_ms =
            static_cast<std::uint32_t>(dist * 100.0f);
        if (remaining_ms <= outer_lead_ms) {
            continue;
        }

        const std::uint32_t local_ms = ignite_age_ms - delay_ms;
        const std::uint32_t grow_ms =
            static_cast<std::uint32_t>(ground_fire_sprites::kGrowFrames) *
            sp.frameMs;
        int frame = 0;
        if (local_ms < grow_ms) {
            frame = static_cast<int>(local_ms / sp.frameMs);
        } else {
            const std::uint32_t steps = (local_ms - grow_ms) / sp.frameMs;
            frame = ground_fire_sprites::kLoopStart +
                    static_cast<int>(
                        steps % static_cast<std::uint32_t>(
                                    ground_fire_sprites::kLoopCount));
        }

        const std::uint32_t rem_local = remaining_ms - outer_lead_ms;
        if (rem_local < 360u) {
            const int die_frame = static_cast<int>(rem_local / 40u);
            if (die_frame < frame) {
                frame = die_frame;
            }
        }

        placed[placed_count++] = PlacedFlame{
            sx + static_cast<int>(std::lround(sp.nx * mirror * rx)) + jx,
            sy + static_cast<int>(std::lround(sp.ny * ry)) + jy,
            sp.tier,
            frame,
        };
    }

    // Painter's order: draw back-to-front by screen Y so closer flames overlap rear ones.
    for (int i = 1; i < placed_count; ++i) {
        const PlacedFlame key = placed[i];
        int j = i - 1;
        while (j >= 0 && placed[j].gy > key.gy) {
            placed[j + 1] = placed[j];
            --j;
        }
        placed[j + 1] = key;
    }

    for (int i = 0; i < placed_count; ++i) {
        atlas::draw_ground_fire_frame(modules, screen_w, screen_h,
                                      placed[i].tier, placed[i].frame,
                                      placed[i].gx, placed[i].gy, 3);
    }
}

void draw_world_object(const d2::v113c::Modules& modules, unsigned screen_w,
                       unsigned screen_h, const shared::WorldObjectVisual& obj,
                       int off_x, int off_y, std::uint32_t now_ms,
                       std::uint32_t world_stamp_ms) {
    if (obj.kind == shared::WorldObjectKind::ShieldSphere) {
        const IsoBasis basis =
            build_iso_basis(modules, obj.x, obj.y, off_x, off_y);
        draw_world_shield_sphere(modules, screen_w, screen_h, obj, basis,
                                 now_ms);
        return;
    }
    if (obj.kind == shared::WorldObjectKind::ShieldDisc) {
        const IsoBasis basis =
            build_iso_basis(modules, obj.x, obj.y, off_x, off_y);
        draw_world_shield_disc(modules, screen_w, screen_h, obj, basis, now_ms);
        return;
    }

    int sx = 0;
    int sy = 0;
    world_point(modules, obj.x, obj.y, off_x, off_y, sx, sy);

    float radius = obj.radius;
    if (radius < 0.5f) {
        radius = 0.5f;
    }
    if (radius > 24.0f) {
        radius = 24.0f;
    }
    const float rx = radius * 14.0f;
    const float ry = rx * 0.5f;
    const float cx = static_cast<float>(sx);
    const float cy = static_cast<float>(sy);
    const float pulse =
        0.5f + 0.5f * std::sin(static_cast<float>(now_ms) * 0.006f);
    const DWORD element = world_element_color(obj.elements);

    if (atlas::is_loaded(atlas::Sheet::World)) {
        const int slow = static_cast<int>((now_ms / 110u) % 2u);
        const int disc = atlas::disc_index_for(obj.elements);
        switch (obj.kind) {
        case shared::WorldObjectKind::Mine: {
            // Authentic Magicka 1 mine: solid dark charcoal stone ground disc
            // with glowing central crystal (no hollow neon red outer ring).
            const bool life = HasElement(obj.elements, Elements::Life);
            const bool armed = (obj.hpRatio < 0.5f);
            const int pulse_frame =
                armed ? static_cast<int>((now_ms / 45u) % 2u) : slow;
            atlas::draw_centered(
                modules, screen_w, screen_h, atlas::Sheet::World,
                (life ? vfx_sprites::kLifeMineBase
                      : vfx_sprites::kArcaneMineBase) +
                    pulse_frame,
                sx, sy);
            // Secondary-element tint/spark at the core so Fire/Cold/Lightning/
            // Steam/Poison mines read distinctly from plain Arcane/Life mines.
            Elements secondary = Elements::None;
            if (HasElement(obj.elements, Elements::Fire)) {
                secondary = Elements::Fire;
            } else if (HasElement(obj.elements, Elements::Cold)) {
                secondary = Elements::Cold;
            } else if (HasElement(obj.elements, Elements::Lightning)) {
                secondary = Elements::Lightning;
            } else if (HasElement(obj.elements, Elements::Steam)) {
                secondary = Elements::Steam;
            } else if (HasElement(obj.elements, Elements::Poison)) {
                secondary = Elements::Poison;
            }
            if (secondary != Elements::None) {
                draw_ellipse(modules, screen_w, screen_h, cx, cy,
                             5.5f + 2.0f * pulse, 3.0f + pulse,
                             world_element_color(secondary), 14);
                if (atlas::is_loaded(atlas::Sheet::Particles)) {
                    int burst_base = vfx_sprites::kSparklesBase;
                    int burst_count = vfx_sprites::kSparklesCount;
                    atlas::element_burst_for(secondary, burst_base,
                                             burst_count);
                    atlas::draw_centered(
                        modules, screen_w, screen_h,
                        atlas::Sheet::Particles,
                        anim_frame(burst_base, burst_count, now_ms, 70u),
                        sx, sy);
                }
            }
            if (armed) {
                // Fuse warning flash before detonation (Magicka 1 activation).
                draw_ellipse(modules, screen_w, screen_h, cx, cy, 24.0f, 13.0f,
                             life ? 0x84 : 0xFF, 16);
                if (atlas::is_loaded(atlas::Sheet::Particles)) {
                    atlas::draw_centered(
                        modules, screen_w, screen_h, atlas::Sheet::Particles,
                        anim_frame(vfx_sprites::kSparklesBase,
                                   vfx_sprites::kSparklesCount, now_ms, 55u),
                        sx, sy - 4);
                }
            }
            break;
        }
        case shared::WorldObjectKind::StoneWall:
        case shared::WorldObjectKind::IceWall: {
            const bool ice = (obj.kind == shared::WorldObjectKind::IceWall);
            const bool has_fire = HasElement(obj.elements, Elements::Fire);
            const bool has_arcane = HasElement(obj.elements, Elements::Arcane);
            const bool has_lightning = HasElement(obj.elements, Elements::Lightning);
            const bool has_cold = HasElement(obj.elements, Elements::Cold);
            const bool has_steam = HasElement(obj.elements, Elements::Steam);
            const bool has_poison = HasElement(obj.elements, Elements::Poison);
            const bool has_life = HasElement(obj.elements, Elements::Life);
            const bool has_water = HasElement(obj.elements, Elements::Water);

            const int base =
                ice ? vfx_sprites::kIceWallBase : vfx_sprites::kStoneWallBase;
            const std::uint32_t seed_base =
                static_cast<std::uint32_t>(obj.x * 73 + obj.y * 139);
            const int variant = static_cast<int>(seed_base % 3u);
            const int px = sx;
            const int py = sy - 18;
            const bool particles_ok = atlas::is_loaded(atlas::Sheet::Particles);

            // Ground aura UNDER the stone/ice pillar so elemental walls glow
            // cleanly like Magicka 1 (pink-red for Arcane, emerald for Life).
            if (has_arcane) {
                atlas::draw_centered(modules, screen_w, screen_h,
                                     atlas::Sheet::World,
                                     vfx_sprites::kDiscSmallBase +
                                         atlas::disc_index_for(Elements::Arcane),
                                     sx, sy + 2);
                const float glow_r = 18.0f + 3.5f * pulse;
                draw_ellipse(modules, screen_w, screen_h, cx, cy + 1.0f,
                             glow_r * 1.25f, glow_r * 0.52f, 0x5B, 14);
            }
            if (has_life) {
                draw_ellipse(modules, screen_w, screen_h, cx, cy + 1.0f,
                             20.0f + 3.0f * pulse, 9.5f + 1.5f * pulse, 0x84,
                             14);
            }

            // One crisp jagged rock/ice pillar cluster per segment (avoids
            // cramped triple overlap across adjacent arc segments).
            atlas::draw_centered(modules, screen_w, screen_h,
                                 atlas::Sheet::World, base + variant, px, py);

            // Magicka 1 Fire Stone Wall (EDF): bright roaring flames atop
            // the pillar with subtle upward flicker.
            if (has_fire && particles_ok) {
                const float flick = jitter01(now_ms / 60u + seed_base);
                atlas::draw_centered(
                    modules, screen_w, screen_h, atlas::Sheet::Particles,
                    anim_frame(vfx_sprites::kFireExplBase,
                               vfx_sprites::kFireExplCount, now_ms, 75u,
                               seed_base),
                    px, py - 6 - static_cast<int>(flick * 4.0f));
                atlas::draw_centered(
                    modules, screen_w, screen_h, atlas::Sheet::Particles,
                    anim_frame(vfx_sprites::kFireTongueBase,
                               vfx_sprites::kFireTongueCount, now_ms, 65u,
                               seed_base + 11u),
                    px, py - 14 - static_cast<int>(flick * 5.0f));
            }

            // Magicka 1 Arcane Stone Wall (EDS): soft glowing pink-red arcane
            // flare & subtle magenta aura around the stone (no teal/white triangles).
            if (has_arcane && particles_ok) {
                atlas::draw_centered(
                    modules, screen_w, screen_h, atlas::Sheet::Particles,
                    anim_frame(vfx_sprites::kArcaneExplBase,
                               vfx_sprites::kArcaneExplCount, now_ms, 85u,
                               seed_base),
                    px, py + 4);
                draw_ellipse(modules, screen_w, screen_h,
                             static_cast<float>(px), static_cast<float>(py + 8),
                             14.0f + 2.5f * pulse, 6.5f + 1.5f * pulse,
                             ((now_ms / 110u + seed_base) % 2u == 0u) ? 0x5B
                                                                      : 0x62,
                             12);
            }

            // Lightning Wall (EDA): crackling violet-white arcs around pillar tip.
            if (has_lightning) {
                const std::uint32_t lseed =
                    (now_ms / 55u) * 7919u + seed_base;
                draw_lightning_arc(modules, screen_w, screen_h, px - 14,
                                   py - 10, px + 14, py - 16, lseed, now_ms);
            }

            // Cold (EDR) frost mist clinging to the pillar.
            if (has_cold && particles_ok) {
                atlas::draw_centered(
                    modules, screen_w, screen_h, atlas::Sheet::Particles,
                    anim_frame(vfx_sprites::kColdMistBase,
                               vfx_sprites::kColdMistCount, now_ms, 100u,
                               seed_base),
                    px, py);
            }

            // Steam (EDQF) billowing white wisps rising off the rocks.
            if (has_steam && particles_ok) {
                atlas::draw_centered(
                    modules, screen_w, screen_h, atlas::Sheet::Particles,
                    anim_frame(vfx_sprites::kSteamCloudBase,
                               vfx_sprites::kSteamCloudCount, now_ms, 95u,
                               seed_base),
                    px, py - 14);
            }

            // Poison gas clinging around the rocks.
            if (has_poison && particles_ok) {
                atlas::draw_centered(
                    modules, screen_w, screen_h, atlas::Sheet::Particles,
                    anim_frame(vfx_sprites::kPoisonCloudBase,
                               vfx_sprites::kPoisonCloudCount, now_ms, 95u,
                               seed_base),
                    px, py - 4);
            }

            // Water glistening splash at the base.
            if (has_water && particles_ok) {
                atlas::draw_centered(
                    modules, screen_w, screen_h, atlas::Sheet::Particles,
                    anim_frame(vfx_sprites::kWaterSplashBase,
                               vfx_sprites::kWaterSplashCount, now_ms, 95u,
                               seed_base),
                    sx, sy + 2);
            }

            // Life healing motes rising from the wall.
            if (has_life && particles_ok) {
                atlas::draw_centered(
                    modules, screen_w, screen_h, atlas::Sheet::Particles,
                    anim_frame(vfx_sprites::kSparklesBase,
                               vfx_sprites::kSparklesCount, now_ms, 90u,
                               seed_base + 7u),
                    px, py - 10);
            }

            // Low HP fracture feedback before shattering.
            if (obj.hpRatio < 0.55f && particles_ok &&
                ((now_ms / 140u + seed_base) % 2u == 0u)) {
                atlas::draw_centered(
                    modules, screen_w, screen_h, atlas::Sheet::Particles,
                    anim_frame(vfx_sprites::kEarthDebrisSmallBase,
                               vfx_sprites::kEarthDebrisSmallCount, now_ms,
                               90u, seed_base),
                    px, py - 4);
            }
            break;
        }
        case shared::WorldObjectKind::LightningStorm: {
            const std::uint32_t storm_seed =
                hash_u32(static_cast<std::uint32_t>(obj.x * 73856093) ^
                         static_cast<std::uint32_t>(obj.y * 19349663));
            const float r_x = 18.0f + 4.0f * pulse;
            const float r_y = 9.0f + 2.0f * pulse;
            draw_ellipse(modules, screen_w, screen_h, static_cast<float>(sx),
                         static_cast<float>(sy), r_x, r_y, 0x8Fu, 14);
            draw_ellipse(modules, screen_w, screen_h, static_cast<float>(sx),
                         static_cast<float>(sy), r_x * 0.72f, r_y * 0.72f,
                         0x9Bu, 12);
            const std::uint32_t arc_tick = now_ms / 85u;
            for (int i = 0; i < 2; ++i) {
                const std::uint32_t s =
                    storm_seed + arc_tick * 977u +
                    static_cast<std::uint32_t>(i) * 313u;
                const float a0 = jitter01(s) * kPi * 2.0f;
                const float a1 = a0 + 1.4f + jitter01(s ^ 0x51a7u) * 2.2f;
                const int ax0 =
                    sx + static_cast<int>(std::lround(std::cos(a0) * 16.0f));
                const int ay0 =
                    sy + static_cast<int>(std::lround(std::sin(a0) * 8.0f)) -
                    (i == 0 ? 4 : 18);
                const int ax1 =
                    sx + static_cast<int>(std::lround(std::cos(a1) * 18.0f));
                const int ay1 =
                    sy + static_cast<int>(std::lround(std::sin(a1) * 9.0f)) -
                    (i == 0 ? 24 : 6);
                draw_lightning_arc(modules, screen_w, screen_h, ax0, ay0, ax1,
                                   ay1, s, now_ms);
            }
            if (atlas::is_loaded(atlas::Sheet::Particles) &&
                ((now_ms / 130u + storm_seed) % 3u == 0u)) {
                atlas::draw_centered(
                    modules, screen_w, screen_h, atlas::Sheet::Particles,
                    anim_frame(vfx_sprites::kLightningBurstBase,
                               vfx_sprites::kLightningBurstCount, now_ms, 65u,
                               storm_seed),
                    sx, sy - 10);
            }
            break;
        }
        case shared::WorldObjectKind::FireStorm:
        case shared::WorldObjectKind::ColdStorm:
        case shared::WorldObjectKind::SteamStorm:
        case shared::WorldObjectKind::WaterStorm: {
            atlas::draw_centered(modules, screen_w, screen_h,
                                 atlas::Sheet::World,
                                 vfx_sprites::kDiscLargeBase + disc, sx, sy);
            int base = vfx_sprites::kFireExplBase;
            int count = vfx_sprites::kFireExplCount;
            atlas::element_burst_for(obj.elements, base, count);
            const float spin = static_cast<float>(now_ms) * 0.0035f;
            for (int i = 0; i < 2; ++i) {
                const float angle = spin + static_cast<float>(i) * kPi;
                const int ox =
                    static_cast<int>(std::lround(std::cos(angle) * 14.0f));
                const int oy =
                    static_cast<int>(std::lround(std::sin(angle) * 7.0f));
                const int frame =
                    base + static_cast<int>(
                               ((now_ms / 70u) +
                                static_cast<std::uint32_t>(i)) %
                               static_cast<std::uint32_t>(count));
                if (atlas::is_loaded(atlas::Sheet::Particles)) {
                    atlas::draw_centered(modules, screen_w, screen_h,
                                         atlas::Sheet::Particles, frame,
                                         sx + ox, sy + oy);
                }
            }
            break;
        }
        case shared::WorldObjectKind::GreasePuddle: {
            atlas::draw_centered(modules, screen_w, screen_h,
                                 atlas::Sheet::World,
                                 vfx_sprites::kGreasePuddleBase, sx, sy);
            if (HasElement(obj.elements, Elements::Fire)) {
                draw_burning_grease_fire(modules, screen_w, screen_h, obj, sx,
                                         sy, rx, ry, now_ms, world_stamp_ms);
            }
            break;
        }
        case shared::WorldObjectKind::Vortex: {
            atlas::draw_centered(
                modules, screen_w, screen_h, atlas::Sheet::World,
                vfx_sprites::kVortexBase +
                    static_cast<int>((now_ms / 70u) % 8u),
                sx, sy);
            atlas::draw_centered(modules, screen_w, screen_h,
                                 atlas::Sheet::World,
                                 vfx_sprites::kPentagramBase, sx, sy);
            break;
        }
        case shared::WorldObjectKind::PushWave: {
            atlas::draw_centered(
                modules, screen_w, screen_h, atlas::Sheet::World,
                vfx_sprites::kPushRingBase +
                    static_cast<int>((now_ms / 60u) % 8u),
                sx, sy);
            break;
        }
        default:
            break;
        }
        return;
    }

    switch (obj.kind) {
    case shared::WorldObjectKind::Mine: {
        const DWORD rune =
            HasElement(obj.elements, Elements::Life) ? 0x84 : 0x5B;
        const float r = 6.0f + 3.0f * pulse;
        draw_line(modules, screen_w, screen_h, sx, sy - static_cast<int>(r),
                  sx + static_cast<int>(r), sy, rune);
        draw_line(modules, screen_w, screen_h, sx + static_cast<int>(r), sy,
                  sx, sy + static_cast<int>(r), rune);
        draw_line(modules, screen_w, screen_h, sx, sy + static_cast<int>(r),
                  sx - static_cast<int>(r), sy, rune);
        draw_line(modules, screen_w, screen_h, sx - static_cast<int>(r), sy,
                  sx, sy - static_cast<int>(r), rune);
        draw_rect(modules, screen_w, screen_h, sx - 1, sy - 1, sx + 1, sy + 1,
                  0xFF, 0);
        break;
    }
    case shared::WorldObjectKind::StoneWall:
    case shared::WorldObjectKind::IceWall: {
        const bool ice = (obj.kind == shared::WorldObjectKind::IceWall);
        const DWORD thick = ice ? 0xA2 : 0xD0;
        float dir_x = static_cast<float>(obj.dirX);
        float dir_y = static_cast<float>(obj.dirY);
        const float dir_len = std::sqrt(dir_x * dir_x + dir_y * dir_y);
        if (dir_len < 0.001f) {
            dir_x = 1.0f;
            dir_y = 0.5f;
        } else {
            dir_x /= dir_len;
            dir_y /= dir_len;
        }
        const float px = -dir_y;
        const float py = dir_x * 0.5f;
        for (int band = -2; band <= 2; ++band) {
            const int ox = static_cast<int>(std::lround(px * band));
            const int oy = static_cast<int>(std::lround(py * band));
            draw_line(modules, screen_w, screen_h,
                      sx - static_cast<int>(std::lround(dir_x * rx)) + ox,
                      sy - static_cast<int>(std::lround(dir_y * rx)) + oy,
                      sx + static_cast<int>(std::lround(dir_x * rx)) + ox,
                      sy + static_cast<int>(std::lround(dir_y * rx)) + oy,
                      thick);
        }
        draw_line(modules, screen_w, screen_h,
                  sx - static_cast<int>(std::lround(dir_x * rx)),
                  sy - static_cast<int>(std::lround(dir_y * rx)),
                  sx + static_cast<int>(std::lround(dir_x * rx)),
                  sy + static_cast<int>(std::lround(dir_y * rx)), 0xFF);
        break;
    }
    case shared::WorldObjectKind::FireStorm:
    case shared::WorldObjectKind::ColdStorm:
    case shared::WorldObjectKind::LightningStorm:
    case shared::WorldObjectKind::SteamStorm:
    case shared::WorldObjectKind::WaterStorm: {
        draw_ellipse(modules, screen_w, screen_h, cx, cy, rx, ry, element,
                     16);
        draw_ellipse(modules, screen_w, screen_h, cx, cy, rx * (0.6f + 0.3f * pulse),
                     ry * (0.6f + 0.3f * pulse), 0xFF, 12);
        const int rise = 10 + static_cast<int>(pulse * 8.0f);
        for (int i = 0; i < 5; ++i) {
            const int tx = sx - static_cast<int>(rx) +
                           static_cast<int>((static_cast<float>(i) + 0.5f) *
                                            (rx * 2.0f / 5.0f));
            draw_line(modules, screen_w, screen_h, tx, sy,
                      tx + (i % 2 == 0 ? 1 : -1), sy - rise, element);
        }
        break;
    }
    case shared::WorldObjectKind::GreasePuddle: {
        fill_ellipse(modules, screen_w, screen_h, cx, cy, rx * 1.15f,
                     ry * 0.9f, 0x0A, 1);
        draw_ellipse(modules, screen_w, screen_h, cx, cy, rx * 1.15f,
                     ry * 0.9f, 0x0A, 16);
        if (HasElement(obj.elements, Elements::Fire)) {
            draw_burning_grease_fire(modules, screen_w, screen_h, obj, sx, sy,
                                     rx, ry, now_ms, world_stamp_ms);
        }
        break;
    }
    case shared::WorldObjectKind::Vortex: {
        for (int ring = 0; ring < 3; ++ring) {
            const float wobble =
                static_cast<float>(ring) * 0.7f +
                static_cast<float>(now_ms % 2000u) / 2000.0f * kPi;
            draw_ellipse(modules, screen_w, screen_h,
                         cx + std::cos(wobble) * 3.0f,
                         cy + std::sin(wobble) * 2.0f,
                         rx * (1.0f - 0.22f * static_cast<float>(ring)),
                         ry * (1.0f - 0.22f * static_cast<float>(ring)), 0x9B,
                         16);
        }
        break;
    }
    case shared::WorldObjectKind::PushWave: {
        const float expand =
            1.0f + 0.6f * std::sin(static_cast<float>(now_ms) * 0.01f);
        draw_ellipse(modules, screen_w, screen_h, cx, cy, rx * expand,
                     ry * expand, 0xFF, 22);
        draw_ellipse(modules, screen_w, screen_h, cx, cy, rx * expand * 0.8f,
                     ry * expand * 0.8f, 0x97, 18);
        break;
    }
    default:
        break;
    }
}

// --- Player status world VFX ----------------------------------------------

void draw_cast_effects(const d2::v113c::Modules& modules, unsigned screen_w,
                       unsigned screen_h, int off_x, int off_y,
                       std::uint32_t now_ms) {
    const std::vector<shared::CastEffectVisual> effects =
        shared::cast_bridge().snapshot_cast_effects();
    for (std::size_t i = 0; i < effects.size(); ++i) {
        const shared::CastEffectVisual& effect = effects[i];
        if (tick_before(now_ms, effect.startTickMs) ||
            tick_after_or_eq(now_ms, effect.expiresTickMs)) {
            continue;
        }
        const std::uint32_t duration =
            effect.expiresTickMs - effect.startTickMs;
        const float t = clamp_ratio(
            static_cast<float>(now_ms - effect.startTickMs) /
            static_cast<float>((duration == 0) ? 1u : duration));
        int x1 = 0;
        int y1 = 0;
        int x2 = 0;
        int y2 = 0;
        world_point(modules, effect.startX, effect.startY, off_x, off_y, x1,
                    y1);
        world_point(modules, effect.endX, effect.endY, off_x, off_y, x2, y2);
        const int sx = static_cast<int>(std::lround(
            static_cast<float>(x1) + static_cast<float>(x2 - x1) * t));
        const int sy = static_cast<int>(std::lround(
            static_cast<float>(y1) + static_cast<float>(y2 - y1) * t));
        float scale = effect.scale;
        if (scale < 0.5f) {
            scale = 0.5f;
        } else if (scale > 2.0f) {
            scale = 2.0f;
        }
        int burst_base = vfx_sprites::kArcaneExplBase;
        int burst_count = vfx_sprites::kArcaneExplCount;
        atlas::element_burst_for(effect.elements, burst_base, burst_count);
        const std::uint32_t phase = effect.seed +
                                    static_cast<std::uint32_t>(i) * 13u;

        switch (effect.kind) {
        case shared::CastEffectKind::SprayPuff:
            if (atlas::is_loaded(atlas::Sheet::Particles)) {
                const float dx_s = static_cast<float>(x2 - x1);
                const float dy_s = static_cast<float>(y2 - y1);
                const float seg_len = std::sqrt(dx_s * dx_s + dy_s * dy_s);
                const float perp_x = (seg_len > 1.0f) ? (-dy_s / seg_len) : 0.0f;
                const float perp_y = (seg_len > 1.0f) ? (dx_s / seg_len) : 1.0f;
                const unsigned stacks =
                    effect.stackCount > 0u ? effect.stackCount : 1u;

                // Collect ALL spray elements present so mixed sprays
                // (Steam+Fire, Steam+Water, Fire+Poison, Cold+Poison, etc.)
                // render layered plumes of each element, just like Magicka 1.
                Elements spray_els[5];
                int el_count = 0;
                if (HasElement(effect.elements, Elements::Steam)) {
                    spray_els[el_count++] = Elements::Steam;
                }
                if (HasElement(effect.elements, Elements::Fire)) {
                    spray_els[el_count++] = Elements::Fire;
                }
                if (HasElement(effect.elements, Elements::Cold) ||
                    HasElement(effect.elements, Elements::Ice)) {
                    spray_els[el_count++] = Elements::Cold;
                }
                if (HasElement(effect.elements, Elements::Water)) {
                    spray_els[el_count++] = Elements::Water;
                }
                if (HasElement(effect.elements, Elements::Poison)) {
                    spray_els[el_count++] = Elements::Poison;
                }
                if (el_count == 0) {
                    spray_els[el_count++] = Elements::Fire;
                }

                // Primary volumetric plume + interleaved secondary element plumes.
                const int primary_idx =
                    static_cast<int>(phase % static_cast<std::uint32_t>(el_count));
                draw_spray_plume(modules, screen_w, screen_h,
                                 spray_els[primary_idx], sx, sy, perp_x,
                                 perp_y, t, scale, stacks, now_ms, phase,
                                 false);
                if (el_count > 1) {
                    const int sec_idx = (primary_idx + 1) % el_count;
                    draw_spray_plume(modules, screen_w, screen_h,
                                     spray_els[sec_idx], sx, sy, perp_x,
                                     perp_y, t, scale, stacks, now_ms,
                                     phase + 53u, true);
                }
                // Electrified steam (Steam + Lightning): crackling electric
                // flashes pulsing inside the rolling steam cloud.
                if (HasElement(effect.elements, Elements::Lightning) &&
                    (phase % 3u == 0u) && t > 0.18f && t < 0.88f) {
                    stamp_sprite(
                        modules, screen_w, screen_h, atlas::Sheet::Particles,
                        anim_frame(vfx_sprites::kLightningBurstBase,
                                   vfx_sprites::kLightningBurstCount, now_ms,
                                   50u, phase % 4u),
                        sx, sy - static_cast<int>(std::lround(12.0f * t)));
                }
            }
            break;
        case shared::CastEffectKind::EarthBoulder:
            if (atlas::is_loaded(atlas::Sheet::Particles)) {
                const unsigned stacks =
                    effect.stackCount > 0u ? effect.stackCount : 1u;
                const float flat = clamp_ratio(effect.charge);
                // Low charge = high lob; full charge = nearly straight cannonball.
                const float arc_peak =
                    (38.0f + 6.0f * (1.0f - flat)) * (1.0f - flat) *
                        (1.0f - flat) +
                    4.0f;
                const float lift_f =
                    14.0f * (1.0f - t * t) + 4.0f * t * (1.0f - t) * arc_peak;
                const int lift = static_cast<int>(std::lround(lift_f));
                int rock_base = vfx_sprites::kEarthBoulderSmallBase;
                int rock_count = vfx_sprites::kEarthBoulderSmallCount;
                float sh_r = 7.0f;
                if (stacks >= 5u) {
                    rock_base = vfx_sprites::kEarthBoulderHugeBase;
                    rock_count = vfx_sprites::kEarthBoulderHugeCount;
                    sh_r = 30.0f;
                } else if (stacks >= 3u) {
                    rock_base = vfx_sprites::kEarthBoulderBase;
                    rock_count = vfx_sprites::kEarthBoulderCount;
                    sh_r = 21.0f;
                } else if (stacks == 2u) {
                    rock_base = vfx_sprites::kEarthBoulderMedBase;
                    rock_count = vfx_sprites::kEarthBoulderMedCount;
                    sh_r = 13.0f;
                }
                fill_ellipse(modules, screen_w, screen_h,
                             static_cast<float>(sx), static_cast<float>(sy + 3),
                             sh_r, sh_r * 0.5f, 0xAC, 1);
                const int rock_frame = anim_frame(
                    rock_base, rock_count, now_ms, 55u, phase % 8u);
                const int by = sy - lift;
                stamp_sprite(modules, screen_w, screen_h,
                             atlas::Sheet::Particles, rock_frame, sx, by);
                const int trails = (stacks >= 3u) ? 2 : 1;
                const int debris_base = (stacks >= 3u)
                                            ? vfx_sprites::kEarthDebrisBase
                                            : vfx_sprites::kEarthDebrisSmallBase;
                const int debris_count =
                    (stacks >= 3u) ? vfx_sprites::kEarthDebrisCount
                                   : vfx_sprites::kEarthDebrisSmallCount;
                for (int trail = 1; trail <= trails; ++trail) {
                    const float back = t - static_cast<float>(trail) * 0.08f;
                    if (back >= 0.0f) {
                        const int tx = static_cast<int>(std::lround(
                            static_cast<float>(x1) +
                            static_cast<float>(x2 - x1) * back));
                        const int tb_lift = static_cast<int>(std::lround(
                            14.0f * (1.0f - back * back) +
                            4.0f * back * (1.0f - back) * arc_peak));
                        const int ty = static_cast<int>(std::lround(
                            static_cast<float>(y1) +
                            static_cast<float>(y2 - y1) * back)) - tb_lift;
                        stamp_sprite(
                            modules, screen_w, screen_h,
                            atlas::Sheet::Particles,
                            anim_frame(debris_base, debris_count, now_ms, 80u,
                                       phase +
                                           static_cast<std::uint32_t>(trail)),
                            tx, ty);
                    }
                }
            }
            break;
        case shared::CastEffectKind::MagmaBoulder:
            if (atlas::is_loaded(atlas::Sheet::Particles)) {
                const unsigned stacks =
                    effect.stackCount > 0u ? effect.stackCount : 1u;
                const float flat = clamp_ratio(effect.charge);
                const float arc_peak =
                    (38.0f + 6.0f * (1.0f - flat)) * (1.0f - flat) *
                        (1.0f - flat) +
                    4.0f;
                const int lift = static_cast<int>(std::lround(
                    14.0f * (1.0f - t * t) + 4.0f * t * (1.0f - t) * arc_peak));
                int magma_base = vfx_sprites::kMagmaBoulderSmallBase;
                int magma_count = vfx_sprites::kMagmaBoulderSmallCount;
                float sh_r = 9.0f;
                if (stacks >= 3u) {
                    magma_base = vfx_sprites::kMagmaBoulderBase;
                    magma_count = vfx_sprites::kMagmaBoulderCount;
                    sh_r = 24.0f;
                } else if (stacks == 2u) {
                    magma_base = vfx_sprites::kMagmaBoulderMedBase;
                    magma_count = vfx_sprites::kMagmaBoulderMedCount;
                    sh_r = 15.0f;
                }
                fill_ellipse(modules, screen_w, screen_h,
                             static_cast<float>(sx), static_cast<float>(sy + 3),
                             sh_r, sh_r * 0.5f, 0xAC, 1);
                const int by = sy - lift;
                stamp_sprite(modules, screen_w, screen_h,
                             atlas::Sheet::Particles,
                             anim_frame(magma_base, magma_count, now_ms, 65u,
                                        phase % 4u),
                             sx, by);
                const int trails = (stacks >= 2u) ? 2 : 1;
                for (int trail = 1; trail <= trails; ++trail) {
                    const float back = t - static_cast<float>(trail) * 0.08f;
                    if (back >= 0.0f) {
                        const int tx = static_cast<int>(std::lround(
                            static_cast<float>(x1) +
                            static_cast<float>(x2 - x1) * back));
                        const int tb_lift = static_cast<int>(std::lround(
                            14.0f * (1.0f - back * back) +
                            4.0f * back * (1.0f - back) * arc_peak));
                        const int ty = static_cast<int>(std::lround(
                            static_cast<float>(y1) +
                            static_cast<float>(y2 - y1) * back)) - tb_lift;
                        stamp_sprite(
                            modules, screen_w, screen_h,
                            atlas::Sheet::Particles,
                            anim_frame(
                                (stacks >= 2u) ? vfx_sprites::kFireSprayBase
                                               : vfx_sprites::kFireTongueBase,
                                (stacks >= 2u) ? vfx_sprites::kFireSprayCount
                                               : vfx_sprites::kFireTongueCount,
                                now_ms, 75u,
                                phase + static_cast<std::uint32_t>(trail)),
                            tx, ty);
                    }
                }
            }
            break;
        case shared::CastEffectKind::IceBoulder:
            if (atlas::is_loaded(atlas::Sheet::Particles)) {
                const unsigned stacks =
                    effect.stackCount > 0u ? effect.stackCount : 1u;
                const float flat = clamp_ratio(effect.charge);
                const float arc_peak =
                    (38.0f + 6.0f * (1.0f - flat)) * (1.0f - flat) *
                        (1.0f - flat) +
                    4.0f;
                const int lift = static_cast<int>(std::lround(
                    14.0f * (1.0f - t * t) + 4.0f * t * (1.0f - t) * arc_peak));
                int ice_frame = vfx_sprites::kIceBoulderSmallBase;
                float sh_r = 8.0f;
                if (stacks >= 3u) {
                    ice_frame = vfx_sprites::kIceBoulderBase;
                    sh_r = 24.0f;
                } else if (stacks == 2u) {
                    ice_frame = vfx_sprites::kIceBoulderMedBase;
                    sh_r = 15.0f;
                }
                fill_ellipse(modules, screen_w, screen_h,
                             static_cast<float>(sx), static_cast<float>(sy + 3),
                             sh_r, sh_r * 0.5f, 0xAC, 1);
                const int by = sy - lift;
                stamp_sprite(modules, screen_w, screen_h,
                             atlas::Sheet::Particles, ice_frame, sx, by);
                const int trails = (stacks >= 2u) ? 2 : 1;
                for (int trail = 1; trail <= trails; ++trail) {
                    const float back = t - static_cast<float>(trail) * 0.08f;
                    if (back >= 0.0f) {
                        const int tx = static_cast<int>(std::lround(
                            static_cast<float>(x1) +
                            static_cast<float>(x2 - x1) * back));
                        const int tb_lift = static_cast<int>(std::lround(
                            14.0f * (1.0f - back * back) +
                            4.0f * back * (1.0f - back) * arc_peak));
                        const int ty = static_cast<int>(std::lround(
                            static_cast<float>(y1) +
                            static_cast<float>(y2 - y1) * back)) - tb_lift;
                        stamp_sprite(
                            modules, screen_w, screen_h,
                            atlas::Sheet::Particles,
                            anim_frame(vfx_sprites::kColdMistBase,
                                       vfx_sprites::kColdMistCount, now_ms,
                                       80u, phase +
                                                static_cast<std::uint32_t>(trail)),
                            tx, ty);
                    }
                }
            }
            break;
        case shared::CastEffectKind::IceShard:
        case shared::CastEffectKind::BlizzardShard: {
            const float fdx = static_cast<float>(x2 - x1);
            const float fdy = static_cast<float>(y2 - y1);
            const float flen = std::sqrt(fdx * fdx + fdy * fdy);
            // Crisp cyan-green-white speed streak tail (Magicka 1 icicle trail),
            // with NO giant ColdMist cotton ball burying the sharp spear.
            if (flen > 2.0f) {
                const float tail_t = std::max(0.0f, t - std::min(0.22f, 44.0f / flen));
                const long tx = static_cast<long>(std::lround(
                    static_cast<float>(x1) + fdx * tail_t));
                const long ty = static_cast<long>(std::lround(
                    static_cast<float>(y1) + fdy * tail_t));
                draw_line(modules, screen_w, screen_h, tx, ty, sx, sy, 0x97);
                const float mid_t = std::max(0.0f, t - std::min(0.10f, 20.0f / flen));
                const long mx = static_cast<long>(std::lround(
                    static_cast<float>(x1) + fdx * mid_t));
                const long my = static_cast<long>(std::lround(
                    static_cast<float>(y1) + fdy * mid_t));
                draw_line(modules, screen_w, screen_h, mx, my, sx, sy, 0xFF);
            }
            if (atlas::is_loaded(atlas::Sheet::Particles)) {
                const int direction = vfx_sprites::direction_index(fdx, fdy);
                stamp_sprite(modules, screen_w, screen_h,
                             atlas::Sheet::Particles,
                             vfx_sprites::kIceShardBase + direction, sx, sy);
            }
            break;
        }
        case shared::CastEffectKind::ElementBolt:
        case shared::CastEffectKind::WeaponWave:
            if (atlas::is_loaded(atlas::Sheet::Beams)) {
                stamp_beam_sprites(modules, screen_w, screen_h, x1, y1, x2,
                                   y2, effect.elements, 24);
            }
            if (atlas::is_loaded(atlas::Sheet::Particles)) {
                stamp_sprite(modules, screen_w, screen_h,
                             atlas::Sheet::Particles,
                             anim_frame(vfx_sprites::kSparklesBase,
                                        vfx_sprites::kSparklesCount, now_ms,
                                        70u, phase % 4u),
                             sx, sy);
                stamp_sprite(modules, screen_w, screen_h,
                             atlas::Sheet::Particles,
                             anim_frame(burst_base, burst_count, now_ms, 65u),
                             sx, sy);
            }
            break;
        case shared::CastEffectKind::AreaNova: {
            // effect.scale carries the real world blast radius in D2 sub-tiles
            // (e.g. ~7 tiles for 1x Fire, ~16 tiles for 5x Fire). Do NOT clamp
            // to 2.0f here so high-stack Area casts erupt across half the screen
            // outward from the caster just like Magicka 1.
            const float world_r = std::clamp(effect.scale, 3.0f, 18.0f);
            const IsoBasis basis =
                build_iso_basis(modules, effect.startX, effect.startY, off_x,
                                off_y);
            const float max_rx =
                std::sqrt(basis.ux_x * basis.ux_x + basis.uy_x * basis.uy_x) *
                world_r;
            const float max_ry =
                std::sqrt(basis.ux_y * basis.ux_y + basis.uy_y * basis.uy_y) *
                world_r;
            const float ease = 1.0f - (1.0f - t) * (1.0f - t);
            const float cur_rx = max_rx * (0.16f + 0.84f * ease);
            const float cur_ry = max_ry * (0.16f + 0.84f * ease);

            if (t < 0.55f && atlas::is_loaded(atlas::Sheet::World)) {
                const int disc = atlas::disc_index_for(effect.elements);
                stamp_sprite(modules, screen_w, screen_h, atlas::Sheet::World,
                             vfx_sprites::kDiscLargeBase + disc, sx, sy);
                if (HasElement(effect.elements, Elements::Arcane)) {
                    stamp_sprite(modules, screen_w, screen_h,
                                 atlas::Sheet::World,
                                 vfx_sprites::kPentagramBase, sx, sy);
                }
            }

            if (t < 0.88f) {
                const DWORD rim_col = outer_element_color(effect.elements);
                draw_ellipse(modules, screen_w, screen_h, basis.cx, basis.cy,
                             cur_rx, cur_ry, rim_col, 28);
                if (t < 0.65f) {
                    draw_ellipse(modules, screen_w, screen_h, basis.cx,
                                 basis.cy, cur_rx * 0.90f, cur_ry * 0.90f,
                                 HasElement(effect.elements, Elements::Fire)
                                     ? 0x6F
                                     : 0xFF,
                                 24);
                }
            }

            if (atlas::is_loaded(atlas::Sheet::Particles)) {
                const bool is_fire = HasElement(effect.elements, Elements::Fire);
                const int outer_n = std::clamp(
                    static_cast<int>(std::lround(world_r * 1.35f)), 8, 20);
                const float spin = static_cast<float>(now_ms) * 0.0018f;
                for (int p = 0; p < outer_n; ++p) {
                    const float a =
                        kPi * 2.0f * (static_cast<float>(p) /
                                      static_cast<float>(outer_n)) +
                        spin;
                    const float jitter_r =
                        0.88f + 0.22f * jitter01(phase + static_cast<std::uint32_t>(p) * 19u);
                    float px = 0.0f;
                    float py = 0.0f;
                    project_iso(basis,
                                std::cos(a) * world_r * (0.16f + 0.84f * ease) * jitter_r,
                                std::sin(a) * world_r * (0.16f + 0.84f * ease) * jitter_r,
                                px, py);
                    const int frame =
                        frame_for_progress(burst_base, burst_count,
                                           clamp_ratio(t * 0.92f + (p % 3) * 0.05f));
                    stamp_sprite(modules, screen_w, screen_h,
                                 atlas::Sheet::Particles, frame,
                                 static_cast<int>(std::lround(px)),
                                 static_cast<int>(std::lround(py)));
                }

                // Billowing interior ring so large blasts (especially 5x Fire)
                // form a dense erupting cloud from the caster, not a hollow rim.
                if (world_r >= 6.0f && t < 0.88f) {
                    const int mid_n = std::clamp(
                        static_cast<int>(std::lround(world_r * 0.85f)), 6, 14);
                    const int mid_base = is_fire ? vfx_sprites::kFireExplBase
                                                 : burst_base;
                    const int mid_count = is_fire ? vfx_sprites::kFireExplCount
                                                  : burst_count;
                    for (int p = 0; p < mid_n; ++p) {
                        const float a =
                            kPi * 2.0f * ((static_cast<float>(p) + 0.5f) /
                                          static_cast<float>(mid_n)) -
                            spin * 0.7f;
                        const float mr =
                            world_r * (0.10f + 0.50f * ease) *
                            (0.85f + 0.28f * jitter01(phase + 97u + static_cast<std::uint32_t>(p) * 31u));
                        float px = 0.0f;
                        float py = 0.0f;
                        project_iso(basis, std::cos(a) * mr, std::sin(a) * mr,
                                    px, py);
                        stamp_sprite(
                            modules, screen_w, screen_h,
                            atlas::Sheet::Particles,
                            frame_for_progress(mid_base, mid_count,
                                               clamp_ratio(t + 0.08f)),
                            static_cast<int>(std::lround(px)),
                            static_cast<int>(std::lround(py)));
                    }
                }

                if (t < 0.50f) {
                    stamp_sprite(modules, screen_w, screen_h,
                                 atlas::Sheet::Particles,
                                 frame_for_progress(burst_base, burst_count,
                                                    clamp_ratio(t * 1.4f)),
                                 sx, sy);
                }
            }
            break;
        }
        case shared::CastEffectKind::ImpactBurst: {
            const bool is_earth_impact =
                HasElement(effect.elements, Elements::Earth);
            if (is_earth_impact) {
                const unsigned stacks =
                    effect.stackCount > 0u ? effect.stackCount : 1u;
                // Crater & debris scale cleanly from 1x tiny pebble scuff up
                // to a massive 5x boulder impact crater.
                const float crater_rx =
                    6.0f + 7.0f * static_cast<float>(stacks);
                const float crater_ry = crater_rx * 0.5f;
                const int crater_alpha = (stacks >= 2u && t < 0.72f) ? 2 : 1;
                fill_ellipse(modules, screen_w, screen_h,
                             static_cast<float>(sx), static_cast<float>(sy),
                             crater_rx, crater_ry, 0xAC, crater_alpha);
                if (stacks >= 2u) {
                    draw_ellipse(modules, screen_w, screen_h,
                                 static_cast<float>(sx), static_cast<float>(sy),
                                 crater_rx * 1.05f, crater_ry * 1.05f, 0x06, 18);
                }
                if (t < 0.62f && atlas::is_loaded(atlas::Sheet::Particles)) {
                    const float bt = clamp_ratio(t / 0.62f);
                    const int chunks =
                        (stacks >= 5u) ? 7 : ((stacks >= 3u) ? 5 : ((stacks == 2u) ? 3 : 2));
                    const int debris_base =
                        (stacks >= 3u) ? vfx_sprites::kEarthDebrisBase
                                       : vfx_sprites::kEarthDebrisSmallBase;
                    const int debris_count =
                        (stacks >= 3u) ? vfx_sprites::kEarthDebrisCount
                                       : vfx_sprites::kEarthDebrisSmallCount;
                    for (int c = 0; c < chunks; ++c) {
                        const float ca =
                            kPi * 2.0f * (static_cast<float>(c) /
                                          static_cast<float>(chunks)) +
                            jitter01(phase + static_cast<std::uint32_t>(c) * 17u) *
                                0.5f;
                        const float spread_r =
                            (6.0f + 10.0f * static_cast<float>(stacks)) *
                            (0.25f + 0.95f * bt);
                        const int cx_p = sx + static_cast<int>(
                            std::lround(std::cos(ca) * spread_r));
                        const int cy_p = sy + static_cast<int>(
                            std::lround(std::sin(ca) * spread_r * 0.5f)) -
                            static_cast<int>(std::lround(
                                4.0f * bt * (1.0f - bt) *
                                (10.0f + 4.5f * static_cast<float>(stacks))));
                        stamp_sprite(
                            modules, screen_w, screen_h,
                            atlas::Sheet::Particles,
                            frame_for_progress(debris_base, debris_count, bt),
                            cx_p, cy_p);
                    }
                }
            }
            if (atlas::is_loaded(atlas::Sheet::Particles)) {
                const bool tiny_earth_only =
                    is_earth_impact && effect.stackCount <= 1u &&
                    effect.elements == Elements::Earth;
                if (!tiny_earth_only) {
                    stamp_sprite(modules, screen_w, screen_h,
                                 atlas::Sheet::Particles,
                                 frame_for_progress(burst_base, burst_count, t),
                                 sx, sy);
                }
                if (!is_earth_impact && effect.scale >= 1.8f && t < 0.85f) {
                    // Punchy multi-puff blast cloud for mines & big impacts.
                    const float rad = 14.0f + 26.0f * t;
                    for (int p = 0; p < 4; ++p) {
                        const float a =
                            kPi * 0.5f * static_cast<float>(p) +
                            jitter01(phase + static_cast<std::uint32_t>(p) * 23u);
                        stamp_sprite(
                            modules, screen_w, screen_h,
                            atlas::Sheet::Particles,
                            frame_for_progress(burst_base, burst_count,
                                               clamp_ratio(t * 0.9f + 0.08f)),
                            sx + static_cast<int>(std::lround(std::cos(a) * rad)),
                            sy + static_cast<int>(
                                     std::lround(std::sin(a) * rad * 0.55f)));
                    }
                }
            }
            if (!is_earth_impact && t < 0.35f &&
                atlas::is_loaded(atlas::Sheet::World)) {
                stamp_sprite(modules, screen_w, screen_h, atlas::Sheet::World,
                             vfx_sprites::kDiscSmallBase +
                                 atlas::disc_index_for(effect.elements),
                             sx, sy);
            }
            break;
        }
        case shared::CastEffectKind::FirePillar:
            if (atlas::is_loaded(atlas::Sheet::Particles)) {
                stamp_sprite(modules, screen_w, screen_h,
                             atlas::Sheet::Particles,
                             anim_frame(vfx_sprites::kFireSprayBase,
                                        vfx_sprites::kFireSprayCount, now_ms,
                                        70u, phase % 8u),
                             sx, sy);
                for (int flame = 0; flame < 2; ++flame) {
                    const float rise = (12.0f + 22.0f * t) * scale;
                    const int fx = sx + (flame == 0 ? -7 : 7);
                    const int fy = sy - static_cast<int>(rise) - flame * 5;
                    stamp_sprite(modules, screen_w, screen_h,
                                 atlas::Sheet::Particles,
                                 anim_frame(vfx_sprites::kFireTongueBase,
                                            vfx_sprites::kFireTongueCount,
                                            now_ms, 65u,
                                            phase + static_cast<std::uint32_t>(flame)),
                                 fx, fy);
                }
            }
            break;
        case shared::CastEffectKind::MeteorFall:
            if (atlas::is_loaded(atlas::Sheet::Particles)) {
                stamp_sprite(modules, screen_w, screen_h,
                             atlas::Sheet::Particles,
                             anim_frame(vfx_sprites::kMagmaBoulderBase,
                                        vfx_sprites::kMagmaBoulderCount,
                                        now_ms, 65u, phase % 4u),
                             sx, sy);
                stamp_sprite(modules, screen_w, screen_h,
                             atlas::Sheet::Particles,
                             anim_frame(vfx_sprites::kFireExplBase,
                                        vfx_sprites::kFireExplCount, now_ms,
                                        70u, phase % 8u),
                             sx - 8, sy + 10);
            }
            break;
        case shared::CastEffectKind::TornadoFunnel:
            if (atlas::is_loaded(atlas::Sheet::Particles)) {
                stamp_sprite(modules, screen_w, screen_h,
                             atlas::Sheet::Particles,
                             anim_frame(vfx_sprites::kTornadoBase,
                                        vfx_sprites::kTornadoCount, now_ms,
                                        90u, phase % 4u),
                             sx, sy);
            }
            if (atlas::is_loaded(atlas::Sheet::World)) {
                stamp_sprite(modules, screen_w, screen_h, atlas::Sheet::World,
                             anim_frame(vfx_sprites::kPushRingBase,
                                        vfx_sprites::kPushRingCount, now_ms,
                                        65u, phase % 8u),
                             sx, sy);
            }
            break;
        case shared::CastEffectKind::TeleportFlash:
            if (atlas::is_loaded(atlas::Sheet::Particles)) {
                const int portal = HasElement(effect.elements, Elements::Fire)
                                       ? vfx_sprites::kPortalOrangeBase
                                       : vfx_sprites::kPortalBlueBase;
                stamp_sprite(modules, screen_w, screen_h,
                             atlas::Sheet::Particles, portal, sx, sy);
                stamp_sprite(modules, screen_w, screen_h,
                             atlas::Sheet::Particles,
                             anim_frame(vfx_sprites::kSparklesBase,
                                        vfx_sprites::kSparklesCount, now_ms,
                                        70u, phase % 4u),
                             sx, sy);
            }
            break;
        case shared::CastEffectKind::LightningImpact:
            if (effect.scale >= 1.4f && t < 0.38f &&
                atlas::is_loaded(atlas::Sheet::Particles)) {
                stamp_sprite(modules, screen_w, screen_h,
                             atlas::Sheet::Particles,
                             vfx_sprites::kLightningHitVioletBase, sx, sy);
            } else {
                if (t < 0.65f &&
                    atlas::is_loaded(atlas::Sheet::Particles)) {
                    stamp_sprite(modules, screen_w, screen_h,
                                 atlas::Sheet::Particles,
                                 anim_frame(vfx_sprites::kLightningBurstBase,
                                            vfx_sprites::kLightningBurstCount,
                                            now_ms, 65u, phase),
                                 sx, sy);
                }
                const int sparks =
                    3 + static_cast<int>(phase % 2u);
                for (int s = 0; s < sparks; ++s) {
                    const float sa =
                        kPi * 2.0f *
                            (static_cast<float>(s) /
                             static_cast<float>(sparks)) +
                        (jitter01(phase +
                                  static_cast<std::uint32_t>(s) * 31u) -
                         0.5f) *
                            0.6f;
                    const float r0 = 5.0f + 10.0f * t;
                    const float r1 =
                        r0 + 7.0f +
                        11.0f * (1.0f - 0.5f * t) *
                            jitter01(phase +
                                     static_cast<std::uint32_t>(s) * 53u +
                                     7u);
                    draw_line(
                        modules, screen_w, screen_h,
                        sx + static_cast<long>(std::lround(std::cos(sa) * r0)),
                        sy + static_cast<long>(
                                 std::lround(std::sin(sa) * r0 * 0.85f)),
                        sx + static_cast<long>(std::lround(std::cos(sa) * r1)),
                        sy + static_cast<long>(
                                 std::lround(std::sin(sa) * r1 * 0.85f)),
                        ((s & 1) != 0) ? 0xDFu : 0xFFu);
                }
            }
            break;
        case shared::CastEffectKind::PushArea: {
            const float age_sec =
                static_cast<float>(now_ms - effect.startTickMs) * 0.001f;
            const float charge = clamp_ratio(effect.charge);
            const float world_r = std::clamp(effect.scale, 4.0f, 14.0f);
            const IsoBasis basis =
                build_iso_basis(modules, effect.startX, effect.startY, off_x,
                                off_y);
            // Layer 1: Expanding soft silver-white shockwave ring (Push_Area.xml
            // Emitter 1: Particle 70, Additive, LifeTime ~0.36s, Size 2 -> 7).
            if (age_sec < 0.36f && atlas::is_loaded(atlas::Sheet::World)) {
                const float rt = clamp_ratio(age_sec / 0.36f);
                const float ease = 1.0f - (1.0f - rt) * (1.0f - rt);
                const int rf = frame_for_progress(
                    vfx_sprites::kPushRingBase, vfx_sprites::kPushRingCount,
                    ease);
                stamp_sprite(modules, screen_w, screen_h, atlas::Sheet::World,
                             rf, static_cast<int>(std::lround(basis.cx)),
                             static_cast<int>(std::lround(basis.cy)) - 6);
            }
            // Layer 2: Billowing earthy-tan dust cloud ring (Push_Area.xml
            // Emitters 2/4/5/6: Particle 69, radial burst with strong air drag
            // and gentle upward drift).
            if (atlas::is_loaded(atlas::Sheet::Particles)) {
                const int puff_count =
                    18 + static_cast<int>(std::lround(charge * 6.0f));
                const float radius_mult = 0.85f + 0.25f * charge;
                for (int p = 0; p < puff_count; ++p) {
                    const std::uint32_t ps =
                        phase + static_cast<std::uint32_t>(p) * 37u;
                    const float h1 = jitter01(ps);
                    const float h2 = jitter01(ps + 73u);
                    const float h3 = jitter01(ps + 151u);
                    const float ang =
                        kPi * 2.0f *
                            (static_cast<float>(p) /
                             static_cast<float>(puff_count)) +
                        (h1 - 0.5f) * 0.26f;
                    const float delay = 0.015f + 0.025f * h3;
                    const float life = 0.78f + 0.26f * h2;
                    if (age_sec < delay || age_sec > delay + life) {
                        continue;
                    }
                    const float u = clamp_ratio((age_sec - delay) / life);
                    const float drag_r = 1.0f - std::exp(-4.6f * u);
                    const float r_tiles = world_r * radius_mult *
                                          (0.76f + 0.30f * h3) *
                                          (0.24f + 0.76f * drag_r);
                    float px = 0.0f;
                    float py = 0.0f;
                    project_iso(basis, std::cos(ang) * r_tiles,
                                std::sin(ang) * r_tiles, px, py);
                    const float lift = 14.0f * std::pow(u, 0.75f);
                    const int var =
                        static_cast<int>((ps + static_cast<std::uint32_t>(p)) & 3u);
                    int fidx = vfx_sprites::kPushDustFadeBase + var;
                    if (u < 0.20f) {
                        fidx = vfx_sprites::kPushDustSmallBase + var;
                    } else if (u < 0.48f) {
                        fidx = vfx_sprites::kPushDustMedBase + var;
                    } else if (u < 0.74f) {
                        fidx = vfx_sprites::kPushDustLargeBase + var;
                    }
                    stamp_sprite(
                        modules, screen_w, screen_h, atlas::Sheet::Particles,
                        fidx, static_cast<int>(std::lround(px)),
                        static_cast<int>(std::lround(py - 8.0f - lift)));
                }
            }
            break;
        }
        case shared::CastEffectKind::PushForce: {
            const float age_sec =
                static_cast<float>(now_ms - effect.startTickMs) * 0.001f;
            const float charge = clamp_ratio(effect.charge);
            const float world_r = std::clamp(effect.scale, 5.0f, 14.0f);
            const IsoBasis basis =
                build_iso_basis(modules, effect.startX, effect.startY, off_x,
                                off_y);
            const float wdx = static_cast<float>(effect.endX - effect.startX);
            const float wdy = static_cast<float>(effect.endY - effect.startY);
            const float aim_world =
                (wdx * wdx + wdy * wdy > 0.01f) ? std::atan2(wdy, wdx) : 0.0f;
            const float sdx = static_cast<float>(x2 - x1);
            const float sdy = static_cast<float>(y2 - y1);

            if (atlas::is_loaded(atlas::Sheet::Particles)) {
                // Layer 1: Brief directional wind cone at cast point
                // (Push_Force.xml Emitter 1: Particle 5, LifeTime ~0.16s).
                if (age_sec < 0.16f) {
                    const int dir16 = vfx_sprites::direction_index(sdx, sdy);
                    float cx_w = 0.0f;
                    float cy_w = 0.0f;
                    project_iso(basis, std::cos(aim_world) * 1.8f,
                                std::sin(aim_world) * 1.8f, cx_w, cy_w);
                    stamp_sprite(modules, screen_w, screen_h,
                                 atlas::Sheet::Particles,
                                 vfx_sprites::kPushWindConeBase + dir16,
                                 static_cast<int>(std::lround(cx_w)),
                                 static_cast<int>(std::lround(cy_w - 20.0f)));
                }
                // Layer 2: Fast leading cool-grey air gust (Push_Force.xml
                // Emitter 3: Particle 69, Hue 160, tight cone, LifeTime ~0.24s).
                if (age_sec < 0.24f) {
                    const float gt = clamp_ratio(age_sec / 0.24f);
                    const float ease = 1.0f - (1.0f - gt) * (1.0f - gt);
                    for (int g = 0; g < 2; ++g) {
                        const float ga =
                            aim_world + (g == 0 ? -0.10f : 0.10f);
                        const float d_tiles =
                            2.2f +
                            world_r * (0.65f + 0.20f * charge) * ease *
                                (0.88f + 0.16f * static_cast<float>(g));
                        float gx = 0.0f;
                        float gy = 0.0f;
                        project_iso(basis, std::cos(ga) * d_tiles,
                                    std::sin(ga) * d_tiles, gx, gy);
                        const int var = static_cast<int>(
                            (phase + static_cast<std::uint32_t>(g)) & 3u);
                        stamp_sprite(modules, screen_w, screen_h,
                                     atlas::Sheet::Particles,
                                     vfx_sprites::kPushAirGustBase + var,
                                     static_cast<int>(std::lround(gx)),
                                     static_cast<int>(std::lround(gy - 14.0f)));
                    }
                }
                // Layer 3: Billowing forward earthy dust plume (Push_Force.xml
                // Emitter 2: Particle 69, 45 deg cone, decelerating with drag).
                const int puff_count =
                    10 + static_cast<int>(std::lround(charge * 4.0f));
                for (int p = 0; p < puff_count; ++p) {
                    const std::uint32_t ps =
                        phase + static_cast<std::uint32_t>(p) * 41u;
                    const float h1 = jitter01(ps);
                    const float h2 = jitter01(ps + 73u);
                    const float h3 = jitter01(ps + 151u);
                    const float a = aim_world + (h1 - 0.5f) * 0.82f;
                    const float delay = 0.02f + 0.045f * h3;
                    const float life = 0.70f + 0.24f * h2;
                    if (age_sec < delay || age_sec > delay + life) {
                        continue;
                    }
                    const float u = clamp_ratio((age_sec - delay) / life);
                    const float drag_r = 1.0f - std::exp(-4.0f * u);
                    const float d_tiles =
                        (1.0f + 1.8f * h2) +
                        world_r * (0.40f + 0.58f * h3) *
                            (0.85f + 0.25f * charge) * drag_r;
                    float px = 0.0f;
                    float py = 0.0f;
                    project_iso(basis, std::cos(a) * d_tiles,
                                std::sin(a) * d_tiles, px, py);
                    const float lift = 12.0f * std::pow(u, 0.75f);
                    const int var =
                        static_cast<int>((ps + static_cast<std::uint32_t>(p)) & 3u);
                    int fidx = vfx_sprites::kPushDustFadeBase + var;
                    if (u < 0.20f) {
                        fidx = vfx_sprites::kPushDustSmallBase + var;
                    } else if (u < 0.48f) {
                        fidx = vfx_sprites::kPushDustMedBase + var;
                    } else if (u < 0.74f) {
                        fidx = vfx_sprites::kPushDustLargeBase + var;
                    }
                    stamp_sprite(
                        modules, screen_w, screen_h, atlas::Sheet::Particles,
                        fidx, static_cast<int>(std::lround(px)),
                        static_cast<int>(std::lround(py - 10.0f - lift)));
                }
            }
            break;
        }
        }
    }
}

void draw_unit_status_effects(const d2::v113c::Modules& modules,
                              unsigned screen_w, unsigned screen_h,
                              int px, int py, StatusEffects statuses,
                              std::uint32_t dry_steam_until_ms,
                              float burning_magnitude,
                              std::uint32_t seed_base, std::uint32_t now_ms,
                              bool is_player) {
    const bool dry_steam_active =
        dry_steam_until_ms != 0 &&
        static_cast<std::int32_t>(dry_steam_until_ms - now_ms) > 0;
    if (statuses == StatusEffects::None && !dry_steam_active) {
        return;
    }

    const int head_y = py - (is_player ? 25 : 22);
    const int torso_y = py - (is_player ? 9 : 8);
    const int feet_y = py + (is_player ? 12 : 10);

    // Greased: subtle dark oil puddle at feet plus slow oil drips.
    if (HasStatus(statuses, StatusEffects::Greased)) {
        const float rx = is_player ? 10.0f : 7.0f;
        const float ry = is_player ? 4.0f : 3.0f;
        fill_ellipse(modules, screen_w, screen_h, static_cast<float>(px),
                     static_cast<float>(feet_y + 1), rx, ry, 0x10, 2);
        draw_line(modules, screen_w, screen_h, px - (is_player ? 5 : 3),
                  feet_y, px - (is_player ? 1 : 0), feet_y, 0x06);
        const int drop_count = is_player ? 2 : 1;
        for (int i = 0; i < drop_count; ++i) {
            const std::uint32_t seed =
                seed_base + static_cast<std::uint32_t>(i) * 40503u;
            const float phase = jitter01(seed);
            float t = phase + static_cast<float>(now_ms % 1400u) / 1400.0f;
            t -= std::floor(t);
            const int dx = px + (i == 0 ? -4 : 5);
            const int dy = torso_y + static_cast<int>(
                                         t * static_cast<float>(feet_y - torso_y));
            draw_rect(modules, screen_w, screen_h, dx, dy, dx + 1, dy + 3,
                      (i % 2 == 0) ? 0x11 : 0x04, is_player ? 2 : 1);
        }
    }

    // Wet: slim falling water droplets and tiny ground ripples (no 90x90 splash).
    if (HasStatus(statuses, StatusEffects::Wet)) {
        const int drop_count = is_player ? 4 : 3;
        const int span_x = is_player ? 16 : 12;
        const DWORD drop_col = is_player ? 0x95 : 0x92;
        const DWORD tip_col = is_player ? 0xA2 : 0x95;
        const DWORD drop_trans = is_player ? 2 : 1;
        const float cycle_ms = 950.0f;
        for (int i = 0; i < drop_count; ++i) {
            const std::uint32_t seed =
                seed_base + 101u + static_cast<std::uint32_t>(i) * 2654435761u;
            const float phase = jitter01(seed);
            float t = phase + static_cast<float>(now_ms % 950u) / cycle_ms;
            t -= std::floor(t);
            const int dx = px + static_cast<int>(
                                    (jitter01(seed + 13u) - 0.5f) *
                                    static_cast<float>(span_x));
            const int drop_len = is_player ? 4 : 3;
            const int dy = head_y + static_cast<int>(
                                        t * static_cast<float>(feet_y - head_y));
            draw_rect(modules, screen_w, screen_h, dx, dy, dx + 1,
                      dy + drop_len, drop_col, drop_trans);
            if (is_player) {
                draw_rect(modules, screen_w, screen_h, dx, dy, dx + 1, dy + 1,
                          tip_col, 2);
            }
            if (t > 0.84f) {
                const int half = is_player ? 3 : 2;
                draw_line(modules, screen_w, screen_h, dx - half, feet_y,
                          dx + half, feet_y, tip_col);
            }
        }
    }

    // Burning: compact flickering flame wisps and occasional rising embers.
    if (HasStatus(statuses, StatusEffects::Burning)) {
        const bool high_burn = burning_magnitude >= 2.0f;
        const int tongue_count = is_player ? (high_burn ? 4 : 3) : 2;
        for (int i = 0; i < tongue_count; ++i) {
            const std::uint32_t seed =
                seed_base + 211u + static_cast<std::uint32_t>(i) * 19349663u;
            const float flicker =
                jitter01(seed + (now_ms / 75u) * 31u);
            const int ox = static_cast<int>(
                (static_cast<float>(i) -
                 static_cast<float>(tongue_count - 1) * 0.5f) *
                (is_player ? 6.0f : 7.0f));
            const int base_y =
                torso_y + (is_player ? 5 : 4) - static_cast<int>(flicker * 3.0f);
            const int h = (is_player ? 6 : 4) +
                          static_cast<int>(flicker * (high_burn ? 5.0f : 3.5f));
            const int half_w = 1;
            draw_rect(modules, screen_w, screen_h, px + ox - half_w,
                      base_y - h, px + ox + half_w + 1, base_y,
                      is_player ? 0x60 : 0x59, is_player ? 2 : 1);
            draw_rect(modules, screen_w, screen_h, px + ox,
                      base_y - (h * 2) / 3, px + ox + 1, base_y,
                      is_player ? 0x6C : 0x68, is_player ? 2 : 1);
            if (is_player) {
                draw_rect(modules, screen_w, screen_h, px + ox, base_y - h - 2,
                          px + ox + 1, base_y - h, 0x68, 1);
            }
        }
        const int ember_count = is_player ? 2 : 1;
        for (int i = 0; i < ember_count; ++i) {
            const std::uint32_t seed =
                seed_base + 307u + static_cast<std::uint32_t>(i) * 83492791u;
            float t = jitter01(seed) +
                      static_cast<float>(now_ms % 1100u) / 1100.0f;
            t -= std::floor(t);
            const int ex = px + static_cast<int>(
                                    (jitter01(seed + 7u) - 0.5f) * 14.0f +
                                    std::sin(t * kPi * 2.0f) * 2.0f);
            const int ey = torso_y - static_cast<int>(t * (is_player ? 26.0f : 20.0f));
            draw_rect(modules, screen_w, screen_h, ex, ey, ex + 1, ey + 2,
                      (i == 0) ? 0x6C : 0x68, is_player ? 2 : 1);
        }
    }

    // Frozen: 3D faceted glacial ice crystal encasement (50% translucent) from
    // vfx_frozen.dc6 (rendered from Magicka 1 ice.xnb), with wireframe fallback.
    if (HasStatus(statuses, StatusEffects::Frozen)) {
        const int variant = static_cast<int>(seed_base & 3u);
        const int frozen_frame =
            is_player ? (armor_sprites::kPlayerFrozenBase +
                         (variant % armor_sprites::kPlayerFrozenCount))
                      : (armor_sprites::kMonsterFrozenBase +
                         (variant % armor_sprites::kMonsterFrozenCount));
        if (!atlas::draw_frozen_frame(modules, screen_w, screen_h, frozen_frame,
                                      px, is_player ? feet_y : (feet_y + 4),
                                      1)) {
            const int hw = is_player ? 9 : 7;
            const int top_y = head_y + (is_player ? 1 : 2);
            const int bot_y = feet_y + 1;
            draw_rect(modules, screen_w, screen_h, px - hw, top_y, px + hw,
                      bot_y, 0x96, 1);
            draw_line(modules, screen_w, screen_h, px - hw, top_y, px + hw,
                      top_y, 0xA4);
            draw_line(modules, screen_w, screen_h, px - hw, top_y, px - hw,
                      bot_y, 0xA2);
            draw_line(modules, screen_w, screen_h, px + hw, top_y, px + hw,
                      bot_y, 0x95);
            draw_line(modules, screen_w, screen_h, px - hw, bot_y, px + hw,
                      bot_y, 0xA2);
            draw_line(modules, screen_w, screen_h, px - hw + 2, top_y + 4,
                      px - 2, top_y + 11, 0xA4);
            if (is_player) {
                draw_line(modules, screen_w, screen_h, px + 2, torso_y + 3,
                          px + hw - 2, torso_y + 9, 0xA2);
            }
        }
    } else if (HasStatus(statuses, StatusEffects::Cold)) {
        // Cold: subtle drifting frost crystals instead of a 92x92 mist sheet.
        const int flake_count = is_player ? 3 : 2;
        for (int i = 0; i < flake_count; ++i) {
            const std::uint32_t seed =
                seed_base + 409u + static_cast<std::uint32_t>(i) * 49979687u;
            float t = jitter01(seed) +
                      static_cast<float>(now_ms % 1600u) / 1600.0f;
            t -= std::floor(t);
            const int fx = px + static_cast<int>(
                                    (jitter01(seed + 19u) - 0.5f) *
                                    (is_player ? 18.0f : 14.0f) +
                                    std::sin(t * kPi * 2.0f) * 2.0f);
            const int fy = head_y + static_cast<int>(
                                        t * static_cast<float>(feet_y - head_y));
            draw_line(modules, screen_w, screen_h, fx - 1, fy, fx + 1, fy,
                      is_player ? 0xA4 : 0xA2);
            draw_line(modules, screen_w, screen_h, fx, fy - 1, fx, fy + 1,
                      0x99);
        }
        draw_line(modules, screen_w, screen_h, px - (is_player ? 6 : 4),
                  feet_y, px + (is_player ? 6 : 4), feet_y, 0x99);
    }

    // Poisoned: small toxic green bubbles rising gently near shoulders.
    if (HasStatus(statuses, StatusEffects::Poisoned)) {
        const int bubble_count = is_player ? 3 : 2;
        for (int i = 0; i < bubble_count; ++i) {
            const std::uint32_t seed =
                seed_base + 521u + static_cast<std::uint32_t>(i) * 67867967u;
            float t = jitter01(seed) +
                      static_cast<float>(now_ms % 1300u) / 1300.0f;
            t -= std::floor(t);
            const int bx = px + static_cast<int>(
                                    (jitter01(seed + 3u) - 0.5f) *
                                    (is_player ? 16.0f : 12.0f));
            const int by = torso_y + 4 - static_cast<int>(t * (is_player ? 20.0f : 16.0f));
            const int sz = (is_player && i == 0) ? 3 : 2;
            draw_rect(modules, screen_w, screen_h, bx, by, bx + sz, by + sz,
                      (i % 2 == 0) ? 0x7D : 0x7A, is_player ? 2 : 1);
            draw_rect(modules, screen_w, screen_h, bx, by, bx + 1, by + 1,
                      is_player ? 0x81 : 0x7F, 1);
        }
    }

    // Healing: light upward-drifting green life motes.
    if (HasStatus(statuses, StatusEffects::Healing)) {
        const int mote_count = is_player ? 3 : 2;
        for (int i = 0; i < mote_count; ++i) {
            const std::uint32_t seed =
                seed_base + 613u + static_cast<std::uint32_t>(i) * 32452843u;
            float t = jitter01(seed) +
                      static_cast<float>(now_ms % 1200u) / 1200.0f;
            t -= std::floor(t);
            const int mx = px + static_cast<int>(
                                    (jitter01(seed + 11u) - 0.5f) *
                                    (is_player ? 16.0f : 12.0f));
            const int my = feet_y - 2 - static_cast<int>(t * (is_player ? 28.0f : 22.0f));
            draw_line(modules, screen_w, screen_h, mx - 1, my, mx + 1, my,
                      is_player ? 0x84 : 0x81);
            draw_line(modules, screen_w, screen_h, mx, my - 1, mx, my + 1,
                      0x7F);
        }
    }

    // Drying steam: delicate translucent gray-white wisps (no 96x96 clouds).
    if (dry_steam_active) {
        const int wisp_count = is_player ? 4 : 3;
        for (int i = 0; i < wisp_count; ++i) {
            const std::uint32_t seed =
                seed_base + 709u + static_cast<std::uint32_t>(i) * 15485863u;
            float t = jitter01(seed) +
                      static_cast<float>(now_ms % 1200u) / 1200.0f;
            t -= std::floor(t);
            const int sx = px + static_cast<int>(
                                    (jitter01(seed + 5u) - 0.5f) *
                                    (is_player ? 16.0f : 12.0f) +
                                    std::sin(t * kPi * 2.0f) * 2.0f);
            const int sy = head_y + 2 - static_cast<int>(t * (is_player ? 22.0f : 17.0f));
            const int w = (is_player ? 4 : 3) + (t > 0.45f ? 1 : 0);
            const int h = (is_player ? 3 : 2) + (t > 0.55f ? 1 : 0);
            draw_rect(modules, screen_w, screen_h, sx - w / 2, sy - h / 2,
                      sx + (w + 1) / 2, sy + (h + 1) / 2,
                      (i % 2 == 0) ? 0xD6 : 0xD2, 1);
        }
    }
}

struct PlayerRenderPose {
    bool valid = false;
    bool dead = false;
    int feetX = 0;
    int feetY = 0;
    int dir16 = 0;  // 0..15 linear CW from SW (45 deg), matches D2Common ((bDir+2)>>2)&15
    armor_sprites::PoseMode mode = armor_sprites::PoseMode::NU;
    int frame = 0;
};

const std::uint8_t* find_client_player_unit(const d2::v113c::Modules& modules,
                                            std::uint32_t unit_id) {
    if (!modules.d2client || unit_id == 0u) return nullptr;
    const std::uintptr_t find_fn = d2::v113c::rva(
        modules.d2client, d2::v113c::d2client::FindClientSideUnit);
    if (!find_fn) return nullptr;
    using FindUnitFn = const std::uint8_t*(__fastcall*)(std::uint32_t,
                                                        std::uint32_t);
    return reinterpret_cast<FindUnitFn>(find_fn)(unit_id, 0u);
}

PlayerRenderPose read_unit_player_pose(const d2::v113c::Modules& modules,
                                       const MouseOffsets& offsets,
                                       const std::uint8_t* player) {
    PlayerRenderPose pose;
    if (!player || !modules.d2common) {
        return pose;
    }
    const std::uintptr_t get_cx_fn = cached_ordinal(
        g_proc_get_unit_client_x, modules.d2common,
        d2::v113c::d2common::GetUnitClientX);
    const std::uintptr_t get_cy_fn = cached_ordinal(
        g_proc_get_unit_client_y, modules.d2common,
        d2::v113c::d2common::GetUnitClientY);
    if (!get_cx_fn || !get_cy_fn) {
        return pose;
    }
    const std::uint32_t unit_type =
        *reinterpret_cast<const std::uint32_t*>(player + 0x00);
    if (unit_type != 0u) {
        return pose;
    }
    const auto* path =
        *reinterpret_cast<const std::uint8_t* const*>(player + 0x2C);
    if (!path) {
        return pose;
    }

    const int client_x = d2::patcher::call_stdcall<int>(
        get_cx_fn, const_cast<std::uint8_t*>(player));
    const int client_y = d2::patcher::call_stdcall<int>(
        get_cy_fn, const_cast<std::uint8_t*>(player));
    // Subtile center offset (+8 px in Y) aligns with D2Client's unit DCC feet pivot.
    pose.feetX = client_x - offsets.x;
    pose.feetY = client_y - offsets.y + 8;

    const std::uint8_t bdir = path[0x64] & 0x3Fu;
    pose.dir16 = ((static_cast<int>(bdir) + 2) >> 2) & 15;

    const std::uint32_t dw_mode =
        *reinterpret_cast<const std::uint32_t*>(player + 0x10);
    const int raw_frame =
        (*reinterpret_cast<const std::int32_t*>(player + 0x44)) >> 8;

    switch (dw_mode) {
        case 0u:   // PLRMODE_DT
        case 17u:  // PLRMODE_DD
            pose.dead = true;
            pose.mode = armor_sprites::PoseMode::NU;
            pose.frame = 0;
            break;
        case 5u:   // PLRMODE_TN
            pose.mode = armor_sprites::PoseMode::TN;
            pose.frame = (raw_frame >> 1) & 3;
            break;
        case 1u:   // PLRMODE_NU
            pose.mode = armor_sprites::PoseMode::NU;
            pose.frame = (raw_frame >> 1) & 3;
            break;
        case 2u:   // PLRMODE_WL
        case 6u:   // PLRMODE_TW
            pose.mode = armor_sprites::PoseMode::WL;
            pose.frame = raw_frame & 7;
            break;
        case 3u:   // PLRMODE_RN
            pose.mode = armor_sprites::PoseMode::RN;
            pose.frame = raw_frame & 7;
            break;
        case 7u:   // PLRMODE_A1
        case 8u:   // PLRMODE_A2
        case 10u:  // PLRMODE_SC
        case 11u:  // PLRMODE_TH
        case 12u:  // PLRMODE_KK
        case 13u:  // PLRMODE_S1
            pose.mode = armor_sprites::PoseMode::SC;
            pose.frame = std::clamp(raw_frame >> 1, 0, 5);
            break;
        case 4u:   // PLRMODE_GH
        case 9u:   // PLRMODE_BL
            pose.mode = armor_sprites::PoseMode::GH;
            pose.frame = std::clamp(raw_frame >> 1, 0, 3);
            break;
        default:
            pose.mode = armor_sprites::PoseMode::NU;
            pose.frame = 0;
            break;
    }

    pose.valid = true;
    return pose;
}

PlayerRenderPose read_player_render_pose(const d2::v113c::Modules& modules,
                                         const MouseOffsets& offsets) {
    if (!modules.d2client) {
        return PlayerRenderPose{};
    }
    const std::uintptr_t get_player_fn =
        d2::v113c::rva(modules.d2client, d2::v113c::d2client::GetPlayerUnit);
    if (!get_player_fn) {
        return PlayerRenderPose{};
    }
    const auto* player =
        d2::patcher::call_stdcall<const std::uint8_t*>(get_player_fn);
    return read_unit_player_pose(modules, offsets, player);
}

struct MonsterRenderPose {
    bool valid = false;
    bool dead = false;
    int feetX = 0;
    int feetY = 0;
    assets::MonsterVisualMetrics metrics{1, 22, 35, 66};
};

const std::uint8_t* find_client_monster_unit(const d2::v113c::Modules& modules,
                                             std::uint32_t unit_id) {
    if (!modules.d2client || unit_id == 0u) {
        return nullptr;
    }
    const std::uintptr_t find_fn = d2::v113c::rva(
        modules.d2client, d2::v113c::d2client::FindClientSideUnit);
    if (!find_fn) {
        return nullptr;
    }
    using FindUnitFn = const std::uint8_t*(__fastcall*)(std::uint32_t,
                                                        std::uint32_t);
    return reinterpret_cast<FindUnitFn>(find_fn)(unit_id, 1u);
}

MonsterRenderPose read_client_monster_pose(const d2::v113c::Modules& modules,
                                           const MouseOffsets& offsets,
                                           std::uint32_t unit_id) {
    MonsterRenderPose pose;
    if (!modules.d2common || unit_id == 0u) {
        return pose;
    }
    const std::uint8_t* monster = find_client_monster_unit(modules, unit_id);
    if (!monster) {
        return pose;
    }
    const std::uint32_t unit_type =
        *reinterpret_cast<const std::uint32_t*>(monster + 0x00);
    if (unit_type != 1u) {
        return pose;
    }
    const auto* path =
        *reinterpret_cast<const std::uint8_t* const*>(monster + 0x2C);
    if (!path) {
        return pose;
    }
    const std::uintptr_t get_cx_fn = cached_ordinal(
        g_proc_get_unit_client_x, modules.d2common,
        d2::v113c::d2common::GetUnitClientX);
    const std::uintptr_t get_cy_fn = cached_ordinal(
        g_proc_get_unit_client_y, modules.d2common,
        d2::v113c::d2common::GetUnitClientY);
    if (!get_cx_fn || !get_cy_fn) {
        return pose;
    }

    const int client_x = d2::patcher::call_stdcall<int>(
        get_cx_fn, const_cast<std::uint8_t*>(monster));
    const int client_y = d2::patcher::call_stdcall<int>(
        get_cy_fn, const_cast<std::uint8_t*>(monster));
    // Subtile center offset (+8 px in Y) matches D2Client's unit DCC feet pivot.
    pose.feetX = client_x - offsets.x;
    pose.feetY = client_y - offsets.y + 8;

    const std::uint32_t txt_file_no =
        *reinterpret_cast<const std::uint32_t*>(monster + 0x04);
    const std::uint32_t dw_mode =
        *reinterpret_cast<const std::uint32_t*>(monster + 0x10);
    const std::uint32_t dw_flags =
        *reinterpret_cast<const std::uint32_t*>(monster + 0xC4);
    pose.dead = (dw_mode == 0u || dw_mode == 12u || (dw_flags & 0x10000u) != 0u);
    pose.metrics = assets::monster_visual_metrics(txt_file_no);
    pose.valid = true;
    return pose;
}

void draw_player_status_vfx(const d2::v113c::Modules& modules,
                            unsigned screen_w, unsigned screen_h,
                            int px, int py,
                            const PlayerRenderPose& pose,
                            const shared::PlayerHudSnapshot& hud,
                            std::uint32_t now_ms, bool is_remote_ally) {
    const int feet_x = pose.valid ? pose.feetX : px;
    const int feet_y = pose.valid ? pose.feetY : (py + 12);
    const int torso_y = py - 8;
    const bool world_loaded = atlas::is_loaded(atlas::Sheet::World);
    const bool particles_loaded = atlas::is_loaded(atlas::Sheet::Particles);

    if (hud.wardElements != Elements::None && world_loaded) {
        stamp_sprite(modules, screen_w, screen_h, atlas::Sheet::World,
                     atlas::ward_ring_frame_for(hud.wardElements), px,
                     feet_y);
    }
    if (hud.selfShieldType == ShieldSubtype::PersonalShield &&
        hud.shieldHp > 0.0f && world_loaded) {
        stamp_sprite(modules, screen_w, screen_h, atlas::Sheet::World,
                     anim_frame(vfx_sprites::kShieldPersonalBase,
                                vfx_sprites::kShieldPersonalCount, now_ms,
                                110u),
                     px, torso_y);
    }
    if (hud.shieldHp > 0.0f && !pose.dead) {
        const bool is_stone =
            hud.selfShieldType == ShieldSubtype::StoneArmor;
        const bool is_ice =
            hud.selfShieldType == ShieldSubtype::IceArmor;
        const bool is_both =
            hud.selfShieldType == ShieldSubtype::IcedEarthArmor;
        if (is_stone || is_ice || is_both) {
            const atlas::ArmorSheet sheet =
                is_both ? atlas::ArmorSheet::Both
                        : (is_ice ? atlas::ArmorSheet::Ice
                                  : atlas::ArmorSheet::Stone);
            const int frame = armor_sprites::armor_frame_index(
                pose.mode, pose.dir16, pose.frame);
            if (!atlas::draw_armor_frame(modules, screen_w, screen_h, sheet,
                                         frame, feet_x, feet_y, 5) &&
                world_loaded) {
                stamp_sprite(modules, screen_w, screen_h, atlas::Sheet::World,
                             is_stone ? vfx_sprites::kSelfEarthArmorBase
                                      : vfx_sprites::kSelfIceArmorBase,
                             px, torso_y);
            }
        }
    }

    draw_unit_status_effects(modules, screen_w, screen_h, px, py,
                             hud.casterState.statuses, hud.drySteamUntilMs,
                             hud.casterState.burningMagnitude,
                             0x1337u + static_cast<std::uint32_t>(pose.dir16 >> 2),
                             now_ms, true);

    if (is_remote_ally && hud.hasteActive) {
        const float pulse =
            0.5f + 0.5f * std::sin(static_cast<float>(now_ms) * 0.012f);
        const float ring_rx = 18.0f + 4.0f * pulse;
        const float ring_ry = ring_rx * 0.45f;
        draw_ellipse(modules, screen_w, screen_h, static_cast<float>(feet_x),
                     static_cast<float>(feet_y), ring_rx, ring_ry, 0x6F, 14);
        draw_ellipse(modules, screen_w, screen_h, static_cast<float>(feet_x),
                     static_cast<float>(feet_y), ring_rx * 0.72f,
                     ring_ry * 0.72f, 0x9B, 12);
    }

    if (tick_before(now_ms, hud.selfCastFlashUntilMs)) {
        if (world_loaded) {
            stamp_sprite(modules, screen_w, screen_h, atlas::Sheet::World,
                         vfx_sprites::kDiscLargeBase +
                             atlas::disc_index_for(hud.selfCastElements),
                         px, feet_y);
        }
        if (particles_loaded) {
            int base = vfx_sprites::kArcaneExplBase;
            int count = vfx_sprites::kArcaneExplCount;
            atlas::element_burst_for(hud.selfCastElements, base, count);
            stamp_sprite(modules, screen_w, screen_h, atlas::Sheet::Particles,
                         anim_frame(base, count, now_ms, 65u), px, feet_y);
        }
        if (!world_loaded && !particles_loaded) {
            const std::uint32_t remaining = hud.selfCastFlashUntilMs - now_ms;
            const float progress = 1.0f - clamp_ratio(
                static_cast<float>(remaining) / 600.0f);
            const float ring_rx = 12.0f + progress * 46.0f;
            const float ring_ry = ring_rx * 0.45f;
            const DWORD color = outer_element_color(hud.selfCastElements);
            draw_ellipse(modules, screen_w, screen_h, static_cast<float>(px),
                         static_cast<float>(feet_y), ring_rx, ring_ry, color, 16);
            draw_ellipse(modules, screen_w, screen_h, static_cast<float>(px),
                         static_cast<float>(feet_y), ring_rx * 0.72f,
                         ring_ry * 0.72f, 0xFF, 16);
        }
    }

    if (tick_before(now_ms, hud.zapFlashUntilMs)) {
        if (particles_loaded) {
            stamp_sprite(modules, screen_w, screen_h, atlas::Sheet::Particles,
                         vfx_sprites::kLightningSourceGlowBase, px, torso_y);
        }
        for (int i = 0; i < 4; ++i) {
            const float angle =
                kPi * 2.0f * (static_cast<float>(i) / 4.0f) + 0.4f;
            const std::uint32_t seed =
                static_cast<std::uint32_t>(now_ms / 50u) +
                static_cast<std::uint32_t>(i) * 7919u;
            const int end_x =
                px + static_cast<int>(std::lround(std::cos(angle) * 22.0f));
            const int end_y =
                torso_y +
                static_cast<int>(std::lround(std::sin(angle) * 16.0f));
            draw_lightning_arc(modules, screen_w, screen_h, px, torso_y,
                               end_x, end_y, seed, now_ms);
        }
    }
}

void draw_magick_rain(const d2::v113c::Modules& modules, unsigned screen_w,
                      unsigned screen_h, std::uint32_t now_ms) {
    const float width = static_cast<float>(screen_w);
    const float height = static_cast<float>(screen_h);
    for (int i = 0; i < 42; ++i) {
        const std::uint32_t seed = static_cast<std::uint32_t>(i) * 2246822519u;
        const float speed = 0.55f + 0.45f * jitter01(seed + 7u);
        const float phase = jitter01(seed + 11u);
        const float x0 = jitter01(seed + 3u) * width;
        float travel = phase +
                       static_cast<float>(now_ms % 1600u) / 1600.0f * speed;
        travel -= std::floor(travel);
        const float y0 = travel * (height + 120.0f) - 60.0f;
        const float streak = 16.0f + 24.0f * jitter01(seed + 13u);
        const float slant = -6.0f;
        draw_line(modules, screen_w, screen_h,
                  static_cast<long>(std::lround(x0)),
                  static_cast<long>(std::lround(y0)),
                  static_cast<long>(std::lround(x0 + slant)),
                  static_cast<long>(std::lround(y0 + streak)), 0x97);
        draw_line(modules, screen_w, screen_h,
                  static_cast<long>(std::lround(x0)) + 1,
                  static_cast<long>(std::lround(y0)),
                  static_cast<long>(std::lround(x0 + slant)) + 1,
                  static_cast<long>(std::lround(y0 + streak)), 0xFF);
        if (i % 7 == 0) {
            const int splash_x = static_cast<int>(std::lround(x0 + slant));
            const int splash_y = static_cast<int>(std::lround(y0 + streak));
            if (atlas::is_loaded(atlas::Sheet::Particles)) {
                stamp_sprite(modules, screen_w, screen_h,
                             atlas::Sheet::Particles,
                             anim_frame(vfx_sprites::kRainSplashBase,
                                        vfx_sprites::kRainSplashCount, now_ms,
                                        80u, seed %
                                                vfx_sprites::kRainSplashCount),
                             splash_x, splash_y);
            } else {
                draw_line(modules, screen_w, screen_h, splash_x - 3, splash_y,
                          splash_x + 3, splash_y, 0xFF);
            }
        }
    }
}

// --- HUD ------------------------------------------------------------------

struct PillSpec {
    const wchar_t* label;
    DWORD text_color;
    DWORD border;
};

} // namespace

void reset_haste_state();

void unload_sprites(const char* reason) {
    atlas::unload(reason);
    reset_cached_ordinals();
    reset_haste_state();
}

struct HasteGhost {
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::uint32_t spawnMs = 0;
    std::uint8_t dir = 4;
    std::uint8_t frame = 0;
    bool active = false;
};

constexpr std::size_t kMaxHasteGhosts = 8;
constexpr std::uint32_t kHasteGhostLifeMs = 210u;
constexpr std::uint32_t kHasteGhostIntervalMs = 48u;
constexpr std::uint32_t kHasteFlashMs = 360u;
// D2 MapToAbsScreen sits ~20 px above the player DCC feet pivot.
constexpr int kHasteFeetOffsetY = 24;
HasteGhost g_haste_ghosts[kMaxHasteGhosts];
std::size_t g_haste_ghost_head = 0;
std::int32_t g_haste_last_x = 0;
std::int32_t g_haste_last_y = 0;
std::uint32_t g_haste_last_spawn_ms = 0;
std::uint8_t g_haste_last_dir = 4;
std::uint8_t g_haste_anim_step = 0;
bool g_haste_prev_active = false;
float g_haste_prev_timer = 0.0f;
std::uint32_t g_haste_flash_start_ms = 0;
bool g_haste_flash_active = false;

void reset_haste_state() {
    for (std::size_t i = 0; i < kMaxHasteGhosts; ++i) {
        g_haste_ghosts[i] = HasteGhost{};
    }
    g_haste_ghost_head = 0;
    g_haste_last_x = 0;
    g_haste_last_y = 0;
    g_haste_last_spawn_ms = 0;
    g_haste_last_dir = 4;
    g_haste_anim_step = 0;
    g_haste_prev_active = false;
    g_haste_prev_timer = 0.0f;
    g_haste_flash_start_ms = 0;
    g_haste_flash_active = false;
}

std::uint8_t d2_dir_from_screen_delta(int sdx, int sdy) {
    // Sector 0..15 clockwise from South (22.5 deg steps) -> D2 DCC direction order.
    static constexpr std::uint8_t kSectorToD2Dir[16] = {
        4, 8, 0, 9, 5, 10, 1, 11, 6, 12, 2, 13, 7, 14, 3, 15,
    };
    const float ang_rad =
        std::atan2(-static_cast<float>(sdx) * 0.5f, static_cast<float>(sdy));
    float ang_deg = ang_rad * (180.0f / kPi);
    if (ang_deg < 0.0f) {
        ang_deg += 360.0f;
    }
    const int sector =
        static_cast<int>(std::lround(ang_deg / 22.5f)) & 15;
    return kSectorToD2Dir[sector];
}

void draw_haste_trail(const d2::v113c::Modules& modules, unsigned screen_w,
                      unsigned screen_h, const shared::PlayerHudSnapshot& hud,
                      const PlayerRenderPose& pose, int off_x, int off_y,
                      int px, int py, std::uint32_t now_ms) {
    const int feet_x = pose.valid ? pose.feetX : px;
    const int feet_y = pose.valid ? pose.feetY : (py + kHasteFeetOffsetY);

    if (hud.hasteActive) {
        if (!g_haste_prev_active || hud.hasteTimerSec > g_haste_prev_timer + 1.0f) {
            g_haste_flash_start_ms = now_ms;
            g_haste_flash_active = true;
            if (hud.hasPlayerPos) {
                g_haste_last_x = hud.playerX;
                g_haste_last_y = hud.playerY;
                g_haste_last_spawn_ms = now_ms;
            }
        }
    }
    g_haste_prev_active = hud.hasteActive;
    g_haste_prev_timer = hud.hasteTimerSec;

    if (hud.hasteActive && hud.hasPlayerPos) {
        const std::int64_t dx = static_cast<std::int64_t>(hud.playerX) -
                                static_cast<std::int64_t>(g_haste_last_x);
        const std::int64_t dy = static_cast<std::int64_t>(hud.playerY) -
                                static_cast<std::int64_t>(g_haste_last_y);
        const std::int64_t dist_sq = dx * dx + dy * dy;
        if (dist_sq >= 1 && (now_ms - g_haste_last_spawn_ms) >= kHasteGhostIntervalMs) {
            int last_sx = 0;
            int last_sy = 0;
            world_point(modules, g_haste_last_x, g_haste_last_y, off_x, off_y,
                        last_sx, last_sy);
            const int sdx = feet_x - last_sx;
            const int sdy = feet_y - (last_sy + kHasteFeetOffsetY);
            if (sdx * sdx + sdy * sdy >= 4) {
                g_haste_last_dir = d2_dir_from_screen_delta(sdx, sdy);
            }

            HasteGhost& slot = g_haste_ghosts[g_haste_ghost_head];
            slot.x = g_haste_last_x;
            slot.y = g_haste_last_y;
            slot.spawnMs = now_ms;
            slot.dir = g_haste_last_dir;
            slot.frame = g_haste_anim_step;
            slot.active = true;

            g_haste_ghost_head = (g_haste_ghost_head + 1u) % kMaxHasteGhosts;
            g_haste_anim_step =
                static_cast<std::uint8_t>((g_haste_anim_step + 1u) & 7u);
            g_haste_last_x = hud.playerX;
            g_haste_last_y = hud.playerY;
            g_haste_last_spawn_ms = now_ms;
        }
    }

    // Authentic Magicka 1 Haste trail: 3-4 compact, translucent additive-glow
    // wizard silhouettes aligned with the player's feet.
    // Dimmed pure-neutral luminance tiers in draw_mode=3 keep the ground and live
    // wizard visible through every ghost without clipping to solid #FFFFFF.
    for (std::size_t step = 0; step < kMaxHasteGhosts; ++step) {
        const std::size_t idx =
            (g_haste_ghost_head + step) % kMaxHasteGhosts;
        HasteGhost& g = g_haste_ghosts[idx];
        if (!g.active) {
            continue;
        }
        const std::uint32_t age = now_ms - g.spawnMs;
        if (age >= kHasteGhostLifeMs) {
            g.active = false;
            continue;
        }
        int gx = 0;
        int gy = 0;
        world_point(modules, g.x, g.y, off_x, off_y, gx, gy);
        const int ghost_feet_y = gy + kHasteFeetOffsetY;

        // Avoid stamping a ghost directly on top of the live wizard when
        // standing still or reversing direction (compare true feet coords).
        const int sep_x = feet_x - gx;
        const int sep_y = feet_y - ghost_feet_y;
        if ((sep_x * sep_x + sep_y * sep_y) < 144) {
            continue;
        }

        const float life = 1.0f - static_cast<float>(age) /
                                      static_cast<float>(kHasteGhostLifeMs);
        const int tier = (life > 0.72f) ? 0 : ((life > 0.36f) ? 1 : 2);
        const int frame =
            tier * haste_sprites::kTierStride +
            static_cast<int>(g.dir & 15u) * haste_sprites::kFramesPerDir +
            static_cast<int>(g.frame & 7u);
        atlas::draw_haste_frame(modules, screen_w, screen_h, frame, gx,
                                ghost_feet_y, 3);
    }

    // Compact radial golden-white additive shimmer around the wizard torso on
    // Haste cast (matching Magicka 1's cast flash without blinding blowout).
    if (g_haste_flash_active) {
        const std::uint32_t flash_age = now_ms - g_haste_flash_start_ms;
        if (flash_age >= kHasteFlashMs) {
            g_haste_flash_active = false;
        } else {
            const float ft = static_cast<float>(flash_age) /
                             static_cast<float>(kHasteFlashMs);
            const int flash_idx = std::clamp(
                static_cast<int>(ft * static_cast<float>(haste_sprites::kFlashCount)),
                0, haste_sprites::kFlashCount - 1);
            atlas::draw_haste_flash(modules, screen_w, screen_h, flash_idx,
                                    feet_x, feet_y - 32);
        }
    }
}

void draw_charge_swirl(const d2::v113c::Modules& modules, unsigned screen_w,
                       unsigned screen_h, int px, int py,
                       const shared::ClientInputSnapshot& input,
                       std::uint32_t now_ms) {
    if (!input.charging) {
        return;
    }
    const float p = clamp_ratio(input.chargeProgress);
    const Elements els = input.queueElements;
    // Bare Push (Force or Area) has no blue wireframe charge ring in Magicka 1:
    // quick taps show nothing, and sustained hold-charges gently draw soft
    // air/dust wisps inward toward the wizard's feet.
    if (els == Elements::None) {
        if (p < 0.14f || !atlas::is_loaded(atlas::Sheet::Particles)) {
            return;
        }
        const float cp = clamp_ratio((p - 0.14f) / 0.86f);
        const float rx = 34.0f - 18.0f * cp;
        const float ry = rx * 0.50f;
        const float spin = static_cast<float>(now_ms) * (0.0045f + 0.0055f * cp);
        const int wisps = (cp > 0.50f) ? 4 : 3;
        for (int i = 0; i < wisps; ++i) {
            const float a = spin + kPi * 2.0f * static_cast<float>(i) /
                                       static_cast<float>(wisps);
            const int mx = px + static_cast<int>(std::lround(std::cos(a) * rx));
            const int my =
                (py - 8) + static_cast<int>(std::lround(std::sin(a) * ry));
            const int frame =
                ((i & 1) == 0 ? vfx_sprites::kPushDustSmallBase
                              : vfx_sprites::kPushAirGustBase) +
                static_cast<int>(((now_ms / 90u) + static_cast<std::uint32_t>(i)) & 3u);
            stamp_sprite(modules, screen_w, screen_h, atlas::Sheet::Particles,
                         frame, mx, my);
        }
        return;
    }

    const DWORD outer_col = outer_element_color(els);
    const float rx = 20.0f + 14.0f * (1.0f - p * 0.35f);
    const float ry = rx * 0.52f;
    const float cy = static_cast<float>(py - 10);
    const float cx = static_cast<float>(px);
    const float spin = static_cast<float>(now_ms) * (0.006f + 0.008f * p);

    // Dual counter-spinning luminous swirl arcs around the wizard.
    draw_arc(modules, screen_w, screen_h, cx, cy, rx, ry, spin,
             spin + 2.2f + p * 0.8f, 10, outer_col);
    draw_arc(modules, screen_w, screen_h, cx, cy, rx * 0.86f, ry * 0.86f,
             spin + kPi, spin + kPi + 2.0f + p * 0.8f, 10, 0xFF);
    if (p > 0.65f) {
        draw_ellipse(modules, screen_w, screen_h, cx, static_cast<float>(py + 8),
                     rx * 1.15f, ry * 0.9f, outer_col, 16);
    }

    if (atlas::is_loaded(atlas::Sheet::Particles)) {
        const int motes = (p > 0.55f) ? 3 : 2;
        for (int i = 0; i < motes; ++i) {
            const float a = spin * 1.3f +
                            kPi * 2.0f * static_cast<float>(i) /
                                static_cast<float>(motes);
            const int mx = px + static_cast<int>(std::lround(std::cos(a) * rx));
            const int my =
                (py - 10) + static_cast<int>(std::lround(std::sin(a) * ry));
            stamp_sprite(modules, screen_w, screen_h, atlas::Sheet::Particles,
                         anim_frame(vfx_sprites::kSparklesBase,
                                    vfx_sprites::kSparklesCount, now_ms, 60u,
                                    static_cast<std::uint32_t>(i)),
                         mx, my);
        }
    }
}

void draw_enemy_stone_bastion(const d2::v113c::Modules& modules,
                              unsigned screen_w, unsigned screen_h,
                              int feet_x, int feet_y,
                              const assets::MonsterVisualMetrics& metrics,
                              std::uint32_t unit_id, float hp_ratio,
                              std::uint32_t now_ms) {
    const int tier = std::clamp<int>(
        static_cast<int>(metrics.sizeTier), 0,
        enemy_stone_sprites::kTierCount - 1);
    const int rx = static_cast<int>(metrics.radiusX);
    const int torso_y = static_cast<int>(metrics.torsoY);
    const int head_y = static_cast<int>(metrics.headY);
    const float hp = clamp_ratio(hp_ratio);

    // Deterministic per-monster side bias so damaged packs don't break identically.
    const bool mirror_damage = (unit_id & 1u) != 0u;
    const int low_jitter =
        (hp <= 0.20f) ? ((((now_ms / 120u) + unit_id) & 1u) ? 1 : -1) : 0;

    const int rim_piece = (hp > 0.50f) ? enemy_stone_sprites::kPieceRimFull
                                       : enemy_stone_sprites::kPieceRimChipped;
    const int rim_y = feet_y + (tier >= 2 ? 2 : 1);
    bool drew_any = atlas::draw_enemy_stone_piece(
        modules, screen_w, screen_h, tier, rim_piece, feet_x, rim_y, 5);

    auto draw_flank_pair = [&](int plate_tier, int left_piece, int right_piece,
                               int off_x, int anchor_y) {
        if (left_piece >= 0) {
            drew_any |= atlas::draw_enemy_stone_piece(
                modules, screen_w, screen_h, plate_tier, left_piece,
                feet_x - off_x + low_jitter, anchor_y, 5);
        }
        if (right_piece >= 0) {
            drew_any |= atlas::draw_enemy_stone_piece(
                modules, screen_w, screen_h, plate_tier, right_piece,
                feet_x + off_x - low_jitter, anchor_y, 5);
        }
    };

    if (tier >= 2) {
        // Large & XL: 2 heavy lower flank bulwarks + 2 distinct upper granite pauldrons.
        const int flank_y =
            feet_y - static_cast<int>(std::lround(static_cast<float>(torso_y) * 0.86f));
        const int shoulder_rx =
            static_cast<int>(std::lround(static_cast<float>(rx) * 0.78f));
        const int shoulder_y =
            feet_y - static_cast<int>(std::lround(static_cast<float>(head_y) * 0.84f));
        const int shoulder_tier = tier - 1;

        if (hp > 0.60f) {
            draw_flank_pair(tier, enemy_stone_sprites::kPiecePlateLeft,
                            enemy_stone_sprites::kPiecePlateRight, rx, flank_y);
            draw_flank_pair(shoulder_tier,
                            enemy_stone_sprites::kPiecePlateShardLeft,
                            enemy_stone_sprites::kPiecePlateShardRight,
                            shoulder_rx, shoulder_y);
        } else if (hp > 0.38f) {
            draw_flank_pair(tier, enemy_stone_sprites::kPiecePlateLeft,
                            enemy_stone_sprites::kPiecePlateRight, rx, flank_y);
        } else if (hp > 0.24f) {
            if (!mirror_damage) {
                draw_flank_pair(tier, enemy_stone_sprites::kPiecePlateLeft,
                                enemy_stone_sprites::kPiecePlateShardRight, rx,
                                flank_y);
            } else {
                draw_flank_pair(tier, enemy_stone_sprites::kPiecePlateShardLeft,
                                enemy_stone_sprites::kPiecePlateRight, rx,
                                flank_y);
            }
        } else {
            if (!mirror_damage) {
                draw_flank_pair(tier, enemy_stone_sprites::kPiecePlateShardLeft,
                                -1, rx - 2, flank_y + 2);
            } else {
                draw_flank_pair(tier, -1,
                                enemy_stone_sprites::kPiecePlateShardRight,
                                rx - 2, flank_y + 2);
            }
        }
    } else {
        // Small & Medium: crisp open-center left/right granite flank shield plates.
        const int plate_y = feet_y - torso_y;
        if (hp > 0.60f) {
            draw_flank_pair(tier, enemy_stone_sprites::kPiecePlateLeft,
                            enemy_stone_sprites::kPiecePlateRight, rx, plate_y);
        } else if (hp > 0.30f) {
            if (!mirror_damage) {
                draw_flank_pair(tier, enemy_stone_sprites::kPiecePlateLeft,
                                enemy_stone_sprites::kPiecePlateShardRight, rx,
                                plate_y);
            } else {
                draw_flank_pair(tier, enemy_stone_sprites::kPiecePlateShardLeft,
                                enemy_stone_sprites::kPiecePlateRight, rx,
                                plate_y);
            }
        } else {
            if (!mirror_damage) {
                draw_flank_pair(tier, enemy_stone_sprites::kPiecePlateShardLeft,
                                -1, rx - 1, plate_y + 2);
            } else {
                draw_flank_pair(tier, -1,
                                enemy_stone_sprites::kPiecePlateShardRight,
                                rx - 1, plate_y + 2);
            }
        }
    }

    if (!drew_any) {
        // Fallback when DC6 is unavailable: crisp open-center stone bracket + ground arc.
        const float rxf = static_cast<float>(rx);
        draw_arc(modules, screen_w, screen_h, static_cast<float>(feet_x),
                 static_cast<float>(feet_y), rxf, rxf * 0.45f, 0.25f,
                 kPi - 0.25f, 10, 0xB7u);
        const int top_y = feet_y - static_cast<int>(std::lround(head_y * 0.72f));
        const int bot_y = feet_y - static_cast<int>(std::lround(torso_y * 0.40f));
        draw_line(modules, screen_w, screen_h, feet_x - rx, top_y, feet_x - rx,
                  bot_y, 0xB7u);
        draw_line(modules, screen_w, screen_h, feet_x + rx, top_y, feet_x + rx,
                  bot_y, 0xB7u);
    }
}

void draw_enemy_defense_vfx(const d2::v113c::Modules& modules,
                            unsigned screen_w, unsigned screen_h, int feet_x,
                            int feet_y,
                            const assets::MonsterVisualMetrics& metrics,
                            const shared::UnitStatusVisual& u,
                            std::uint32_t now_ms) {
    const int torso_y = feet_y - static_cast<int>(metrics.torsoY);
    const int bar_y = feet_y - static_cast<int>(metrics.headY) - 8;
    const float ward_rx = std::max(15.0f, static_cast<float>(metrics.radiusX) * 0.85f);
    const bool world_loaded = atlas::is_loaded(atlas::Sheet::World);

    if (u.wardElements != Elements::None) {
        if (!u.wardSuppressed) {
            if (world_loaded) {
                stamp_sprite(modules, screen_w, screen_h, atlas::Sheet::World,
                             atlas::ward_ring_frame_for(u.wardElements), feet_x,
                             feet_y);
            } else {
                const float pulse =
                    0.5f + 0.5f * std::sin(static_cast<float>(now_ms % 1400u) /
                                           1400.0f * kPi * 2.0f);
                draw_ellipse(modules, screen_w, screen_h,
                             static_cast<float>(feet_x),
                             static_cast<float>(feet_y), ward_rx + pulse * 3.0f,
                             ward_rx * 0.45f + pulse * 1.2f,
                             outer_element_color(u.wardElements), 16);
            }
        } else {
            const bool flicker = ((now_ms / 90u) & 1u) == 0u;
            const DWORD color = flicker ? 0x93u : 0x6Du;
            const float step = kPi * 2.0f / 8.0f;
            for (int i = 0; i < 8; ++i) {
                if (flicker && (i & 1) != 0) {
                    continue;
                }
                const float a0 = step * static_cast<float>(i);
                draw_arc(modules, screen_w, screen_h, static_cast<float>(feet_x),
                         static_cast<float>(feet_y), ward_rx + 2.0f,
                         (ward_rx + 2.0f) * 0.48f, a0, a0 + step * 0.55f, 3,
                         color);
            }
        }
    }

    const bool stone = u.shieldType == ShieldSubtype::StoneArmor;
    const bool personal = u.shieldType == ShieldSubtype::PersonalShield;
    if (u.shieldHpRatio > 0.0f && (stone || personal)) {
        if (stone) {
            draw_enemy_stone_bastion(modules, screen_w, screen_h, feet_x,
                                     feet_y, metrics, u.unitId, u.shieldHpRatio,
                                     now_ms);
        } else if (world_loaded) {
            stamp_sprite(modules, screen_w, screen_h, atlas::Sheet::World,
                         anim_frame(vfx_sprites::kShieldPersonalBase,
                                    vfx_sprites::kShieldPersonalCount,
                                    now_ms, 110u),
                         feet_x, torso_y);
        }
        const int half_w = (metrics.sizeTier >= 2u) ? 17 : 13;
        const int left = feet_x - half_w;
        const int right = feet_x + half_w;
        const int top = bar_y;
        const int bottom = bar_y + 3;
        draw_rect(modules, screen_w, screen_h, left - 1, top - 1, right + 1,
                  bottom + 1, 0x00u, 5);
        draw_rect(modules, screen_w, screen_h, left, top, right, bottom,
                  stone ? 0x1Bu : 0x10u, 5);
        const int fill_right =
            left + static_cast<int>(
                       std::lround((right - left) * clamp_ratio(u.shieldHpRatio)));
        if (fill_right > left) {
            draw_rect(modules, screen_w, screen_h, left, top, fill_right, bottom,
                      stone ? 0xB7u : 0x8Fu, 5);
            draw_rect(modules, screen_w, screen_h, left, top, fill_right, top + 1,
                      stone ? 0x62u : 0x9Bu, 5);
        }
    }
}

void draw_world_vfx(const d2::v113c::Modules& modules, unsigned screen_w,
                    unsigned screen_h,
                    const shared::PlayerHudSnapshot& hud,
                    const shared::ClientInputSnapshot& input,
                    std::uint32_t now_ms) {
    atlas::ensure_loaded(modules);
    if (screen_w == 0 || screen_h == 0) {
        return;
    }

    const MouseOffsets offsets = mouse_offsets(modules);
    const PlayerRenderPose player_pose =
        read_player_render_pose(modules, offsets);

    int px = static_cast<int>(screen_w / 2u);
    int py = static_cast<int>(screen_h / 2u);
    if (player_pose.valid) {
        px = player_pose.feetX;
        py = player_pose.feetY - 12;
    } else if (hud.hasPlayerPos &&
               world_to_screen(modules, static_cast<long>(hud.playerX),
                               static_cast<long>(hud.playerY), offsets.x,
                               offsets.y, px, py)) {
        // Player screen position resolved through the game camera.
    }

    if (hud.magickRainActive) {
        draw_magick_rain(modules, screen_w, screen_h, now_ms);
    }

    std::uint32_t world_stamp_ms = 0;
    const std::vector<shared::WorldObjectVisual> objects =
        shared::cast_bridge().snapshot_world_objects(&world_stamp_ms);
    for (std::size_t i = 0; i < objects.size(); ++i) {
        draw_world_object(modules, screen_w, screen_h, objects[i], offsets.x,
                          offsets.y, now_ms, world_stamp_ms);
    }

    draw_cast_effects(modules, screen_w, screen_h, offsets.x, offsets.y,
                      now_ms);

    const std::vector<shared::ActiveBeamVisual> beams =
        shared::cast_bridge().snapshot_active_beams();
    for (std::size_t i = 0; i < beams.size(); ++i) {
        const shared::ActiveBeamVisual& beam = beams[i];
        int x1 = 0;
        int y1 = 0;
        int x2 = 0;
        int y2 = 0;
        world_point(modules, beam.startX, beam.startY, offsets.x, offsets.y, x1,
                    y1);
        world_point(modules, beam.endX, beam.endY, offsets.x, offsets.y, x2,
                    y2);
        draw_beam(modules, screen_w, screen_h, x1, y1, x2, y2, beam,
                  outer_element_color(beam.elements), now_ms,
                  static_cast<std::uint32_t>(i) * 131u + beam.colorRgb);
    }

    const std::vector<shared::LightningArcVisual> arcs =
        shared::cast_bridge().snapshot_lightning_arcs();
    for (std::size_t i = 0; i < arcs.size(); ++i) {
        const shared::LightningArcVisual& arc = arcs[i];
        int x1 = 0;
        int y1 = 0;
        int x2 = 0;
        int y2 = 0;
        world_point(modules, arc.startX, arc.startY, offsets.x, offsets.y, x1,
                    y1);
        world_point(modules, arc.endX, arc.endY, offsets.x, offsets.y, x2, y2);
        draw_lightning_bolt(modules, screen_w, screen_h, arc, x1, y1, x2, y2,
                            now_ms);
    }

    const std::vector<shared::UnitStatusVisual> unit_statuses =
        shared::cast_bridge().snapshot_unit_statuses();
    for (std::size_t i = 0; i < unit_statuses.size(); ++i) {
        const shared::UnitStatusVisual& u = unit_statuses[i];
        if (u.unitType == 0u) {
            // Remote player: use live client-side UnitAny* for subpixel pose
            // sync (3D armor, PersonalShield, ward ring, Frozen crystal, statuses).
            const PlayerRenderPose rpose = read_unit_player_pose(
                modules, offsets, find_client_player_unit(modules, u.unitId));
            int rx = 0;
            int ry = 0;
            if (rpose.valid) {
                rx = rpose.feetX;
                ry = rpose.feetY - 12;
            } else if (!world_to_screen(modules, static_cast<long>(u.x),
                                        static_cast<long>(u.y), offsets.x,
                                        offsets.y, rx, ry)) {
                continue;
            }
            shared::PlayerHudSnapshot remote_hud{};
            remote_hud.casterState.statuses = u.statuses;
            remote_hud.casterState.burningMagnitude = u.burningMagnitude;
            remote_hud.drySteamUntilMs = u.drySteamUntilMs;
            remote_hud.wardElements = u.wardElements;
            remote_hud.selfShieldType = u.shieldType;
            remote_hud.shieldHp = u.shieldHpRatio > 0.0f ? u.shieldHpRatio : 0.0f;
            remote_hud.shieldMaxHp = u.shieldHpRatio > 0.0f ? 1.0f : 0.0f;
            remote_hud.hasteActive = u.hasteActive;
            draw_player_status_vfx(modules, screen_w, screen_h, rx, ry, rpose,
                                   remote_hud, now_ms, true);
            continue;
        }
        const MonsterRenderPose mpose =
            read_client_monster_pose(modules, offsets, u.unitId);
        int feet_x = 0;
        int feet_y = 0;
        int ux = 0;
        int uy = 0;
        assets::MonsterVisualMetrics metrics{1, 22, 35, 66};
        if (mpose.valid) {
            if (mpose.dead) {
                continue;
            }
            feet_x = mpose.feetX;
            feet_y = mpose.feetY;
            ux = feet_x;
            uy = feet_y - 12;
            metrics = mpose.metrics;
        } else {
            if (!world_to_screen(modules, static_cast<long>(u.x),
                                 static_cast<long>(u.y), offsets.x, offsets.y,
                                 ux, uy)) {
                continue;
            }
            feet_x = ux;
            feet_y = uy + 12;
        }
        draw_enemy_defense_vfx(modules, screen_w, screen_h, feet_x, feet_y,
                               metrics, u, now_ms);
        draw_unit_status_effects(modules, screen_w, screen_h, ux, uy,
                                 u.statuses, u.drySteamUntilMs,
                                 u.burningMagnitude,
                                 hash_u32(u.unitId * 747796405u + 2891336453u),
                                 now_ms, false);
    }

    draw_haste_trail(modules, screen_w, screen_h, hud, player_pose, offsets.x,
                     offsets.y, px, py, now_ms);
    draw_charge_swirl(modules, screen_w, screen_h, px, py, input, now_ms);
    draw_player_status_vfx(modules, screen_w, screen_h, px, py, player_pose,
                           hud, now_ms, false);
}

void draw_magicka_hud(const d2::v113c::Modules& modules, unsigned screen_w,
                      unsigned screen_h, unsigned queue_top_y,
                      const shared::PlayerHudSnapshot& hud,
                      const shared::ClientInputSnapshot& input,
                      std::uint32_t now_ms) {
    if (screen_w == 0 || screen_h == 0) {
        return;
    }

    // D2WIN font is global state: always restore whatever was active before.
    std::uintptr_t set_font = 0;
    DWORD previous_font = 0;
    bool font_saved = false;
    if (modules.d2win) {
        set_font = d2::v113c::ordinal(modules.d2win,
                                      d2::v113c::d2win::SetTextSize);
        if (set_font) {
            previous_font =
                d2::patcher::call_fastcall<DWORD>(set_font, static_cast<DWORD>(6));
            font_saved = true;
        }
    }

    const int pill_height = 14;
    int row_y = static_cast<int>(queue_top_y) - 24;

    // --- 1. Status pill row, centered horizontally -------------------------
    PillSpec pills[14];
    int pill_count = 0;
    wchar_t overcharge_label[32]{};
    if (!hud.overchargeEnabled) {
        pills[pill_count++] = PillSpec{L"OVER OFF [V]", 5, 0x1B};
    } else if (hud.overchargeActive && hud.overchargeBonusPct > 0.0f) {
        to_wide("OVER +", overcharge_label, sizeof(overcharge_label) / sizeof(overcharge_label[0]));
        append_int(overcharge_label, sizeof(overcharge_label) / sizeof(overcharge_label[0]),
                   static_cast<int>(std::lround(static_cast<double>(hud.overchargeBonusPct))));
        append_text(overcharge_label, sizeof(overcharge_label) / sizeof(overcharge_label[0]), L"%");
        const bool flashing = hud.overchargeFlashUntilMs != 0u &&
                              static_cast<std::int32_t>(hud.overchargeFlashUntilMs - now_ms) > 0;
        pills[pill_count++] = flashing
            ? PillSpec{overcharge_label, 0, 0xA2}
            : PillSpec{overcharge_label, 3, 0x97};
    } else {
        pills[pill_count++] = PillSpec{L"OVER OOM [V]", 8, 0x68};
    }
    if (HasStatus(hud.casterState.statuses, StatusEffects::Wet)) {
        const bool rejected =
            input.wetLightningRejectMs != 0 &&
            tick_after_or_eq(now_ms, input.wetLightningRejectMs) &&
            now_ms - input.wetLightningRejectMs < 700u;
        if (rejected) {
            pills[pill_count++] = PillSpec{L"WET! NO LIGHTNING", 1, 0x0A};
        } else {
            pills[pill_count++] = PillSpec{L"WET", 3, 0x97};
        }
    }
    if (HasStatus(hud.casterState.statuses, StatusEffects::Burning)) {
        pills[pill_count++] = PillSpec{L"BURN", 8, 0x68};
    }
    if (HasStatus(hud.casterState.statuses, StatusEffects::Cold)) {
        pills[pill_count++] = PillSpec{L"COLD", 3, 0x97};
    }
    if (HasStatus(hud.casterState.statuses, StatusEffects::Frozen)) {
        pills[pill_count++] = PillSpec{L"FROZEN", 0, 0xA2};
    }
    if (HasStatus(hud.casterState.statuses, StatusEffects::Greased)) {
        pills[pill_count++] = PillSpec{L"GREASE", 7, 0x06};
    }
    if (HasStatus(hud.casterState.statuses, StatusEffects::Poisoned)) {
        pills[pill_count++] = PillSpec{L"POISON", 2, 0x84};
    }
    if (hud.hasteActive) {
        pills[pill_count++] = PillSpec{L"HASTE", 4, 0x6F};
    }
    if (hud.aegisBuffActive) {
        pills[pill_count++] = PillSpec{L"AEGIS", 0, 0xA2};
    }
    if (hud.invisibilityActive) {
        pills[pill_count++] = PillSpec{L"INVIS", 11, 0x9B};
    }
    if (hud.wardElements != Elements::None) {
        pills[pill_count++] = PillSpec{L"WARD", 4, 0x6F};
    }
    if (hud.magickRainActive) {
        pills[pill_count++] = PillSpec{L"RAIN", 3, 0x97};
    }

    if (pill_count > 0) {
        int total_width = 0;
        for (int i = 0; i < pill_count; ++i) {
            total_width += static_cast<int>(text_width(modules, pills[i].label)) + 10;
        }
        total_width += (pill_count - 1) * 4;
        int cursor = static_cast<int>(screen_w) / 2 - total_width / 2;
        if (cursor < 2) {
            cursor = 2;
        }
        const int max_pill_x = (screen_w > 100u)
                                   ? static_cast<int>(screen_w) - 100
                                   : static_cast<int>(screen_w);
        for (int i = 0; i < pill_count; ++i) {
            const int width =
                static_cast<int>(text_width(modules, pills[i].label)) + 10;
            if (cursor > 2 && cursor + width > max_pill_x) {
                cursor = 2;
                row_y -= pill_height + 4;
            }
            draw_pill(modules, screen_w, screen_h, cursor, row_y, width,
                      pills[i].label, pills[i].text_color, pills[i].border);
            cursor += width + 4;
        }
    }

    int next_y = row_y - pill_height - 4;

    if (hud.castCooldownUntilMs != 0u &&
        static_cast<std::int32_t>(hud.castCooldownUntilMs - now_ms) > 0) {
        const std::int32_t remaining =
            static_cast<std::int32_t>(hud.castCooldownUntilMs - now_ms);
        const std::int32_t total = static_cast<std::int32_t>(
            hud.castCooldownUntilMs - hud.castCooldownStartMs);
        const float ratio = clamp_ratio(
            static_cast<float>(remaining) /
            static_cast<float>(std::max(1, total)));
        const int cd_w = 120;
        const int cd_h = 4;
        const int cd_x = static_cast<int>(screen_w) / 2 - cd_w / 2;
        draw_bar(modules, screen_w, screen_h, cd_x,
                 static_cast<int>(queue_top_y) - 7, cd_w, cd_h, ratio, 0xA2,
                 0x97);
    }

    // --- 2. Shield / armor HP bar -----------------------------------------
    const bool has_shield = hud.shieldHp > 0.0f && hud.shieldMaxHp > 0.0f;
    if (has_shield) {
        const wchar_t* name = L"SHIELD";
        DWORD fill = 0x97;
        switch (hud.selfShieldType) {
        case ShieldSubtype::StoneArmor:
            name = L"STONE";
            fill = 0x0A;
            break;
        case ShieldSubtype::IceArmor:
        case ShieldSubtype::IcedEarthArmor:
            name = L"ICE";
            fill = 0xA2;
            break;
        case ShieldSubtype::ElementalWard:
            name = L"WARD";
            fill = 0x6F;
            break;
        default:
            break;
        }
        int bar_w = 120;
        const int bar_h = 10;
        const bool has_mana_shield = hud.manaShieldAbsorbPct > 0.5f;
        if (has_mana_shield) {
            bar_w = 144;
        }
        int bar_x = static_cast<int>(screen_w) / 2 - bar_w / 2;
        draw_bar(modules, screen_w, screen_h, bar_x, next_y, bar_w, bar_h,
                 hud.shieldHp / hud.shieldMaxHp, fill, 0xFF);
        wchar_t label[48];
        to_wide("", label, sizeof(label) / sizeof(label[0]));
        append_text(label, sizeof(label) / sizeof(label[0]), name);
        append_text(label, sizeof(label) / sizeof(label[0]), L" ");
        append_int(label, sizeof(label) / sizeof(label[0]),
                   static_cast<int>(std::lround(static_cast<double>(hud.shieldHp))));
        if (has_mana_shield) {
            append_text(label, sizeof(label) / sizeof(label[0]), L" [M ");
            append_int(label, sizeof(label) / sizeof(label[0]),
                       static_cast<int>(std::lround(static_cast<double>(hud.manaShieldAbsorbPct))));
            append_text(label, sizeof(label) / sizeof(label[0]), L"%]");
        }
        draw_text(modules, label, bar_x + 4, next_y + 9, 0);
        next_y -= bar_h + 4;
    }

    // --- 3. Charge bar ------------------------------------------------------
    if (input.charging) {
        const int bar_w = 120;
        const int bar_h = 8;
        const int bar_x = static_cast<int>(screen_w) / 2 - bar_w / 2;
        const float progress = clamp_ratio(input.chargeProgress);
        const DWORD fill = (progress > 0.66f) ? 0x68 : 0x6F;
        draw_bar(modules, screen_w, screen_h, bar_x, next_y, bar_w, bar_h,
                 progress, fill, 0xFF);
        draw_text(modules, L"CHARGE", bar_x + 4, next_y + 8, 0);
        next_y -= bar_h + 4;
    }

    // --- 4. Magick prompt ---------------------------------------------------
    if (input.matchedMagick.has_value()) {
        const char* ascii = MagickDisplayName(input.matchedMagick.value());
        const std::size_t magick_idx =
            static_cast<std::size_t>(input.matchedMagick.value());
        const bool on_cooldown =
            magick_idx < kMagickCount && hud.magickCooldownUntilMs[magick_idx] != 0u &&
            static_cast<std::int32_t>(hud.magickCooldownUntilMs[magick_idx] - now_ms) > 0;
        wchar_t label[96];
        if (on_cooldown) {
            char prefix[32]{};
            const double rem_sec =
                static_cast<double>(static_cast<std::int32_t>(
                    hud.magickCooldownUntilMs[magick_idx] - now_ms)) / 1000.0;
            std::snprintf(prefix, sizeof(prefix), "[CD %.1fs] ", rem_sec);
            to_wide(prefix, label, sizeof(label) / sizeof(label[0]));
        } else {
            to_wide("[SPACE] ", label, sizeof(label) / sizeof(label[0]));
        }
        wchar_t wide_name[64];
        to_wide(ascii, wide_name, sizeof(wide_name) / sizeof(wide_name[0]));
        append_text(label, sizeof(label) / sizeof(label[0]), wide_name);
        const DWORD border_color = on_cooldown ? 0x68 : 0x6F;
        const DWORD text_color = on_cooldown ? 1 : 4;
        const int text_w = static_cast<int>(text_width(modules, label));
        const int box_w = text_w + 12;
        const int box_h = 16;
        const int box_x = static_cast<int>(screen_w) / 2 - box_w / 2;
        draw_rect(modules, screen_w, screen_h, box_x, next_y, box_x + box_w,
                  next_y + box_h, 0xAC, 1);
        draw_line(modules, screen_w, screen_h, box_x, next_y, box_x + box_w,
                  next_y, border_color);
        draw_line(modules, screen_w, screen_h, box_x, next_y + box_h,
                  box_x + box_w, next_y + box_h, border_color);
        draw_line(modules, screen_w, screen_h, box_x, next_y, box_x,
                  next_y + box_h, border_color);
        draw_line(modules, screen_w, screen_h, box_x + box_w, next_y,
                  box_x + box_w, next_y + box_h, border_color);
        draw_text(modules, label, box_x + 6, next_y + 12, text_color);
        next_y -= box_h + 4;
    }

    // --- 5. Weapon imbue badge ---------------------------------------------
    if (hud.weaponImbued) {
        const wchar_t* label = L"[SHIFT+LMB] SWORD READY";
        const int text_w = static_cast<int>(text_width(modules, label));
        const int box_w = text_w + 10;
        const int box_h = 14;
        const int box_x = static_cast<int>(screen_w) / 2 - box_w / 2;
        draw_rect(modules, screen_w, screen_h, box_x, next_y, box_x + box_w,
                  next_y + box_h, 0xAC, 2);
        draw_line(modules, screen_w, screen_h, box_x, next_y, box_x + box_w,
                  next_y, 0x84);
        draw_line(modules, screen_w, screen_h, box_x, next_y + box_h,
                  box_x + box_w, next_y + box_h, 0x84);
        draw_text(modules, label, box_x + 5, next_y + 11, 2);
    }

    if (font_saved) {
        d2::patcher::call_fastcall<DWORD>(set_font, previous_font);
    }
}

} // namespace vfx
} // namespace client
} // namespace magicka
