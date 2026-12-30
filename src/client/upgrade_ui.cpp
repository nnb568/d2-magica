#include "client/upgrade_ui.hpp"

#include "core/upgrades.hpp"
#include "d2/d2_113c.hpp"
#include "d2/patcher.hpp"
#include "shared/cast_bridge.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace magicka::client::upgrade_ui {
namespace {

struct Rect {
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;
};

bool contains(const Rect& r, int x, int y) noexcept {
    return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}

struct PanelGeometry {
    int left = 0;
    int top = 0;
    int bottom = 0;
    unsigned screen_w = 800;
    unsigned screen_h = 600;
};

struct UiState {
    unsigned tab = 0;
    int mouse_x = -1;
    int mouse_y = -1;
    int pressed_icon = -1;
    int pressed_button = 0;
    bool reset_armed = false;
    DWORD reset_armed_at = 0;
    bool tooltip = false;
    std::array<char, 80> tip_title{};
    std::array<char, 128> tip_meta{};
    std::array<char, 224> tip_summary{};
    std::array<char, 160> tip_current{};
    std::array<char, 160> tip_next{};
    std::array<char, 128> tip_hint{};
    DWORD tip_next_color = 2;
};

UiState g_ui;
void* g_back_cell = nullptr;
void* g_icons_cell = nullptr;
void* g_buttons_cell = nullptr;
bool g_sprites_attempted = false;

constexpr DWORD kWhite = 0;
constexpr DWORD kGreen = 2;
constexpr DWORD kGold = 4;
constexpr DWORD kGrey = 5;
constexpr DWORD kPaletteGold = 0x6F;
constexpr char kBackPath[] = "data\\global\\ui\\magicka\\grimoire_back";
constexpr char kIconsPath[] = "data\\global\\ui\\magicka\\grimoire_icons";
constexpr char kButtonsPath[] = "data\\global\\ui\\panel\\buysellbtn";

constexpr std::array<ElementSkill, 8> kElements{{
    ElementSkill::Fire, ElementSkill::Cold, ElementSkill::Lightning, ElementSkill::Earth,
    ElementSkill::Arcane, ElementSkill::Water, ElementSkill::Life, ElementSkill::Shield
}};
constexpr std::array<FormSkill, 6> kForms{{
    FormSkill::Beam, FormSkill::Projectile, FormSkill::Spray,
    FormSkill::Lightning, FormSkill::Area, FormSkill::Weapon
}};
constexpr std::array<MagickType, 14> kMagicks{{
    MagickType::Haste, MagickType::Grease, MagickType::Rain, MagickType::Nullify,
    MagickType::Fear, MagickType::Invisibility, MagickType::Thunderbolt,
    MagickType::Blizzard, MagickType::Tornado, MagickType::Teleport,
    MagickType::Conflagration, MagickType::Thunderstorm,
    MagickType::MeteorShower, MagickType::Vortex
}};
constexpr std::array<ArcanumPassive, 6> kPassives{{
    ArcanumPassive::ElementalConvergence, ArcanumPassive::CatalystMastery,
    ArcanumPassive::SwiftInvocation, ArcanumPassive::AegisReflex,
    ArcanumPassive::GrimoireSavant, ArcanumPassive::ArcaneChanneling
}};
constexpr std::array<const char*, 8> kElementSummary{{
    "Boosts Fire damage and enemy Burning DoT. Contributes 50% to Steam.",
    "Boosts Cold damage and Cold/Freeze duration. Contributes 50% to Ice.",
    "Boosts Lightning damage. Adds +1 chain jump at ranks 5 and 10.",
    "Boosts Earth damage and Earth knockback.",
    "Boosts Arcane beam, blast, and mine damage.",
    "Contributes 50% to Steam and Ice damage and boosts Water knockback.",
    "Boosts healing from Life beams, self-cast Life, and Life mines.",
    "Boosts personal shield, armor, wall, storm, and world Shield Sphere & Disc HP, Boost repair, and Ward duration."
}};
constexpr std::array<const char*, 6> kFormSummary{{
    "Held Arcane/Life beams (RMB). Scales damage, turn speed, and duration.",
    "Charged Earth boulders and Ice shards (RMB). Faster charge at higher ranks.",
    "Held Fire/Cold/Water/Steam cones (RMB). Scales damage and cone range.",
    "Lightning arc bursts (RMB / Shift+RMB). Scales damage and search range.",
    "Area waves, mines, and storms (Shift+RMB). Scales damage, radius, and trap TTL.",
    "Weapon infusions (Shift+LMB). Scales melee cast damage (plus up to +25% from STR) and reach."
}};
constexpr std::array<const char*, 14> kMagickSummary{{
    "Boosts move speed (+60%) for 10s. Scales: Duration (Savant).",
    "Spills oil puddle (12s); Fire deals 4x+ burn. Scales: Duration (Savant).",
    "Summons rain (17.5s) applying Wet. 1 weather active. Scales: Duration (Savant).",
    "Clears all shields, mines, walls, Vortex, Grease, and statuses.",
    "Knocks back enemies around caster (radius 8).",
    "Grants stealth for 12s. Scales: Duration (Savant).",
    "Calls sky bolt on cursor (1.5s CD, Friendly Fire). Scales: Lightning, Savant.",
    "Ice storm (12s, 1 weather active, Friendly Fire). Scales: Cold, Savant.",
    "Spawns tornado with knockback. Scales: Earth/Water, Savant.",
    "Instant blink to cursor position.",
    "Line of 6 fire pillars forward. Scales: Fire, Savant.",
    "Storm rain + bolts (15s, 1 weather, Friendly Fire). Scales: Lightning, Savant.",
    "Falling meteors (8s, 1 weather, Friendly Fire). Scales: Fire/Earth, Savant.",
    "Arcane gravity well (8s, max 1, Friendly Fire). Scales: Arcane, Savant."
}};
constexpr std::array<const char*, 6> kPassiveSummary{{
    "Multi-element spells (2+ distinct elements) cut enemy resist per extra element. Does not break immunes (100%+ res).",
    "Boosts bonus damage from Wet+Ltng, Frozen+Phys/Mag, and Greased+Fire, plus Cold/Freeze duration.",
    "Reduces movement speed penalty for each queued element slot (up to 5 slots).",
    "Absorbs overkill when personal shield/armor breaks. Rank 1+: cleansing a status on self grants +10% speed and -15% dmg taken for 2s.",
    "Increases damage and duration of Magicks (Space casts). Does not affect cast speed.",
    "Toggle [V]: spends Mana for Overcharge (+dmg/heal/shield HP; not Magicks) and Mana Shield. OFF = 0 mana spent."
}};
constexpr std::array<int, 14> kMagickX{{15, 84, 153, 15, 84, 153, 15, 84, 153, 15, 153, 84, 15, 153}};
constexpr std::array<int, 14> kMagickY{{16, 16, 16, 76, 76, 76, 136, 136, 136, 198, 198, 258, 318, 318}};
constexpr std::array<int, 8> kElementX{{15, 84, 153, 15, 84, 153, 15, 153}};
constexpr std::array<int, 8> kElementY{{16, 16, 16, 76, 76, 76, 136, 136}};
constexpr std::array<int, 6> kFormX{{15, 84, 153, 15, 84, 153}};
constexpr std::array<int, 6> kFormY{{208, 208, 208, 272, 272, 272}};
constexpr std::array<int, 6> kPassiveX{{15, 153, 15, 153, 15, 153}};
constexpr std::array<int, 6> kPassiveY{{16, 16, 76, 76, 136, 136}};

std::uint32_t read_u32(std::uintptr_t address) noexcept {
    return address ? *reinterpret_cast<const volatile std::uint32_t*>(address) : 0;
}

int read_i32(std::uintptr_t address) noexcept {
    return address ? *reinterpret_cast<const volatile std::int32_t*>(address) : 0;
}

PanelGeometry geometry(const d2::v113c::Modules& modules) noexcept {
    PanelGeometry result{};
    const auto client = modules.d2client;
    const unsigned width = read_u32(d2::v113c::rva(client, d2::v113c::d2client::ScreenSizeX));
    const unsigned height = read_u32(d2::v113c::rva(client, d2::v113c::d2client::ScreenSizeY));
    if (width >= 320 && width <= 4096) result.screen_w = width;
    if (height >= 432 && height <= 4096) result.screen_h = height;
    const int off_x = read_i32(d2::v113c::rva(client, d2::v113c::d2client::PanelOffsetX));
    const int off_y = read_i32(d2::v113c::rva(client, d2::v113c::d2client::PanelOffsetY));
    result.left = static_cast<int>(result.screen_w) - off_x - 320;
    result.bottom = static_cast<int>(result.screen_h) + off_y - 48;
    result.top = result.bottom - 432;
    return result;
}

bool ui_var_open(const d2::v113c::Modules& modules) noexcept {
    const auto table = d2::v113c::rva(modules.d2client, d2::v113c::d2client::UIVar_Game);
    return table && reinterpret_cast<const volatile BOOL*>(table)[d2::v113c::d2client::UIVarSkillTree] != FALSE;
}

void set_ui_var(DWORD how) noexcept {
    const auto modules = d2::v113c::resolve_modules();
    const auto fn = d2::v113c::rva(modules.d2client, d2::v113c::d2client::SetUiVar);
    if (fn) d2::patcher::call_fastcall<void>(fn, static_cast<DWORD>(d2::v113c::d2client::UIVarSkillTree), how, DWORD{0});
}

// D2CLIENT_LoadUiImage_I custom regcall: eax=filename, stack=filetype (0).
void* load_ui_image(std::uintptr_t address, const char* filename) noexcept {
    void* result = nullptr;
    std::uint32_t filetype = 0;
    __asm__ __volatile__("push %[filetype]\n\t"
                         "call %[target]"
                         : "=a"(result), [target] "+c"(address), [filetype] "+d"(filetype)
                         : "0"(filename)
                         : "memory", "cc");
    return result;
}

void ensure_sprites(const d2::v113c::Modules& modules) noexcept {
    if (g_sprites_attempted) return;
    if (!modules.d2client) return;
    const auto fn = d2::v113c::rva(modules.d2client, d2::v113c::d2client::LoadUiImage_I);
    if (!fn) return;
    g_sprites_attempted = true;
    g_back_cell = load_ui_image(fn, kBackPath);
    g_icons_cell = load_ui_image(fn, kIconsPath);
    g_buttons_cell = load_ui_image(fn, kButtonsPath);
}

void draw_cell(const d2::v113c::Modules& modules, void* cell, unsigned frame,
               int x, int y) noexcept {
    if (!cell || !modules.d2gfx) return;
    const auto fn = d2::v113c::ordinal(modules.d2gfx, d2::v113c::d2gfx::DrawCellContext);
    if (!fn) return;
    d2::v113c::CellContext context{};
    context.nCellNo = frame;
    context.pCellFile = cell;
    d2::patcher::call_stdcall<void>(fn, &context, x, y, DWORD{0xFFFFFFFF}, DWORD{5}, nullptr);
}

class FontRestore {
public:
    explicit FontRestore(const d2::v113c::Modules& modules) noexcept {
        if (!modules.d2win) return;
        fn_ = d2::v113c::ordinal(modules.d2win, d2::v113c::d2win::SetTextSize);
        if (!fn_) return;
        previous_ = d2::patcher::call_fastcall<DWORD>(fn_, DWORD{6});
        active_ = true;
    }
    ~FontRestore() {
        if (active_) (void)d2::patcher::call_fastcall<DWORD>(fn_, previous_);
    }
    FontRestore(const FontRestore&) = delete;
    FontRestore& operator=(const FontRestore&) = delete;
private:
    std::uintptr_t fn_ = 0;
    DWORD previous_ = 0;
    bool active_ = false;
};

void ascii_to_wide(const char* src, wchar_t* dst, std::size_t cap) noexcept {
    if (!dst || cap == 0) return;
    std::size_t i = 0;
    while (src && src[i] != '\0' && i + 1 < cap) {
        dst[i] = static_cast<wchar_t>(static_cast<unsigned char>(src[i]));
        ++i;
    }
    dst[i] = L'\0';
}

void draw_text(const d2::v113c::Modules& modules, const char* text,
               int x, int y, DWORD color) noexcept {
    if (!modules.d2win || !text) return;
    wchar_t wbuf[240]{};
    ascii_to_wide(text, wbuf, sizeof(wbuf) / sizeof(wbuf[0]));
    const auto fn = d2::v113c::ordinal(modules.d2win, d2::v113c::d2win::DrawText);
    if (fn) d2::patcher::call_fastcall<void>(fn, wbuf, x, y, color, DWORD{0});
}

DWORD text_width(const d2::v113c::Modules& modules, const char* text) noexcept {
    if (!modules.d2win || !text) return 0;
    wchar_t wbuf[240]{};
    ascii_to_wide(text, wbuf, sizeof(wbuf) / sizeof(wbuf[0]));
    const auto fn = d2::v113c::ordinal(modules.d2win, d2::v113c::d2win::GetTextSize);
    if (!fn) return 0;
    DWORD width = 0;
    DWORD file_no = 0;
    (void)d2::patcher::call_fastcall<DWORD>(fn, wbuf, &width, &file_no);
    return width;
}

void draw_centered(const d2::v113c::Modules& modules, const char* text,
                   int center_x, int y, DWORD color) noexcept {
    const int width = static_cast<int>(text_width(modules, text));
    draw_text(modules, text, center_x - width / 2, y, color);
}

void fill_rect(const d2::v113c::Modules& modules, const Rect& r,
               DWORD color, DWORD transparency) noexcept {
    if (!modules.d2gfx || r.right <= r.left || r.bottom <= r.top) return;
    const auto fn = d2::v113c::ordinal(modules.d2gfx, d2::v113c::d2gfx::DrawRectangle);
    if (fn) d2::patcher::call_stdcall<void>(fn, r.left, r.top, r.right, r.bottom, color, transparency);
}

void line(const d2::v113c::Modules& modules, int x1, int y1, int x2, int y2,
          DWORD color) noexcept {
    if (!modules.d2gfx) return;
    const auto fn = d2::v113c::ordinal(modules.d2gfx, d2::v113c::d2gfx::DrawLine);
    if (fn) d2::patcher::call_stdcall<void>(fn, x1, y1, x2, y2, color, DWORD{0xFF});
}

void outline(const d2::v113c::Modules& modules, const Rect& r, DWORD color) noexcept {
    line(modules, r.left, r.top, r.right - 1, r.top, color);
    line(modules, r.left, r.bottom - 1, r.right - 1, r.bottom - 1, color);
    line(modules, r.left, r.top, r.left, r.bottom - 1, color);
    line(modules, r.right - 1, r.top, r.right - 1, r.bottom - 1, color);
}

Rect icon_rect(const PanelGeometry& p, int x, int sy) noexcept {
    const int left = p.left + x;
    const int top = p.top + sy;
    return Rect{left, top, left + 48, top + 48};
}

Rect close_rect(const PanelGeometry& p) noexcept {
    return Rect{p.left + 16, p.top + 382, p.left + 48, p.top + 414};
}

Rect reset_rect(const PanelGeometry& p) noexcept {
    return Rect{p.left + 180, p.top + 382, p.left + 212, p.top + 414};
}

Rect sidebar_tab_rect(const PanelGeometry& p, unsigned tab) noexcept {
    return Rect{p.left + 230, p.top + 108 + static_cast<int>(tab) * 108,
                p.left + 320, p.top + (tab == 2 ? 432 : 216 + static_cast<int>(tab) * 108)};
}

void reset_tooltip() noexcept {
    g_ui.tooltip = false;
    g_ui.tip_title[0] = '\0';
    g_ui.tip_meta[0] = '\0';
    g_ui.tip_summary[0] = '\0';
    g_ui.tip_current[0] = '\0';
    g_ui.tip_next[0] = '\0';
    g_ui.tip_hint[0] = '\0';
    g_ui.tip_next_color = kGreen;
}

void set_tooltip(const char* title, const char* meta, const char* summary,
                 const char* current, const char* next, DWORD next_color,
                 const char* hint) noexcept {
    g_ui.tooltip = true;
    std::snprintf(g_ui.tip_title.data(), g_ui.tip_title.size(), "%s", title ? title : "Skill");
    std::snprintf(g_ui.tip_meta.data(), g_ui.tip_meta.size(), "%s", meta ? meta : "");
    std::snprintf(g_ui.tip_summary.data(), g_ui.tip_summary.size(), "%s", summary ? summary : "");
    std::snprintf(g_ui.tip_current.data(), g_ui.tip_current.size(), "%s", current ? current : "");
    std::snprintf(g_ui.tip_next.data(), g_ui.tip_next.size(), "%s", next ? next : "");
    g_ui.tip_next_color = next_color;
    std::snprintf(g_ui.tip_hint.data(), g_ui.tip_hint.size(), "%s", hint ? hint : "");
}

void format_hint(char* out, std::size_t cap, unsigned rank, unsigned max_rank,
                 unsigned req_level, unsigned player_level, std::uint32_t unspent,
                 bool allocatable, bool is_magick = false) noexcept {
    if (rank >= max_rank) {
        std::snprintf(out, cap, "%s", is_magick ? "Already unlocked" : "Maximum rank reached");
    } else if (player_level < req_level) {
        std::snprintf(out, cap, "Requires character level %u", req_level);
    } else if (unspent == 0u) {
        std::snprintf(out, cap, "Need 1 unspent Skill Point");
    } else if (allocatable) {
        std::snprintf(out, cap, "Left-click to allocate 1 Skill Point");
    } else {
        std::snprintf(out, cap, "Not currently allocatable");
    }
}

int element_soft_skills(ElementSkill skill, const GearCombatStats& gear) noexcept {
    int soft = std::max(0, gear.allSkills);
    switch (skill) {
    case ElementSkill::Fire: soft += std::max(0, gear.fireSkills); break;
    case ElementSkill::Cold: soft += std::max(0, gear.coldSkills); break;
    case ElementSkill::Lightning: soft += std::max(0, gear.ltngSkills); break;
    default: break;
    }
    return soft;
}

Elements element_for_skill(ElementSkill skill) noexcept {
    switch (skill) {
    case ElementSkill::Fire: return Elements::Fire;
    case ElementSkill::Cold: return Elements::Cold;
    case ElementSkill::Lightning: return Elements::Lightning;
    case ElementSkill::Earth: return Elements::Earth;
    case ElementSkill::Arcane: return Elements::Arcane;
    case ElementSkill::Water: return Elements::Water;
    case ElementSkill::Life: return Elements::Life;
    case ElementSkill::Shield: return Elements::Shield;
    default: return Elements::None;
    }
}

unsigned element_bonus_pct(const UpgradeProfile& profile, std::size_t index,
                           ElementSkill skill, unsigned rank,
                           const GearCombatStats& gear) noexcept {
    UpgradeProfile temp = profile;
    if (index < temp.elementRanks.size())
        temp.elementRanks[index] = static_cast<std::uint8_t>(rank);
    const float multiplier =
        ElementDamageMultiplier(temp, element_for_skill(skill), gear);
    float pct = (multiplier - 1.0f) * 100.0f;
    if (skill == ElementSkill::Water) pct *= 0.5f;
    if (pct < 0.0f) pct = 0.0f;
    return static_cast<unsigned>(pct + 0.5f);
}

void format_element_value(char* out, std::size_t cap, ElementSkill skill,
                          unsigned rank, unsigned bonus_pct) noexcept {
    switch (skill) {
    case ElementSkill::Fire:
        std::snprintf(out, cap, "+%u%% Fire dmg, +%u%% enemy Burn DoT",
                      bonus_pct, rank * 6u);
        break;
    case ElementSkill::Cold:
        std::snprintf(out, cap, "+%u%% Cold dmg, +%u%% Cold/Freeze dur.",
                      bonus_pct, rank * 4u);
        break;
    case ElementSkill::Lightning: {
        const unsigned jumps = (rank >= 5u ? 1u : 0u) + (rank >= 10u ? 1u : 0u);
        std::snprintf(out, cap, "+%u%% Lightning dmg, +%u chain jump%s",
                      bonus_pct, jumps, jumps == 1u ? "" : "s");
        break;
    }
    case ElementSkill::Earth:
        std::snprintf(out, cap, "+%u%% Earth dmg, +%u%% knockback",
                      bonus_pct, rank * 4u);
        break;
    case ElementSkill::Arcane:
        std::snprintf(out, cap, "+%u%% Arcane dmg", bonus_pct);
        break;
    case ElementSkill::Water:
        std::snprintf(out, cap, "+%u%% Steam/Ice base share, +%u%% knockback",
                      bonus_pct, rank * 5u);
        break;
    case ElementSkill::Life:
        std::snprintf(out, cap, "+%u%% Life healing", bonus_pct);
        break;
    case ElementSkill::Shield:
        std::snprintf(out, cap, "+%u%% HP, +%u%% Boost, +%us Ward dur.",
                      bonus_pct, rank * 5u, rank);
        break;
    default:
        std::snprintf(out, cap, "+%u%%", bonus_pct);
        break;
    }
}

void format_form_value(char* out, std::size_t cap, FormSkill form,
                       unsigned rank, const UpgradeProfile& profile,
                       const GearCombatStats& gear) noexcept {
    switch (form) {
    case FormSkill::Beam:
        std::snprintf(out, cap, "+%u%% dmg, +%u%% turn speed, +%.1fs dur.",
                      rank * 7u, rank * 4u, static_cast<double>(rank) * 0.2);
        break;
    case FormSkill::Projectile: {
        UpgradeProfile temp = profile;
        temp.formRanks[static_cast<std::size_t>(FormSkill::Projectile)] =
            static_cast<std::uint8_t>(rank);
        const double total = (1.0 - static_cast<double>(ChargeTimeScale(temp, gear))) * 100.0;
        std::snprintf(out, cap, "+%u%% dmg, -%.0f%% charge time (rank -%u%%)",
                      rank * 7u, total, rank * 3u);
        break;
    }
    case FormSkill::Spray:
        std::snprintf(out, cap, "+%u%% dmg, +%u%% cone range",
                      rank * 7u, rank * 3u);
        break;
    case FormSkill::Lightning:
        std::snprintf(out, cap, "+%u%% dmg, +%u%% search range",
                      rank * 7u, rank * 3u);
        break;
    case FormSkill::Area:
        std::snprintf(out, cap, "+%u%% dmg, +%.1f%% radius, +%u%% trap TTL",
                      rank * 7u, static_cast<double>(rank) * 2.5, rank * 5u);
        break;
    case FormSkill::Weapon:
        std::snprintf(out, cap, "+%u%% dmg (+STR up to +25%%), +%u%% weapon range",
                      rank * 8u, rank * 3u);
        break;
    default:
        std::snprintf(out, cap, "+%u%%", rank * 7u);
        break;
    }
}

void format_passive_value(char* out, std::size_t cap, const UpgradeProfile& profile,
                          ArcanumPassive passive, unsigned rank,
                          const GearCombatStats& gear) noexcept {
    switch (passive) {
    case ArcanumPassive::ElementalConvergence:
        if (rank == 0u) {
            std::snprintf(out, cap, "0%% enemy resist reduction");
        } else {
            const unsigned per = rank * 2u;
            std::snprintf(out, cap, "-%u%%/extra el. (2:-%u%%, 3:-%u%%, 4:-%u%%)",
                          per, per, per * 2u, per * 3u);
        }
        break;
    case ArcanumPassive::CatalystMastery: {
        const unsigned r_pct = rank * 6u;
        const unsigned c_pct = rank * 5u;
        const double wet_x = 2.0 + static_cast<double>(rank) * 0.06;
        const double frz_x = 3.0 + static_cast<double>(rank) * 0.12;
        const double oil_x = 4.0 + static_cast<double>(rank) * 0.18;
        std::snprintf(out, cap, "+%u%% (Wet %.2fx, Frz %.2fx, Oil %.2fx), +%u%% Cold/Frz",
                      r_pct, wet_x, frz_x, oil_x, c_pct);
        break;
    }
    case ArcanumPassive::SwiftInvocation: {
        const unsigned per = 12u - std::min(rank, 5u);
        std::snprintf(out, cap, "-%u%%/slot (5 slots: -%u%%)", per, per * 5u);
        break;
    }
    case ArcanumPassive::AegisReflex:
        if (rank == 0u) {
            std::snprintf(out, cap, "0%% overkill absorbed, cleanse buff OFF");
        } else {
            std::snprintf(out, cap, "%u%% overkill absorbed, cleanse buff ON (2s)",
                          rank * 15u);
        }
        break;
    case ArcanumPassive::GrimoireSavant:
        std::snprintf(out, cap, "+%u%% Magick dmg & +%u%% duration",
                      rank * 4u, rank * 4u);
        break;
    case ArcanumPassive::ArcaneChanneling: {
        UpgradeProfile tmp = profile;
        tmp.passiveRanks[static_cast<std::size_t>(passive)] = static_cast<std::uint8_t>(rank);
        const double overcharge_pct = static_cast<double>(OverchargeBonus(tmp, gear)) * 100.0;
        const unsigned cost_reduction = rank * 6u;
        const double shield_pct =
            static_cast<double>(ManaShieldAbsorbRatio(tmp)) * 100.0;
        const double cost_per_hp = static_cast<double>(ManaShieldCostPerHp(tmp));
        std::snprintf(out, cap, "+%.1f%% Overcharge, -%u%% Mana cost, Shield %u%%@%.2fM",
                      overcharge_pct, cost_reduction,
                      static_cast<unsigned>(std::lround(shield_pct)), cost_per_hp);
        break;
    }
    default:
        std::snprintf(out, cap, "-");
        break;
    }
}

bool enqueue_upgrade(UpgradeCategory category, std::size_t index,
                     const shared::UpgradeSnapshot& snapshot) noexcept {
    if (!snapshot.loaded || !CanAllocateUpgrade(snapshot.profile, category, index,
                                                 snapshot.playerLevel, snapshot.unspentPoints)) return false;
    shared::CastCommand command{};
    command.kind = shared::CommandKind::AllocateUpgrade;
    command.upgradeCategory = category;
    command.upgradeIndex = static_cast<std::uint8_t>(index);
    return shared::cast_bridge().push_cast(command);
}

void draw_icon(const d2::v113c::Modules& modules, const PanelGeometry& p,
               unsigned icon, int x, int sy, const char* title, unsigned rank,
               bool bright, const char* meta, const char* summary,
               const char* current, const char* next, DWORD next_color,
               const char* hint) noexcept {
    const Rect box = icon_rect(p, x, sy);
    const bool hovered = contains(box, g_ui.mouse_x, g_ui.mouse_y);
    const bool pressed = g_ui.pressed_icon == static_cast<int>(icon) && hovered;
    const unsigned state = pressed ? 1u : (bright ? 0u : 2u);
    draw_cell(modules, g_icons_cell, icon * 3u + state, p.left + x, p.top + sy + 48);

    char rank_text[8]{};
    std::snprintf(rank_text, sizeof(rank_text), "%u", rank);
    const int rank_center_x = p.left + x + 57;
    const int rank_y = p.top + sy + 47;
    draw_centered(modules, rank_text, rank_center_x, rank_y, rank > 0 ? kWhite : kGrey);
    if (!hovered) return;

    set_tooltip(title, meta, summary, current, next, next_color, hint);
}

void draw_sidebar(const d2::v113c::Modules& modules, const PanelGeometry& p,
                  const shared::UpgradeSnapshot& snapshot) noexcept {
    const int left = p.left + 230;
    draw_centered(modules, "Remaining", left + 45, p.top + 22, kGold);
    draw_centered(modules, "Skill", left + 45, p.top + 35, kGold);
    draw_centered(modules, "Points", left + 45, p.top + 48, kGold);
    char points[16]{};
    std::snprintf(points, sizeof(points), "%u", snapshot.unspentPoints);
    draw_centered(modules, points, left + 45, p.top + 76,
                  snapshot.unspentPoints ? kGold : kWhite);

    constexpr const char* labels[3][2] = {
        {"Elemental", "Skills"}, {"Magick", "Grimoire"}, {"Arcanum", "Mastery"}
    };
    constexpr const char* tab_titles[3] = {
        "Elemental Skills", "Magick Grimoire", "Arcanum Mastery"
    };
    constexpr const char* tab_summary[3] = {
        "Allocate Skill Points into the 8 elements and 6 spell forms.",
        "Unlock Magicks cast with Space after queueing their element recipe.",
        "Passive masteries: Convergence, Catalyst, Swift Invocation, Aegis, Savant, Arcane Channeling."
    };
    for (unsigned i = 0; i < 3; ++i) {
        const Rect r = sidebar_tab_rect(p, i);
        draw_centered(modules, labels[i][0], left + 45, r.top + 52,
                      i == g_ui.tab ? kGold : kWhite);
        draw_centered(modules, labels[i][1], left + 45, r.top + 66,
                      i == g_ui.tab ? kGold : kWhite);
        if (contains(r, g_ui.mouse_x, g_ui.mouse_y)) {
            char meta[48]{};
            std::snprintf(meta, sizeof(meta), "Tab %u/3 | Keys: 1-3", i + 1u);
            set_tooltip(tab_titles[i], meta, tab_summary[i], "", "", kGreen,
                        "Left-click to switch tab");
        }
    }
}

void draw_buttons(const d2::v113c::Modules& modules, const PanelGeometry& p) noexcept {
    const Rect close = close_rect(p);
    const Rect reset = reset_rect(p);
    draw_cell(modules, g_buttons_cell, g_ui.pressed_button == 1 ? 11u : 10u,
              p.left + 16, p.top + 414);
    draw_cell(modules, g_buttons_cell, g_ui.pressed_button == 2 ? 5u : 4u,
              p.left + 180, p.top + 414);
    const bool close_hover = contains(close, g_ui.mouse_x, g_ui.mouse_y);
    const bool reset_hover = contains(reset, g_ui.mouse_x, g_ui.mouse_y);
    if (close_hover) {
        outline(modules, close, kPaletteGold);
        set_tooltip("Close", "Key: K", "Closes the grimoire window.", "", "",
                    kGreen, "Left-click to close");
    }
    if (reset_hover) {
        outline(modules, reset, kPaletteGold);
        set_tooltip("Reset Skills", "Respec | Two clicks within 3s",
                    "Refunds all spent Skill Points so they can be reallocated.",
                    "", "", kGreen, "Left-click twice to confirm respec");
    }
    if (g_ui.reset_armed && GetTickCount() - g_ui.reset_armed_at > 3000u)
        g_ui.reset_armed = false;
    if (g_ui.reset_armed) draw_centered(modules, "CONFIRM?", p.left + 196, p.top + 378, kGold);
}

void draw_skill_icons(const d2::v113c::Modules& modules, const PanelGeometry& p,
                      const shared::UpgradeSnapshot& s) noexcept {
    for (std::size_t i = 0; i < kElements.size(); ++i) {
        const auto skill = kElements[i];
        const unsigned rank = s.profile.elementRanks[i];
        const bool can = CanAllocateUpgrade(s.profile, UpgradeCategory::Element, i,
                                            s.playerLevel, s.unspentPoints);
        const int soft = element_soft_skills(skill, s.gear);

        char title[64]{}, meta[96]{}, cur_val[128]{}, nxt_val[128]{};
        char cur[160]{}, nxt[160]{}, hint[96]{};
        std::snprintf(title, sizeof(title), "%s [%c]",
                      ElementSkillName(skill), ElementSkillKey(skill));
        if (soft > 0) {
            std::snprintf(meta, sizeof(meta), "Rank %u/%u (+%d gear) | Req. Lv 1",
                          rank, static_cast<unsigned>(kMaxElementRank), soft);
        } else {
            std::snprintf(meta, sizeof(meta), "Rank %u/%u | Req. Lv 1",
                          rank, static_cast<unsigned>(kMaxElementRank));
        }
        format_element_value(cur_val, sizeof(cur_val), skill, rank,
                             element_bonus_pct(s.profile, i, skill, rank, s.gear));
        std::snprintf(cur, sizeof(cur), "Current: %s", cur_val);
        DWORD next_color = kGreen;
        if (rank >= kMaxElementRank) {
            std::snprintf(nxt, sizeof(nxt), "Next: Max rank reached");
            next_color = kGold;
        } else {
            format_element_value(nxt_val, sizeof(nxt_val), skill, rank + 1u,
                                 element_bonus_pct(s.profile, i, skill, rank + 1u, s.gear));
            std::snprintf(nxt, sizeof(nxt), "Next: %s", nxt_val);
        }
        format_hint(hint, sizeof(hint), rank, kMaxElementRank, 1u,
                    s.playerLevel, s.unspentPoints, can);
        draw_icon(modules, p, static_cast<unsigned>(i), kElementX[i], kElementY[i],
                  title, rank, true, meta, kElementSummary[i], cur, nxt, next_color, hint);
    }

    for (std::size_t i = 0; i < kForms.size(); ++i) {
        const auto form = kForms[i];
        const unsigned rank = s.profile.formRanks[i];
        const bool can = CanAllocateUpgrade(s.profile, UpgradeCategory::Form, i,
                                            s.playerLevel, s.unspentPoints);
        char meta[96]{}, cur_val[128]{}, nxt_val[128]{};
        char cur[160]{}, nxt[160]{}, hint[96]{};
        std::snprintf(meta, sizeof(meta), "Rank %u/%u | Req. Lv 1",
                      rank, static_cast<unsigned>(kMaxFormRank));
        format_form_value(cur_val, sizeof(cur_val), form, rank, s.profile, s.gear);
        std::snprintf(cur, sizeof(cur), "Current: %s", cur_val);
        DWORD next_color = kGreen;
        if (rank >= kMaxFormRank) {
            std::snprintf(nxt, sizeof(nxt), "Next: Max rank reached");
            next_color = kGold;
        } else {
            format_form_value(nxt_val, sizeof(nxt_val), form, rank + 1u, s.profile, s.gear);
            std::snprintf(nxt, sizeof(nxt), "Next: %s", nxt_val);
        }
        format_hint(hint, sizeof(hint), rank, kMaxFormRank, 1u,
                    s.playerLevel, s.unspentPoints, can);
        draw_icon(modules, p, static_cast<unsigned>(8 + i), kFormX[i], kFormY[i],
                  FormSkillName(form), rank, true, meta, kFormSummary[i], cur, nxt,
                  next_color, hint);
    }
}

void draw_magick_icons(const d2::v113c::Modules& modules, const PanelGeometry& p,
                       const shared::UpgradeSnapshot& s) noexcept {
    for (std::size_t i = 0; i < kMagicks.size(); ++i) {
        const auto type = kMagicks[i];
        const unsigned required = MagickRequiredLevel(type);
        const bool unlocked = IsMagickUnlocked(s.profile, type);
        const bool can = CanAllocateUpgrade(s.profile, UpgradeCategory::Magick,
                                            static_cast<std::size_t>(type), s.playerLevel,
                                            s.unspentPoints);
        char meta[120]{}, cur[80]{}, nxt[80]{}, hint[96]{};
        std::snprintf(meta, sizeof(meta), "%s | Req. Lv %u | Keys: %s",
                      unlocked ? "Unlocked" : "Locked", required,
                      MagickRecipeKeys(type));
        std::snprintf(cur, sizeof(cur), "Status: %s",
                      unlocked ? "Cast with Space" : "Sealed");
        std::snprintf(nxt, sizeof(nxt), "%s",
                      unlocked ? "Ready in combat" : "Unlock cost: 1 Skill Point");
        format_hint(hint, sizeof(hint), unlocked ? 1u : 0u, 1u, required,
                    s.playerLevel, s.unspentPoints, can, true);
        draw_icon(modules, p, static_cast<unsigned>(14 + i), kMagickX[i], kMagickY[i],
                  MagickDisplayName(type), unlocked ? 1u : 0u, unlocked || can,
                  meta, kMagickSummary[i], cur, nxt, unlocked ? kGold : kGreen, hint);
    }
}

void draw_arcanum(const d2::v113c::Modules& modules, const PanelGeometry& p,
                  const shared::UpgradeSnapshot& s) noexcept {
    for (std::size_t i = 0; i < kPassives.size(); ++i) {
        const auto passive = kPassives[i];
        const unsigned rank = s.profile.passiveRanks[i];
        const unsigned required = ArcanumRequiredLevel(passive);
        const bool can = CanAllocateUpgrade(s.profile, UpgradeCategory::Arcanum, i,
                                            s.playerLevel, s.unspentPoints);
        char meta[96]{}, cur_val[140]{}, nxt_val[140]{};
        char cur[160]{}, nxt[160]{}, hint[96]{};
        std::snprintf(meta, sizeof(meta), "Rank %u/%u | Req. Lv %u",
                      rank, static_cast<unsigned>(kMaxPassiveRank), required);
        format_passive_value(cur_val, sizeof(cur_val), s.profile, passive, rank, s.gear);
        std::snprintf(cur, sizeof(cur), "Current: %s", cur_val);
        DWORD next_color = kGreen;
        if (rank >= kMaxPassiveRank) {
            std::snprintf(nxt, sizeof(nxt), "Next: Max rank reached");
            next_color = kGold;
        } else {
            format_passive_value(nxt_val, sizeof(nxt_val), s.profile, passive, rank + 1u, s.gear);
            std::snprintf(nxt, sizeof(nxt), "Next: %s", nxt_val);
        }
        format_hint(hint, sizeof(hint), rank, kMaxPassiveRank, required,
                    s.playerLevel, s.unspentPoints, can);
        draw_icon(modules, p, static_cast<unsigned>(28 + i), kPassiveX[i], kPassiveY[i],
                  ArcanumPassiveName(passive), rank, rank > 0 || can,
                  meta, kPassiveSummary[i], cur, nxt, next_color, hint);
    }

    const double overcharge_pct = static_cast<double>(OverchargeBonus(s.profile, s.gear)) * 100.0;
    const double mana_shield_pct =
        static_cast<double>(ManaShieldAbsorbRatio(s.profile)) * 100.0;
    char line_text[96]{};
    std::snprintf(line_text, sizeof(line_text), "Level %u", static_cast<unsigned>(s.playerLevel));
    draw_text(modules, line_text, p.left + 28, p.top + 227, kWhite);
    std::snprintf(line_text, sizeof(line_text), "+All Skills  %d", s.gear.allSkills);
    draw_text(modules, line_text, p.left + 28, p.top + 244, kGold);
    std::snprintf(line_text, sizeof(line_text), "FCR  %d%% (CD %.2fx)", s.gear.fcr,
                  static_cast<double>(s.castCooldownScale));
    draw_text(modules, line_text, p.left + 28, p.top + 261, kWhite);
    std::snprintf(line_text, sizeof(line_text), "Max Mana  %d", s.gear.maxMana);
    draw_text(modules, line_text, p.left + 28, p.top + 278, kWhite);
    const bool oc_on = shared::cast_bridge().snapshot_hud().overchargeEnabled;
    std::snprintf(line_text, sizeof(line_text),
                  "Over [V:%s] +%.1f%% (MS %u%%)", oc_on ? "ON" : "OFF",
                  overcharge_pct, static_cast<unsigned>(std::lround(mana_shield_pct)));
    draw_text(modules, line_text, p.left + 28, p.top + 295,
              (oc_on && overcharge_pct > 0.0) ? kGreen : kGrey);
    std::snprintf(line_text, sizeof(line_text), "Charge scale  %.2f", static_cast<double>(s.chargeTimeScale));
    draw_text(modules, line_text, p.left + 28, p.top + 312, kWhite);
    std::snprintf(line_text, sizeof(line_text), "Mastery  F%+d L%+d C%+d P%+d",
                  s.gear.fireMasteryPct, s.gear.ltngMasteryPct,
                  s.gear.coldMasteryPct, s.gear.poisMasteryPct);
    draw_text(modules, line_text, p.left + 28, p.top + 329, kWhite);
    std::snprintf(line_text, sizeof(line_text), "Pierce   F%+d L%+d C%+d P%+d",
                  s.gear.firePiercePct, s.gear.ltngPiercePct,
                  s.gear.coldPiercePct, s.gear.poisPiercePct);
    draw_text(modules, line_text, p.left + 28, p.top + 346, kWhite);
}

struct WrappedLine {
    std::array<char, 112> text{};
    DWORD color = kWhite;
    int gap_before = 0;
};

constexpr std::size_t kMaxTipLines = 22;

void append_wrapped(const d2::v113c::Modules& modules, const char* src,
                    DWORD max_px, DWORD color, int first_gap,
                    std::array<WrappedLine, kMaxTipLines>& lines,
                    std::size_t& count, DWORD& widest) noexcept {
    if (!src || src[0] == '\0' || count >= lines.size()) return;
    const char* cursor = src;
    bool first_line = true;
    std::array<char, 112> line_buf{};
    std::size_t line_len = 0;

    auto flush = [&]() noexcept {
        if (line_len == 0 || count >= lines.size()) return;
        line_buf[line_len] = '\0';
        lines[count].text = line_buf;
        lines[count].color = color;
        lines[count].gap_before = first_line ? first_gap : 0;
        widest = std::max(widest, text_width(modules, line_buf.data()));
        ++count;
        line_len = 0;
        first_line = false;
    };

    while (*cursor != '\0' && count < lines.size()) {
        while (*cursor == ' ') ++cursor;
        if (*cursor == '\0') break;
        const char* word_start = cursor;
        while (*cursor != '\0' && *cursor != ' ') ++cursor;
        std::size_t word_len = static_cast<std::size_t>(cursor - word_start);
        if (word_len >= line_buf.size()) word_len = line_buf.size() - 1;

        std::array<char, 112> candidate{};
        std::size_t cand_len = 0;
        if (line_len > 0) {
            std::memcpy(candidate.data(), line_buf.data(), line_len);
            cand_len = line_len;
            if (cand_len + 1 < candidate.size()) candidate[cand_len++] = ' ';
        }
        const std::size_t copy_len = std::min(word_len, candidate.size() - 1 - cand_len);
        std::memcpy(candidate.data() + cand_len, word_start, copy_len);
        cand_len += copy_len;
        candidate[cand_len] = '\0';

        if (line_len > 0 && text_width(modules, candidate.data()) > max_px) {
            flush();
            if (count >= lines.size()) break;
            std::memcpy(line_buf.data(), word_start, word_len);
            line_len = word_len;
            line_buf[line_len] = '\0';
        } else {
            line_buf = candidate;
            line_len = cand_len;
        }
    }
    flush();
}

void draw_tooltip(const d2::v113c::Modules& modules, const PanelGeometry& p) noexcept {
    if (!g_ui.tooltip) return;
    const int max_width = std::max(160, p.left - 8);
    const DWORD wrap_px = static_cast<DWORD>(std::max(120, std::min(304, max_width - 18)));
    constexpr int kLineHeight = 14;
    std::array<WrappedLine, kMaxTipLines> lines{};
    std::size_t count = 0;
    DWORD widest = 0;

    append_wrapped(modules, g_ui.tip_title.data(), wrap_px, kGold, 0, lines, count, widest);
    append_wrapped(modules, g_ui.tip_meta.data(), wrap_px, kWhite, 1, lines, count, widest);
    append_wrapped(modules, g_ui.tip_summary.data(), wrap_px, kGrey, 4, lines, count, widest);
    append_wrapped(modules, g_ui.tip_current.data(), wrap_px, kWhite, 4, lines, count, widest);
    append_wrapped(modules, g_ui.tip_next.data(), wrap_px, g_ui.tip_next_color, 1, lines, count, widest);
    append_wrapped(modules, g_ui.tip_hint.data(), wrap_px, kGrey, 4, lines, count, widest);
    if (count == 0) return;

    int total_h = 10;
    for (std::size_t i = 0; i < count; ++i) {
        total_h += lines[i].gap_before + kLineHeight;
    }
    total_h += 2;
    int width = std::clamp(static_cast<int>(widest) + 18, 220, 326);
    width = std::min(width, max_width);
    int left = p.left - width - 8;
    left = std::max(4, std::min(left, static_cast<int>(p.screen_w) - width - 4));
    int top = g_ui.mouse_y - total_h / 2;
    const int bottom_margin = (left < 120) ? 108 : 56;
    top = std::max(4, std::min(top, static_cast<int>(p.screen_h) - total_h - bottom_margin));
    const Rect r{left, top, left + width, top + total_h};
    fill_rect(modules, r, 0xAC, 2);
    outline(modules, r, kPaletteGold);

    int y = top + 4;
    for (std::size_t i = 0; i < count; ++i) {
        y += lines[i].gap_before + kLineHeight;
        draw_text(modules, lines[i].text.data(), left + 9, y - 2, lines[i].color);
    }
}

bool is_down(UINT msg) noexcept {
    return msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK ||
           msg == WM_RBUTTONDOWN || msg == WM_RBUTTONDBLCLK ||
           msg == WM_MBUTTONDOWN || msg == WM_MBUTTONDBLCLK;
}

bool is_up(UINT msg) noexcept {
    return msg == WM_LBUTTONUP || msg == WM_RBUTTONUP || msg == WM_MBUTTONUP;
}

bool is_left_down(UINT msg) noexcept {
    return msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK;
}

int hit_icon(const PanelGeometry& p, unsigned tab, int x, int y) noexcept {
    if (tab == 0) {
        for (std::size_t i = 0; i < kElements.size(); ++i)
            if (contains(icon_rect(p, kElementX[i], kElementY[i]), x, y)) return static_cast<int>(i);
        for (std::size_t i = 0; i < kForms.size(); ++i)
            if (contains(icon_rect(p, kFormX[i], kFormY[i]), x, y)) return static_cast<int>(8 + i);
    } else if (tab == 1) {
        for (std::size_t i = 0; i < kMagicks.size(); ++i)
            if (contains(icon_rect(p, kMagickX[i], kMagickY[i]), x, y)) return static_cast<int>(14 + i);
    } else {
        for (std::size_t i = 0; i < kPassives.size(); ++i)
            if (contains(icon_rect(p, kPassiveX[i], kPassiveY[i]), x, y)) return static_cast<int>(28 + i);
    }
    return -1;
}

} // namespace

