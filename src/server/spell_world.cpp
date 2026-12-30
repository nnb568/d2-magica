#include "server/spell_world.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <unordered_map>
#include <vector>

#include "d2/d2_113c.hpp"
#include "core/monster_tactics.hpp"
#include "core/upgrades.hpp"
#include "server/upgrade_store.hpp"
#include "shared/cast_bridge.hpp"
#include "shared/magicka_assets.hpp"
#include "shared/monster_flags.hpp"

// The damage packet must stay layout-compatible with the one D2Game fills in
// for 1.13c, so every field Magicka reads or writes is pinned here.
static_assert(sizeof(D2DamageStrc) == 0x70, "D2DamageStrc must be 0x70 bytes in 1.13c");
static_assert(offsetof(D2DamageStrc, dwHitFlags) == 0x00, "D2DamageStrc::dwHitFlags offset");
static_assert(offsetof(D2DamageStrc, dwResultFlags) == 0x04, "D2DamageStrc::dwResultFlags offset");
static_assert(offsetof(D2DamageStrc, dwPhysDamage) == 0x08, "D2DamageStrc::dwPhysDamage offset");
static_assert(offsetof(D2DamageStrc, dwEnDmgPct) == 0x0C, "D2DamageStrc::dwEnDmgPct offset");
static_assert(offsetof(D2DamageStrc, dwFireDamage) == 0x10, "D2DamageStrc::dwFireDamage offset");
static_assert(offsetof(D2DamageStrc, dwBurnDamage) == 0x14, "D2DamageStrc::dwBurnDamage offset");
static_assert(offsetof(D2DamageStrc, dwBurnLen) == 0x18, "D2DamageStrc::dwBurnLen offset");
static_assert(offsetof(D2DamageStrc, dwLtngDamage) == 0x1C, "D2DamageStrc::dwLtngDamage offset");
static_assert(offsetof(D2DamageStrc, dwMagDamage) == 0x20, "D2DamageStrc::dwMagDamage offset");
static_assert(offsetof(D2DamageStrc, dwColdDamage) == 0x24, "D2DamageStrc::dwColdDamage offset");
static_assert(offsetof(D2DamageStrc, dwPoisDamage) == 0x28, "D2DamageStrc::dwPoisDamage offset");
static_assert(offsetof(D2DamageStrc, dwPoisLen) == 0x2C, "D2DamageStrc::dwPoisLen offset");
static_assert(offsetof(D2DamageStrc, dwColdLen) == 0x30, "D2DamageStrc::dwColdLen offset");
static_assert(offsetof(D2DamageStrc, dwFrzLen) == 0x34, "D2DamageStrc::dwFrzLen offset");
static_assert(offsetof(D2DamageStrc, dwLifeLeech) == 0x38, "D2DamageStrc::dwLifeLeech offset");
static_assert(offsetof(D2DamageStrc, dwManaLeech) == 0x3C, "D2DamageStrc::dwManaLeech offset");
static_assert(offsetof(D2DamageStrc, dwStamLeech) == 0x40, "D2DamageStrc::dwStamLeech offset");
static_assert(offsetof(D2DamageStrc, dwStunLen) == 0x44, "D2DamageStrc::dwStunLen offset");
static_assert(offsetof(D2DamageStrc, dwAbsLife) == 0x48, "D2DamageStrc::dwAbsLife offset");
static_assert(offsetof(D2DamageStrc, dwTotalDamage) == 0x4C, "D2DamageStrc::dwTotalDamage offset");
static_assert(offsetof(D2DamageStrc, _50) == 0x50, "D2DamageStrc::_50 offset");
static_assert(offsetof(D2DamageStrc, dwHitClass) == 0x60, "D2DamageStrc::dwHitClass offset");
static_assert(offsetof(D2DamageStrc, bHitClassActiveSet) == 0x64, "D2DamageStrc::bHitClassActiveSet offset");
static_assert(offsetof(D2DamageStrc, eConvType) == 0x65, "D2DamageStrc::eConvType offset");
static_assert(offsetof(D2DamageStrc, _66) == 0x66, "D2DamageStrc::_66 offset");
static_assert(offsetof(D2DamageStrc, dwConvPct) == 0x68, "D2DamageStrc::dwConvPct offset");
static_assert(offsetof(D2DamageStrc, _6C) == 0x6C, "D2DamageStrc::_6C offset");

