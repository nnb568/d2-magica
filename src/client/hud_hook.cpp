#include "client/hud_hook.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_set>

#include "client/input_hook.hpp"
#include "client/upgrade_ui.hpp"
#include "client/vfx_renderer.hpp"
#include "core/magicka_core.hpp"
#include "core/upgrades.hpp"
#include "d2/d2_113c.hpp"
#include "d2/patcher.hpp"
#include "server/game_tick_hook.hpp"
#include "shared/barrier_collision.hpp"
#include "shared/cast_bridge.hpp"
#include "shared/magicka_assets.hpp"
#include "shared/net_transport.hpp"

namespace magicka::client {
namespace {

// --- Diagnostics ------------------------------------------------------------

// magicka_mod.log lives next to the host process executable.
std::string log_path() {
    char exe_path[MAX_PATH] = {};
    const DWORD len = ::GetModuleFileNameA(nullptr, exe_path, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        return "magicka_mod.log";
    }

    std::string path(exe_path, len);
    const std::size_t slash = path.find_last_of("\\/");
    if (slash == std::string::npos) {
        return "magicka_mod.log";
    }

    path.resize(slash + 1);
    path += "magicka_mod.log";
    return path;
}

void log_line(const char* format, ...) {
    static const std::string path = log_path();
    static std::mutex log_mutex;
    std::lock_guard<std::mutex> lock(log_mutex);
    std::FILE* log = std::fopen(path.c_str(), "a");
    if (log == nullptr) {
        return;
    }

    va_list args;
    va_start(args, format);
    std::vfprintf(log, format, args);
    va_end(args);
    std::fputc('\n', log);
    std::fflush(log);
    std::fclose(log);
}

// --- Verified 1.13c constants -----------------------------------------------

constexpr DWORD kPollIntervalMs = 100;

constexpr std::uint32_t kUiEscMenu = 0x09u;

// D2CLIENT_DrawGameUI (D2Client + 0x285C0) prologue:
// sub esp, 0x48; push esi; push edi
constexpr std::uint8_t kDrawGameUiPrologue[] = {0x83, 0xEC, 0x48, 0x56, 0x57};
constexpr std::size_t kDrawGameUiPrologueSize = sizeof(kDrawGameUiPrologue);

// D2CLIENT_ExitGame (D2Client + 0x42850) prologue starts with a 10-byte
// absolute "mov dword ptr [imm32], 0" (0xC7 0x05 imm32 imm32).
constexpr std::uint8_t kExitGameProloguePrefix[] = {0xC7, 0x05};
constexpr std::size_t kExitGamePrologueSize = 10;

constexpr std::size_t kMaxIcons = ElementQueue::Capacity;
constexpr unsigned kIconWidth = 24;
constexpr unsigned kIconGap = 4;
constexpr unsigned kIconRowBottomOffset = 64;
constexpr std::uint32_t kMinScreenWidth = 640;
constexpr std::uint32_t kMinScreenHeight = 480;
constexpr std::uint32_t kMaxScreenSide = 4096;

// LoadUiImage_I appends ".dc6" itself when filetype == 0.
constexpr char kElementsImagePath[] = "data\\global\\ui\\magicka\\elements";

constexpr std::size_t kTrampolineSize = 64;

using DrawGameUiFn = void(__stdcall *)(void);
using ExitGameFn = void(__fastcall *)(void);
using DeleteCellFileFn = DWORD(__stdcall *)(void*);
using DrawCellContextFn = void(__stdcall *)(const d2::v113c::CellContext*, DWORD, DWORD,
                                            DWORD, DWORD, BYTE*);

// --- Hook state -------------------------------------------------------------

std::unique_ptr<d2::patcher::MemoryPatcher> g_patcher;
std::mutex g_hook_mutex;
std::atomic<std::uintptr_t> g_hooked_base{0};

void* g_draw_trampoline = nullptr;
void* g_exit_trampoline = nullptr;

std::atomic<void*> g_elements_cell{nullptr};
std::atomic<bool> g_load_attempted{false};

std::atomic<bool> g_enabled{false};
std::atomic<bool> g_installed{false};
std::atomic<bool> g_installing{false};
std::atomic<bool> g_stop{false};
std::atomic<int> g_active_hooks{0};
HANDLE g_poll_thread = nullptr;

struct ActiveHookGuard {
    ActiveHookGuard() noexcept {
        g_active_hooks.fetch_add(1, std::memory_order_acq_rel);
    }
    ~ActiveHookGuard() noexcept {
        g_active_hooks.fetch_sub(1, std::memory_order_acq_rel);
    }
};

// --- D2 1.13c bindings ------------------------------------------------------

std::uint32_t read_u32(std::uintptr_t addr) {
    if (addr < 0x10000u) {
        return 0;
    }
    std::uint32_t value = 0;
    std::memcpy(&value, reinterpret_cast<const void*>(addr), sizeof(value));
    return value;
}

void* player_unit(const d2::v113c::Modules& modules) {
    const std::uintptr_t fn =
        d2::v113c::rva(modules.d2client, d2::v113c::d2client::GetPlayerUnit);
    if (fn == 0) {
        return nullptr;
    }
    return d2::patcher::call_stdcall<void*>(fn);
}

bool player_is_dead(void* player) {
    if (player == nullptr) {
        return false;
    }
    const std::uintptr_t address = reinterpret_cast<std::uintptr_t>(player);
    const std::uint32_t mode = read_u32(address + 0x10);
    const std::uint32_t flags = read_u32(address + 0xC4);
    return (flags & 0x10000u) != 0 || mode == 0u || mode == 0x11u;
}

bool ui_var_open(const d2::v113c::Modules& modules, std::uint32_t ui_var) {
    const std::uintptr_t table =
        d2::v113c::rva(modules.d2client, d2::v113c::d2client::UIVar_Game);
    if (table == 0 || ui_var >= d2::v113c::d2client::UIVarCount) {
        return false;
    }
    return reinterpret_cast<const volatile BOOL*>(table)[ui_var] != FALSE;
}

// D2CLIENT_LoadUiImage_I custom regcall: eax = filename, [esp+4] = filetype,
// callee cleans the stack argument (ret 4) and returns the CellFile* in eax.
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

// Drops the element CellFile so the next game triggers a fresh load.
void unload_elements(const char* reason) {
    void* cell = g_elements_cell.exchange(nullptr, std::memory_order_acq_rel);
    g_load_attempted.store(false, std::memory_order_release);
    if (cell == nullptr) {
        return;
    }
    delete_cell_file(cell);
    log_line("HudHook: unloaded elements.dc6 cell=0x%08X (%s)",
             static_cast<unsigned>(reinterpret_cast<std::uintptr_t>(cell)), reason);
}

// --- Trampolines ------------------------------------------------------------

bool fits_rel32(std::uintptr_t from, std::uintptr_t to) {
    if constexpr (sizeof(std::uintptr_t) == 4) {
        return true;
    }
    const auto delta = static_cast<std::int64_t>(to) - static_cast<std::int64_t>(from) - 5;
    return delta >= -2147483648LL && delta <= 2147483647LL;
}

void store_rel32(std::uint8_t* out, std::uintptr_t from, std::uintptr_t to) {
    const auto delta = static_cast<std::int32_t>(
        static_cast<std::int64_t>(to) - static_cast<std::int64_t>(from) - 5);
    std::memcpy(out, &delta, sizeof(delta));
}

bool verify_bytes(std::uintptr_t addr, const std::uint8_t* expected, std::size_t len) {
    if (addr == 0 || expected == nullptr) {
        return false;
    }
    return std::memcmp(reinterpret_cast<const void*>(addr), expected, len) == 0;
}

// Allocates executable memory close to `target` so the ±2 GB rel32 jump back
// lands inside the hooked function.
void* allocate_near(std::uintptr_t target) {
    SYSTEM_INFO info;
    ::GetSystemInfo(&info);
    const std::uintptr_t granularity =
        info.dwAllocationGranularity != 0 ? info.dwAllocationGranularity : 0x10000u;
    const std::uintptr_t base = target & ~(granularity - 1);

    for (std::uintptr_t step = 0; step < 0x4000000u; step += granularity) {
        if (base < step + granularity) {
            break;
        }
        void* mem = ::VirtualAlloc(reinterpret_cast<void*>(base - step), kTrampolineSize,
                                   MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (mem != nullptr) {
            return mem;
        }
    }

    return ::VirtualAlloc(nullptr, kTrampolineSize, MEM_COMMIT | MEM_RESERVE,
                          PAGE_READWRITE);
}

// Copies the overwritten prologue bytes into fresh RWX memory and appends an
// 0xE9 rel32 jump to `target + prologue_size`.
void* build_trampoline(std::uintptr_t target, std::size_t prologue_size) {
    void* mem = allocate_near(target);
    if (mem == nullptr) {
        log_line("HudHook: VirtualAlloc failed near 0x%08X error=%lu",
                 static_cast<unsigned>(target),
                 static_cast<unsigned long>(::GetLastError()));
        return nullptr;
    }

    auto* code = static_cast<std::uint8_t*>(mem);
    std::memcpy(code, reinterpret_cast<const void*>(target), prologue_size);

    const std::uintptr_t resume = target + prologue_size;
    const std::uintptr_t jump_at =
        reinterpret_cast<std::uintptr_t>(mem) + prologue_size;
    if (!fits_rel32(jump_at, resume)) {
        log_line("HudHook: rel32 jump out of range trampoline=0x%08X target=0x%08X",
                 static_cast<unsigned>(jump_at), static_cast<unsigned>(resume));
        ::VirtualFree(mem, 0, MEM_RELEASE);
        return nullptr;
    }

    code[prologue_size] = 0xE9;
    store_rel32(code + prologue_size + 1, jump_at, resume);

    DWORD old_prot = 0;
    if (!::VirtualProtect(mem, kTrampolineSize, PAGE_EXECUTE_READ, &old_prot)) {
        log_line("HudHook: VirtualProtect trampoline failed error=%lu",
                 static_cast<unsigned long>(::GetLastError()));
        ::VirtualFree(mem, 0, MEM_RELEASE);
        return nullptr;
    }
    ::FlushInstructionCache(::GetCurrentProcess(), mem, prologue_size + 5);
    return mem;
}

void release_trampolines() {
    if (g_draw_trampoline != nullptr) {
        ::VirtualFree(g_draw_trampoline, 0, MEM_RELEASE);
        g_draw_trampoline = nullptr;
    }
    if (g_exit_trampoline != nullptr) {
        ::VirtualFree(g_exit_trampoline, 0, MEM_RELEASE);
        g_exit_trampoline = nullptr;
    }
}

// --- Element icon rendering -------------------------------------------------

// Frame indices inside data\\global\\ui\\magicka\\elements.dc6.
int frame_for_element(Elements element) {
    switch (element) {
    case Elements::Water: return 0;
    case Elements::Life: return 1;
    case Elements::Shield: return 2;
    case Elements::Cold: return 3;
    case Elements::Lightning: return 4;
    case Elements::Arcane: return 5;
    case Elements::Earth: return 6; // Elements::Physical aliases Earth
    case Elements::Fire: return 7;
    case Elements::Steam: return 8;
    case Elements::Ice: return 9;
    default: return -1;
    }
}

void screen_size(const d2::v113c::Modules& modules, unsigned& width, unsigned& height) {
    width = read_u32(d2::v113c::rva(modules.d2client, d2::v113c::d2client::ScreenSizeX));
    height = read_u32(d2::v113c::rva(modules.d2client, d2::v113c::d2client::ScreenSizeY));

    if (width >= kMinScreenWidth && width <= kMaxScreenSide && height >= kMinScreenHeight &&
        height <= kMaxScreenSide) {
        return;
    }

    unsigned mode = 0;
    const std::uintptr_t fn =
        d2::v113c::ordinal(modules.d2gfx, d2::v113c::d2gfx::GetScreenSize);
    if (fn != 0) {
        mode = d2::patcher::call_stdcall<DWORD>(fn);
    }
    if (mode == 2) {
        width = 800;
        height = 600;
    } else {
        width = 640;
        height = 480;
    }
}

// Lazily loads elements.dc6 once per game; a failed load is not retried until
// the next game starts.
void ensure_elements_loaded(const d2::v113c::Modules& modules) {
    if (g_load_attempted.load(std::memory_order_acquire)) {
        return;
    }
    if (modules.d2client == 0) {
        return;
    }
    const std::uintptr_t fn =
        d2::v113c::rva(modules.d2client, d2::v113c::d2client::LoadUiImage_I);
    if (fn == 0) {
        log_line("HudHook: D2CLIENT_LoadUiImage_I unavailable");
        return;
    }

    bool expected = false;
    if (!g_load_attempted.compare_exchange_strong(expected, true,
                                                  std::memory_order_acq_rel)) {
        return;
    }

    void* cell = load_ui_image_usercall(fn, kElementsImagePath, 0);
    if (!g_enabled.load(std::memory_order_acquire)) {
        delete_cell_file(cell);
        g_load_attempted.store(false, std::memory_order_release);
        return;
    }
    g_elements_cell.store(cell, std::memory_order_release);
    if (cell == nullptr) {
        log_line("HudHook: LoadUiImage_I(\"%s\") returned null", kElementsImagePath);
    } else {
        log_line("HudHook: loaded elements.dc6 cell=0x%08X",
                 static_cast<unsigned>(reinterpret_cast<std::uintptr_t>(cell)));
    }
}

void draw_element_queue(const d2::v113c::Modules& modules) {
    const ElementQueue queue = element_queue_snapshot();
    if (queue.Empty()) {
        return;
    }

    void* cell = g_elements_cell.load(std::memory_order_acquire);
    if (cell == nullptr) {
        return;
    }

    const std::uintptr_t draw_cell_fn =
        d2::v113c::ordinal(modules.d2gfx, d2::v113c::d2gfx::DrawCellContext);
    if (draw_cell_fn == 0) {
        return;
    }

    unsigned width = 0;
    unsigned height = 0;
    screen_size(modules, width, height);

    const std::size_t count = queue.Count() < kMaxIcons ? queue.Count() : kMaxIcons;
    const unsigned total_width =
        static_cast<unsigned>(count) * kIconWidth + static_cast<unsigned>(count - 1) * kIconGap;
    const unsigned start_x = width > total_width ? (width - total_width) / 2 : 0;
    const unsigned ypos = height > kIconRowBottomOffset ? height - kIconRowBottomOffset : 0;

    // Subtle dark tray behind the icons. elements.dc6 ypos is the baseline
    // (bottom) of the 24 px icon, so the bar spans [ypos - 26, ypos + 2] and is
    // padded by 4 px horizontally around the icon row.
    const std::uintptr_t draw_rect_fn =
        d2::v113c::ordinal(modules.d2gfx, d2::v113c::d2gfx::DrawRectangle);
    if (draw_rect_fn != 0) {
        constexpr unsigned kTrayPad = 4;
        constexpr unsigned kTrayAbove = 26;
        constexpr unsigned kTrayBelow = 2;

        const unsigned left = start_x > kTrayPad ? start_x - kTrayPad : 0;
        unsigned right = start_x + total_width + kTrayPad;
        if (width != 0 && right > width) {
            right = width;
        }
        const unsigned top = ypos > kTrayAbove ? ypos - kTrayAbove : 0;
        unsigned bottom = ypos + kTrayBelow;
        if (height != 0 && bottom > height) {
            bottom = height;
        }

        if (right > left && bottom > top) {
            // Palette 0xAC (near-black) instead of 0x00 so D2GL HDText::drawSolidRect
            // does not hijack the tray into the post-sprite overlay layer over the icons.
            d2::patcher::call_stdcall<void>(
                draw_rect_fn, static_cast<int>(left), static_cast<int>(top),
                static_cast<int>(right), static_cast<int>(bottom),
                static_cast<DWORD>(0xACu), static_cast<DWORD>(1u));
        }
    }

    const auto draw_cell = reinterpret_cast<DrawCellContextFn>(draw_cell_fn);
    for (std::size_t i = 0; i < count; ++i) {
        const int frame = frame_for_element(queue.At(i));
        if (frame < 0) {
            continue;
        }

        d2::v113c::CellContext ctx;
        std::memset(&ctx, 0, sizeof(ctx));
        ctx.nCellNo = static_cast<std::uint32_t>(frame);
        ctx.pCellFile = cell;

        const unsigned xpos =
            start_x + static_cast<unsigned>(i) * (kIconWidth + kIconGap);
        draw_cell(&ctx, xpos, ypos, 0xFFFFFFFFu, 5u, nullptr);
    }
}

void wheel_to_wide(const char* src, wchar_t* dst, std::size_t capacity) {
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

int wheel_text_width(std::uintptr_t get_width_fn, const wchar_t* text) {
    if (get_width_fn == 0 || text == nullptr) {
        return 0;
    }
    DWORD w = 0;
    DWORD file_no = 0;
    (void)d2::patcher::call_fastcall<DWORD>(
        get_width_fn, const_cast<wchar_t*>(text), &w, &file_no);
    return static_cast<int>(w);
}

bool resolve_player_screen_pos(const d2::v113c::Modules& modules,
                               unsigned width, unsigned height,
                               const shared::PlayerHudSnapshot& hud,
                               int& out_x, int& out_y) {
    out_x = static_cast<int>(width / 2);
    out_y = static_cast<int>(height / 2);
    if (!hud.hasPlayerPos || modules.d2common == 0 || modules.d2client == 0) {
        return false;
    }
    const std::uintptr_t map_fn =
        d2::v113c::ordinal(modules.d2common, d2::v113c::d2common::MapToAbsScreen);
    const std::uintptr_t get_off_x =
        d2::v113c::rva(modules.d2client, d2::v113c::d2client::GetMouseXOffset);
    const std::uintptr_t get_off_y =
        d2::v113c::rva(modules.d2client, d2::v113c::d2client::GetMouseYOffset);
    if (map_fn == 0 || get_off_x == 0 || get_off_y == 0) {
        return false;
    }
    long sx = static_cast<long>(hud.playerX);
    long sy = static_cast<long>(hud.playerY);
    d2::patcher::call_stdcall<void>(map_fn, &sx, &sy);
    const int off_x = d2::patcher::call_fastcall<int>(get_off_x);
    const int off_y = d2::patcher::call_fastcall<int>(get_off_y);
    out_x = static_cast<int>(sx - static_cast<long>(off_x));
    out_y = static_cast<int>(sy - static_cast<long>(off_y));
    return true;
}

void draw_magick_bracket(std::uintptr_t draw_line_fn, int x, int top_y,
                         int bot_y, bool left_side) {
    if (draw_line_fn == 0) {
        return;
    }
    const int dir = left_side ? 1 : -1;
    // Outer bronze-gold bracket like Magicka 1's under-feet spell bar.
    d2::patcher::call_stdcall<void>(draw_line_fn, x, top_y, x, bot_y, 0x6Cu,
                                    0xFFu);
    d2::patcher::call_stdcall<void>(draw_line_fn, x - dir, top_y + 1, x - dir,
                                    bot_y - 1, 0x0Bu, 0xFFu);
    d2::patcher::call_stdcall<void>(draw_line_fn, x, top_y, x + dir * 3, top_y,
                                    0x6Cu, 0xFFu);
    d2::patcher::call_stdcall<void>(draw_line_fn, x, bot_y, x + dir * 3, bot_y,
                                    0x6Cu, 0xFFu);
}

void draw_magick_wheel(const d2::v113c::Modules& modules, unsigned width,
                       unsigned height, const shared::PlayerHudSnapshot& hud,
                       DWORD now_ms) {
    const MagickWheelSnapshot snap = magick_wheel_snapshot(now_ms);
    if (!snap.visible || width == 0 || height == 0) {
        return;
    }

    const std::uintptr_t draw_line_fn =
        d2::v113c::ordinal(modules.d2gfx, d2::v113c::d2gfx::DrawLine);
    const std::uintptr_t draw_cell_fn =
        d2::v113c::ordinal(modules.d2gfx, d2::v113c::d2gfx::DrawCellContext);
    const std::uintptr_t set_font_fn =
        d2::v113c::ordinal(modules.d2win, d2::v113c::d2win::SetTextSize);
    const std::uintptr_t get_width_fn =
        d2::v113c::ordinal(modules.d2win, d2::v113c::d2win::GetTextSize);
    const std::uintptr_t draw_text_fn =
        d2::v113c::ordinal(modules.d2win, d2::v113c::d2win::DrawText);

    if (draw_text_fn == 0 || get_width_fn == 0) {
        return;
    }

    DWORD prev_font = 0;
    bool font_saved = false;
    if (set_font_fn != 0) {
        prev_font = d2::patcher::call_fastcall<DWORD>(set_font_fn,
                                                      static_cast<DWORD>(6));
        font_saved = true;
    }

    int px = static_cast<int>(width / 2);
    int py = static_cast<int>(height / 2);
    (void)resolve_player_screen_pos(modules, width, height, hud, px, py);

    const int bar_w = static_cast<int>(kMaxIcons * kIconWidth +
                                       (kMaxIcons - 1) * kIconGap);
    if (px < bar_w / 2 + 12) px = bar_w / 2 + 12;
    if (px > static_cast<int>(width) - bar_w / 2 - 12) {
        px = static_cast<int>(width) - bar_w / 2 - 12;
    }

    int icons_bottom = py + 46;
    if (icons_bottom < 40) icons_bottom = 40;
    if (icons_bottom > static_cast<int>(height) - 44) {
        icons_bottom = static_cast<int>(height) - 44;
    }
    const int icons_top = icons_bottom - static_cast<int>(kIconWidth);

    if (snap.count <= 0) {
        const wchar_t* msg = L"No Magicks unlocked (open Skill Tree)";
        const int tw = wheel_text_width(get_width_fn, msg);
        d2::patcher::call_fastcall<void>(
            draw_text_fn, const_cast<wchar_t*>(msg), px - tw / 2,
            icons_bottom + 4, static_cast<DWORD>(4u), static_cast<DWORD>(0u));
        if (font_saved) {
            d2::patcher::call_fastcall<DWORD>(set_font_fn, prev_font);
        }
        return;
    }

    const MagickType active_magick =
        snap.items[static_cast<std::size_t>(snap.selectedIndex)];
    const MagickSequence seq = GetMagickSequence(active_magick);

    const int left_x = px - bar_w / 2;
    const int right_x = left_x + bar_w;

    // Small side brackets flanking the 5-slot recipe bar under the wizard.
    draw_magick_bracket(draw_line_fn, left_x - 5, icons_top + 3,
                        icons_bottom - 3, true);
    draw_magick_bracket(draw_line_fn, right_x + 4, icons_top + 3,
                        icons_bottom - 3, false);

    // Draw recipe element icons left-to-right; already-matched prefix slots
    // render fully opaque while remaining slots render softly translucent.
    void* cell = g_elements_cell.load(std::memory_order_acquire);
    if (cell != nullptr && draw_cell_fn != 0 && seq.length > 0) {
        const auto draw_cell = reinterpret_cast<DrawCellContextFn>(draw_cell_fn);
        const ElementQueue queue = element_queue_snapshot();
        const int strip_w = static_cast<int>(seq.length) * static_cast<int>(kIconWidth) +
                            static_cast<int>(seq.length - 1) * static_cast<int>(kIconGap);
        const int strip_x = left_x + (bar_w > strip_w ? (bar_w - strip_w) / 2 : 0);
        bool prefix_ok = true;
        for (std::size_t i = 0; i < seq.length; ++i) {
            const bool matched =
                prefix_ok && i < queue.Count() && queue.At(i) == seq.elements[i];
            if (!matched) {
                prefix_ok = false;
            }
            const int frame = frame_for_element(seq.elements[i]);
            if (frame < 0) continue;
            d2::v113c::CellContext ctx;
            std::memset(&ctx, 0, sizeof(ctx));
            ctx.nCellNo = static_cast<std::uint32_t>(frame);
            ctx.pCellFile = cell;
            const DWORD draw_mode = matched ? 5u : 1u;
            draw_cell(&ctx,
                      static_cast<DWORD>(
                          strip_x + static_cast<int>(i) *
                                        static_cast<int>(kIconWidth + kIconGap)),
                      static_cast<DWORD>(icons_bottom), 0xFFFFFFFFu, draw_mode,
                      nullptr);
        }
    }

    // White Magick name right below the icons (font 1 for crisp readability);
    // red with remaining cooldown time while the Magick is on cooldown.
    wchar_t name_w[64];
    bool name_on_cd = false;
    const std::size_t magick_idx = static_cast<std::size_t>(active_magick);
    if (magick_idx < hud.magickCooldownUntilMs.size()) {
        const std::uint32_t until = hud.magickCooldownUntilMs[magick_idx];
        const std::int32_t remain_ms =
            static_cast<std::int32_t>(until - static_cast<std::uint32_t>(now_ms));
        if (until != 0u && remain_ms > 0) {
            name_on_cd = true;
            char name_ascii[64];
            std::snprintf(name_ascii, sizeof(name_ascii), "%s (%.1fs)",
                          MagickDisplayName(active_magick),
                          static_cast<double>(remain_ms) / 1000.0);
            wheel_to_wide(name_ascii, name_w,
                          sizeof(name_w) / sizeof(name_w[0]));
        }
    }
    if (!name_on_cd) {
        wheel_to_wide(MagickDisplayName(active_magick), name_w,
                      sizeof(name_w) / sizeof(name_w[0]));
    }
    if (set_font_fn != 0) {
        (void)d2::patcher::call_fastcall<DWORD>(set_font_fn,
                                                static_cast<DWORD>(1));
    }
    const int name_w_px = wheel_text_width(get_width_fn, name_w);
    const int name_y = icons_bottom + 15;
    d2::patcher::call_fastcall<void>(
        draw_text_fn, name_w, px - name_w_px / 2, name_y,
        static_cast<DWORD>(name_on_cd ? 1u : 0u), static_cast<DWORD>(0u));

    // Compact key sequence hint (e.g. "Q-QF") subtly beneath the name.
    if (set_font_fn != 0) {
        (void)d2::patcher::call_fastcall<DWORD>(set_font_fn,
                                                static_cast<DWORD>(6));
    }
    wchar_t keys_w[64];
    wheel_to_wide(MagickRecipeKeys(active_magick), keys_w,
                  sizeof(keys_w) / sizeof(keys_w[0]));
    const int keys_w_px = wheel_text_width(get_width_fn, keys_w);
    d2::patcher::call_fastcall<void>(
        draw_text_fn, keys_w, px - keys_w_px / 2, name_y + 11,
        static_cast<DWORD>(5u), static_cast<DWORD>(0u));

    if (font_saved) {
        d2::patcher::call_fastcall<DWORD>(set_font_fn, prev_font);
    }
}

// --- Audio, weather and native gfx state overlays ---------------------------

// D2CLIENT_PlaySound_I usercall: eax = function, edx = sound id, ecx = unit
// (optional target). Three stack arguments are zero.
void play_sound_usercall(std::uintptr_t fn, std::int32_t sound_id, void* unit) {
    if (fn == 0 || sound_id <= 0) {
        return;
    }
    __asm__ __volatile__(
        "push ebx\n\t"
        "mov ebx, edx\n\t"
        "push 0\n\t"
        "push 0\n\t"
        "push 0\n\t"
        "push ecx\n\t"
        "call eax\n\t"
        "pop ebx\n\t"
        : "+a"(fn), "+c"(unit), "+d"(sound_id)
        :
        : "memory", "cc");
}

void drain_and_play_sounds(const d2::v113c::Modules& modules, void* player) {
    const std::uintptr_t play_fn =
        d2::v113c::rva(modules.d2client, d2::v113c::d2client::PlaySound_I);
    if (play_fn == 0) {
        return;
    }

    constexpr int kMaxSoundsPerFrame = 8;
    shared::SoundEvent event;
    for (int i = 0; i < kMaxSoundsPerFrame; ++i) {
        if (!shared::cast_bridge().pop_sound(event)) {
            return;
        }
        play_sound_usercall(play_fn, event.soundId,
                            event.attachToPlayer ? player : nullptr);
    }
}

// Environment Particles pool (0x11BF68) holds falling raindrops; Environment
// Splashes (RainParticlePool, 0x11BF60) is often idle during rain. Both keep
// the live particle count at pool + 0x114.
bool is_d2_raining(const d2::v113c::Modules& modules) {
    if (modules.d2client == 0) {
        return false;
    }
    const std::uintptr_t snowing_addr =
        d2::v113c::rva(modules.d2client, d2::v113c::d2client::IsSnowing);
    if (*reinterpret_cast<const volatile std::uint32_t*>(snowing_addr) != 0) {
        return false;
    }
    const std::uintptr_t pools[2] = {
        d2::v113c::rva(modules.d2client, d2::v113c::d2client::EnvParticlePool),
        d2::v113c::rva(modules.d2client, d2::v113c::d2client::RainParticlePool),
    };
    for (const std::uintptr_t pool_addr : pools) {
        if (pool_addr == 0) continue;
        void* pool = *reinterpret_cast<void* const volatile*>(pool_addr);
        if (pool == nullptr) continue;
        if (*reinterpret_cast<const volatile std::uint32_t*>(
                static_cast<const std::uint8_t*>(pool) + 0x114) > 0) {
            return true;
        }
    }
    return false;
}

// Managed native D2 state visuals, indexed by bit position.
constexpr int kManagedGfxStateCount = 11;
constexpr int kManagedGfxStateIds[kManagedGfxStateCount] = {
    1,   // FREEZE
    11,  // COLD
    13,  // BLAZE
    2,   // POISON
    30,  // ENERGYSHIELD
    14,  // BONEARMOR
    88,  // SHIVERARMOR
    151, // CYCLONEARMOR
    159, // FADE
    16,  // ENCHANT
    21,  // STUNNED
};

std::uint32_t g_applied_state_mask = 0;
void* g_last_player_unit = nullptr;

bool toggle_gfx_state(const d2::v113c::Modules& modules, void* player, int state_id,
                      bool enabled) {
    const std::uintptr_t fn =
        d2::v113c::ordinal(modules.d2common, d2::v113c::d2common::ToggleGfxState);
    if (fn == 0) {
        return false;
    }
    d2::patcher::call_stdcall<void>(fn, player, state_id, enabled ? 1 : 0);
    return true;
}

void sync_player_gfx_states(const d2::v113c::Modules& modules, void* player,
                            const shared::PlayerHudSnapshot& hud, DWORD now_ms) {
    if (player == nullptr || modules.d2common == 0) {
        return;
    }

    if (player != g_last_player_unit) {
        g_applied_state_mask = 0;
        g_last_player_unit = player;
    }

    const bool shield_alive = hud.shieldHp > 0.0f;
    const bool active[kManagedGfxStateCount] = {
        HasStatus(hud.casterState.statuses, StatusEffects::Frozen),
        HasStatus(hud.casterState.statuses, StatusEffects::Cold) &&
            !HasStatus(hud.casterState.statuses, StatusEffects::Frozen),
        false, // Native D2 BLAZE (13) is too loud; custom flames render instead.
        HasStatus(hud.casterState.statuses, StatusEffects::Poisoned),
        hud.selfShieldType == ShieldSubtype::PersonalShield && shield_alive,
        hud.selfShieldType == ShieldSubtype::StoneArmor && shield_alive,
        (hud.selfShieldType == ShieldSubtype::IceArmor ||
         hud.selfShieldType == ShieldSubtype::IcedEarthArmor) &&
            shield_alive,
        hud.wardElements != Elements::None,
        hud.invisibilityActive,
        hud.weaponImbued,
        static_cast<std::int32_t>(hud.zapFlashUntilMs - now_ms) > 0 &&
            hud.zapFlashUntilMs != 0,
    };

    for (int i = 0; i < kManagedGfxStateCount; ++i) {
        const std::uint32_t bit = 1u << static_cast<unsigned>(i);
        const bool want = active[i];
        if (want == ((g_applied_state_mask & bit) != 0)) {
            continue;
        }
        if (!toggle_gfx_state(modules, player, kManagedGfxStateIds[i], want)) {
            continue;
        }
        g_applied_state_mask =
            want ? (g_applied_state_mask | bit) : (g_applied_state_mask & ~bit);
    }
}

void clear_player_gfx_states(const d2::v113c::Modules& modules) {
    void* cur = player_unit(modules);
    if (cur != nullptr && cur == g_last_player_unit && g_applied_state_mask != 0) {
        for (int i = 0; i < kManagedGfxStateCount; ++i) {
            if ((g_applied_state_mask & (1u << static_cast<unsigned>(i))) != 0) {
                (void)toggle_gfx_state(modules, cur, kManagedGfxStateIds[i], false);
            }
        }
    }
    g_applied_state_mask = 0;
    g_last_player_unit = nullptr;
}

std::unordered_set<std::uint32_t> g_stone_tinted_monsters;
void* g_last_stone_player_unit = nullptr;

void* find_client_monster_unit(const d2::v113c::Modules& modules,
                               std::uint32_t unit_id) {
    if (modules.d2client == 0 || unit_id == 0u) {
        return nullptr;
    }
    const std::uintptr_t find_fn =
        d2::v113c::rva(modules.d2client, d2::v113c::d2client::FindClientSideUnit);
    if (find_fn == 0) {
        return nullptr;
    }
    using FindUnitFn = void*(__fastcall*)(std::uint32_t, std::uint32_t);
    return reinterpret_cast<FindUnitFn>(find_fn)(unit_id, 1u);
}

bool unit_has_state(const d2::v113c::Modules& modules, void* unit, int state_id) {
    if (unit == nullptr || modules.d2common == 0 || state_id <= 0) {
        return false;
    }
    const std::uintptr_t fn =
        d2::v113c::ordinal(modules.d2common, d2::v113c::d2common::GetUnitState);
    if (fn == 0) {
        return false;
    }
    return d2::patcher::call_stdcall<int>(fn, unit, static_cast<DWORD>(state_id)) != 0;
}

bool toggle_unit_state(const d2::v113c::Modules& modules, void* unit, int state_id,
                       bool enabled) {
    if (unit == nullptr || modules.d2common == 0 || state_id <= 0) {
        return false;
    }
    const std::uintptr_t fn =
        d2::v113c::ordinal(modules.d2common, d2::v113c::d2common::ToggleState);
    if (fn == 0) {
        return false;
    }
    d2::patcher::call_stdcall<void>(fn, unit, static_cast<DWORD>(state_id),
                                    enabled ? 1 : 0);
    return true;
}

bool client_monster_is_dead(const void* unit) {
    if (unit == nullptr) {
        return true;
    }
    const auto* bytes = static_cast<const std::uint8_t*>(unit);
    const std::uint32_t mode = *reinterpret_cast<const std::uint32_t*>(bytes + 0x10);
    const std::uint32_t flags = *reinterpret_cast<const std::uint32_t*>(bytes + 0xC4);
    return mode == 0u || mode == 12u || (flags & 0x10000u) != 0u;
}

void sync_enemy_stone_states(const d2::v113c::Modules& modules, void* player) {
    constexpr int kStateId = magicka::assets::kStateEnemyStoneArmor;
    if (kStateId <= 0 || modules.d2client == 0 || modules.d2common == 0) {
        return;
    }
    if (player != g_last_stone_player_unit) {
        g_stone_tinted_monsters.clear();
        g_last_stone_player_unit = player;
    }

    const std::vector<shared::UnitStatusVisual> units =
        shared::cast_bridge().snapshot_unit_statuses();
    std::unordered_set<std::uint32_t> active_ids;
    active_ids.reserve(units.size());

    for (const shared::UnitStatusVisual& u : units) {
        if (u.unitType == 0u || u.unitId == 0u) {
            continue;
        }
        if (u.shieldType != ShieldSubtype::StoneArmor || u.shieldHpRatio <= 0.0f) {
            continue;
        }
        void* mon = find_client_monster_unit(modules, u.unitId);
        if (mon == nullptr || client_monster_is_dead(mon)) {
            continue;
        }
        active_ids.insert(u.unitId);
        if (!unit_has_state(modules, mon, kStateId)) {
            (void)toggle_unit_state(modules, mon, kStateId, true);
        }
        g_stone_tinted_monsters.insert(u.unitId);
    }

    for (auto it = g_stone_tinted_monsters.begin();
         it != g_stone_tinted_monsters.end();) {
        if (active_ids.find(*it) != active_ids.end()) {
            ++it;
            continue;
        }
        void* mon = find_client_monster_unit(modules, *it);
        if (mon != nullptr && unit_has_state(modules, mon, kStateId)) {
            (void)toggle_unit_state(modules, mon, kStateId, false);
        }
        it = g_stone_tinted_monsters.erase(it);
    }
}

void clear_enemy_stone_states(const d2::v113c::Modules& modules) {
    constexpr int kStateId = magicka::assets::kStateEnemyStoneArmor;
    if (kStateId > 0 && modules.d2client != 0 && modules.d2common != 0) {
        for (std::uint32_t unit_id : g_stone_tinted_monsters) {
            void* mon = find_client_monster_unit(modules, unit_id);
            if (mon != nullptr && unit_has_state(modules, mon, kStateId)) {
                (void)toggle_unit_state(modules, mon, kStateId, false);
            }
        }
    }
    g_stone_tinted_monsters.clear();
    g_last_stone_player_unit = nullptr;
}

std::int32_t g_last_synced_velocity = INT32_MIN;

void sync_player_velocity(const d2::v113c::Modules& modules, void* player,
                          const shared::PlayerHudSnapshot& hud) {
    if (player == nullptr) {
        g_last_synced_velocity = INT32_MIN;
        return;
    }
    if (modules.d2common == 0 || !hud.hasTargetVelocity) {
        return;
    }
    const std::uintptr_t set_stat =
        d2::v113c::ordinal(modules.d2common, d2::v113c::d2common::SetUnitStat);
    const std::uintptr_t refresh_vel = d2::v113c::ordinal(
        modules.d2common, d2::v113c::d2common::UpdateAnimRateAndVelocity);
    if (!set_stat || !refresh_vel) {
        return;
    }
    const std::int32_t target = hud.targetVelocityPercent;
    if (target != g_last_synced_velocity) {
        d2::patcher::call_stdcall<void>(set_stat, player,
                                        static_cast<std::uint32_t>(67u), target,
                                        static_cast<std::uint32_t>(0u));
        d2::patcher::call_stdcall<void>(refresh_vel, player, "hud_hook.cpp",
                                        __LINE__);
        g_last_synced_velocity = target;
    }
}

// --- Hooks ------------------------------------------------------------------

void __stdcall draw_skill_tree_hook(void) {
    ActiveHookGuard guard;
    try {
        if (!g_enabled.load(std::memory_order_acquire)) {
            return;
        }
        const d2::v113c::Modules modules = d2::v113c::resolve_modules();
        if (modules.d2client != 0 && modules.d2gfx != 0 &&
            player_unit(modules) != nullptr && !ui_var_open(modules, kUiEscMenu)) {
            upgrade_ui::draw_skill_tree(modules);
        }
    } catch (...) {
    }
}

shared::BarrierCollisionTracker g_client_barrier_coll;
std::uint8_t g_client_barrier_act = 0u;
bool g_client_barrier_has_act = false;

std::uint8_t client_act_from_level_id(std::uint32_t levelId) noexcept {
    if (levelId == 0u || levelId <= 39u) return 0u;
    if (levelId <= 74u) return 1u;
    if (levelId <= 102u) return 2u;
    if (levelId <= 108u) return 3u;
    return 4u;
}

void sync_client_barrier_collision(const d2::v113c::Modules& modules,
                                   void* player, DWORD now_ms) {
    if (player == nullptr || modules.d2common == 0) {
        return;
    }
    using GetRoomFn = void*(__stdcall*)(void*);
    using GetLvlFn = std::uint32_t(__stdcall*)(void*);
    static HMODULE s_common = nullptr;
    static GetRoomFn s_get_room = nullptr;
    static GetLvlFn s_get_lvl = nullptr;
    HMODULE cur = reinterpret_cast<HMODULE>(modules.d2common);
    if (cur != s_common) {
        s_common = cur;
        s_get_room = reinterpret_cast<GetRoomFn>(reinterpret_cast<void*>(
            ::GetProcAddress(
                cur, MAKEINTRESOURCEA(d2::v113c::d2common::GetRoomFromUnit))));
        s_get_lvl = reinterpret_cast<GetLvlFn>(reinterpret_cast<void*>(
            ::GetProcAddress(
                cur, MAKEINTRESOURCEA(d2::v113c::d2common::GetLevelIdFromRoom))));
    }
    if (s_get_room == nullptr || s_get_lvl == nullptr) {
        return;
    }
    void* room = s_get_room(player);
    if (room == nullptr) {
        return;
    }
    const std::uint8_t actNo = client_act_from_level_id(s_get_lvl(room));
    if (g_client_barrier_has_act && actNo != g_client_barrier_act) {
        g_client_barrier_coll.clear_tracking_only();
    }
    g_client_barrier_has_act = true;
    g_client_barrier_act = actNo;

    const auto objects = shared::cast_bridge().snapshot_world_objects();
    std::vector<shared::BarrierSpec> specs;
    specs.reserve(objects.size());
    for (const auto& obj : objects) {
        if (!shared::is_solid_barrier_kind(obj.kind)) continue;
        if (obj.expiresTickMs != 0u &&
            static_cast<std::int32_t>(obj.expiresTickMs - now_ms) <= 0) {
            continue;
        }
        shared::BarrierSpec spec{};
        spec.kind = obj.kind;
        spec.actNo = actNo;
        spec.x = obj.x;
        spec.y = obj.y;
        spec.dirX = obj.dirX;
        spec.dirY = obj.dirY;
        spec.radius = obj.radius;
        specs.push_back(spec);
    }

    shared::D2RoomCollisionOps ops;
    ops.hintRooms.push_back({actNo, room});
    g_client_barrier_coll.sync(specs, ops);
}

void clear_client_barrier_tracking() {
    // Reset stamped collision bits against the live player room when possible
    // before dropping all tracking state.
    const d2::v113c::Modules modules = d2::v113c::resolve_modules();
    void* player = player_unit(modules);
    if (player != nullptr && modules.d2common != 0) {
        using GetRoomFn = void*(__stdcall*)(void*);
        using GetLvlFn = std::uint32_t(__stdcall*)(void*);
        HMODULE cur = reinterpret_cast<HMODULE>(modules.d2common);
        const GetRoomFn get_room = reinterpret_cast<GetRoomFn>(reinterpret_cast<void*>(
            ::GetProcAddress(
                cur, MAKEINTRESOURCEA(d2::v113c::d2common::GetRoomFromUnit))));
        const GetLvlFn get_lvl = reinterpret_cast<GetLvlFn>(reinterpret_cast<void*>(
            ::GetProcAddress(
                cur, MAKEINTRESOURCEA(d2::v113c::d2common::GetLevelIdFromRoom))));
        void* room = get_room != nullptr ? get_room(player) : nullptr;
        if (room != nullptr && get_lvl != nullptr) {
            const std::uint8_t actNo = client_act_from_level_id(get_lvl(room));
            shared::D2RoomCollisionOps ops;
            ops.hintRooms.push_back({actNo, room});
            const std::vector<shared::BarrierSpec> empty;
            g_client_barrier_coll.sync(empty, ops);
        }
    }
    g_client_barrier_coll.clear_tracking_only();
    g_client_barrier_has_act = false;
    g_client_barrier_act = 0u;
}

void __stdcall draw_game_ui_hook(void) {
    ActiveHookGuard guard;
    try {
        if (g_draw_trampoline != nullptr) {
            reinterpret_cast<DrawGameUiFn>(g_draw_trampoline)();
        }
        if (!g_enabled.load(std::memory_order_acquire)) {
            return;
        }

        const d2::v113c::Modules modules = d2::v113c::resolve_modules();
        if (modules.d2client == 0 || modules.d2gfx == 0) {
            return;
        }

        void* player = player_unit(modules);
        if (player == nullptr) {
            return;
        }

        const DWORD now_ms = ::GetTickCount();
        shared::cast_bridge().set_d2_weather_raining(is_d2_raining(modules));
        shared::cast_bridge().prune_expired_vfx(now_ms);

        if (ui_var_open(modules, kUiEscMenu)) {
            net::client_on_frame(modules, player, now_ms);
            sync_client_barrier_collision(modules, player, now_ms);
            return;
        }
        if (player_is_dead(player)) {
            update_live_input_from_hud();
            net::client_on_frame(modules, player, now_ms);
            sync_client_barrier_collision(modules, player, now_ms);
            drain_and_play_sounds(modules, player);
            clear_player_gfx_states(modules);
            return;
        }

        update_live_input_from_hud();
        net::client_on_frame(modules, player, now_ms);
        sync_client_barrier_collision(modules, player, now_ms);
        ensure_elements_loaded(modules);

        const shared::PlayerHudSnapshot hud = shared::cast_bridge().snapshot_hud();
        const shared::ClientInputSnapshot input = shared::cast_bridge().snapshot_client_input();

        drain_and_play_sounds(modules, player);
        sync_player_gfx_states(modules, player, hud, now_ms);
        sync_enemy_stone_states(modules, player);
        sync_player_velocity(modules, player, hud);

        unsigned width = 0;
        unsigned height = 0;
        screen_size(modules, width, height);

        const unsigned ypos = height > kIconRowBottomOffset ? height - kIconRowBottomOffset : 0;
        const unsigned queue_top_y = ypos > 28 ? ypos - 28 : 0;

        vfx::draw_world_vfx(modules, width, height, hud, input, now_ms);
        draw_element_queue(modules);
        vfx::draw_magicka_hud(modules, width, height, queue_top_y, hud, input, now_ms);
        draw_magick_wheel(modules, width, height, hud, now_ms);
    } catch (...) {
    }
}

void __fastcall exit_game_hook(void) {
    ActiveHookGuard guard;
    try {
        if (g_enabled.load(std::memory_order_acquire)) {
            clear_client_barrier_tracking();
            upgrade_ui::unload_sprites("exit game");
            const d2::v113c::Modules exit_modules = d2::v113c::resolve_modules();
            clear_player_gfx_states(exit_modules);
            clear_enemy_stone_states(exit_modules);
            g_last_synced_velocity = INT32_MIN;
            reset_input_state_on_exit();
            net::client_on_exit_game();
            magicka::server::notify_client_exit_game();
            unload_elements("exit game");
            vfx::unload_sprites("exit game");
        }

        if (g_exit_trampoline != nullptr) {
            reinterpret_cast<ExitGameFn>(g_exit_trampoline)();
        }
    } catch (...) {
    }
}

// --- Installation -----------------------------------------------------------

enum class InstallResult { Installed, Waiting, Failed };

InstallResult attempt_install() {
    std::lock_guard<std::mutex> hook_lock(g_hook_mutex);
    if (g_stop.load(std::memory_order_acquire)) {
        return InstallResult::Failed;
    }

    const d2::v113c::Modules modules = d2::v113c::resolve_modules();
    if (modules.d2client == 0 || modules.d2gfx == 0 || modules.d2cmp == 0) {
        return InstallResult::Waiting;
    }

    const std::uintptr_t draw =
        d2::v113c::rva(modules.d2client, d2::v113c::d2client::DrawGameUI);
    const std::uintptr_t exit_game =
        d2::v113c::rva(modules.d2client, d2::v113c::d2client::ExitGame);
    const std::uintptr_t skill_tree_call =
        d2::v113c::rva(modules.d2client,
                       d2::v113c::d2client::DrawSkillTreeCall);
    const std::uintptr_t skill_tree_draw =
        d2::v113c::rva(modules.d2client, d2::v113c::d2client::DrawSkillTree);

    std::int32_t skill_tree_rel32 = 0;
    const bool skill_tree_call_valid = skill_tree_call != 0 && skill_tree_draw != 0 &&
        *reinterpret_cast<const std::uint8_t*>(skill_tree_call) == 0xE8;
    if (skill_tree_call_valid) {
        std::memcpy(&skill_tree_rel32,
                    reinterpret_cast<const void*>(skill_tree_call + 1),
                    sizeof(skill_tree_rel32));
    }
    const std::uintptr_t skill_tree_target = static_cast<std::uintptr_t>(
        static_cast<std::int64_t>(skill_tree_call + 5) + skill_tree_rel32);
    if (!skill_tree_call_valid || skill_tree_target != skill_tree_draw) {
        log_line("HudHook: D2CLIENT_DrawSkillTree CALL mismatch at 0x%08X "
                 "target=0x%08X expected=0x%08X",
                 static_cast<unsigned>(skill_tree_call),
                 static_cast<unsigned>(skill_tree_target),
                 static_cast<unsigned>(skill_tree_draw));
        return InstallResult::Failed;
    }

    if (!verify_bytes(draw, kDrawGameUiPrologue, kDrawGameUiPrologueSize)) {
        log_line("HudHook: D2CLIENT_DrawGameUI prologue mismatch at 0x%08X",
                 static_cast<unsigned>(draw));
        return InstallResult::Failed;
    }
    if (!verify_bytes(exit_game, kExitGameProloguePrefix, sizeof(kExitGameProloguePrefix))) {
        log_line("HudHook: D2CLIENT_ExitGame prologue mismatch at 0x%08X",
                 static_cast<unsigned>(exit_game));
        return InstallResult::Failed;
    }

    g_draw_trampoline = build_trampoline(draw, kDrawGameUiPrologueSize);
    if (g_draw_trampoline == nullptr) {
        return InstallResult::Failed;
    }

    g_exit_trampoline = build_trampoline(exit_game, kExitGamePrologueSize);
    if (g_exit_trampoline == nullptr) {
        release_trampolines();
        return InstallResult::Failed;
    }

    if (!g_patcher) {
        g_patcher = std::make_unique<d2::patcher::MemoryPatcher>();
    }

    if (!g_patcher->write_jmp(exit_game,
                              reinterpret_cast<std::uintptr_t>(&exit_game_hook),
                              kExitGamePrologueSize - 5)) {
        log_line("HudHook: patching D2CLIENT_ExitGame failed");
        release_trampolines();
        return InstallResult::Failed;
    }

    if (!g_patcher->write_jmp(draw,
                              reinterpret_cast<std::uintptr_t>(&draw_game_ui_hook))) {
        log_line("HudHook: patching D2CLIENT_DrawGameUI failed");
        (void)g_patcher->restore_all();
        release_trampolines();
        return InstallResult::Failed;
    }

    if (!g_patcher->write_call(
            skill_tree_call,
            reinterpret_cast<std::uintptr_t>(&draw_skill_tree_hook))) {
        log_line("HudHook: patching D2CLIENT_DrawSkillTree CALL failed");
        (void)g_patcher->restore_all();
        release_trampolines();
        return InstallResult::Failed;
    }

    g_hooked_base.store(modules.d2client, std::memory_order_release);
    g_enabled.store(true, std::memory_order_release);
    g_installed.store(true, std::memory_order_release);
    log_line("HudHook: installed DrawGameUI trampoline=0x%08X ExitGame trampoline=0x%08X "
             "DrawSkillTree CALL=0x%08X",
             static_cast<unsigned>(reinterpret_cast<std::uintptr_t>(g_draw_trampoline)),
             static_cast<unsigned>(reinterpret_cast<std::uintptr_t>(g_exit_trampoline)),
             static_cast<unsigned>(skill_tree_call));
    return InstallResult::Installed;
}

// Serialises install attempts without blocking callers.
InstallResult install_once() {
    if (g_installed.load(std::memory_order_acquire)) {
        return InstallResult::Installed;
    }

    bool expected = false;
    if (!g_installing.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        return InstallResult::Waiting;
    }

    const InstallResult result = attempt_install();
    g_installing.store(false, std::memory_order_release);
    return result;
}

DWORD WINAPI poll_thread(LPVOID) {
    log_line("HudHook: D2 modules not ready, polling every %lu ms",
             static_cast<unsigned long>(kPollIntervalMs));
    while (!g_stop.load(std::memory_order_acquire)) {
        const InstallResult result = install_once();
        if (result == InstallResult::Installed) {
            return 0;
        }
        if (result == InstallResult::Failed) {
            log_line("HudHook: installation failed, polling stopped");
            return 0;
        }
        ::Sleep(kPollIntervalMs);
    }
    log_line("HudHook: polling stopped");
    return 0;
}

} // namespace

void install_hud_hook() {
    {
        std::lock_guard<std::mutex> hook_lock(g_hook_mutex);
        if (g_installed.load(std::memory_order_acquire) || g_poll_thread != nullptr) {
            return;
        }
        g_stop.store(false, std::memory_order_release);
    }

    const InstallResult result = install_once();
    if (result == InstallResult::Installed || result == InstallResult::Failed) {
        return;
    }

    std::lock_guard<std::mutex> hook_lock(g_hook_mutex);
    if (g_stop.load(std::memory_order_acquire) || g_poll_thread != nullptr) {
        return;
    }
    g_poll_thread = ::CreateThread(nullptr, 0, &poll_thread, nullptr, 0, nullptr);
    if (g_poll_thread == nullptr) {
        log_line("HudHook: CreateThread failed error=%lu",
                 static_cast<unsigned long>(::GetLastError()));
    }
}

void uninstall_hud_hook(bool process_terminating) {
    g_enabled.store(false, std::memory_order_release);
    g_stop.store(true, std::memory_order_release);

    if (process_terminating) {
        // Leak the patcher so ~MemoryPatcher never writes into a possibly
        // unloaded D2Client during DLL_PROCESS_DETACH.
        if (g_patcher) {
            g_patcher.release();
        }
        g_installed.store(false, std::memory_order_release);
        return;
    }

    HANDLE poll = nullptr;
    {
        std::lock_guard<std::mutex> hook_lock(g_hook_mutex);
        poll = g_poll_thread;
        g_poll_thread = nullptr;
    }
    if (poll != nullptr) {
        ::WaitForSingleObject(poll, 500);
        ::CloseHandle(poll);
    }

    {
        std::lock_guard<std::mutex> hook_lock(g_hook_mutex);
        if (g_patcher) {
            HMODULE hMod = nullptr;
            const bool loaded = ::GetModuleHandleExA(0, "D2Client.dll", &hMod) != 0;
            const std::uintptr_t hooked_base =
                g_hooked_base.load(std::memory_order_acquire);
            const bool matches_base =
                loaded && hMod != nullptr && hooked_base != 0 &&
                reinterpret_cast<std::uintptr_t>(hMod) == hooked_base;
            if (matches_base) {
                (void)g_patcher->restore_all();
            } else {
                g_patcher->abandon();
            }
            if (loaded && hMod != nullptr) {
                ::FreeLibrary(hMod);
            }
            g_patcher.reset();
        }
        g_hooked_base.store(0, std::memory_order_release);
    }

    for (int waited = 0;
         waited < 200 && g_active_hooks.load(std::memory_order_acquire) != 0;
         waited += 10) {
        ::Sleep(10);
    }
    if (g_active_hooks.load(std::memory_order_acquire) != 0) {
        log_line("HudHook: hooks still active after teardown wait");
    }

    clear_client_barrier_tracking();
    const d2::v113c::Modules modules = d2::v113c::resolve_modules();
    clear_player_gfx_states(modules);
    clear_enemy_stone_states(modules);
    unload_elements("uninstall");
    vfx::unload_sprites("uninstall");
    upgrade_ui::unload_sprites("uninstall");
    g_installed.store(false, std::memory_order_release);

    log_line("HudHook: uninstalled");
}

} // namespace magicka::client