bool is_open() noexcept {
    return ui_var_open(d2::v113c::resolve_modules());
}

void set_open(bool open) noexcept {
    set_ui_var(open ? DWORD{0} : DWORD{1});
    if (!open) {
        g_ui.reset_armed = false;
        g_ui.pressed_button = -1;
        g_ui.pressed_icon = -1;
        g_ui.tooltip = false;
    }
}

void toggle_open() noexcept {
    const bool closing = is_open();
    set_ui_var(DWORD{2});
    if (closing) {
        g_ui.reset_armed = false;
        g_ui.pressed_icon = -1;
        g_ui.pressed_button = -1;
        g_ui.tooltip = false;
    }
}

bool contains_point(int mouse_x, int mouse_y) noexcept {
    const auto modules = d2::v113c::resolve_modules();
    if (!ui_var_open(modules)) return false;
    const auto p = geometry(modules);
    return mouse_x >= p.left && mouse_x < p.left + 320 &&
           mouse_y >= p.top && mouse_y < p.top + 432;
}

bool handle_keydown(WPARAM vk) noexcept {
    if (vk == 'K') {
        toggle_open();
        return true;
    }
    if (is_open() && vk >= '1' && vk <= '3') {
        g_ui.tab = static_cast<unsigned>(vk - '1');
        return true;
    }
    return false;
}

