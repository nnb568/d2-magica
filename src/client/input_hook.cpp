#include "client/input_hook.hpp"

#include <windows.h>
#include <windowsx.h>

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <optional>
#include <string>

#include "client/upgrade_ui.hpp"
#include "core/upgrades.hpp"
#include "d2/d2_113c.hpp"
#include "d2/patcher.hpp"
#include "shared/cast_bridge.hpp"
#include "shared/magicka_assets.hpp"

namespace magicka::client {
namespace {

constexpr DWORD kPollIntervalMs = 50;
// Hold-to-charge saturates after this long; matches Magicka's ~1 s wind-up.
constexpr float kChargeDurationMs = 1200.0f;
// Live aiming refresh for stationary-mouse frames (~60 Hz).
constexpr DWORD kAimSyncIntervalMs = 16;

constexpr bool kEnableInputTraceLog = false;

constexpr std::uint32_t kUiInventory   = 0x01u;
constexpr std::uint32_t kUiCharacter   = 0x02u;
constexpr std::uint32_t kUiSkill       = 0x04u;
constexpr std::uint32_t kUiChatConsole = 0x05u;
constexpr std::uint32_t kUiNpcMenu     = 0x08u;
constexpr std::uint32_t kUiEscMenu     = 0x09u;
constexpr std::uint32_t kUiShop        = 0x0Cu;
constexpr std::uint32_t kUiQuest       = 0x0Fu;
constexpr std::uint32_t kUiWaypoint    = 0x14u;
constexpr std::uint32_t kUiParty       = 0x16u;
constexpr std::uint32_t kUiTrade       = 0x17u;
constexpr std::uint32_t kUiStash       = 0x19u;
constexpr std::uint32_t kUiCube        = 0x1Au;
constexpr std::uint32_t kUiMerc        = 0x24u;

ElementQueue g_queue;

// --- Magick scroll-wheel selector state -------------------------------------

constexpr DWORD kMagickWheelTimeoutMs = 4500u;
constexpr std::array<MagickType, 14> kWheelMagickOrder{{
    MagickType::Haste,
    MagickType::Grease,
    MagickType::Rain,
    MagickType::Nullify,
    MagickType::Fear,
    MagickType::Invisibility,
    MagickType::Thunderbolt,
    MagickType::Blizzard,
    MagickType::Tornado,
    MagickType::Teleport,
    MagickType::Conflagration,
    MagickType::Thunderstorm,
    MagickType::MeteorShower,
    MagickType::Vortex,
}};

bool g_wheel_visible = false;
int g_wheel_index = 0;
DWORD g_wheel_last_ms = 0;

int build_unlocked_magicks(std::array<MagickType, 34>& out) {
    const auto upgrades = magicka::shared::cast_bridge().snapshot_upgrades();
    int count = 0;
    for (MagickType m : kWheelMagickOrder) {
        if (IsMagickImplemented(m) && IsMagickUnlocked(upgrades.profile, m)) {
            out[static_cast<std::size_t>(count++)] = m;
        }
    }
    return count;
}

// --- RMB hold state ---------------------------------------------------------

bool g_charging = false;
CastType g_charge_cast_type = CastType::Force;
DWORD g_charge_start_ms = 0;
bool g_charge_sound_played = false;
bool g_channeling = false;
DWORD g_channel_start_ms = 0;
bool g_channel_seen_active = false;
bool g_rmb_swallowed = false;

DWORD g_cast_cd_until_ms = 0;
DWORD g_boost_cd_until_ms = 0;
DWORD g_last_cd_fail_sfx_ms = 0;

bool is_cd_active(std::uint32_t until_ms, DWORD now_ms) {
    return until_ms != 0u &&
           static_cast<std::int32_t>(until_ms - static_cast<std::uint32_t>(now_ms)) > 0;
}

bool cast_on_cooldown(const magicka::shared::PlayerHudSnapshot& hud, DWORD now_ms) {
    return is_cd_active(g_cast_cd_until_ms, now_ms) ||
           is_cd_active(hud.castCooldownUntilMs, now_ms);
}

void start_client_cast_cd(std::uint32_t dur_ms, DWORD now_ms) {
    if (dur_ms > 0u) {
        g_cast_cd_until_ms = now_ms + dur_ms;
    }
}

// --- Live aim mirror --------------------------------------------------------

std::int32_t g_live_target_x = 0;
std::int32_t g_live_target_y = 0;
bool g_has_live_target = false;
DWORD g_last_aim_sync_ms = 0;
std::uint32_t g_wet_lightning_reject_ms = 0;
bool g_overcharge_enabled = false;

std::atomic<HWND> g_hwnd{nullptr};
std::atomic<WNDPROC> g_original_wndproc{nullptr};
HANDLE g_poll_thread = nullptr;
std::atomic<bool> g_stop{false};
std::atomic<bool> g_disabled{false};

std::recursive_mutex g_state_mutex;
std::mutex g_hook_mutex;
std::mutex g_log_mutex;
bool g_releasing_capture = false;

// --- Diagnostics ------------------------------------------------------------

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
    if (!kEnableInputTraceLog) {
        return;
    }
    std::lock_guard<std::mutex> lock(g_log_mutex);
    static const std::string path = log_path();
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

const char* element_name(Elements element) {
    switch (element) {
    case Elements::Earth: return "Earth";
    case Elements::Water: return "Water";
    case Elements::Cold: return "Cold";
    case Elements::Fire: return "Fire";
    case Elements::Lightning: return "Lightning";
    case Elements::Arcane: return "Arcane";
    case Elements::Life: return "Life";
    case Elements::Shield: return "Shield";
    case Elements::Ice: return "Ice";
    case Elements::Steam: return "Steam";
    case Elements::Poison: return "Poison";
    case Elements::None: return "None";
    default: return "Mixed";
    }
}

const char* add_result_name(AddResultCode code) {
    switch (code) {
    case AddResultCode::Added: return "Added";
    case AddResultCode::Ignored: return "Ignored";
    case AddResultCode::SelfElectrocuted: return "SelfElectrocuted";
    case AddResultCode::SelfIgnited: return "SelfIgnited";
    default: return "Unknown";
    }
}

const char* spell_type_name(SpellType type) {
    switch (type) {
    case SpellType::Magick: return "Magick";
    case SpellType::Push: return "Push";
    case SpellType::Shield: return "Shield";
    case SpellType::Projectile: return "Projectile";
    case SpellType::Beam: return "Beam";
    case SpellType::Lightning: return "Lightning";
    case SpellType::Spray: return "Spray";
    default: return "Unknown";
    }
}

const char* cast_type_name(CastType type) {
    switch (type) {
    case CastType::Force: return "Force";
    case CastType::Area: return "Area";
    case CastType::Self: return "Self";
    case CastType::Weapon: return "Weapon";
    default: return "Unknown";
    }
}

const char* shield_subtype_name(ShieldSubtype subtype) {
    switch (subtype) {
    case ShieldSubtype::None: return "None";
    case ShieldSubtype::Disc: return "Disc";
    case ShieldSubtype::Sphere: return "Sphere";
    case ShieldSubtype::Wall: return "Wall";
    case ShieldSubtype::PersonalShield: return "PersonalShield";
    case ShieldSubtype::StoneArmor: return "StoneArmor";
    case ShieldSubtype::IceArmor: return "IceArmor";
    case ShieldSubtype::IcedEarthArmor: return "IcedEarthArmor";
    case ShieldSubtype::ElementalWard: return "ElementalWard";
    case ShieldSubtype::Mines: return "Mines";
    case ShieldSubtype::Barrier: return "Barrier";
    case ShieldSubtype::Storm: return "Storm";
    default: return "Unknown";
    }
}

std::string queue_text(const ElementQueue& queue) {
    std::string text;
    for (std::size_t i = 0; i < queue.Count(); ++i) {
        if (!text.empty()) {
            text += ',';
        }
        text += element_name(queue.At(i));
    }
    if (text.empty()) {
        text = "empty";
    }
    return text;
}

void log_queue(const char* context, const ElementQueue& queue) {
    log_line("%s: count=%u [%s]", context, static_cast<unsigned>(queue.Count()),
             queue_text(queue).c_str());
}

// --- D2 1.13c bindings ------------------------------------------------------

HWND game_hwnd() {
    const d2::v113c::Modules modules = d2::v113c::resolve_modules();
    const std::uintptr_t fn = d2::v113c::ordinal(modules.d2gfx, d2::v113c::d2gfx::GetHwnd);
    if (fn == 0) {
        return nullptr;
    }
    return d2::patcher::call_stdcall<HWND>(fn);
}

bool in_game() {
    const d2::v113c::Modules modules = d2::v113c::resolve_modules();
    const std::uintptr_t fn =
        d2::v113c::rva(modules.d2client, d2::v113c::d2client::GetPlayerUnit);
    if (fn == 0) {
        return false;
    }
    return d2::patcher::call_stdcall<void*>(fn) != nullptr;
}

bool player_is_dead() {
    const d2::v113c::Modules modules = d2::v113c::resolve_modules();
    const std::uintptr_t fn =
        d2::v113c::rva(modules.d2client, d2::v113c::d2client::GetPlayerUnit);
    if (fn == 0) {
        return false;
    }
    void* player = d2::patcher::call_stdcall<void*>(fn);
    if (player == nullptr) {
        return false;
    }
    const auto* bytes = static_cast<const std::uint8_t*>(player);
    const std::uint32_t mode = *reinterpret_cast<const volatile std::uint32_t*>(bytes + 0x10);
    const std::uint32_t flags = *reinterpret_cast<const volatile std::uint32_t*>(bytes + 0xC4);
    return (flags & 0x10000u) != 0 || mode == 0u || mode == 0x11u;
}

bool ui_var_open(std::uint32_t ui_var) {
    const d2::v113c::Modules modules = d2::v113c::resolve_modules();
    const std::uintptr_t table =
        d2::v113c::rva(modules.d2client, d2::v113c::d2client::UIVar_Game);
    if (table == 0 || ui_var >= d2::v113c::d2client::UIVarCount) {
        return false;
    }
    return reinterpret_cast<const BOOL*>(table)[ui_var] != FALSE;
}

bool keyboard_blocked() {
    return ui_var_open(kUiChatConsole) || ui_var_open(kUiEscMenu);
}

bool mouse_cast_blocked() {
    return keyboard_blocked() || ui_var_open(kUiInventory) ||
           ui_var_open(kUiCharacter) || ui_var_open(kUiSkill) ||
           ui_var_open(kUiNpcMenu) || ui_var_open(kUiShop) ||
           ui_var_open(kUiQuest) || ui_var_open(kUiWaypoint) ||
           ui_var_open(kUiParty) || ui_var_open(kUiTrade) ||
           ui_var_open(kUiStash) || ui_var_open(kUiCube) ||
           ui_var_open(kUiMerc);
}

bool mouse_over_d2_bottom_hud() {
    const d2::v113c::Modules modules = d2::v113c::resolve_modules();
    if (modules.d2client == 0) {
        return false;
    }
    const std::uintptr_t mouse_y_addr =
        d2::v113c::rva(modules.d2client, d2::v113c::d2client::MouseY);
    const std::uintptr_t screen_h_addr =
        d2::v113c::rva(modules.d2client, d2::v113c::d2client::ScreenSizeY);
    if (mouse_y_addr == 0 || screen_h_addr == 0) {
        return false;
    }
    const DWORD mouse_y =
        *reinterpret_cast<const volatile DWORD*>(mouse_y_addr);
    DWORD screen_h =
        *reinterpret_cast<const volatile DWORD*>(screen_h_addr);
    if (screen_h < 480u || screen_h > 2160u) {
        screen_h = 600u;
    }
    // Bottom 48px D2 HUD strip (belt potion slots, skill buttons, orbs).
    return mouse_y + 48u >= screen_h;
}

bool resolve_cursor_world_coords(std::int32_t& out_x, std::int32_t& out_y) {
    const d2::v113c::Modules modules = d2::v113c::resolve_modules();
    if (modules.d2client == 0 || modules.d2common == 0) {
        return false;
    }

    const std::uintptr_t mouse_x_addr =
        d2::v113c::rva(modules.d2client, d2::v113c::d2client::MouseX);
    const std::uintptr_t mouse_y_addr =
        d2::v113c::rva(modules.d2client, d2::v113c::d2client::MouseY);
    if (mouse_x_addr == 0 || mouse_y_addr == 0) {
        return false;
    }

    const DWORD mouse_x = *reinterpret_cast<const DWORD*>(mouse_x_addr);
    const DWORD mouse_y = *reinterpret_cast<const DWORD*>(mouse_y_addr);

    const std::uintptr_t offset_x_fn =
        d2::v113c::rva(modules.d2client, d2::v113c::d2client::GetMouseXOffset);
    const std::uintptr_t offset_y_fn =
        d2::v113c::rva(modules.d2client, d2::v113c::d2client::GetMouseYOffset);
    if (offset_x_fn == 0 || offset_y_fn == 0) {
        return false;
    }

    const int off_x = d2::patcher::call_fastcall<int>(offset_x_fn);
    const int off_y = d2::patcher::call_fastcall<int>(offset_y_fn);

    long map_x = static_cast<long>(mouse_x) + off_x;
    long map_y = static_cast<long>(mouse_y) + off_y;

    const std::uintptr_t to_map = d2::v113c::ordinal(
        modules.d2common, d2::v113c::d2common::AbsScreenToMap);
    if (to_map == 0) {
        return false;
    }
    d2::patcher::call_stdcall<void>(to_map, &map_x, &map_y);

    out_x = static_cast<std::int32_t>(map_x);
    out_y = static_cast<std::int32_t>(map_y);
    return true;
}

// --- Shared client input mirror ---------------------------------------------

float clamp01(float value) {
    if (value < 0.0f) {
        return 0.0f;
    }
    if (value > 1.0f) {
        return 1.0f;
    }
    return value;
}

constexpr std::int32_t ui_sound_for_element(Elements element) noexcept {
    switch (element) {
    case Elements::Water: return magicka::assets::kSfxUiWater;
    case Elements::Life: return magicka::assets::kSfxUiLife;
    case Elements::Shield: return magicka::assets::kSfxUiShield;
    case Elements::Cold: return magicka::assets::kSfxUiCold;
    case Elements::Lightning: return magicka::assets::kSfxUiLightning;
    case Elements::Arcane: return magicka::assets::kSfxUiArcane;
    case Elements::Earth: return magicka::assets::kSfxUiEarth;
    case Elements::Fire: return magicka::assets::kSfxUiFire;
    default: return 0;
    }
}

// Publishes the whole client-side mirror; d2WeatherRaining is preserved inside
// CastBridge::set_client_input, and the wet-lightning timestamp is replayed so
// later publishes never clear the HUD flash.
void publish_client_input() {
    magicka::shared::ClientInputSnapshot snapshot;
    snapshot.liveTargetX = g_live_target_x;
    snapshot.liveTargetY = g_live_target_y;
    snapshot.hasLiveTarget = g_has_live_target;
    snapshot.queueCount = static_cast<std::uint8_t>(g_queue.Count());
    snapshot.queueElements = g_queue.Combined();
    snapshot.charging = g_charging;
    snapshot.chargeProgress = current_charge_progress();
    if (!g_queue.Empty()) {
        const std::optional<MagickType> magick = TryMatchMagick(g_queue);
        if (magick.has_value() && IsMagickUnlocked(
                                      magicka::shared::cast_bridge()
                                          .snapshot_upgrades().profile,
                                      *magick)) {
            snapshot.matchedMagick = magick;
        }
    }
    snapshot.wetLightningRejectMs = g_wet_lightning_reject_ms;
    snapshot.overchargeEnabled = g_overcharge_enabled;
    magicka::shared::cast_bridge().set_client_input(snapshot);
}

bool sync_live_target(bool force) {
    const DWORD now = ::GetTickCount();
    if (!force && static_cast<DWORD>(now - g_last_aim_sync_ms) < kAimSyncIntervalMs) {
        return false;
    }
    g_last_aim_sync_ms = now;

    std::int32_t target_x = 0;
    std::int32_t target_y = 0;
    if (resolve_cursor_world_coords(target_x, target_y)) {
        g_live_target_x = target_x;
        g_live_target_y = target_y;
        g_has_live_target = true;
    } else {
        g_has_live_target = false;
    }
    return true;
}

bool push_cast_command(magicka::shared::CommandKind kind,
                       const SpellBlueprint& spell,
                       const std::optional<MagickType>& magick,
                       const char* source) {
    std::int32_t target_x = 0;
    std::int32_t target_y = 0;
    const bool has_target = resolve_cursor_world_coords(target_x, target_y);
    if (has_target) {
        g_live_target_x = target_x;
        g_live_target_y = target_y;
        g_has_live_target = true;
    }

    magicka::shared::CastCommand command{spell, magick, target_x, target_y,
                                         has_target, kind};
    if (kind == magicka::shared::CommandKind::CastSpell ||
        kind == magicka::shared::CommandKind::StartChannel ||
        kind == magicka::shared::CommandKind::ImbueWeapon) {
        const std::size_t slot_count =
            std::min<std::size_t>(g_queue.Count(), ElementQueue::Capacity);
        command.queueCount = static_cast<std::uint8_t>(slot_count);
        for (std::size_t i = 0; i < slot_count; ++i) {
            command.queueSlots[i] = g_queue.At(i);
        }
    }
    const bool enqueued = magicka::shared::cast_bridge().push_cast(command);
    log_line("CastBridge: source=%s kind=%u target=(%d,%d) hasTarget=%d "
             "enqueued=%d",
             source, static_cast<unsigned>(kind), static_cast<int>(target_x),
             static_cast<int>(target_y), has_target ? 1 : 0,
             enqueued ? 1 : 0);
    return enqueued;
}

void release_capture_safe() {
    const HWND hwnd = g_hwnd.load(std::memory_order_acquire);
    if (hwnd == nullptr) {
        return;
    }
    DWORD pid = 0;
    const DWORD owner_tid = ::GetWindowThreadProcessId(hwnd, &pid);
    if (owner_tid == 0 || owner_tid != ::GetCurrentThreadId()) {
        return;
    }
    g_releasing_capture = true;
    ::ReleaseCapture();
    g_releasing_capture = false;
}

void cancel_active_cast(bool send_stop_channel) {
    const bool was_active = g_channeling || g_charging;
    if (g_channeling) {
        if (send_stop_channel) {
            push_cast_command(magicka::shared::CommandKind::StopChannel,
                              SpellBlueprint{}, std::nullopt, "cancel channel");
        }
        g_channeling = false;
        g_channel_start_ms = 0;
        g_channel_seen_active = false;
        log_line("Channel cancelled");
    }
    if (g_charging) {
        g_charging = false;
        g_charge_start_ms = 0;
        g_charge_sound_played = false;
        log_line("Charge cancelled");
    }
    g_rmb_swallowed = false;
    if (was_active) {
        release_capture_safe();
    }
}

// --- Input handling ---------------------------------------------------------

bool element_for_key(WPARAM vk, Elements& element) {
    switch (vk) {
    case 'Q': element = Elements::Water; return true;
    case 'W': element = Elements::Life; return true;
    case 'E': element = Elements::Shield; return true;
    case 'R': element = Elements::Cold; return true;
    case 'A': element = Elements::Lightning; return true;
    case 'S': element = Elements::Arcane; return true;
    case 'D': element = Elements::Earth; return true;
    case 'F': element = Elements::Fire; return true;
    default: return false;
    }
}

void log_spell(const char* source, const SpellBlueprint& spell, CastType cast_type) {
    unsigned elements = 0;
    for (unsigned count : spell.elementCounts) {
        elements += count;
    }
    log_line("EvaluateSpell[%s]: castType=%s spellType=%s shieldSubtype=%s damage=%.1f "
             "elements=%u projectiles=%u mines=%u",
             source, cast_type_name(cast_type), spell_type_name(spell.type),
             shield_subtype_name(spell.shieldSubtype), static_cast<double>(spell.damage),
             elements, spell.projectileCount, spell.mineCount);
}

bool is_shift_down(WPARAM wparam) {
    if ((wparam & MK_SHIFT) != 0) {
        return true;
    }
    return (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
}

void resolve_ui_mouse_coords(LPARAM lparam, int& mx, int& my) {
    mx = GET_X_LPARAM(lparam);
    my = GET_Y_LPARAM(lparam);
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);

LRESULT wnd_proc_impl(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam,
                      WNDPROC orig) {
    const bool is_mouse_msg =
        (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK ||
         msg == WM_LBUTTONUP || msg == WM_RBUTTONDOWN ||
         msg == WM_RBUTTONDBLCLK || msg == WM_RBUTTONUP ||
         msg == WM_MBUTTONDOWN || msg == WM_MBUTTONDBLCLK ||
         msg == WM_MBUTTONUP || msg == WM_MOUSEMOVE ||
         msg == WM_MOUSEWHEEL);
    const bool is_focus_msg = (msg == WM_KILLFOCUS || msg == WM_CAPTURECHANGED ||
                               msg == WM_ACTIVATEAPP || msg == WM_CANCELMODE);

    if (msg != WM_KEYDOWN && !is_mouse_msg && !is_focus_msg) {
        return ::CallWindowProcA(orig, hwnd, msg, wparam, lparam);
    }
    if (!in_game() || player_is_dead()) {
        g_wheel_visible = false;
        if (g_charging || g_channeling || !g_queue.Empty()) {
            if (g_charging || g_channeling) {
                cancel_active_cast(false);
            }
            g_queue.Clear();
            publish_client_input();
        }
        return ::CallWindowProcA(orig, hwnd, msg, wparam, lparam);
    }

    if (is_focus_msg) {
        if (msg == WM_CAPTURECHANGED && g_releasing_capture) {
            return ::CallWindowProcA(orig, hwnd, msg, wparam, lparam);
        }
        g_wheel_visible = false;
        if (g_charging || g_channeling) {
            cancel_active_cast(true);
            publish_client_input();
        }
        return ::CallWindowProcA(orig, hwnd, msg, wparam, lparam);
    }

    if (msg == WM_MOUSEWHEEL) {
        if (!mouse_cast_blocked() && !upgrade_ui::is_open()) {
            const short delta = GET_WHEEL_DELTA_WPARAM(wparam);
            if (delta != 0) {
                std::array<MagickType, 34> items{};
                const int count = build_unlocked_magicks(items);
                if (count == 0) {
                    g_wheel_visible = false;
                    return ::CallWindowProcA(orig, hwnd, msg, wparam, lparam);
                }
                const DWORD now_ms = ::GetTickCount();
                const bool was_visible =
                    g_wheel_visible &&
                    static_cast<std::int32_t>(now_ms - g_wheel_last_ms) <
                        static_cast<std::int32_t>(kMagickWheelTimeoutMs);
                if (!was_visible) {
                    if (g_wheel_index < 0 || g_wheel_index >= count) {
                        g_wheel_index = 0;
                    }
                } else {
                    const int step = (delta > 0) ? -1 : 1;
                    g_wheel_index = (g_wheel_index + step + count) % count;
                }
                g_wheel_visible = true;
                g_wheel_last_ms = now_ms;
                return 0;
            }
        }
        return ::CallWindowProcA(orig, hwnd, msg, wparam, lparam);
    }

    if (msg == WM_KEYDOWN) {
        const bool ctrl_down = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
        const bool alt_down = (::GetKeyState(VK_MENU) & 0x8000) != 0;
        const bool repeat = (lparam & (1L << 30)) != 0;
        if (!keyboard_blocked() && !ctrl_down && !alt_down) {
            if (!repeat) {
                if (upgrade_ui::handle_keydown(wparam)) {
                    if (upgrade_ui::is_open() && (g_charging || g_channeling)) {
                        cancel_active_cast(true);
                        publish_client_input();
                    }
                    return 0;
                }
            } else if (wparam == 'K' || wparam == 'k' ||
                       ((wparam >= '1' && wparam <= '3') && upgrade_ui::is_open())) {
                return 0;
            }
        }

        if (wparam == VK_ESCAPE) {
            g_wheel_visible = false;
            if (g_charging || g_channeling) {
                cancel_active_cast(true);
                publish_client_input();
            }
            return ::CallWindowProcA(orig, hwnd, msg, wparam, lparam);
        }

        if (!ctrl_down && !alt_down && !keyboard_blocked()) {
            if (wparam == 'V' || wparam == 'v') {
                if (!repeat) {
                    g_overcharge_enabled = !g_overcharge_enabled;
                    magicka::shared::cast_bridge().push_sound(
                        {g_overcharge_enabled ? magicka::assets::kSfxUiArcane
                                              : magicka::assets::kSfxUiShield,
                         false});
                    publish_client_input();
                }
                return 0;
            }
            Elements element = Elements::None;
            if (element_for_key(wparam, element)) {
                if (g_charging) {
                    return 0;
                }
                if (!repeat) {
                    // Never use a cached CasterState: the server owns the live
                    // Wet/Greased status and mirrors it through the HUD.
                    const magicka::shared::PlayerHudSnapshot hud =
                        magicka::shared::cast_bridge().snapshot_hud();
                    CasterState caster = hud.casterState;
                    const AddResult res = g_queue.TryAddToQueue(element, &caster);
                    log_line("TryAddToQueue: element=%s result=%s rawDamage=%.1f",
                             element_name(element), add_result_name(res.code),
                             static_cast<double>(res.rawDamage));

                    if (res.code == AddResultCode::SelfElectrocuted) {
                        // Wet + Lightning: the element is rejected, the player
                        // shocks themselves instead.
                        g_wet_lightning_reject_ms = ::GetTickCount();
                        push_cast_command(
                            magicka::shared::CommandKind::SelfElectrocute,
                            SpellBlueprint{}, std::nullopt,
                            "Wet+Lightning self electrocute");
                        log_line("Wet+Lightning: lightning NOT queued, "
                                 "self electrocution pushed");
                        log_queue("Queue after reject", g_queue);
                        publish_client_input();
                        return 0;
                    }

                    if (res.code == AddResultCode::SelfIgnited) {
                        push_cast_command(
                            magicka::shared::CommandKind::SelfIgnite,
                            SpellBlueprint{}, std::nullopt,
                            "Greased+Fire self ignite");
                        log_line("Greased+Fire: self ignite pushed");
                        log_queue("Queue after reject", g_queue);
                        publish_client_input();
                        return 0;
                    }

                    if (res.ElementAdded()) {
                        if (g_wheel_visible) {
                            g_wheel_last_ms = ::GetTickCount();
                        }
                        const std::int32_t chime = ui_sound_for_element(element);
                        if (chime != 0) {
                            magicka::shared::cast_bridge().push_sound(
                                {chime, false});
                        }
                    }

                    log_queue("Queue after add", g_queue);
                    publish_client_input();
                }
                return 0;
            }

            if (wparam == VK_SPACE) {
                if (g_charging) {
                    cancel_active_cast(true);
                    publish_client_input();
                    return 0;
                }
                if (mouse_cast_blocked() || upgrade_ui::is_open()) {
                    return ::CallWindowProcA(orig, hwnd, msg, wparam, lparam);
                }
                if (repeat) {
                    return 0;
                }

                const magicka::shared::PlayerHudSnapshot hud =
                    magicka::shared::cast_bridge().snapshot_hud();

                if (!g_queue.Empty()) {
                    const DWORD now = ::GetTickCount();
                    if (cast_on_cooldown(hud, now)) {
                        return 0;
                    }
                    log_queue("TryMatchMagick queue", g_queue);
                    const std::optional<MagickType> magick = TryMatchMagick(g_queue);
                    const magicka::shared::UpgradeSnapshot upgrades =
                        magicka::shared::cast_bridge().snapshot_upgrades();
                    if (magick.has_value() &&
                        IsMagickUnlocked(upgrades.profile, *magick)) {
                        const std::size_t magick_idx =
                            static_cast<std::size_t>(*magick);
                        if (magick_idx < hud.magickCooldownUntilMs.size() &&
                            is_cd_active(hud.magickCooldownUntilMs[magick_idx], now)) {
                            if (g_last_cd_fail_sfx_ms == 0 ||
                                static_cast<std::int32_t>(now - g_last_cd_fail_sfx_ms) >= 350) {
                                g_last_cd_fail_sfx_ms = now;
                                magicka::shared::cast_bridge().push_sound(
                                    {magicka::assets::kSfxMagickFail, false});
                            }
                            return 0;
                        }
                        log_line("TryMatchMagick: matched magick=%u",
                                 static_cast<unsigned>(*magick));

                        SpellBlueprint spell{};
                        spell.type = SpellType::Magick;
                        spell.castType = CastType::Force;

                        push_cast_command(
                            magicka::shared::CommandKind::CastSpell, spell, magick,
                            "Magick");
                        start_client_cast_cd(MagickCastCooldownMs(*magick, upgrades.gear),
                                             now);
                        g_queue.Clear();
                        g_wheel_visible = false;
                        log_queue("Queue after magick", g_queue);
                    } else {
                        if (magick.has_value()) {
                            log_line("TryMatchMagick: locked magick=%u",
                                     static_cast<unsigned>(*magick));
                        }
                        log_line("TryMatchMagick: no match, fail sound");
                        magicka::shared::cast_bridge().push_sound(
                            {magicka::assets::kSfxMagickFail, false});
                    }
                    publish_client_input();
                    return 0;
                }

                // Empty queue: Space boosts a live personal shield or nearby
                // world shield (Sphere / Disc), otherwise it stays a normal D2
                // binding (panel close).
                bool has_nearby_world_shield = false;
                if (hud.hasPlayerPos) {
                    const auto objects =
                        magicka::shared::cast_bridge().snapshot_world_objects();
                    for (const auto& obj : objects) {
                        if (obj.kind != magicka::shared::WorldObjectKind::ShieldSphere &&
                            obj.kind != magicka::shared::WorldObjectKind::ShieldDisc) {
                            continue;
                        }
                        const float dx = static_cast<float>(hud.playerX - obj.x);
                        const float dy = static_cast<float>(hud.playerY - obj.y);
                        if (dx * dx + dy * dy <= 14.0f * 14.0f) {
                            has_nearby_world_shield = true;
                            break;
                        }
                    }
                }
                if (hud.selfShieldType == ShieldSubtype::PersonalShield ||
                    has_nearby_world_shield) {
                    const DWORD now = ::GetTickCount();
                    if (is_cd_active(g_boost_cd_until_ms, now)) {
                        return 0;
                    }
                    SpellBlueprint spell{};
                    spell.type = SpellType::Shield;
                    spell.castType = CastType::Self;
                    push_cast_command(
                        magicka::shared::CommandKind::BoostShield, spell,
                        std::nullopt, "Space shield boost");
                    g_boost_cd_until_ms = now + ShieldBoostCooldownMs();
                    publish_client_input();
                    return 0;
                }
                return ::CallWindowProcA(orig, hwnd, msg, wparam, lparam);
            }

            if (wparam == 'X') {
                if (!repeat) {
                    log_queue("Clear queue (X)", g_queue);
                    cancel_active_cast(true);
                    g_queue.Clear();
                    log_queue("Queue after clear", g_queue);
                    publish_client_input();
                }
                return 0;
            }
        }
    }

    const bool upgrade_ui_mouse_msg =
        msg == WM_MOUSEMOVE || msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK ||
        msg == WM_LBUTTONUP || msg == WM_RBUTTONDOWN || msg == WM_RBUTTONDBLCLK ||
        msg == WM_RBUTTONUP || msg == WM_MBUTTONDOWN || msg == WM_MBUTTONDBLCLK ||
        msg == WM_MBUTTONUP;
    if (upgrade_ui_mouse_msg && !keyboard_blocked()) {
        int mx = 0;
        int my = 0;
        resolve_ui_mouse_coords(lparam, mx, my);
        const bool handled = upgrade_ui::handle_mouse(msg, mx, my);
        if (handled && msg != WM_MOUSEMOVE) {
            const bool button_down =
                msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK ||
                msg == WM_RBUTTONDOWN || msg == WM_RBUTTONDBLCLK ||
                msg == WM_MBUTTONDOWN || msg == WM_MBUTTONDBLCLK;
            if (button_down && (g_charging || g_channeling)) {
                cancel_active_cast(true);
                publish_client_input();
            }
            return 0;
        }
    }

    if (msg == WM_MOUSEMOVE) {
        const bool active = g_charging || g_channeling;
        sync_live_target(active);
        publish_client_input();
        return ::CallWindowProcA(orig, hwnd, msg, wparam, lparam);
    }

    if (is_mouse_msg && mouse_cast_blocked()) {
        if (g_charging || g_channeling) {
            cancel_active_cast(true);
            publish_client_input();
        }
        return ::CallWindowProcA(orig, hwnd, msg, wparam, lparam);
    }

    if (msg == WM_RBUTTONUP) {
        if (g_charging) {
            const DWORD now = ::GetTickCount();
            const DWORD elapsed = now - g_charge_start_ms;
            const float charge_scale = std::clamp(
                magicka::shared::cast_bridge().snapshot_upgrades().chargeTimeScale,
                0.35f, 1.0f);
            const float charge =
                clamp01(static_cast<float>(elapsed) /
                        (kChargeDurationMs * charge_scale));

            const magicka::shared::PlayerHudSnapshot hud =
                magicka::shared::cast_bridge().snapshot_hud();
            CasterState caster = hud.casterState;
            const SpellBlueprint spell =
                EvaluateSpell(g_queue, g_charge_cast_type, caster, charge);
            log_spell("RMB release", spell, g_charge_cast_type);
            log_line("Charge release: elapsed=%lu ms charge=%.3f",
                     static_cast<unsigned long>(elapsed),
                     static_cast<double>(charge));

            const magicka::shared::UpgradeSnapshot upgrades =
                magicka::shared::cast_bridge().snapshot_upgrades();
            push_cast_command(magicka::shared::CommandKind::CastSpell, spell,
                              std::nullopt, "RMB charged cast");
            start_client_cast_cd(
                SpellCastCooldownMs(spell.type, g_charge_cast_type, upgrades.gear),
                now);
            g_queue.Clear();
            g_charging = false;
            g_charge_start_ms = 0;
            g_charge_sound_played = false;
            g_rmb_swallowed = false;
            release_capture_safe();
            log_queue("Queue after cast", g_queue);
            publish_client_input();
            return 0;
        }

        if (g_channeling) {
            const DWORD now = ::GetTickCount();
            const magicka::shared::UpgradeSnapshot upgrades =
                magicka::shared::cast_bridge().snapshot_upgrades();
            push_cast_command(magicka::shared::CommandKind::StopChannel,
                              SpellBlueprint{}, std::nullopt, "RMB stop channel");
            start_client_cast_cd(
                SpellCastCooldownMs(SpellType::Beam, CastType::Force, upgrades.gear),
                now);
            g_channeling = false;
            g_channel_start_ms = 0;
            g_channel_seen_active = false;
            g_rmb_swallowed = false;
            release_capture_safe();
            publish_client_input();
            return 0;
        }

        if (g_rmb_swallowed) {
            g_rmb_swallowed = false;
            return 0;
        }

        return ::CallWindowProcA(orig, hwnd, msg, wparam, lparam);
    }

    if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK) {
        const bool shift = is_shift_down(wparam);
        const magicka::shared::PlayerHudSnapshot hud =
            magicka::shared::cast_bridge().snapshot_hud();
        const DWORD now = ::GetTickCount();
        const magicka::shared::UpgradeSnapshot upgrades =
            magicka::shared::cast_bridge().snapshot_upgrades();

        // Step 1: Shift+LMB with a queued element imbues the current weapon.
        if (shift && !g_queue.Empty()) {
            if (cast_on_cooldown(hud, now)) {
                return 0;
            }
            CasterState caster = hud.casterState;
            const SpellBlueprint spell =
                EvaluateSpell(g_queue, CastType::Weapon, caster, 1.0f);
            log_spell("Shift+LMB imbue", spell, CastType::Weapon);
            push_cast_command(magicka::shared::CommandKind::ImbueWeapon, spell,
                              std::nullopt, "Shift+LMB imbue");
            start_client_cast_cd(WeaponImbueCooldownMs(upgrades.gear), now);
            g_queue.Clear();
            log_queue("Queue after imbue", g_queue);
            publish_client_input();
            return 0;
        }

        // Step 2: Shift+LMB with an empty queue unleashes the stored imbue.
        if (shift && g_queue.Empty() && hud.weaponImbued) {
            if (cast_on_cooldown(hud, now)) {
                return 0;
            }
            push_cast_command(magicka::shared::CommandKind::UnleashWeapon,
                              SpellBlueprint{}, std::nullopt,
                              "Shift+LMB unleash");
            start_client_cast_cd(
                SpellCastCooldownMs(SpellType::Projectile, CastType::Weapon,
                                    upgrades.gear),
                now);
            publish_client_input();
            return 0;
        }

        return ::CallWindowProcA(orig, hwnd, msg, wparam, lparam);
    }

    if (msg == WM_RBUTTONDOWN || msg == WM_RBUTTONDBLCLK) {
        if (g_charging || g_channeling) {
            cancel_active_cast(true);
            publish_client_input();
        }
        const bool shift = is_shift_down(wparam);
        const CastType cast_type = shift ? CastType::Area : CastType::Force;
        const magicka::shared::PlayerHudSnapshot hud =
            magicka::shared::cast_bridge().snapshot_hud();
        const DWORD now = ::GetTickCount();

        if (g_queue.Empty() && !shift && mouse_over_d2_bottom_hud()) {
            // Allow plain RMB on the bottom D2 HUD strip (e.g. belt potions).
            // Never pass world RMB to D2 so RMB cannot initiate walking.
            g_rmb_swallowed = false;
            return ::CallWindowProcA(orig, hwnd, msg, wparam, lparam);
        }
        if (cast_on_cooldown(hud, now)) {
            g_rmb_swallowed = true;
            return 0;
        }
        if (g_queue.Empty()) {
            // Empty queue RMB casts Force Push (plain RMB) or Area Push
            // (Shift+RMB), matching Magicka 1; never walks.
            g_charging = true;
            g_charge_cast_type = cast_type;
            g_charge_start_ms = ::GetTickCount();
            g_charge_sound_played = false;
            g_rmb_swallowed = true;
            ::SetCapture(hwnd);
            log_line("Charge start: %s empty queue (%s Push)",
                     shift ? "Shift+RMB" : "RMB",
                     shift ? "Area" : "Force");
            publish_client_input();
            return 0;
        }

        CasterState caster = hud.casterState;
        const SpellBlueprint preview =
            EvaluateSpell(g_queue, cast_type, caster, 0.0f);
        log_spell("RMB preview", preview, cast_type);

        if (RequiresCharge(preview.type, cast_type)) {
            g_charging = true;
            g_charge_cast_type = cast_type;
            g_charge_start_ms = ::GetTickCount();
            g_charge_sound_played = false;
            g_rmb_swallowed = true;
            ::SetCapture(hwnd);
            log_line("Charge start: %s", cast_type_name(cast_type));
            publish_client_input();
            return 0;
        }

        if (IsChanneled(preview.type, cast_type)) {
            push_cast_command(magicka::shared::CommandKind::StartChannel,
                              preview, std::nullopt,
                              shift ? "Shift+RMB start channel"
                                    : "RMB start channel");
            g_queue.Clear();
            g_channeling = true;
            g_channel_start_ms = ::GetTickCount();
            g_channel_seen_active = false;
            g_rmb_swallowed = true;
            ::SetCapture(hwnd);
            log_queue("Queue after channel start", g_queue);
            publish_client_input();
            return 0;
        }

        const SpellBlueprint spell =
            EvaluateSpell(g_queue, cast_type, caster, 1.0f);
        log_spell("RMB cast", spell, cast_type);
        const magicka::shared::UpgradeSnapshot upgrades =
            magicka::shared::cast_bridge().snapshot_upgrades();
        push_cast_command(magicka::shared::CommandKind::CastSpell, spell,
                          std::nullopt,
                          shift ? "Shift+RMB" : "RMB");
        start_client_cast_cd(
            SpellCastCooldownMs(spell.type, cast_type, upgrades.gear), now);
        g_queue.Clear();
        g_rmb_swallowed = true;
        log_queue("Queue after cast", g_queue);
        publish_client_input();
        return 0;
    }

    if (msg == WM_MBUTTONDOWN || msg == WM_MBUTTONDBLCLK) {
        const bool was_active = g_charging || g_channeling;
        if (g_channeling) {
            push_cast_command(magicka::shared::CommandKind::StopChannel,
                              SpellBlueprint{}, std::nullopt,
                              "MMB stop channel");
            g_channeling = false;
            g_channel_start_ms = 0;
            g_channel_seen_active = false;
        }
        g_charging = false;
        g_charge_start_ms = 0;
        g_charge_sound_played = false;
        if (was_active) {
            release_capture_safe();
        }

        if (g_queue.Empty()) {
            publish_client_input();
            return ::CallWindowProcA(orig, hwnd, msg, wparam, lparam);
        }

        const DWORD now = ::GetTickCount();
        const magicka::shared::PlayerHudSnapshot hud =
            magicka::shared::cast_bridge().snapshot_hud();
        if (!HasStatus(hud.casterState.statuses, StatusEffects::Frozen) &&
            cast_on_cooldown(hud, now)) {
            return 0;
        }
        CasterState caster = hud.casterState;
        const SpellBlueprint spell =
            EvaluateSpell(g_queue, CastType::Self, caster, 1.0f);
        log_spell("MMB self", spell, CastType::Self);
        const magicka::shared::UpgradeSnapshot upgrades =
            magicka::shared::cast_bridge().snapshot_upgrades();
        push_cast_command(magicka::shared::CommandKind::CastSpell, spell,
                          std::nullopt, "MMB self");
        start_client_cast_cd(
            SpellCastCooldownMs(spell.type, CastType::Self, upgrades.gear), now);
        g_queue.Clear();
        log_queue("Queue after self cast", g_queue);
        publish_client_input();
        return 0;
    }

    return ::CallWindowProcA(orig, hwnd, msg, wparam, lparam);
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (g_disabled.load(std::memory_order_acquire)) {
        const WNDPROC orig = g_original_wndproc.load(std::memory_order_acquire);
        return orig != nullptr
                   ? ::CallWindowProcA(orig, hwnd, msg, wparam, lparam)
                   : ::DefWindowProcA(hwnd, msg, wparam, lparam);
    }
    try {
        std::lock_guard<std::recursive_mutex> lock(g_state_mutex);
        const WNDPROC orig = g_original_wndproc.load(std::memory_order_acquire);
        if (orig == nullptr) {
            return ::DefWindowProcA(hwnd, msg, wparam, lparam);
        }
        return wnd_proc_impl(hwnd, msg, wparam, lparam, orig);
    } catch (...) {
        const WNDPROC orig = g_original_wndproc.load(std::memory_order_acquire);
        return orig != nullptr
                   ? ::CallWindowProcA(orig, hwnd, msg, wparam, lparam)
                   : ::DefWindowProcA(hwnd, msg, wparam, lparam);
    }
}

bool subclass_locked(HWND hwnd) {
    if (g_stop.load(std::memory_order_acquire) ||
        g_disabled.load(std::memory_order_acquire)) {
        return false;
    }
    if (g_original_wndproc.load(std::memory_order_acquire) != nullptr) {
        return true;
    }
    if (!::IsWindow(hwnd)) {
        return false;
    }

    std::lock_guard<std::recursive_mutex> state_lock(g_state_mutex);
    ::SetLastError(0);
    const LONG previous =
        ::SetWindowLongA(hwnd, GWL_WNDPROC, static_cast<LONG>(
            reinterpret_cast<LONG_PTR>(&wnd_proc)));
    if (previous == 0 && ::GetLastError() != 0) {
        log_line("InputHook: SetWindowLongA failed hwnd=0x%08X error=%lu",
                 static_cast<unsigned>(reinterpret_cast<std::uintptr_t>(hwnd)),
                 static_cast<unsigned long>(::GetLastError()));
        return false;
    }

    const WNDPROC prev = reinterpret_cast<WNDPROC>(previous);
    if (prev != nullptr && prev != &wnd_proc) {
        g_original_wndproc.store(prev, std::memory_order_release);
    }
    g_hwnd.store(hwnd, std::memory_order_release);
    log_line("InputHook: subclassed hwnd=0x%08X original=0x%08X",
             static_cast<unsigned>(reinterpret_cast<std::uintptr_t>(hwnd)),
             static_cast<unsigned>(static_cast<std::uintptr_t>(previous)));
    return true;
}

bool subclass(HWND hwnd) {
    std::lock_guard<std::mutex> lock(g_hook_mutex);
    return subclass_locked(hwnd);
}

DWORD WINAPI poll_thread(LPVOID) {
    log_line("InputHook: polling for game window");
    while (!g_stop.load(std::memory_order_acquire)) {
        const HWND hwnd = game_hwnd();
        if (hwnd != nullptr && subclass(hwnd)) {
            return 0;
        }
        ::Sleep(kPollIntervalMs);
    }
    log_line("InputHook: polling stopped");
    return 0;
}

} // namespace

ElementQueue& element_queue() {
    return g_queue;
}

ElementQueue element_queue_snapshot() {
    std::lock_guard<std::recursive_mutex> lock(g_state_mutex);
    return g_queue;
}

float current_charge_progress() {
    std::lock_guard<std::recursive_mutex> lock(g_state_mutex);
    if (!g_charging) {
        return 0.0f;
    }
    const DWORD elapsed = ::GetTickCount() - g_charge_start_ms;
    const float charge_scale = std::clamp(
        magicka::shared::cast_bridge().snapshot_upgrades().chargeTimeScale,
        0.35f, 1.0f);
    return clamp01(static_cast<float>(elapsed) /
                   (kChargeDurationMs * charge_scale));
}

void update_live_input_from_hud() {
    std::lock_guard<std::recursive_mutex> lock(g_state_mutex);
    if (!in_game()) {
        return;
    }
    if (player_is_dead()) {
        if (g_charging || g_channeling) {
            cancel_active_cast(false);
        }
        if (!g_queue.Empty()) {
            g_queue.Clear();
        }
        publish_client_input();
        return;
    }
    const magicka::shared::PlayerHudSnapshot hud =
        magicka::shared::cast_bridge().snapshot_hud();
    if (g_channeling && !hud.channelingActive &&
        (::GetTickCount() - g_channel_start_ms) > 200u) {
        g_channeling = false;
        g_channel_start_ms = 0;
        g_channel_seen_active = false;
        release_capture_safe();
    }
    if ((g_charging || g_channeling) && mouse_cast_blocked()) {
        cancel_active_cast(true);
    }
    // Only play the 3s precharge wind howl once RMB is actually held (not on
    // quick taps, which otherwise leave a howling noise tail for 3 seconds).
    if (g_charging && !g_charge_sound_played &&
        (::GetTickCount() - g_charge_start_ms) >= 180u) {
        g_charge_sound_played = true;
        magicka::shared::cast_bridge().push_sound(
            {magicka::assets::kSfxPrecharge, true});
    }
    sync_live_target(g_charging || g_channeling);
    publish_client_input();
}

void reset_input_state_on_exit() {
    std::lock_guard<std::recursive_mutex> lock(g_state_mutex);
    cancel_active_cast(false);
    g_queue.Clear();
    g_cast_cd_until_ms = 0;
    g_boost_cd_until_ms = 0;
    g_last_cd_fail_sfx_ms = 0;
    g_wheel_visible = false;
    g_wheel_index = 0;
    g_wheel_last_ms = 0;
    g_wet_lightning_reject_ms = 0;
    g_overcharge_enabled = false;
    g_has_live_target = false;
    publish_client_input();
}

void install_input_hook() {
    std::lock_guard<std::mutex> lock(g_hook_mutex);
    if (g_poll_thread != nullptr ||
        g_original_wndproc.load(std::memory_order_acquire) != nullptr) {
        return;
    }

    g_stop.store(false, std::memory_order_release);
    g_disabled.store(false, std::memory_order_release);
    const HWND hwnd = game_hwnd();
    if (hwnd != nullptr && subclass_locked(hwnd)) {
        log_line("InputHook: attached immediately");
        return;
    }

    log_line("InputHook: HWND unavailable, starting poll thread");
    g_poll_thread = ::CreateThread(nullptr, 0, &poll_thread, nullptr, 0, nullptr);
    if (g_poll_thread == nullptr) {
        log_line("InputHook: CreateThread failed error=%lu",
                 static_cast<unsigned long>(::GetLastError()));
    }
}

void uninstall_input_hook(bool process_terminating) {
    g_disabled.store(true, std::memory_order_release);
    g_stop.store(true, std::memory_order_release);
    if (process_terminating) {
        return;
    }

    {
        std::lock_guard<std::recursive_mutex> lock(g_state_mutex);
        if (g_charging || g_channeling) {
            cancel_active_cast(false);
            publish_client_input();
        }
    }

    HANDLE thread = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_hook_mutex);
        thread = g_poll_thread;
        g_poll_thread = nullptr;
    }
    if (thread != nullptr) {
        ::WaitForSingleObject(thread, 500);
        ::CloseHandle(thread);
        log_line("InputHook: poll thread handle closed");
    }

    std::lock_guard<std::mutex> lock(g_hook_mutex);
    const HWND hwnd = g_hwnd.load(std::memory_order_acquire);
    const WNDPROC orig = g_original_wndproc.load(std::memory_order_acquire);
    if (orig != nullptr && hwnd != nullptr && ::IsWindow(hwnd) &&
        ::GetWindowLongA(hwnd, GWL_WNDPROC) ==
            static_cast<LONG>(reinterpret_cast<LONG_PTR>(&wnd_proc))) {
        ::SetWindowLongA(hwnd, GWL_WNDPROC,
                         static_cast<LONG>(reinterpret_cast<LONG_PTR>(orig)));
        g_original_wndproc.store(nullptr, std::memory_order_release);
        g_hwnd.store(nullptr, std::memory_order_release);
        log_line("InputHook: restored original WndProc hwnd=0x%08X",
                 static_cast<unsigned>(reinterpret_cast<std::uintptr_t>(hwnd)));
    }
}

MagickWheelSnapshot magick_wheel_snapshot(std::uint32_t now_ms) {
    std::lock_guard<std::recursive_mutex> lock(g_state_mutex);
    MagickWheelSnapshot snap{};
    if (!g_wheel_visible) {
        return snap;
    }
    if (static_cast<std::int32_t>(now_ms - g_wheel_last_ms) >=
        static_cast<std::int32_t>(kMagickWheelTimeoutMs)) {
        g_wheel_visible = false;
        return snap;
    }
    snap.visible = true;
    snap.lastActivityMs = g_wheel_last_ms;
    snap.count = build_unlocked_magicks(snap.items);
    if (snap.count > 0) {
        if (g_wheel_index < 0 || g_wheel_index >= snap.count) {
            g_wheel_index = 0;
        }
        snap.selectedIndex = g_wheel_index;
    } else {
        snap.selectedIndex = 0;
    }
    return snap;
}

} // namespace magicka::client
