#pragma once

#ifndef MAGICKA_SERVER_D2_SERVER_API_HPP
#define MAGICKA_SERVER_D2_SERVER_API_HPP

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#include "core/monster_tactics.hpp"
#include "core/upgrades.hpp"
#include "d2/d2_113c.hpp"
#include "server/spell_world.hpp"
#include "shared/monster_flags.hpp"

// Low-level D2 1.13c server helpers. Header-only: every entry point is inline
// and the raw call stubs are internal-linkage naked thunks, so this header can
// be included from any translation unit without ODR collisions.
// Requires -masm=intel (the inline asm below is Intel syntax).

namespace magicka::server::d2api {

// ---------------------------------------------------------------- structures

// Missile parameter packet consumed by D2Game's CreateMissileFromParams.
struct D2MissileStrc {
    std::uint32_t dwFlags;       // +0x00
    void* pOwner;                // +0x04
    void* pOrigin;               // +0x08
    std::uint32_t _0C;
    std::int32_t nMissile;       // +0x10
    std::uint32_t _14[2];
    std::int32_t nTargetX;       // +0x1C
    std::int32_t nTargetY;       // +0x20
    std::uint32_t _24[2];
    std::int32_t nSkill;         // +0x2C
    std::int32_t nSkillLevel;    // +0x30
    std::uint32_t _34[10];
};
static_assert(sizeof(D2MissileStrc) == 0x5C, "D2MissileStrc layout");
static_assert(offsetof(D2MissileStrc, dwFlags) == 0x00, "dwFlags offset");
static_assert(offsetof(D2MissileStrc, pOwner) == 0x04, "pOwner offset");
static_assert(offsetof(D2MissileStrc, pOrigin) == 0x08, "pOrigin offset");
static_assert(offsetof(D2MissileStrc, nMissile) == 0x10, "nMissile offset");
static_assert(offsetof(D2MissileStrc, nTargetX) == 0x1C, "nTargetX offset");
static_assert(offsetof(D2MissileStrc, nTargetY) == 0x20, "nTargetY offset");
static_assert(offsetof(D2MissileStrc, nSkill) == 0x2C, "nSkill offset");
static_assert(offsetof(D2MissileStrc, nSkillLevel) == 0x30, "nSkillLevel offset");

// ----------------------------------------------------------------- constants

constexpr std::uintptr_t kRoomUnitFirst = 0x74;
constexpr std::uintptr_t kUnitType = 0x00;
constexpr std::uintptr_t kUnitTxtFileNo = 0x04;
constexpr std::uintptr_t kUnitId = 0x0C;
constexpr std::uintptr_t kUnitMode = 0x10;
constexpr std::uintptr_t kUnitMonsterData = 0x14;
constexpr std::uintptr_t kMonDataFlags = 0x16;
constexpr std::uintptr_t kMonDataEnchants = 0x1C;
constexpr std::uintptr_t kUnitFlags = 0xC4;
constexpr std::uintptr_t kRoomNext = 0xE8;
constexpr std::uint8_t kMonBitSuperUnique = 0x02;
constexpr std::uint8_t kMonBitChamp = 0x04;
constexpr std::uint8_t kMonBitBoss = 0x08;
constexpr std::uint8_t kMonBitMinion = 0x10;

static_assert(assets::kMonFlagUndead == tactics::kMonFlagUndead, "mon presets: undead flag");
static_assert(assets::kMonFlagHighUndead == tactics::kMonFlagHighUndead, "mon presets: high undead flag");
static_assert(assets::kMonFlagDemon == tactics::kMonFlagDemon, "mon presets: demon flag");
static_assert(assets::kMonFlagBoss == tactics::kMonFlagBoss, "mon presets: boss flag");
static_assert(assets::kMonFlagWaterDweller == tactics::kMonFlagWaterDweller, "mon presets: water dweller flag");
static_assert(assets::kMonFlagArmoredType == tactics::kMonFlagArmoredType, "mon presets: armored type flag");
static_assert(assets::kMonFlagRegenBrute == tactics::kMonFlagRegenBrute, "mon presets: regen brute flag");
constexpr std::uint32_t kDeadFlag = 0x10000;
constexpr std::uint32_t kHitActiveSpell = 0x20;
constexpr std::uint32_t kHitFriendlyFire = 0x1000;
constexpr std::uint32_t kSuccessfulHit = 0x0001;

// Unit stat ids used by the hitpoint helpers.
constexpr std::uint32_t kStatHp = 6;
constexpr std::uint32_t kStatHpMax = 7;
constexpr std::uint32_t kStatMana = 8;
constexpr std::uint32_t kStatMaxMana = 9;
constexpr std::uint32_t kStatLevel = 12;

// Unit walk limits (guards against corrupted room/unit chains).
constexpr std::size_t kUnitWalkLimit = 512;
constexpr std::size_t kRoomWalkLimit = 64;

// ------------------------------------------------------------- address fetch

struct DllFunctionCache {
    struct Entry {
        std::uintptr_t key = 0;
        std::uintptr_t address = 0;
        bool used = false;
    };
    static constexpr std::size_t kCapacity = 64;
    std::uintptr_t moduleBase = 0;
    Entry entries[kCapacity]{};
    std::size_t nextVictim = 0;

