#pragma once

#ifndef MAGICKA_SERVER_SPELL_WORLD_HPP
#define MAGICKA_SERVER_SPELL_WORLD_HPP

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "core/magicka_core.hpp"
#include "shared/cast_bridge.hpp"

// D2 1.13c damage packet. Kept at global scope so it is layout-compatible with
// the packet handed to D2Game's damage pipeline.
#ifndef MAGICKA_D2_DAMAGE_STRC_DEFINED
#define MAGICKA_D2_DAMAGE_STRC_DEFINED
struct D2DamageStrc {
    std::uint32_t dwHitFlags;        // +0x00
    std::uint32_t dwResultFlags;     // +0x04
    std::int32_t dwPhysDamage;       // +0x08
    std::int32_t dwEnDmgPct;         // +0x0C
    std::int32_t dwFireDamage;       // +0x10
    std::int32_t dwBurnDamage;       // +0x14
    std::int32_t dwBurnLen;          // +0x18
    std::int32_t dwLtngDamage;       // +0x1C
    std::int32_t dwMagDamage;        // +0x20
    std::int32_t dwColdDamage;       // +0x24
    std::int32_t dwPoisDamage;       // +0x28
    std::int32_t dwPoisLen;          // +0x2C
    std::int32_t dwColdLen;          // +0x30
    std::int32_t dwFrzLen;           // +0x34
    std::int32_t dwLifeLeech;        // +0x38
    std::int32_t dwManaLeech;        // +0x3C
    std::int32_t dwStamLeech;        // +0x40
    std::int32_t dwStunLen;          // +0x44
    std::int32_t dwAbsLife;          // +0x48
    std::int32_t dwTotalDamage;      // +0x4C
    std::uint32_t _50[4];
    std::uint32_t dwHitClass;        // +0x60
    std::uint8_t bHitClassActiveSet; // +0x64
    std::uint8_t eConvType;          // +0x65
    std::uint8_t _66[2];
    std::int32_t dwConvPct;          // +0x68
    std::uint32_t _6C;
};
#endif // MAGICKA_D2_DAMAGE_STRC_DEFINED