namespace magicka::server::world {

namespace {

constexpr std::size_t kWorldObjectCap = 64;
constexpr std::uint32_t kVeloCityPercentStat = 67; // "velocitypercent"

// Fixed-point D2 stats are 1/256th of a display unit.
constexpr float kFixedPoint = 256.0f;
constexpr float kDamageFixedPoint = 256.0f;

std::unordered_map<std::uint64_t, UnitMagickaState> g_unitStates;
std::unordered_map<std::uint32_t, std::int32_t> g_speedBaselines;
std::unordered_map<std::uint32_t, std::int32_t> g_lastAppliedVelocity;
std::vector<WorldObject> g_worldObjects;
SoundCallbackFn g_soundCallback = nullptr;
thread_local bool g_inMagickaHitGuard = false;

void push_player_sound(std::uint32_t playerId, std::int32_t soundId) {
    if (soundId <= 0) return;
    if (g_soundCallback != nullptr) {
        g_soundCallback(playerId, soundId);
    }
}

std::uint8_t read_unit_act(const void* unit) {
    if (unit == nullptr) return 0u;
    const auto* bytes = static_cast<const std::uint8_t*>(unit);
    std::uint32_t act = 0u;
    std::memcpy(&act, bytes + 0x18, sizeof(act));
    return static_cast<std::uint8_t>(act & 0xFFu);
}

bool removed_status(StatusEffects before, StatusEffects after, StatusEffects status) {
    return HasStatus(before, status) && !HasStatus(after, status);
}

bool is_shield_armor(ShieldSubtype type) {
    return type == ShieldSubtype::StoneArmor || type == ShieldSubtype::IceArmor ||
           type == ShieldSubtype::IcedEarthArmor;
}

// D2 UnitAny: +0x00 = dwUnitType (0 = player, 1 = monster, ...), +0x0C = dwUnitId.
void read_unit_identity(const void* unit, std::uint8_t& unitType,
                        std::uint32_t& unitId) {
    unitType = 0;
    unitId = 0;
    if (unit == nullptr) {
        return;
    }
    const auto* bytes = static_cast<const std::uint8_t*>(unit);
    std::memcpy(&unitType, bytes + 0x00, sizeof(unitType));
    std::memcpy(&unitId, bytes + 0x0C, sizeof(unitId));
}

// Sum of every damage field Magicka can reduce (all fields are fixed point).
std::int64_t positive_damage_total(const D2DamageStrc& damage) {
    const std::int32_t values[] = {
        damage.dwPhysDamage, damage.dwFireDamage, damage.dwBurnDamage,
        damage.dwLtngDamage, damage.dwMagDamage,  damage.dwColdDamage,
        damage.dwPoisDamage};
    std::int64_t total = 0;
    for (std::int32_t value : values) {
        if (value > 0) {
            total += value;
        }
    }
    return total;
}

// D2Common #10973 is a 3-argument stdcall export (unit, stat, layer); passing a
// fourth argument would leave the stack unbalanced.
using GetUnitStatFn = std::int32_t(__stdcall*)(void*, std::uint32_t, std::uint32_t);
using SetUnitStatFn = void(__stdcall*)(void*, std::uint32_t, std::int32_t, std::uint32_t);
using UpdateAnimRateAndVelocityFn = void(__stdcall*)(void*, const char*, int);
using GetPositionFn = void(__stdcall*)(void*, POINT*);

GetUnitStatFn get_unit_stat_fn() {
    static const GetUnitStatFn fn = reinterpret_cast<GetUnitStatFn>(d2::v113c::ordinal(
        d2::v113c::resolve_modules().d2common, d2::v113c::d2common::GetUnitStat));
    return fn;
}

SetUnitStatFn set_unit_stat_fn() {
    static const SetUnitStatFn fn = reinterpret_cast<SetUnitStatFn>(d2::v113c::ordinal(
        d2::v113c::resolve_modules().d2common, d2::v113c::d2common::SetUnitStat));
    return fn;
}

UpdateAnimRateAndVelocityFn update_anim_rate_and_velocity_fn() {
    static const UpdateAnimRateAndVelocityFn fn =
        reinterpret_cast<UpdateAnimRateAndVelocityFn>(d2::v113c::ordinal(
            d2::v113c::resolve_modules().d2common,
            d2::v113c::d2common::UpdateAnimRateAndVelocity));
    return fn;
}

void refresh_unit_velocity(void* unit, std::int32_t line) {
    if (!unit) {
        return;
    }
    if (const UpdateAnimRateAndVelocityFn fn = update_anim_rate_and_velocity_fn()) {
        fn(unit, "spell_world.cpp", line);
    }
}

GetPositionFn get_position_fn() {
    static const GetPositionFn fn = reinterpret_cast<GetPositionFn>(d2::v113c::ordinal(
        d2::v113c::resolve_modules().d2common, d2::v113c::d2common::GetPosition));
    return fn;
}

std::int32_t read_unit_stat(void* unit, std::uint32_t stat) {
    const GetUnitStatFn fn = get_unit_stat_fn();
    return fn ? fn(unit, stat, 0) : 0;
}

bool read_unit_pos(void* unit, Point& out) {
    const GetPositionFn fn = get_position_fn();
    if (!unit || !fn) {
        return false;
    }
    POINT pt{};
    fn(unit, &pt);
    out.x = pt.x;
    out.y = pt.y;
    return true;
}

void write_unit_stat(void* unit, std::uint32_t stat, std::int32_t value) {
    const SetUnitStatFn fn = set_unit_stat_fn();
    if (fn) {
        fn(unit, stat, value, 0);
    }
}

float distance_squared(const Point& a, const Point& b) {
    const float dx = static_cast<float>(a.x - b.x);
    const float dy = static_cast<float>(a.y - b.y);
    return dx * dx + dy * dy;
}

float angle_diff_rad(float a, float b) {
    constexpr float kPiLocal = 3.14159265358979323846f;
    constexpr float kTwoPiLocal = kPiLocal * 2.0f;
    float diff = std::fmod(std::fabs(a - b), kTwoPiLocal);
    if (diff > kPiLocal) {
        diff = kTwoPiLocal - diff;
    }
    return diff;
}

// Tests whether the 2D segment A->B intersects the circle (or arc) centered at
// center with radius r. For a full sphere pass halfArc >= pi.
bool segment_hits_shield_arc(const Point& a, const Point& b, const Point& center,
                             float r, float arcAngle, float halfArc) {
    if (r <= 0.1f) {
        return false;
    }
    const float ax = static_cast<float>(a.x - center.x);
    const float ay = static_cast<float>(a.y - center.y);
    const float bx = static_cast<float>(b.x - center.x);
    const float by = static_cast<float>(b.y - center.y);
    const float dx = bx - ax;
    const float dy = by - ay;
    const float qa = dx * dx + dy * dy;
    if (qa < 0.0001f) {
        return false;
    }
    const float qb = 2.0f * (ax * dx + ay * dy);
    const float qc = (ax * ax + ay * ay) - r * r;
    const float disc = qb * qb - 4.0f * qa * qc;
    if (disc < 0.0f) {
        return false;
    }
    const float root = std::sqrt(disc);
    const float t1 = (-qb - root) / (2.0f * qa);
    const float t2 = (-qb + root) / (2.0f * qa);
    const auto check_t = [&](float t) {
        if (t < 0.0f || t > 1.0f) {
            return false;
        }
        if (halfArc >= 3.14f) {
            return true;
        }
        const float px = ax + dx * t;
        const float py = ay + dy * t;
        const float hitAngle = std::atan2(py, px);
        return angle_diff_rad(hitAngle, arcAngle) <= halfArc;
    };
    return check_t(t1) || check_t(t2);
}

} // namespace

std::uint64_t make_unit_key(std::uint8_t unitType, std::uint32_t unitId) {
    return (static_cast<std::uint64_t>(unitType) << 32) |
           static_cast<std::uint64_t>(unitId);
}

std::uint8_t unit_key_type(std::uint64_t key) {
    return static_cast<std::uint8_t>(key >> 32);
}

std::uint32_t unit_key_id(std::uint64_t key) {
    return static_cast<std::uint32_t>(key & 0xFFFFFFFFu);
}

UnitMagickaState& get_unit_state(std::uint64_t unitKey) {
    return g_unitStates[unitKey];
}

UnitMagickaState* find_unit_state(std::uint64_t unitKey) {
    auto it = g_unitStates.find(unitKey);
    return it == g_unitStates.end() ? nullptr : &it->second;
}

std::unordered_map<std::uint64_t, UnitMagickaState>& all_unit_states() {
    return g_unitStates;
}

void prune_stale_unit_states(const std::vector<std::uint64_t>& activePlayerKeys,
                             std::uint32_t currentTickSeq) {
    for (auto it = g_unitStates.begin(); it != g_unitStates.end();) {
        if (std::find(activePlayerKeys.begin(), activePlayerKeys.end(),
                      it->first) != activePlayerKeys.end()) {
            ++it;
            continue;
        }
        const UnitMagickaState& st = it->second;
        bool erase = false;
        if (currentTickSeq == 0u) {
            erase = st.caster.statuses == StatusEffects::None &&
                    !st.enemyDefensesInitialized;
        } else {
            const std::uint32_t age = currentTickSeq - st.lastSeenTickSeq;
            erase = age > 750u ||
                    (age > 250u && st.caster.statuses == StatusEffects::None &&
                     !st.enemyDefensesInitialized);
        }
        if (erase) {
            it = g_unitStates.erase(it);
        } else {
            ++it;
        }
    }
}

void clear_all_states() {
    g_unitStates.clear();
    g_speedBaselines.clear();
    g_lastAppliedVelocity.clear();
    g_worldObjects.clear();
}

void set_sound_callback(SoundCallbackFn callback) {
    g_soundCallback = callback;
}

bool& in_magicka_hit_guard() {
    return g_inMagickaHitGuard;
}

float self_damage_scale(std::int32_t playerMaxHpFixed) {
    const float maxHp = static_cast<float>(playerMaxHpFixed) / kFixedPoint;
    return std::clamp(maxHp / 1000.0f, 0.04f, 3.0f);
}

float enemy_damage_scale(std::int32_t playerMaxHpFixed, std::int32_t playerLevel) {
    if (playerLevel > 0) {
        const std::int32_t lvl = std::clamp(playerLevel, 1, 99);
        return 0.028f * std::pow(1.058f, static_cast<float>(lvl - 1));
    }
    return std::clamp((static_cast<float>(playerMaxHpFixed) / kFixedPoint) / 1500.0f,
                      0.028f, 15.0f);
}

StatusReaction apply_element_status(UnitMagickaState& st, Elements elements,
                                    bool selfCast, std::uint32_t tickMs,
                                    bool isPlayer, std::uint32_t playerId) {
    StatusReaction combined{};

    // Lightning is deliberately absent from this list: it must never clear Wet
    // (that would remove the electrocution combo), so it never touches the
    // caster's status set here.
    constexpr Elements kStatusOrder[] = {
        Elements::Water, Elements::Steam, Elements::Cold,
        Elements::Fire,  Elements::Life,  Elements::Poison,
    };

    for (Elements element : kStatusOrder) {
        if (!HasElement(elements, element)) {
            continue;
        }

        const StatusEffects before = st.caster.statuses;
        const StatusReaction reaction = ApplyStatusReaction(st.caster, element, selfCast);
        const StatusEffects after = st.caster.statuses;

        combined.statusApplied = combined.statusApplied || reaction.statusApplied;
        combined.statusRemoved = combined.statusRemoved || reaction.statusRemoved;
        combined.becameFrozen = combined.becameFrozen || reaction.becameFrozen;

        if (element == Elements::Cold && HasStatus(after, StatusEffects::Cold)) {
            st.coldMagnitude = 1.0f;
        }
        if (element == Elements::Fire && HasStatus(after, StatusEffects::Burning)) {
            st.caster.burningMagnitude =
                std::min(3.0f, st.caster.burningMagnitude + 1.0f);
            if (!HasStatus(before, StatusEffects::Burning)) {
                st.burningDps = 60.0f * st.caster.burningDpsMultiplier;
            } else {
                st.burningDps = std::max(
                    st.burningDps, 60.0f * st.caster.burningDpsMultiplier);
            }
        }
        if (element == Elements::Life && HasStatus(after, StatusEffects::Healing)) {
            st.healingTimerSec = 2.0f;
            st.healingTickAccum = 0.0f;
        }

        bool dried = false;
        if (element == Elements::Fire) {
            dried = removed_status(before, after, StatusEffects::Wet) ||
                    removed_status(before, after, StatusEffects::Cold) ||
                    removed_status(before, after, StatusEffects::Frozen);
        } else if (element == Elements::Water || element == Elements::Cold ||
                   element == Elements::Steam) {
            dried = removed_status(before, after, StatusEffects::Burning);
        }
        if (dried) {
            st.drySteamUntilMs = tickMs + 900u;
            if (isPlayer) {
                push_player_sound(playerId, assets::kSfxSteamSelf);
            }
        }

        if (!HasStatus(before, StatusEffects::Wet) &&
            HasStatus(after, StatusEffects::Wet) && isPlayer) {
            push_player_sound(playerId, assets::kSfxWaterDrip);
            st.dripSoundTimer = 4.5f;
        }

        if (reaction.becameFrozen && isPlayer) {
            push_player_sound(playerId, assets::kSfxIceFrozen);
        }

        if (element == Elements::Fire && !HasStatus(before, StatusEffects::Burning) &&
            HasStatus(after, StatusEffects::Burning) && isPlayer) {
            push_player_sound(playerId, assets::kSfxFireOnFire);
            st.fireSoundTimer = 2.5f;
        }
    }

    if (isPlayer && selfCast && combined.statusRemoved && playerId != 0u) {
        const auto profile = ::magicka::server::upgrades::profile_for(playerId);
        if (profile.passiveRanks[static_cast<std::size_t>(
                ::magicka::ArcanumPassive::AegisReflex)] > 0) {
            st.aegisBuffTimerSec = 2.0f;
        }
    }

    return combined;
}

bool is_protected_from_rain(std::uint64_t unitKey, std::uint8_t actNo,
                            const Point& pos) {
    if (const UnitMagickaState* st = find_unit_state(unitKey)) {
        if (st->selfShieldType == ShieldSubtype::PersonalShield && st->shieldHp > 0.0f) {
            return true;
        }
        if (HasElement(st->wardElements, Elements::Water)) {
            return true;
        }
    }

    for (const WorldObject& obj : g_worldObjects) {
        if (obj.kind != shared::WorldObjectKind::ShieldSphere ||
            obj.actNo != actNo) {
            continue;
        }
        const float radius = obj.radius > 0.0f ? obj.radius : 0.0f;
        if (distance_squared(pos, obj.pos) <= radius * radius) {
            return true;
        }
    }

    return false;
}

void add_world_object(const WorldObject& obj) {
    if (g_worldObjects.size() >= kWorldObjectCap) {
        g_worldObjects.erase(g_worldObjects.begin());
    }
    g_worldObjects.push_back(obj);
}

std::vector<WorldObject>& world_objects() {
    return g_worldObjects;
}

std::vector<shared::WorldObjectVisual> build_world_object_visuals(
    std::uint32_t tickMs, std::uint8_t actNo, const Point& viewerPos,
    float maxRadius) {
    std::vector<shared::WorldObjectVisual> visuals;
    visuals.reserve(g_worldObjects.size());
    const float maxDist2 = maxRadius * maxRadius;

    for (const WorldObject& obj : g_worldObjects) {
        if (obj.actNo != actNo) continue;
        if (maxRadius > 0.0f && distance_squared(viewerPos, obj.pos) > maxDist2) {
            continue;
        }
        shared::WorldObjectVisual visual;
        visual.kind = obj.kind;
        visual.x = obj.pos.x;
        visual.y = obj.pos.y;
        visual.dirX = obj.dir.x;
        visual.dirY = obj.dir.y;
        visual.radius = obj.radius;
        if (obj.kind == shared::WorldObjectKind::Mine) {
            visual.hpRatio = obj.detonateArmed ? 0.25f : 1.0f;
        } else {
            visual.hpRatio = obj.maxHp > 0.0f
                                 ? std::clamp(obj.hp / obj.maxHp, 0.0f, 1.0f)
                                 : 1.0f;
        }
        visual.elements = obj.spell.elements;
        if (obj.kind == shared::WorldObjectKind::GreasePuddle) {
            if (obj.greaseIgnited) {
                visual.elements = obj.spell.elements | Elements::Fire;
                const std::int32_t diff =
                    static_cast<std::int32_t>(tickMs - obj.greaseIgniteTickMs);
                const std::uint32_t elapsed =
                    diff > 0 ? std::min<std::uint32_t>(
                                   static_cast<std::uint32_t>(diff), 0x3FFFFFFFu)
                             : 0u;
                visual.dirX = static_cast<std::int32_t>(elapsed & 0x7FFFu);
                visual.dirY = static_cast<std::int32_t>((elapsed >> 15) & 0x7FFFu);
            } else {
                visual.elements = obj.spell.elements & ~Elements::Fire;
                visual.dirX = 0;
                visual.dirY = 0;
            }
        }
        visual.expiresTickMs = tickMs + static_cast<std::uint32_t>(
                                             std::max(0.0f, obj.ttlSec) * 1000.0f);
        visuals.push_back(visual);
    }

    return visuals;
}

namespace {

constexpr float kShieldReach = 14.0f; // sub-tiles

WorldObject* find_nearest_world_shield(std::uint8_t actNo,
                                       const Point& playerPos) {
    WorldObject* nearest = nullptr;
    float nearestDist2 = kShieldReach * kShieldReach;

    for (WorldObject& obj : g_worldObjects) {
        if (obj.actNo != actNo) continue;
        if (obj.kind != shared::WorldObjectKind::ShieldDisc &&
            obj.kind != shared::WorldObjectKind::ShieldSphere) {
            continue;
        }
        if (obj.hp <= 0.0f || obj.ttlSec <= 0.0f) {
            continue;
        }
        const float dist2 = distance_squared(playerPos, obj.pos);
        if (dist2 <= nearestDist2) {
            nearestDist2 = dist2;
            nearest = &obj;
        }
    }
    return nearest;
}

} // namespace

bool has_boostable_shield(std::uint32_t playerId, std::uint8_t actNo,
                          const Point& playerPos) {
    if (const UnitMagickaState* st = find_unit_state(make_unit_key(0u, playerId))) {
        if (st->selfShieldType == ShieldSubtype::PersonalShield &&
            st->shieldHp > 0.0f) {
            return true;
        }
    }
    return find_nearest_world_shield(actNo, playerPos) != nullptr;
}

float absorb_damage_with_mana(void* unit, std::uint32_t playerId,
                              float damageHp, const UpgradeProfile& profile) {
    if (unit == nullptr || damageHp <= 0.0f || playerId == 0u) {
        return 0.0f;
    }
    const UnitMagickaState* st = find_unit_state(make_unit_key(0u, playerId));
    if (st == nullptr || !st->overchargeEnabled) {
        return 0.0f;
    }
    const std::int32_t curManaFixed = read_unit_stat(unit, 8u);
    if (curManaFixed <= 0) {
        return 0.0f;
    }
    const float absorbRatio = ::magicka::ManaShieldAbsorbRatio(profile);
    const float costPerHp = ::magicka::ManaShieldCostPerHp(profile);
    if (absorbRatio <= 0.0f || costPerHp <= 0.0f) {
        return 0.0f;
    }
    const float absorbedHp =
        std::min(damageHp * absorbRatio,
                 (static_cast<float>(curManaFixed) / kDamageFixedPoint) / costPerHp);
    if (absorbedHp <= 0.0f) {
        return 0.0f;
    }
    const std::int32_t costFixed = static_cast<std::int32_t>(std::lround(
        absorbedHp * costPerHp * kDamageFixedPoint));
    const std::int32_t newManaFixed = std::max(0, curManaFixed - costFixed);
    if (const SetUnitStatFn fn = set_unit_stat_fn()) {
        fn(unit, 8u, newManaFixed, 0u);
    }
    return absorbedHp;
}

bool boost_shields(std::uint32_t playerId, std::uint8_t actNo,
                   const Point& playerPos, float overchargeMult) {
    UnitMagickaState& st = get_unit_state(make_unit_key(0u, playerId));
    const float boostScale =
        ::magicka::ShieldBoostMultiplier(
            ::magicka::server::upgrades::profile_for(playerId)) *
        std::max(1.0f, overchargeMult);

    if (st.selfShieldType == ShieldSubtype::PersonalShield && st.shieldHp > 0.0f) {
        const float amount = 50.0f * boostScale;
        const float cap = st.shieldMaxHp > 0.0f ? st.shieldMaxHp : st.shieldHp + amount;
        st.shieldHp = std::min(cap, st.shieldHp + amount);
        push_player_sound(playerId, assets::kSfxShield);
        return true;
    }

    WorldObject* nearest = find_nearest_world_shield(actNo, playerPos);
    if (!nearest) {
        return false;
    }

    nearest->hp = std::min(5000.0f, nearest->hp + 100.0f * boostScale);
    nearest->maxHp = std::min(5000.0f, std::max(nearest->maxHp, nearest->hp));
    nearest->ttlSec = std::max(nearest->ttlSec, 6.0f);
    push_player_sound(playerId, assets::kSfxShield);
    return true;
}

void nullify_all(std::uint8_t actNo) {
    if (actNo == 0xFFu) {
        g_worldObjects.clear();
    } else {
        g_worldObjects.erase(
            std::remove_if(g_worldObjects.begin(), g_worldObjects.end(),
                           [actNo](const WorldObject& o) {
                               return o.actNo == actNo;
                           }),
            g_worldObjects.end());
    }

    for (auto& entry : g_unitStates) {
        UnitMagickaState& st = entry.second;
        if (actNo != 0xFFu && st.lastActNo != actNo) {
            continue;
        }
        const std::uint8_t unitType = unit_key_type(entry.first);
        if (unitType == 0u) {
            st.caster = CasterState{};
            st.coldMagnitude = 0.0f;
            st.burningDps = 60.0f;
            st.healingTimerSec = 0.0f;
            st.healingTickAccum = 0.0f;
            st.healingOverchargeBonus = 0.0f;
            st.burnTickAccum = 0.0f;
            st.dripSoundTimer = 0.0f;
            st.fireSoundTimer = 0.0f;
            st.selfShieldType = ShieldSubtype::None;
            st.shieldHp = 0.0f;
            st.shieldMaxHp = 0.0f;
            st.iceArmorCount = 0;
            st.earthArmorCount = 0;
            st.wardElements = Elements::None;
            st.wardTimerSec = 0.0f;
            st.wardMaxTimerSec = 0.0f;
            st.hasteActive = false;
            st.hasteTimerSec = 0.0f;
            st.aegisBuffTimerSec = 0.0f;
            st.invisibilityActive = false;
            st.invisibilityTimerSec = 0.0f;
            continue;
        }
        if (unitType != 1u) {
            continue;
        }
        st.caster = CasterState{};
        st.coldMagnitude = 0.0f;
        st.burningDps = 60.0f;
        st.healingTimerSec = 0.0f;
        st.healingTickAccum = 0.0f;
        st.healingOverchargeBonus = 0.0f;
        st.burnTickAccum = 0.0f;
        st.dripSoundTimer = 0.0f;
        st.fireSoundTimer = 0.0f;
        if (st.wardElements != Elements::None) {
            st.wardSuppressedSec = 8.0f;
        }
        if (st.selfShieldType == ShieldSubtype::PersonalShield) {
            st.shieldHp = 0.0f;
            st.shieldMaxHp = 0.0f;
            st.selfShieldType = ShieldSubtype::None;
        } else if (st.selfShieldType == ShieldSubtype::StoneArmor &&
                   st.shieldHp > 0.0f) {
            st.shieldHp *= 0.5f;
            if (st.shieldHp <= 0.001f) {
                st.shieldHp = 0.0f;
                st.shieldMaxHp = 0.0f;
                st.selfShieldType = ShieldSubtype::None;
            }
        }
    }
}

void update_player_speed(void* player, std::uint32_t playerId,
                         std::uint8_t queueCount) {
    if (!player) {
        return;
    }
    if (!set_unit_stat_fn()) {
        return;
    }

    auto it = g_speedBaselines.find(playerId);
    std::int32_t baseline = 0;
    if (it == g_speedBaselines.end()) {
        baseline = read_unit_stat(player, kVeloCityPercentStat);
        g_speedBaselines.emplace(playerId, baseline);
    } else {
        baseline = it->second;
    }

    const auto profile = ::magicka::server::upgrades::profile_for(playerId);
    std::int32_t delta =
        -static_cast<std::int32_t>(std::lround(
             ::magicka::QueueSpeedPenaltyPerSlotPct(profile))) *
        static_cast<std::int32_t>(queueCount);

    if (const UnitMagickaState* st = find_unit_state(make_unit_key(0u, playerId))) {
        if (st->hasteActive) {
            delta += 60;
        }
        if (st->aegisBuffTimerSec > 0.0f) {
            delta += 10;
        }
        if (HasStatus(st->caster.statuses, StatusEffects::Frozen)) {
            delta -= 100;
        } else if (HasStatus(st->caster.statuses, StatusEffects::Cold)) {
            delta -= 45;
        }
        if (is_shield_armor(st->selfShieldType)) {
            delta -= 25;
        }
    }

    const std::int32_t target = std::max<std::int32_t>(25, baseline + delta);
    const auto prev_it = g_lastAppliedVelocity.find(playerId);
    const bool changed = (prev_it == g_lastAppliedVelocity.end() || prev_it->second != target);
    const std::int32_t current = read_unit_stat(player, kVeloCityPercentStat);
    if (current != target) {
        write_unit_stat(player, kVeloCityPercentStat, target);
    }
    if (changed || current != target) {
        refresh_unit_velocity(player, __LINE__);
        g_lastAppliedVelocity[playerId] = target;
    }
}

bool get_last_target_velocity(std::uint32_t playerId, std::int32_t& out) {
    const auto it = g_lastAppliedVelocity.find(playerId);
    if (it == g_lastAppliedVelocity.end()) {
        return false;
    }
    out = it->second;
    return true;
}

void revert_player_speed(void* player, std::uint32_t playerId) {
    if (!player) {
        return;
    }

    auto it = g_speedBaselines.find(playerId);
    if (it == g_speedBaselines.end()) {
        return;
    }

    write_unit_stat(player, kVeloCityPercentStat, it->second);
    refresh_unit_velocity(player, __LINE__);
    g_speedBaselines.erase(it);
    g_lastAppliedVelocity.erase(playerId);
}

void clear_player_speed_tracking(std::uint32_t playerId) {
    g_speedBaselines.erase(playerId);
    g_lastAppliedVelocity.erase(playerId);
}

void filter_incoming_damage(void* pGame, void* pAttacker, void* pDefender,
                            D2DamageStrc* pDamage, bool bApplyResists) {
    (void)pGame;

    if (!pDefender || !pDamage) {
        return;
    }

    std::uint8_t unitType = 0;
    std::uint32_t unitId = 0;
    read_unit_identity(pDefender, unitType, unitId);
    const std::uint64_t unitKey = make_unit_key(unitType, unitId);
    const bool isPlayer = (unitType == 0u);
    const std::uint8_t defActNo = read_unit_act(pDefender);

    UnitMagickaState* st = find_unit_state(unitKey);
    if (!st) {
        return;
    }

    // D2 only recomputes dwTotalDamage from the damage fields when
    // bApplyResists != 0. Melee/precomputed packets are subtracted verbatim, so
    // every shield/armor/ward reduction below must be mirrored into the total.
    class TotalSync {
    public:
        TotalSync(D2DamageStrc* damage, std::int64_t before, bool active)
            : damage_(damage), before_(before), active_(active) {}
        ~TotalSync() {
            if (!active_ || damage_ == nullptr || before_ <= 0) {
                return;
            }
            const double factor =
                static_cast<double>(positive_damage_total(*damage_)) /
                static_cast<double>(before_);
            double total = static_cast<double>(damage_->dwTotalDamage) * factor;
            if (total < 0.0) {
                total = 0.0;
            }
            damage_->dwTotalDamage = static_cast<std::int32_t>(std::lround(total));
        }
        TotalSync(const TotalSync&) = delete;
        TotalSync& operator=(const TotalSync&) = delete;

    private:
        D2DamageStrc* damage_;
        std::int64_t before_;
        bool active_;
    } totalSync(pDamage, positive_damage_total(*pDamage), !bApplyResists);

    std::uint8_t attackerType = 0;
    std::uint32_t attackerId = 0;
    read_unit_identity(pAttacker, attackerType, attackerId);
    const bool attackerIsPlayer = (pAttacker != nullptr && attackerType == 0u);
    const bool hostileHit = pAttacker != nullptr && pAttacker != pDefender;
    // Catalyst Mastery only amplifies reactions caused by a player, never
    // damage that monsters deal to players.
    const float reaction =
        hostileHit && attackerIsPlayer
            ? ::magicka::ReactionBonusMultiplier(
                  ::magicka::server::upgrades::profile_for(attackerId))
            : 1.0f;

    const UpgradeProfile profile =
        isPlayer ? ::magicka::server::upgrades::profile_for(unitId)
                 : UpgradeProfile{};
    const auto scale_field = [](std::int32_t& value, float factor) {
        if (value > 0) {
            const double scaled =
                static_cast<double>(value) * static_cast<double>(factor);
            if (!std::isfinite(scaled)) {
                return;
            }
            const double clamped =
                std::min(std::max(0.0, scaled),
                         static_cast<double>(INT32_MAX));
            value = static_cast<std::int32_t>(std::lround(clamped));
        }
    };
    if (isPlayer && pAttacker != pDefender && st->aegisBuffTimerSec > 0.0f) {
        scale_field(pDamage->dwPhysDamage, 0.85f);
        scale_field(pDamage->dwFireDamage, 0.85f);
        scale_field(pDamage->dwBurnDamage, 0.85f);
        scale_field(pDamage->dwLtngDamage, 0.85f);
        scale_field(pDamage->dwMagDamage, 0.85f);
        scale_field(pDamage->dwColdDamage, 0.85f);
        scale_field(pDamage->dwPoisDamage, 0.85f);
    }

    // Status multipliers are applied once per hit, never on a re-entrant pass,
    // otherwise a Wet target would take 4x lightning damage. The guard covers
    // only this block: wards and shields must still run on nested hits.
    if (!in_magicka_hit_guard()) {
        HitGuardScope guard;
        if (HasStatus(st->caster.statuses, StatusEffects::Wet)) {
            scale_field(pDamage->dwLtngDamage, 1.0f + reaction);
        }
        if (HasStatus(st->caster.statuses, StatusEffects::Frozen)) {
            scale_field(pDamage->dwPhysDamage, 1.0f + 2.0f * reaction);
            scale_field(pDamage->dwMagDamage, 1.0f + 2.0f * reaction);
        }
        if (HasStatus(st->caster.statuses, StatusEffects::Greased) &&
            (pDamage->dwFireDamage > 0 || pDamage->dwBurnDamage > 0)) {
            // Magicka 1: Greased doubles direct Fire (1 + reaction) and
            // quadruples Burning DoT (1 + 3 * reaction).
            scale_field(pDamage->dwFireDamage, 1.0f + reaction);
            scale_field(pDamage->dwBurnDamage, 1.0f + 3.0f * reaction);
            st->caster.statuses &= ~StatusEffects::Greased;
        }
    }

    if (!isPlayer || pAttacker == pDefender) {
        return;
    }

    // Active world shields (Area Dome & Force Arc) block incoming melee,
    // ranged missile, and spell attacks that cross the barrier shell.
    if (!g_worldObjects.empty() && pAttacker != nullptr) {
        Point defPos{};
        Point attPos{};
        if (read_unit_pos(pDefender, defPos) && read_unit_pos(pAttacker, attPos)) {
            std::int64_t totalFixedWorld = 0;
            std::int32_t* worldFields[] = {
                &pDamage->dwPhysDamage, &pDamage->dwFireDamage,
                &pDamage->dwBurnDamage, &pDamage->dwLtngDamage,
                &pDamage->dwMagDamage,  &pDamage->dwColdDamage,
                &pDamage->dwPoisDamage,
            };
            for (std::int32_t* value : worldFields) {
                if (*value > 0) {
                    totalFixedWorld += *value;
                }
            }
            if (totalFixedWorld > 0) {
                for (WorldObject& obj : g_worldObjects) {
                    if (obj.actNo != defActNo || obj.hp <= 0.0f ||
                        obj.ttlSec <= 0.0f) {
                        continue;
                    }
                    bool intercepted = false;
                    if (obj.kind == shared::WorldObjectKind::ShieldSphere) {
                        const float r = obj.radius;
                        const float defD2 = distance_squared(defPos, obj.pos);
                        const float attD2 = distance_squared(attPos, obj.pos);
                        const bool defInside = defD2 <= (r + 0.6f) * (r + 0.6f);
                        const bool attOutside = attD2 >= (r - 0.8f) * (r - 0.8f);
                        if ((defInside && attOutside) ||
                            segment_hits_shield_arc(attPos, defPos, obj.pos, r,
                                                    0.0f, 3.2f)) {
                            intercepted = true;
                        }
                    } else if (obj.kind == shared::WorldObjectKind::ShieldDisc) {
                        const float r = obj.radius;
                        const float discAngle = std::atan2(
                            static_cast<float>(obj.dir.y),
                            static_cast<float>(obj.dir.x));
                        constexpr float kDiscHalfArc = 0.96f; // ~55 deg
                        if (segment_hits_shield_arc(attPos, defPos, obj.pos, r,
                                                    discAngle, kDiscHalfArc)) {
                            intercepted = true;
                        } else {
                            const float defD2 = distance_squared(defPos, obj.pos);
                            const float attD2 = distance_squared(attPos, obj.pos);
                            const float attAngle = std::atan2(
                                static_cast<float>(attPos.y - obj.pos.y),
                                static_cast<float>(attPos.x - obj.pos.x));
                            if (defD2 <= (r + 1.0f) * (r + 1.0f) &&
                                attD2 >= (r - 1.4f) * (r - 1.4f) &&
                                angle_diff_rad(attAngle, discAngle) <= kDiscHalfArc) {
                                intercepted = true;
                            }
                        }
                    }
                    if (!intercepted) {
                        continue;
                    }

                    const float totalHp =
                        static_cast<float>(totalFixedWorld) / kDamageFixedPoint;
                    std::int32_t maxHpFixed = read_unit_stat(pDefender, 7);
                    if (maxHpFixed <= 0) {
                        maxHpFixed = 25600;
                    }
                    const float shieldScale = self_damage_scale(maxHpFixed);
                    const float shieldDmg =
                        std::max(8.0f, totalHp / (shieldScale * 2.0f));
                    const float absorbed = std::min(obj.hp, shieldDmg);
                    obj.hp -= absorbed;
                    const float remainScale =
                        shieldDmg > 0.0f
                            ? std::max(0.0f, (shieldDmg - absorbed) / shieldDmg)
                            : 0.0f;

                    for (std::int32_t* value : worldFields) {
                        *value = static_cast<std::int32_t>(
                            std::lround(static_cast<float>(*value) * remainScale));
                    }
                    if (remainScale <= 0.001f) {
                        pDamage->dwColdLen = 0;
                        pDamage->dwFrzLen = 0;
                        pDamage->dwPoisLen = 0;
                        pDamage->dwBurnLen = 0;
                        pDamage->dwStunLen = 0;
                    }

                    if (obj.hp <= 0.0f) {
                        obj.hp = 0.0f;
                        obj.ttlSec = 0.0f;
                        push_player_sound(unitId, assets::kSfxEarthBlast);
                    } else {
                        push_player_sound(unitId, assets::kSfxShield);
                    }

                    if (remainScale <= 0.001f) {
                        return;
                    }
                    totalFixedWorld = 0;
                    for (std::int32_t* value : worldFields) {
                        if (*value > 0) {
                            totalFixedWorld += *value;
                        }
                    }
                    if (totalFixedWorld <= 0) {
                        return;
                    }
                }
            }
        }
    }

    // Elemental wards. A ward covers its own element plus the composite damage
    // Magicka 1 derives from it: Steam (Fire + Water), Water splash (Cold +
    // Earth) and Life beams. Steam and Life share D2's magic field with Arcane
    // in this port, so a Steam/Life-covering ward clears that field as well.
    const Elements wards = st->wardElements;
    if (wards != Elements::None) {
        const bool blocksSteamOrLife =
            HasElement(wards, Elements::Steam) ||
            HasElement(wards, Elements::Life) ||
            HasElement(wards, Elements::Fire);
        if (HasElement(wards, Elements::Fire)) {
            pDamage->dwFireDamage = 0;
            pDamage->dwBurnDamage = 0;
            pDamage->dwBurnLen = 0;
        }
        if (HasElement(wards, Elements::Cold)) {
            pDamage->dwColdDamage = 0;
            pDamage->dwColdLen = 0;
            pDamage->dwFrzLen = 0;
        }
        if (HasElement(wards, Elements::Water)) {
            // Water = Cold + Earth; the splash lands on both damage fields.
            pDamage->dwPhysDamage = 0;
            pDamage->dwColdDamage = 0;
            pDamage->dwColdLen = 0;
            pDamage->dwFrzLen = 0;
        }
        if (HasElement(wards, Elements::Lightning)) {
            pDamage->dwLtngDamage = 0;
        }
        if (HasElement(wards, Elements::Arcane) || blocksSteamOrLife) {
            pDamage->dwMagDamage = 0;
        }
        if (HasElement(wards, Elements::Poison)) {
            pDamage->dwPoisDamage = 0;
            pDamage->dwPoisLen = 0;
        }
    }

    // Armor modifiers apply even when the armor HP pool is already gone, so an
    // armor shell and an elemental ward can be active at the same time.
    const bool iced = st->selfShieldType == ShieldSubtype::IceArmor ||
                      st->selfShieldType == ShieldSubtype::IcedEarthArmor;
    const bool earthen = st->selfShieldType == ShieldSubtype::StoneArmor ||
                         st->selfShieldType == ShieldSubtype::IcedEarthArmor;

    if (iced && st->iceArmorCount > 0) {
        const double multiplier = 1.0 + static_cast<double>(st->iceArmorCount);
        const auto double_fire = [multiplier](std::int32_t& value) {
            const double scaled = static_cast<double>(value) * multiplier;
            if (!std::isfinite(scaled)) {
                value = 0;
                return;
            }
            const double clamped =
                std::min(std::max(0.0, scaled),
                         static_cast<double>(INT32_MAX));
            value = static_cast<std::int32_t>(std::lround(clamped));
        };
        double_fire(pDamage->dwFireDamage);
        double_fire(pDamage->dwBurnDamage);
    }
    if (earthen && st->earthArmorCount > 0) {
        float factor = 1.0f - 0.15f * static_cast<float>(st->earthArmorCount);
        factor = std::max(0.25f, factor);
        pDamage->dwPhysDamage =
            static_cast<std::int32_t>(static_cast<float>(pDamage->dwPhysDamage) * factor);
    }

    bool fullyBlocked = false;
    if (st->shieldHp > 0.0f) {
        std::int64_t totalFixed = 0;
        std::int32_t* fields[] = {
            &pDamage->dwPhysDamage, &pDamage->dwFireDamage, &pDamage->dwBurnDamage,
            &pDamage->dwLtngDamage, &pDamage->dwMagDamage,  &pDamage->dwColdDamage,
            &pDamage->dwPoisDamage,
        };
        for (std::int32_t* value : fields) {
            if (*value > 0) {
                totalFixed += *value;
            }
        }

        const float total = static_cast<float>(totalFixed) / kDamageFixedPoint;
        if (total > 0.0f) {
            float manaAbsorbed = 0.0f;
            if (isPlayer) {
                manaAbsorbed =
                    absorb_damage_with_mana(pDefender, unitId, total, profile);
            }
            const float afterMana = std::max(0.0f, total - manaAbsorbed);
            const bool personal =
                st->selfShieldType == ShieldSubtype::PersonalShield;
            float remainingScale = 0.0f;
            if (personal) {
                // Magicka 1 Character.cs: a personal shield swallows the entire
                // hit that breaks it, with zero overkill leaking through.
                st->shieldHp = std::max(0.0f, st->shieldHp - afterMana);
                remainingScale = 0.0f;
            } else {
                const float absorbed = std::min(st->shieldHp, afterMana);
                st->shieldHp -= absorbed;
                remainingScale = (afterMana - absorbed) / total;
                if (st->shieldHp <= 0.0f) {
                    remainingScale *=
                        1.0f - ::magicka::AegisOverkillMitigation(profile);
                }
            }

            fullyBlocked = (personal || remainingScale <= 0.001f);

            for (std::int32_t* value : fields) {
                *value = static_cast<std::int32_t>(
                    static_cast<float>(*value) * remainingScale);
            }

            if (personal || remainingScale <= 0.001f) {
                pDamage->dwColdLen = 0;
                pDamage->dwFrzLen = 0;
                pDamage->dwPoisLen = 0;
                pDamage->dwBurnLen = 0;
            }

            if (st->shieldHp <= 0.0f) {
                st->selfShieldType = ShieldSubtype::None;
                st->shieldHp = 0.0f;
                st->shieldMaxHp = 0.0f;
                st->iceArmorCount = 0;
                st->earthArmorCount = 0;
                push_player_sound(unitId, assets::kSfxEarthBlast);
            } else {
                push_player_sound(unitId, assets::kSfxShield);
            }
        }
    }

    if (isPlayer && pAttacker != nullptr &&
        pAttacker != pDefender && !in_magicka_hit_guard() && bApplyResists &&
        !fullyBlocked) {
        const auto* attackerBytes = static_cast<const std::uint8_t*>(pAttacker);
        std::uint32_t attackerTypeU32 = 0;
        std::uint32_t attackerTxt = 0;
        std::memcpy(&attackerTypeU32, attackerBytes + 0x00,
                    sizeof(attackerTypeU32));
        std::memcpy(&attackerTxt, attackerBytes + 0x04, sizeof(attackerTxt));
        if (attackerTypeU32 == 1u) {
            tactics::IncomingPlayerHit hit{};
            hit.phys = static_cast<float>(pDamage->dwPhysDamage) / kDamageFixedPoint;
            hit.fire = static_cast<float>(pDamage->dwFireDamage) / kDamageFixedPoint;
            hit.burn = static_cast<float>(pDamage->dwBurnDamage) / kDamageFixedPoint;
            hit.cold = static_cast<float>(pDamage->dwColdDamage) / kDamageFixedPoint;
            hit.ltng = static_cast<float>(pDamage->dwLtngDamage) / kDamageFixedPoint;
            hit.pois = static_cast<float>(pDamage->dwPoisDamage) / kDamageFixedPoint;
            hit.coldLen = pDamage->dwColdLen;
            hit.poisLen = pDamage->dwPoisLen;
            hit.burnLen = pDamage->dwBurnLen;
            hit.attackerFlags = assets::monster_flags(attackerTxt);
            const std::int32_t playerMaxHpFixed = read_unit_stat(pDefender, 7);
            hit.playerMaxHp = std::max(
                1.0f, static_cast<float>(playerMaxHpFixed) / kDamageFixedPoint);
            hit.fullyBlocked = false;
            hit.playerWardElements =
                (st->wardTimerSec > 0.0f ? st->wardElements : Elements::None);

            const StatusEffects incoming =
                tactics::DetermineIncomingPlayerStatus(hit);
            if (incoming != StatusEffects::None) {
                const std::uint32_t nowMs =
                    static_cast<std::uint32_t>(GetTickCount());
                if ((nowMs - st->lastIncomingStatusTickMs) >= 750u) {
                    Elements elems = Elements::None;
                    if (HasStatus(incoming, StatusEffects::Burning)) {
                        elems |= Elements::Fire;
                    }
                    if (HasStatus(incoming, StatusEffects::Cold)) {
                        elems |= Elements::Cold;
                    }
                    if (HasStatus(incoming, StatusEffects::Poisoned)) {
                        elems |= Elements::Poison;
                    }
                    if (HasStatus(incoming, StatusEffects::Wet)) {
                        elems |= Elements::Water;
                    }
                    if (elems != Elements::None) {
                        const float prevBurnMag = st->caster.burningMagnitude;
                        apply_element_status(*st, elems, false, nowMs, true,
                                             unitId);
                        if (HasStatus(incoming, StatusEffects::Burning)) {
                            st->caster.burningMagnitude = std::min(
                                st->caster.burningMagnitude,
                                std::max(prevBurnMag, 0.7f));
                        }
                    }
                    st->lastIncomingStatusTickMs = nowMs;
                }
            }
        }
    }
}

} // namespace magicka::server::world