    void reset(std::uintptr_t base) noexcept {
        moduleBase = base;
        for (Entry& entry : entries) entry = Entry{};
        nextVictim = 0;
    }

    std::uintptr_t find(std::uintptr_t key) const noexcept {
        for (const Entry& entry : entries) {
            if (entry.used && entry.key == key) return entry.address;
        }
        return 0;
    }

    void insert(std::uintptr_t key, std::uintptr_t address) noexcept {
        for (Entry& entry : entries) {
            if (!entry.used) {
                entry.key = key;
                entry.address = address;
                entry.used = true;
                return;
            }
        }
        entries[nextVictim % kCapacity] = Entry{key, address, true};
        nextVictim = (nextVictim + 1) % kCapacity;
    }
};

inline std::uintptr_t game_fn(std::uintptr_t offset) noexcept {
    static DllFunctionCache cache;
    const std::uintptr_t base =
        reinterpret_cast<std::uintptr_t>(GetModuleHandleA("D2Game.dll"));
    if (base == 0) return 0;
    if (cache.moduleBase != base) cache.reset(base);
    const std::uintptr_t cached = cache.find(offset);
    if (cached != 0) return cached;
    const std::uintptr_t resolved = d2::v113c::rva(base, offset);
    if (resolved != 0) cache.insert(offset, resolved);
    return resolved;
}

inline std::uintptr_t common_fn(std::uint16_t ordinal) noexcept {
    static DllFunctionCache cache;
    const std::uintptr_t base =
        reinterpret_cast<std::uintptr_t>(GetModuleHandleA("D2Common.dll"));
    if (base == 0) return 0;
    if (cache.moduleBase != base) cache.reset(base);
    const std::uintptr_t key = static_cast<std::uintptr_t>(ordinal);
    const std::uintptr_t cached = cache.find(key);
    if (cached != 0) return cached;
    const std::uintptr_t resolved = d2::v113c::ordinal(base, ordinal);
    if (resolved != 0) cache.insert(key, resolved);
    return resolved;
}

// ------------------------------------------------------------- raw accessors

inline std::uint32_t read_u32(const void* base, std::uintptr_t offset) noexcept {
    return *reinterpret_cast<const std::uint32_t*>(
        static_cast<const std::uint8_t*>(base) + offset);
}

inline void* read_ptr(const void* base, std::uintptr_t offset) noexcept {
    return *reinterpret_cast<void* const*>(
        static_cast<const std::uint8_t*>(base) + offset);
}

inline tactics::MonsterTacticsInfo read_monster_tactics(void* unit) noexcept {
    tactics::MonsterTacticsInfo info{};
    if (unit == nullptr || read_u32(unit, kUnitType) != 1u) {
        return info;
    }
    info.monFlags = assets::monster_flags(read_u32(unit, kUnitTxtFileNo));
    if (void* mdata = read_ptr(unit, kUnitMonsterData)) {
        const auto* bytes = static_cast<const std::uint8_t*>(mdata);
        const std::uint8_t flags = bytes[kMonDataFlags];
        info.isChampion = (flags & kMonBitChamp) != 0;
        info.isUnique = (flags & (kMonBitSuperUnique | kMonBitBoss)) != 0;
        info.isMinion = (flags & kMonBitMinion) != 0;
        std::memcpy(info.enchants.data(), bytes + kMonDataEnchants,
                    info.enchants.size());
    }
    return info;
}

inline bool get_position(void* unit, world::Point& pos) noexcept {
    const std::uintptr_t fn = common_fn(d2::v113c::d2common::GetPosition);
    if (unit == nullptr || fn == 0) return false;
    using Fn = void(__attribute__((stdcall)) *)(void*, POINT*);
    POINT native{};
    reinterpret_cast<Fn>(fn)(unit, &native);
    pos = {native.x, native.y};
    return true;
}

inline void* get_room(void* unit) noexcept {
    if (unit == nullptr) return nullptr;
    const std::uintptr_t room_fn = common_fn(d2::v113c::d2common::GetRoomFromUnit);
    if (room_fn == 0) return nullptr;
    using RoomFn = void*(__attribute__((stdcall)) *)(void*);
    return reinterpret_cast<RoomFn>(room_fn)(unit);
}

inline std::uint32_t get_level_id(void* unit) noexcept {
    void* room = get_room(unit);
    if (room == nullptr) return 0u;
    const std::uintptr_t lvl_fn =
        common_fn(d2::v113c::d2common::GetLevelIdFromRoom);
    if (lvl_fn == 0) return 0u;
    using LvlFn = std::uint32_t(__attribute__((stdcall)) *)(void*);
    return reinterpret_cast<LvlFn>(lvl_fn)(room);
}

inline std::uint8_t act_from_level_id(std::uint32_t levelId) noexcept {
    if (levelId == 0u) return 0u;
    if (levelId <= 39u) return 0u;
    if (levelId <= 74u) return 1u;
    if (levelId <= 102u) return 2u;
    if (levelId <= 108u) return 3u;
    return 4u;
}

inline bool is_town_level(std::uint32_t levelId) noexcept {
    return levelId == 1u || levelId == 40u || levelId == 75u ||
           levelId == 103u || levelId == 109u;
}

inline std::uint8_t get_unit_act(void* unit) noexcept {
    if (unit == nullptr) return 0u;
    const std::uint32_t lvl = get_level_id(unit);
    if (lvl != 0u) return act_from_level_id(lvl);
    return static_cast<std::uint8_t>(read_u32(unit, 0x18) & 0xFFu);
}

inline bool is_dead(void* unit) noexcept {
    if (unit == nullptr) return true;
    if ((read_u32(unit, kUnitFlags) & kDeadFlag) != 0) return true;

    const std::uint32_t type = read_u32(unit, kUnitType);
    const std::uint32_t mode = read_u32(unit, kUnitMode);
    if (type == 0u) return mode == 0u || mode == 0x11u;
    if (type == 1u) return mode == 0u || mode == 0x0Cu;
    return mode == 0u;
}

template <typename Fn>
void for_each_unit(void* player, Fn&& fn) {
    const std::uintptr_t room_fn = common_fn(d2::v113c::d2common::GetRoomFromUnit);
    const std::uintptr_t adjacent_fn = common_fn(
        d2::v113c::d2common::GetAdjacentRoomsListFromRoom);
    if (player == nullptr || room_fn == 0 || adjacent_fn == 0) return;
    using RoomFn = void*(__attribute__((stdcall)) *)(void*);
    using AdjacentFn = void(__attribute__((stdcall)) *)(void*, void***, int*);
    void* room = reinterpret_cast<RoomFn>(room_fn)(player);
    if (room == nullptr) return;
    void** adjacent = nullptr;
    int adjacent_count = 0;
    reinterpret_cast<AdjacentFn>(adjacent_fn)(room, &adjacent, &adjacent_count);
    std::vector<void*> rooms;
    rooms.reserve(1u + std::min<std::size_t>(
        adjacent_count > 0 ? static_cast<std::size_t>(adjacent_count) : 0u,
        kRoomWalkLimit));
    rooms.push_back(room);
    for (int i = 0; adjacent != nullptr && i < adjacent_count &&
                    static_cast<std::size_t>(i) < kRoomWalkLimit; ++i) {
        if (adjacent[i] != nullptr &&
            std::find(rooms.begin(), rooms.end(), adjacent[i]) == rooms.end()) {
            rooms.push_back(adjacent[i]);
        }
    }
    std::size_t walked = 0;
    for (void* current_room : rooms) {
        for (void* unit = read_ptr(current_room, kRoomUnitFirst);
             unit != nullptr && walked < kUnitWalkLimit;
             unit = read_ptr(unit, kRoomNext), ++walked) {
            if (read_u32(unit, kUnitType) <= 1u && !is_dead(unit)) {
                fn(unit);
            }
        }
        if (walked >= kUnitWalkLimit) break;
    }
}

inline bool within_radius(const world::Point& a, const world::Point& b,
                          float radius) noexcept {
    const float dx = static_cast<float>(a.x - b.x);
    const float dy = static_cast<float>(a.y - b.y);
    return dx * dx + dy * dy <= radius * radius;
}

// Converts a float amount into D2's 8.8 fixed-point damage units.
inline std::int32_t fixed_damage(float damage) noexcept {
    if (!std::isfinite(damage)) {
        return 0;
    }
    const double scaled = static_cast<double>(damage) * 256.0;
    const double bounded = std::max<double>(
        static_cast<double>(INT32_MIN),
        std::min<double>(static_cast<double>(INT32_MAX), scaled));
    return static_cast<std::int32_t>(std::lround(bounded));
}

inline bool get_hitpoints(void* unit, std::int32_t& current,
                          std::int32_t& maximum) {
    const std::uintptr_t get_fn = common_fn(d2::v113c::d2common::GetUnitStat);
    if (unit == nullptr || get_fn == 0) return false;
    using Fn = std::int32_t(__attribute__((stdcall)) *)(void*, std::uint32_t,
                                                        std::uint32_t);
    const auto get_stat = reinterpret_cast<Fn>(get_fn);
    current = get_stat(unit, kStatHp, 0);
    maximum = get_stat(unit, kStatHpMax, 0);
    return maximum > 0;
}

inline std::int32_t get_unit_level(void* unit) {
    const std::uintptr_t get_fn = common_fn(d2::v113c::d2common::GetUnitStat);
    if (unit == nullptr || get_fn == 0) return 1;
    using Fn = std::int32_t(__attribute__((stdcall)) *)(void*, std::uint32_t,
                                                        std::uint32_t);
    const std::int32_t level = reinterpret_cast<Fn>(get_fn)(unit, kStatLevel, 0);
    if (level <= 0) return 1;
    return std::clamp(level, 1, 99);
}

inline void set_hitpoints(void* unit, std::int32_t value) {
    const std::uintptr_t set_fn = common_fn(d2::v113c::d2common::SetUnitStat);
    if (unit == nullptr || set_fn == 0) return;
    using Fn = void(__attribute__((stdcall)) *)(void*, std::uint32_t,
                                                std::int32_t, std::uint32_t);
    reinterpret_cast<Fn>(set_fn)(unit, kStatHp, value, 0);
}

inline void heal_unit(void* unit, float amount) {
    if (unit == nullptr || is_dead(unit)) return;
    std::int32_t current = 0;
    std::int32_t maximum = 0;
    if (!get_hitpoints(unit, current, maximum) || current < 0) return;
    const std::int64_t healed = static_cast<std::int64_t>(current) +
                                fixed_damage(std::max(0.0f, amount));
    set_hitpoints(unit,
                  static_cast<std::int32_t>(std::min<std::int64_t>(maximum, healed)));
}

inline bool get_mana(void* unit, std::int32_t& current, std::int32_t& maximum) {
    const std::uintptr_t get_fn = common_fn(d2::v113c::d2common::GetUnitStat);
    if (unit == nullptr || get_fn == 0) return false;
    using Fn = std::int32_t(__attribute__((stdcall)) *)(void*, std::uint32_t,
                                                        std::uint32_t);
    const auto get_stat = reinterpret_cast<Fn>(get_fn);
    current = get_stat(unit, kStatMana, 0);
    maximum = get_stat(unit, kStatMaxMana, 0);
    return maximum > 0;
}

inline void set_mana(void* unit, std::int32_t value) {
    const std::uintptr_t set_fn = common_fn(d2::v113c::d2common::SetUnitStat);
    if (unit == nullptr || set_fn == 0) return;
    using Fn = void(__attribute__((stdcall)) *)(void*, std::uint32_t,
                                                std::int32_t, std::uint32_t);
    reinterpret_cast<Fn>(set_fn)(unit, kStatMana, std::max<std::int32_t>(0, value), 0);
}

inline float consume_mana_for_overcharge(void* unit, float cost) {
    if (unit == nullptr || is_dead(unit)) return 0.0f;
    std::int32_t current = 0;
    std::int32_t maximum = 0;
    if (!get_mana(unit, current, maximum) || current <= 0) return 0.0f;
    const float curMana = static_cast<float>(current) / 256.0f;
    const float factor = ::magicka::OverchargeSpendFraction(curMana, cost);
    if (factor <= 0.0f) return 0.0f;
    const std::int32_t spend = fixed_damage(cost * factor);
    set_mana(unit, std::max<std::int32_t>(0, current - spend));
    return factor;
}

inline bool spend_exact_mana(void* unit, float amount) {
    if (amount <= 0.0f) return true;
    if (unit == nullptr || is_dead(unit)) return false;
    std::int32_t current = 0;
    std::int32_t maximum = 0;
    if (!get_mana(unit, current, maximum)) return false;
    const std::int32_t need = fixed_damage(amount);
    if (current < need) return false;
    set_mana(unit, current - need);
    return true;
}

// ------------------------------------------------------- 1.13c call thunks

// `static` inside the C linkage block keeps these thunks TU-local, so including
// this header from several translation units does not create duplicate symbols.
extern "C" {

// SUNITDMG_ApplyDamage(pGame, pAttacker, pDefender, 1, pDamage) with the
// verified 1.13c ebx/eax/esi/edi register setup.
__attribute__((naked, unused)) static void __cdecl call_sunitdmg_apply_damage(
    std::uintptr_t, void*, void*, void*, D2DamageStrc*) {
    __asm__ __volatile__(
        "push ebx\n\t"
        "push esi\n\t"
        "push edi\n\t"
        "mov ebx, DWORD PTR [esp+0x10]\n\t"
        "mov eax, DWORD PTR [esp+0x1C]\n\t"
        "mov esi, DWORD PTR [esp+0x14]\n\t"
        "mov edi, DWORD PTR [esp+0x18]\n\t"
        "push DWORD PTR [esp+0x20]\n\t"
        "push 1\n\t"
        "push edi\n\t"
        "push esi\n\t"
        "call ebx\n\t"
        "pop edi\n\t"
        "pop esi\n\t"
        "pop ebx\n\t"
        "ret\n\t");
}

// SUNITDMG_ExecuteHitReactions(pGame, pAttacker, pDefender, pDamage).
__attribute__((naked, unused)) static void __cdecl call_sunitdmg_hit_reactions(
    std::uintptr_t, void*, void*, void*, D2DamageStrc*) {
    __asm__ __volatile__(
        "push ebx\n\t"
        "push esi\n\t"
        "push edi\n\t"
        "mov ebx, DWORD PTR [esp+0x10]\n\t"
        "mov eax, DWORD PTR [esp+0x1C]\n\t"
        "mov esi, DWORD PTR [esp+0x14]\n\t"
        "mov edi, DWORD PTR [esp+0x18]\n\t"
        "push DWORD PTR [esp+0x20]\n\t"
        "push edi\n\t"
        "push esi\n\t"
        "call ebx\n\t"
        "pop edi\n\t"
        "pop esi\n\t"
        "pop ebx\n\t"
        "ret\n\t");
}

// d2game::Teleport(pGame, pUnit, nX, nY, bSkipWalkCheck, 0) -> BOOL.
__attribute__((naked, unused)) static std::int32_t __cdecl call_sunit_teleport_ex(
    std::uintptr_t, void*, void*, std::int32_t, std::int32_t, std::int32_t) {
    __asm__ __volatile__(
        "push ebx\n\t"
        "push esi\n\t"
        "push edi\n\t"
        "mov ebx, DWORD PTR [esp+0x10]\n\t"
        "mov esi, DWORD PTR [esp+0x14]\n\t"
        "mov edi, DWORD PTR [esp+0x18]\n\t"
        "mov ecx, DWORD PTR [esp+0x1C]\n\t"
        "mov eax, DWORD PTR [esp+0x20]\n\t"
        "mov edx, DWORD PTR [esp+0x24]\n\t"
        "push 0\n\t"
        "push edx\n\t"
        "push edi\n\t"
        "push esi\n\t"
        "xor edx, edx\n\t"
        "call ebx\n\t"
        "pop edi\n\t"
        "pop esi\n\t"
        "pop ebx\n\t"
        "ret\n\t");
}

} // extern "C"

// --------------------------------------------------------- high-level wrappers

inline void apply_d2_damage(void* game, void* attacker, void* defender,
                            D2DamageStrc* damage) {
    if (game == nullptr || attacker == nullptr || defender == nullptr ||
        damage == nullptr) {
        return;
    }
    const std::uintptr_t apply_fn =
        game_fn(d2::v113c::d2game::SunitDmgApplyDamage);
    if (apply_fn != 0) {
        call_sunitdmg_apply_damage(apply_fn, game, attacker, defender, damage);
    }
    const std::uintptr_t react_fn =
        game_fn(d2::v113c::d2game::SunitDmgExecuteHitReactions);
    if (react_fn != 0) {
        call_sunitdmg_hit_reactions(react_fn, game, attacker, defender, damage);
    }
}

inline bool has_line_collision(void* unit, std::int32_t x, std::int32_t y,
                               std::uint32_t mask) noexcept {
    if (unit == nullptr) return true;
    const std::uintptr_t fn =
        common_fn(d2::v113c::d2common::CheckUnitLineCollision);
    if (fn == 0) return false;
    using Fn = std::int32_t(__stdcall*)(void*, std::int32_t, std::int32_t,
                                        std::uint32_t);
    return reinterpret_cast<Fn>(fn)(unit, x, y, mask) != 0;
}

inline bool teleport_unit(void* game, void* unit, std::int32_t x,
                          std::int32_t y) {
    if (game == nullptr || unit == nullptr) return false;
    const std::uintptr_t fn = game_fn(d2::v113c::d2game::Teleport);
    if (fn == 0) return false;
    return call_sunit_teleport_ex(fn, game, unit, x, y, 0) != 0;
}

// Moves unit to exact verified coordinates (bSkipWalkCheck=1), avoiding
// FindFreeCoords(0x1C09) colliding with the unit's own 0x0400/0x0800 footprint
// during short-range shield/wall barrier pushbacks.
inline bool teleport_unit_exact(void* game, void* unit, std::int32_t x,
                                std::int32_t y) {
    if (game == nullptr || unit == nullptr) return false;
    const std::uintptr_t fn = game_fn(d2::v113c::d2game::Teleport);
    if (fn == 0) return false;
    return call_sunit_teleport_ex(fn, game, unit, x, y, 1) != 0;
}

inline void create_missile(void* game, void* player, const world::Point& target,
                           std::int32_t missile_id, std::int32_t level) {
    if (game == nullptr || player == nullptr) return;
    const std::uintptr_t fn = game_fn(d2::v113c::d2game::CreateMissileFromParams);
    if (fn == 0) return;
    D2MissileStrc params{};
    params.dwFlags = 0x20;
    params.pOwner = player;
    params.pOrigin = player;
    params.nMissile = missile_id;
    params.nTargetX = target.x;
    params.nTargetY = target.y;
    params.nSkill = 36;
    params.nSkillLevel = std::clamp(level, 1, 15);
    using Fn = void*(__attribute__((fastcall)) *)(void*, D2MissileStrc*);
    (void)reinterpret_cast<Fn>(fn)(game, &params);
}

inline bool knockback_unit(void* game, void* unit, const world::Point& from,
                           float distance) {
    if (game == nullptr || unit == nullptr) return false;
    world::Point pos{};
    if (!get_position(unit, pos)) return false;
    const float dx = static_cast<float>(pos.x - from.x);
    const float dy = static_cast<float>(pos.y - from.y);
    const float length = std::sqrt(dx * dx + dy * dy);
    float dir_x = 1.0f;
    float dir_y = 0.0f;
    if (length > 0.0001f) {
        dir_x = dx / length;
        dir_y = dy / length;
    }
    const float step = std::clamp(distance, 1.0f, 3.5f);
    const std::int32_t target_x =
        pos.x + static_cast<std::int32_t>(std::lround(dir_x * step));
    const std::int32_t target_y =
        pos.y + static_cast<std::int32_t>(std::lround(dir_y * step));
    return teleport_unit(game, unit, target_x, target_y);
}

} // namespace magicka::server::d2api

#endif // MAGICKA_SERVER_D2_SERVER_API_HPP