namespace magicka::server::world {

struct Point {
    std::int32_t x = 0;
    std::int32_t y = 0;
};

// Per-unit Magicka state. Keyed by D2 unit id.
struct UnitMagickaState {
    CasterState caster{};
    float coldMagnitude = 0.0f;
    float burningDps = 60.0f;
    float healingTimerSec = 0.0f;
    float healingTickAccum = 0.0f;
    float healingOverchargeBonus = 0.0f;
    float burnTickAccum = 0.0f;
    float dripSoundTimer = 0.0f;
    float fireSoundTimer = 0.0f;
    ShieldSubtype selfShieldType = ShieldSubtype::None;
    float shieldHp = 0.0f;
    float shieldMaxHp = 0.0f;
    unsigned iceArmorCount = 0;
    unsigned earthArmorCount = 0;
    Elements wardElements = Elements::None;
    float wardTimerSec = 0.0f;
    float wardMaxTimerSec = 0.0f;
    bool hasteActive = false;
    float hasteTimerSec = 0.0f;
    float aegisBuffTimerSec = 0.0f;
    bool invisibilityActive = false;
    float invisibilityTimerSec = 0.0f;
    bool weaponImbued = false;
    SpellBlueprint imbuedSpell{};
    std::uint32_t zapFlashUntilMs = 0;
    std::uint32_t drySteamUntilMs = 0;
    std::uint32_t selfCastFlashUntilMs = 0;
    Elements selfCastElements = Elements::None;
    bool enemyDefensesInitialized = false;
    float wardSuppressedSec = 0.0f;
    std::int32_t lastObservedHpFixed = 0;
    float regenAccumSec = 0.0f;
    bool allowNextHpIncrease = false;
    bool overchargeEnabled = false;
    std::uint8_t lastActNo = 0;
    std::uint32_t lastSeenTickSeq = 0;
    std::uint32_t lastIncomingStatusTickMs = 0;
};

// Server-authoritative spell object (shields, mines, walls, storms, ...).
struct WorldObject {
    shared::WorldObjectKind kind = shared::WorldObjectKind::ShieldDisc;
    std::uint32_t ownerId = 0;
    std::uint8_t actNo = 0;
    Point pos{};
    Point dir{};
    float radius = 2.5f;
    float hp = 500.0f;
    float maxHp = 500.0f;
    float hpDecayPerSec = 0.0f;
    float ttlSec = 10.0f;
    float pulseAccum = 0.0f;
    float armDelaySec = 0.0f;
    bool detonateArmed = false;
    float detonateTimerSec = 0.0f;
    bool destroyed = false;
    bool greaseIgnited = false;
    std::uint32_t greaseIgniteTickMs = 0;
    float overchargeBonus = 0.0f;
    SpellBlueprint spell{};
};

std::uint64_t make_unit_key(std::uint8_t unitType, std::uint32_t unitId);
std::uint8_t unit_key_type(std::uint64_t key);
std::uint32_t unit_key_id(std::uint64_t key);

UnitMagickaState& get_unit_state(std::uint64_t unitKey);
UnitMagickaState* find_unit_state(std::uint64_t unitKey);
std::unordered_map<std::uint64_t, UnitMagickaState>& all_unit_states();
void prune_stale_unit_states(const std::vector<std::uint64_t>& activePlayerKeys,
                             std::uint32_t currentTickSeq = 0);
void clear_all_states();

using SoundCallbackFn = void (*)(std::uint32_t playerId, std::int32_t soundId);
void set_sound_callback(SoundCallbackFn callback);

// Re-entrancy guard so filtering the same hit twice does not double status
// multipliers.
bool& in_magicka_hit_guard();

struct HitGuardScope {
    bool previous;
    HitGuardScope() : previous(in_magicka_hit_guard()) {
        in_magicka_hit_guard() = true;
    }
    ~HitGuardScope() { in_magicka_hit_guard() = previous; }
    HitGuardScope(const HitGuardScope&) = delete;
    HitGuardScope& operator=(const HitGuardScope&) = delete;
};

float self_damage_scale(std::int32_t playerMaxHpFixed);
float enemy_damage_scale(std::int32_t playerMaxHpFixed,
                         std::int32_t playerLevel = 0);

StatusReaction apply_element_status(UnitMagickaState& st, Elements elements,
                                    bool selfCast, std::uint32_t tickMs,
                                    bool isPlayer,
                                    std::uint32_t playerId = 0);

bool is_protected_from_rain(std::uint64_t unitKey, std::uint8_t actNo,
                            const Point& pos);

void add_world_object(const WorldObject& obj);
std::vector<WorldObject>& world_objects();

std::vector<shared::WorldObjectVisual> build_world_object_visuals(
    std::uint32_t tickMs, std::uint8_t actNo, const Point& viewerPos,
    float maxRadius);

// Boosts the player's personal shield or the nearest disc/sphere shield.
bool has_boostable_shield(std::uint32_t playerId, std::uint8_t actNo,
                          const Point& playerPos);
bool boost_shields(std::uint32_t playerId, std::uint8_t actNo,
                   const Point& playerPos, float overchargeMult = 1.0f);
float absorb_damage_with_mana(void* unit, std::uint32_t playerId,
                              float damageHp, const UpgradeProfile& profile);

void nullify_all(std::uint8_t actNo = 0xFFu);

void update_player_speed(void* player, std::uint32_t playerId,
                         std::uint8_t queueCount);
bool get_last_target_velocity(std::uint32_t playerId, std::int32_t& out);
void revert_player_speed(void* player, std::uint32_t playerId);
void clear_player_speed_tracking(std::uint32_t playerId);

void filter_incoming_damage(void* pGame, void* pAttacker, void* pDefender,
                            D2DamageStrc* pDamage, bool bApplyResists = true);

} // namespace magicka::server::world

#endif // MAGICKA_SERVER_SPELL_WORLD_HPP