bool handle_mouse(UINT msg, int mouse_x, int mouse_y) noexcept {
    g_ui.mouse_x = mouse_x;
    g_ui.mouse_y = mouse_y;
    if (is_up(msg)) {
        g_ui.pressed_icon = -1;
        g_ui.pressed_button = -1;
    }
    if (!is_down(msg) && !is_up(msg)) return false;
    const auto modules = d2::v113c::resolve_modules();
    if (!ui_var_open(modules)) return false;
    const auto p = geometry(modules);
    if (mouse_x < p.left || mouse_x >= p.left + 320 ||
        mouse_y < p.top || mouse_y >= p.top + 432) return false;

    if (!is_left_down(msg)) return true;
    for (unsigned i = 0; i < 3; ++i) {
        if (contains(sidebar_tab_rect(p, i), mouse_x, mouse_y)) {
            g_ui.tab = i;
            g_ui.pressed_icon = -1;
            return true;
        }
    }
    if (contains(close_rect(p), mouse_x, mouse_y)) {
        g_ui.pressed_button = 1;
        set_open(false);
        return true;
    }
    if (contains(reset_rect(p), mouse_x, mouse_y)) {
        g_ui.pressed_button = 2;
        const DWORD now = GetTickCount();
        if (g_ui.reset_armed && now - g_ui.reset_armed_at <= 3000u) {
            shared::CastCommand command{};
            command.kind = shared::CommandKind::RespecUpgrades;
            if (shared::cast_bridge().push_cast(command)) g_ui.reset_armed = false;
        } else {
            g_ui.reset_armed = true;
            g_ui.reset_armed_at = now;
        }
        return true;
    }

    const int hit = hit_icon(p, g_ui.tab, mouse_x, mouse_y);
    g_ui.pressed_icon = hit;
    if (hit < 0) return true;
    const auto snapshot = shared::cast_bridge().snapshot_upgrades();
    if (g_ui.tab == 0) {
        if (hit < 8) (void)enqueue_upgrade(UpgradeCategory::Element, static_cast<std::size_t>(hit), snapshot);
        else (void)enqueue_upgrade(UpgradeCategory::Form, static_cast<std::size_t>(hit - 8), snapshot);
    } else if (g_ui.tab == 1) {
        const auto index = static_cast<std::size_t>(hit - 14);
        if (index < kMagicks.size())
            (void)enqueue_upgrade(UpgradeCategory::Magick, static_cast<std::size_t>(kMagicks[index]), snapshot);
    } else {
        (void)enqueue_upgrade(UpgradeCategory::Arcanum, static_cast<std::size_t>(hit - 28), snapshot);
    }
    return true;
}

void draw_skill_tree(const d2::v113c::Modules& modules) noexcept {
    reset_tooltip();
    if (!ui_var_open(modules) || !modules.d2gfx || !modules.d2win) return;
    const auto p = geometry(modules);
    const auto snapshot = shared::cast_bridge().snapshot_upgrades();
    ensure_sprites(modules);
    FontRestore restore_font(modules);

    for (unsigned i = 0; i < 4; ++i) {
        const int x = p.left + ((i & 1u) ? 256 : 0);
        const int y = ((i & 2u) ? p.bottom : p.bottom - 176);
        draw_cell(modules, g_back_cell, i, x, y);
    }
    const unsigned group = g_ui.tab == 0 ? 3u : g_ui.tab == 1 ? 2u : 1u;
    for (unsigned i = 0; i < 4; ++i) {
        const int x = p.left + ((i & 1u) ? 256 : 0);
        const int y = ((i & 2u) ? p.bottom : p.bottom - 176);
        draw_cell(modules, g_back_cell, group * 4u + i, x, y);
    }

    draw_sidebar(modules, p, snapshot);
    if (g_ui.tab == 0) draw_skill_icons(modules, p, snapshot);
    else if (g_ui.tab == 1) draw_magick_icons(modules, p, snapshot);
    else draw_arcanum(modules, p, snapshot);
    draw_buttons(modules, p);
    draw_tooltip(modules, p);
}

void unload_sprites(const char* reason) noexcept {
    (void)reason;
    const auto modules = d2::v113c::resolve_modules();
    const auto fn = d2::v113c::ordinal(modules.d2cmp, d2::v113c::d2cmp::DeleteCellFile);
    if (fn) {
        if (g_back_cell) (void)d2::patcher::call_stdcall<DWORD>(fn, g_back_cell);
        if (g_icons_cell) (void)d2::patcher::call_stdcall<DWORD>(fn, g_icons_cell);
        if (g_buttons_cell) (void)d2::patcher::call_stdcall<DWORD>(fn, g_buttons_cell);
    }
    g_back_cell = nullptr;
    g_icons_cell = nullptr;
    g_buttons_cell = nullptr;
    g_sprites_attempted = false;
    g_ui.reset_armed = false;
    g_ui.pressed_icon = -1;
    g_ui.pressed_button = -1;
    g_ui.tooltip = false;
}

void draw(const d2::v113c::Modules& modules, unsigned screen_w,
          unsigned screen_h, void* elements_cell) noexcept {
    (void)screen_w;
    (void)screen_h;
    (void)elements_cell;
    draw_skill_tree(modules);
}

} // namespace magicka::client::upgrade_ui
