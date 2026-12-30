// Server-side spell executor: turns CastCommand queues into D2 1.13c damage
// packets, missiles and transient Magicka state.
//
// Everything here runs inside the game tick hook. Damage is routed through the
// verified SUNITDMG thunks from d2_server_api.hpp and the re-entrancy guard
// keeps damage_hook.cpp from applying the same status multipliers twice.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <vector>

#include "core/monster_tactics.hpp"
#include "core/upgrades.hpp"
#include "server/d2_server_api.hpp"
#include "server/damage_hook.hpp"
#include "server/game_tick_hook.hpp"
#include "server/spell_world.hpp"
#include "server/upgrade_store.hpp"
#include "shared/barrier_collision.hpp"
#include "shared/cast_bridge.hpp"
#include "shared/magicka_assets.hpp"
#include "shared/net_protocol.hpp"
#include "shared/net_transport.hpp"

namespace magicka::server {
namespace {

using world::Point;

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = kPi * 2.0f;
constexpr float kTickDt = 0.04f;
constexpr float kStatusInterval = 0.24f;
constexpr float kRainWetRadius = 22.0f;
constexpr float kBeamLength = 50.0f;
constexpr int kMissileLevel = 12;

// ------------------------------------------------------------------ state

struct ChannelState {
    bool active = false;
    bool isBeam = false;
    bool isLightning = false;
    bool isAreaLightning = false;
    bool stopRequested = false;
    SpellBlueprint spell{};
    float aimAngle = 0.0f;
    float ttlSec = 0.0f;
    std::uint32_t frameCounter = 0;
    float soundTimer = 0.0f;
    float lastOverchargeBonus = 0.0f;
    float elapsedSec = 0.0f;
    float minDurationSec = 0.0f;
    int lightningFramesUntilNext = 0;
    int lightningBoltsFired = 0;
};

struct LightningBurstState {
    std::uint32_t ownerPlayerId = 0u;
    std::uint8_t actNo = 0u;
    bool isArea = false;
    int remainingBursts = 0;
    int framesUntilNext = 0;
    float range = 10.0f;
    float hitMultiplier = 0.125f;
    float angle = 0.0f;
    CastType castType = CastType::Force;
    SpellBlueprint spell{};
    float overchargeBonus = 0.0f;
};

struct PendingImpact {
    std::uint32_t ownerPlayerId = 0u;
    std::uint8_t actNo = 0u;
    Point pos{};
    Point knockOrigin{};
    float radius = 3.0f;
    float damageMult = 1.0f;
    bool knockback = false;
    bool emitRing = false;
    std::int32_t ringMissile = 0;
    std::uint32_t detonateMs = 0;
    std::uint32_t hitGroupId = 0;
    int maxGroupHits = 0;
    bool skipCaster = false;
    SpellBlueprint spell{};
    float overchargeBonus = 0.0f;
};

struct ImpactHitGroup {
    std::vector<std::uint64_t> seenUnits;
    int hits = 0;
    bool stopped = false;
};

struct PlayerSession {
    std::uint32_t unitId = 0u;
    std::uint32_t clientId = 0u;
    void* pPlayer = nullptr;
    std::uint8_t actNo = 0u;
    Point pos{};
    bool hasPos = false;
    Point prevPos{};
    bool hasPrevPos = false;
    bool barrierFailedThisTick = false;
    float shieldBumpCd = 0.0f;

    ChannelState channel{};
    shared::ClientInputSnapshot input{};
    std::uint32_t castCdStartMs = 0u;
    std::uint32_t castCdUntilMs = 0u;
    std::uint32_t boostCdUntilMs = 0u;
    std::uint32_t selfHazardCdUntilMs = 0u;
    std::uint32_t overchargeFlashUntilMs = 0u;
    std::array<std::uint32_t, kMagickCount> magickCdUntilMs{};
    float rainWetAccum = 0.0f;

    // Network culling / change-detection state
    std::uint8_t worldSeq = 0u;
    std::uint8_t statusSeq = 0u;
    bool hadNonEmptyWorld = false;
    bool hadNonEmptyBeams = false;
    bool hadNonEmptyStatuses = false;
    std::uint64_t lastHudHash = 0u;
    std::uint64_t lastBarrierSig = 0u;
    std::uint32_t lastHudSentTick = 0u;
    std::uint32_t lastWorldSentTick = 0u;
    std::uint32_t lastStatusSentTick = 0u;
    bool forceFullSync = true;
    std::vector<shared::SoundEvent> pendingSounds;
};

struct ActWeatherState {
    float magickRainSec = 0.0f;
    float thunderstormSec = 0.0f;
    float thunderBoltTimer = 0.0f;
    float blizzardSec = 0.0f;
    float blizzardTimer = 0.0f;
    float meteorSec = 0.0f;
    float meteorTimer = 0.0f;
    std::uint32_t casterPlayerId = 0u;
    Point center{};
    bool hasCenter = false;
};

struct TaggedBeam {
    std::uint8_t actNo = 0u;
    shared::ActiveBeamVisual beam{};
};

struct TaggedArc {
    std::uint8_t actNo = 0u;
    shared::LightningArcVisual arc{};
};

struct TaggedCastEffect {
    std::uint8_t actNo = 0u;
    shared::CastEffectVisual effect{};
};

struct TaggedWorldSound {
    std::uint8_t actNo = 0u;
    Point pos{};
    bool hasPos = false;
    std::int32_t soundId = 0;
};

std::unordered_map<std::uint32_t, PlayerSession> g_players;
std::array<ActWeatherState, 5> g_act_weather{};
std::vector<LightningBurstState> g_lightning_bursts;
std::vector<PendingImpact> g_pending_impacts;
std::unordered_map<std::uint32_t, ImpactHitGroup> g_impact_hit_groups;
std::uint32_t g_next_impact_group_id = 1u;
std::vector<TaggedArc> g_tick_new_arcs;
std::vector<TaggedCastEffect> g_tick_new_cast_effects;
std::vector<TaggedWorldSound> g_tick_world_sounds;
std::uint32_t g_effect_seed = 1u;
std::vector<TaggedBeam> g_last_beam_visuals;
std::unordered_map<std::uint64_t, void*> g_unit_ptr_cache;
std::unordered_map<std::uint64_t, Point> g_prev_unit_pos;
shared::BarrierCollisionTracker g_server_barrier_coll;
std::uint32_t g_tick_sequence = 0u;

std::uint32_t g_active_player_id = 0u;
std::uint8_t g_active_act_no = 0u;
Point g_active_origin{};
bool g_active_has_origin = false;

void* g_last_game = nullptr;
std::uint32_t g_last_frame = 0xFFFFFFFFu;

struct ActiveCasterScope {
    std::uint32_t prevId;
    std::uint8_t prevAct;
    Point prevOrigin;
    bool prevHasOrigin;

    ActiveCasterScope(std::uint32_t id, std::uint8_t act, const Point& pos,
                      bool hasPos) noexcept
        : prevId(g_active_player_id),
          prevAct(g_active_act_no),
          prevOrigin(g_active_origin),
          prevHasOrigin(g_active_has_origin) {
        g_active_player_id = id;
        g_active_act_no = act;
        g_active_origin = pos;
        g_active_has_origin = hasPos;
    }

    ~ActiveCasterScope() noexcept {
        g_active_player_id = prevId;
        g_active_act_no = prevAct;
        g_active_origin = prevOrigin;
        g_active_has_origin = prevHasOrigin;
    }
};

PlayerSession* find_session(std::uint32_t playerId) {
    auto it = g_players.find(playerId);
    return it == g_players.end() ? nullptr : &it->second;
}

PlayerSession* active_session() {
    return find_session(g_active_player_id);
}

ActWeatherState& weather_for_act(std::uint8_t actNo) {
    return g_act_weather[actNo < g_act_weather.size() ? actNo : 0u];
}

// ------------------------------------------------------------------ math

std::uint32_t next_random() {
    static std::uint32_t state = 0x9E3779B9u;
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}

float random_unit() {
    return static_cast<float>(next_random() & 0x00FFFFFFu) / 16777215.0f;
}

float random_range(float low, float high) {
    return low + (high - low) * random_unit();
}

Point point_at(const Point& origin, float angle, float distance) {
    Point out{};
    out.x = origin.x + static_cast<std::int32_t>(std::lround(std::cos(angle) * distance));
    out.y = origin.y + static_cast<std::int32_t>(std::lround(std::sin(angle) * distance));
    return out;
}

float angle_between(const Point& from, const Point& to) {
    return std::atan2(static_cast<float>(to.y - from.y),
                      static_cast<float>(to.x - from.x));
}

float rotate_toward(float current, float desired, float max_step) {
    float diff = desired - current;
    while (diff > kPi) diff -= kTwoPi;
    while (diff < -kPi) diff += kTwoPi;
    if (diff > max_step) diff = max_step;
    if (diff < -max_step) diff = -max_step;
    return current + diff;
}

bool near_segment(const Point& p, const Point& start, float angle, float length,
                  float width, float& projection) {
    const float dir_x = std::cos(angle);
    const float dir_y = std::sin(angle);
    const float rel_x = static_cast<float>(p.x - start.x);
    const float rel_y = static_cast<float>(p.y - start.y);
    const float along = rel_x * dir_x + rel_y * dir_y;
    projection = along;
    if (along < 0.0f || along > length) return false;
    const float perp = std::fabs(rel_x * dir_y - rel_y * dir_x);
    return perp <= width;
}

float angle_difference(float a, float b) {
    float diff = std::fmod(std::fabs(a - b), kTwoPi);
    if (diff > kPi) diff = kTwoPi - diff;
    return diff;
}

// --------------------------------------------------------------- elements

constexpr Elements kElementOrder[11] = {
    Elements::Earth, Elements::Water,  Elements::Cold, Elements::Fire,
    Elements::Lightning, Elements::Arcane, Elements::Life, Elements::Shield,
    Elements::Ice,   Elements::Steam,  Elements::Poison};

float element_damage(const SpellBlueprint& spell, Elements element) {
    for (std::size_t i = 0; i < 11; ++i) {
        if (kElementOrder[i] == element) return spell.damageByElement[i];
    }
    return 0.0f;
}

::magicka::UpgradeProfile current_upgrade_profile() {
    return ::magicka::server::upgrades::profile_for(g_active_player_id);
}

::magicka::GearCombatStats current_gear_stats() {
    return ::magicka::server::upgrades::gear_for(g_active_player_id);
}

unsigned total_spell_slots(const SpellBlueprint& s) {
    unsigned total = 0u;
    for (unsigned count : s.elementCounts) total += count;
    return std::max(1u, total);
}

bool is_cd_active(std::uint32_t until, std::uint32_t now) {
    return until != 0u && static_cast<std::int32_t>(until - now) > 0;
}

void start_cast_cd(std::uint32_t dur, std::uint32_t now) {
    if (dur > 0u) {
        if (PlayerSession* s = active_session()) {
            s->castCdStartMs = now;
            s->castCdUntilMs = now + dur;
        }
    }
}

bool is_overcharge_enabled() {
    const PlayerSession* s = active_session();
    return s != nullptr && s->input.overchargeEnabled;
}

float spend_overcharge_factor(void* player, ::magicka::ManaSpendKind kind,
                              unsigned slots, std::uint32_t tickMs) {
    if (!is_overcharge_enabled()) return 0.0f;
    const float cost = ::magicka::OverchargeManaCost(
        current_upgrade_profile(),
        static_cast<std::uint8_t>(d2api::get_unit_level(player)),
        static_cast<std::uint8_t>(slots), kind);
    const float factor = d2api::consume_mana_for_overcharge(player, cost);
    if (factor > 0.0f) {
        if (PlayerSession* s = active_session()) {
            s->overchargeFlashUntilMs = tickMs + 650u;
        }
    }
    return factor;
}

float overcharge_bonus_from_factor(float factor) {
    return factor > 0.0f
               ? ::magicka::OverchargeBonus(current_upgrade_profile(),
                                            current_gear_stats()) *
                     factor
               : 0.0f;
}

std::int32_t read_unit_stat(void* unit, std::uint32_t stat) {
    const std::uintptr_t fn = d2api::common_fn(d2::v113c::d2common::GetUnitStat);
    if (unit == nullptr || fn == 0) return 0;
    using Fn = std::int32_t(__attribute__((stdcall)) *)(void*, std::uint32_t,
                                                        std::uint32_t);
    return reinterpret_cast<Fn>(fn)(unit, stat, 0);
}

float resistance_factor(void* defender, std::uint32_t stat, float piercePct) {
    const std::int32_t resistance = read_unit_stat(defender, stat);
    if (resistance >= 100 || piercePct <= 0.0f) return 1.0f;
    const float resistance_value = static_cast<float>(resistance);
    const float effective =
        resistance < -100
            ? resistance_value
            : std::max(-100.0f, resistance_value - piercePct);
    return (100.0f - effective) / (100.0f - resistance_value);
}

unsigned element_count(const SpellBlueprint& spell, Elements element) {
    for (std::size_t i = 0; i < 11; ++i) {
        if (kElementOrder[i] == element) return spell.elementCounts[i];
    }
    return 0u;
}

std::uint32_t color_for_elements(Elements elements) {
    if (HasElement(elements, Elements::Fire)) return 0xFF6020u;
    if (HasElement(elements, Elements::Cold) || HasElement(elements, Elements::Ice))
        return 0x80C0FFu;
    if (HasElement(elements, Elements::Lightning)) return 0xFFE040u;
    if (HasElement(elements, Elements::Arcane)) return 0xB060FFu;
    if (HasElement(elements, Elements::Life)) return 0x60FF80u;
    if (HasElement(elements, Elements::Steam)) return 0xD8D8D8u;
    if (HasElement(elements, Elements::Water)) return 0x4080FFu;
    if (HasElement(elements, Elements::Earth)) return 0x907040u;
    if (HasElement(elements, Elements::Poison)) return 0x60C040u;
    return 0xFFFFFFu;
}

std::int32_t self_sound_for(Elements elements) {
    if (HasElement(elements, Elements::Fire)) return assets::kSfxFireSelf;
    if (HasElement(elements, Elements::Cold) || HasElement(elements, Elements::Ice))
        return assets::kSfxColdSelf;
    if (HasElement(elements, Elements::Lightning)) return assets::kSfxLightningSelf;
    if (HasElement(elements, Elements::Arcane)) return assets::kSfxArcaneSelf;
    if (HasElement(elements, Elements::Life)) return assets::kSfxLifeSelf;
    if (HasElement(elements, Elements::Water)) return assets::kSfxWaterSelf;
    if (HasElement(elements, Elements::Steam)) return assets::kSfxSteamSelf;
    if (HasElement(elements, Elements::Earth)) return assets::kSfxEarthForce;
    return assets::kSfxShieldSelf;
}

std::int32_t area_sound_for(Elements elements) {
    if (HasElement(elements, Elements::Fire)) return assets::kSfxFireArea;
    if (HasElement(elements, Elements::Cold) || HasElement(elements, Elements::Ice))
        return assets::kSfxColdArea;
    if (HasElement(elements, Elements::Lightning)) return assets::kSfxLightningArea;
    if (HasElement(elements, Elements::Arcane)) return assets::kSfxArcaneArea;
    if (HasElement(elements, Elements::Life)) return assets::kSfxLifeArea;
    if (HasElement(elements, Elements::Earth)) return assets::kSfxEarthArea;
    if (HasElement(elements, Elements::Water)) return assets::kSfxWaterArea;
    if (HasElement(elements, Elements::Steam)) return assets::kSfxSteamArea;
    return assets::kSfxShield;
}

std::int32_t channel_sound_for(const SpellBlueprint& spell) {
    if (spell.type == SpellType::Lightning) {
        return spell.castType == CastType::Area ? assets::kSfxLightningArea
                                                : assets::kSfxLightningBeam;
    }
    if (spell.type == SpellType::Beam) {
        if (HasElement(spell.elements, Elements::Life)) return assets::kSfxLifeRay;
        return assets::kSfxArcaneRay;
    }
    if (HasElement(spell.elements, Elements::Water)) return assets::kSfxWaterSpray;
    if (HasElement(spell.elements, Elements::Cold) || HasElement(spell.elements, Elements::Ice))
        return assets::kSfxColdSpray;
    if (HasElement(spell.elements, Elements::Steam)) return assets::kSfxSteamSpray;
    if (HasElement(spell.elements, Elements::Fire)) return assets::kSfxFireSpray;
    return assets::kSfxArcaneRay;
}

std::int32_t channel_start_sound_for(const SpellBlueprint& spell) {
    if (spell.type == SpellType::Lightning) return 0;
    if (spell.type == SpellType::Beam) {
        if (HasElement(spell.elements, Elements::Life)) return assets::kSfxLifeRayStart;
        return assets::kSfxArcaneRayStart;
    }
    if (HasElement(spell.elements, Elements::Water)) return assets::kSfxWaterSprayStart;
    if (HasElement(spell.elements, Elements::Cold) || HasElement(spell.elements, Elements::Ice))
        return assets::kSfxColdSprayStart;
    if (HasElement(spell.elements, Elements::Steam)) return assets::kSfxSteamSprayStart;
    if (HasElement(spell.elements, Elements::Fire)) return assets::kSfxFireSprayStart;
    return 0;
}

std::int32_t unleash_sound_for(Elements elements) {
    if (HasElement(elements, Elements::Lightning)) return assets::kSfxLightningBeam;
    if (HasElement(elements, Elements::Ice)) return assets::kSfxIceForce;
    if (HasElement(elements, Elements::Earth)) return assets::kSfxEarthForce;
    if (HasElement(elements, Elements::Fire)) return assets::kSfxFireSpray;
    if (HasElement(elements, Elements::Life)) return assets::kSfxLifeRay;
    return assets::kSfxArcaneRay;
}

// ------------------------------------------------------------------ sounds

void play_personal_sound(std::uint32_t player_id, std::int32_t sound_id) {
    if (sound_id <= 0 || player_id == 0u) return;
    if (PlayerSession* s = find_session(player_id)) {
        if (s->pendingSounds.size() < shared::CastBridge::kSoundCapacity) {
            s->pendingSounds.push_back(shared::SoundEvent{sound_id, true});
        }
    }
}

void play_sound_at(std::int32_t sound_id, std::uint8_t actNo, const Point& pos,
                   bool hasPos) {
    if (sound_id <= 0) return;
    if (g_tick_world_sounds.size() < 64u) {
        g_tick_world_sounds.push_back(TaggedWorldSound{actNo, pos, hasPos, sound_id});
    }
}

void play_sound(std::int32_t sound_id) {
    play_sound_at(sound_id, g_active_act_no, g_active_origin, g_active_has_origin);
}

// Magicka's Spell.PlaySound layers cues per element in combo spells.
void play_channel_sounds(const SpellBlueprint& spell, bool with_start) {
    const std::int32_t primary_loop = channel_sound_for(spell);
    if (with_start) {
        play_sound(channel_start_sound_for(spell));
    }
    play_sound(primary_loop);

    // Layer one secondary element loop for multi-element beams/sprays.
    std::int32_t secondary = 0;
    if (spell.type == SpellType::Beam) {
        if (HasElement(spell.elements, Elements::Fire)) secondary = assets::kSfxFireSpray;
        else if (HasElement(spell.elements, Elements::Cold) || HasElement(spell.elements, Elements::Ice))
            secondary = assets::kSfxColdSpray;
        else if (HasElement(spell.elements, Elements::Steam)) secondary = assets::kSfxSteamSpray;
        else if (HasElement(spell.elements, Elements::Water)) secondary = assets::kSfxWaterSpray;
    } else {
        if (primary_loop != assets::kSfxFireSpray && HasElement(spell.elements, Elements::Fire))
            secondary = assets::kSfxFireSpray;
        else if (primary_loop != assets::kSfxColdSpray &&
                 (HasElement(spell.elements, Elements::Cold) || HasElement(spell.elements, Elements::Ice)))
            secondary = assets::kSfxColdSpray;
        else if (primary_loop != assets::kSfxSteamSpray && HasElement(spell.elements, Elements::Steam))
            secondary = assets::kSfxSteamSpray;
    }
    if (secondary > 0 && secondary != primary_loop) {
        play_sound(secondary);
    }
}

void play_area_sounds(Elements elements) {
    const std::int32_t primary = area_sound_for(elements);
    play_sound(primary);
    // Layer secondary element cue if combo has multiple distinct elements.
    const std::pair<Elements, std::int32_t> layers[] = {
        {Elements::Fire, assets::kSfxFireArea},
        {Elements::Cold, assets::kSfxColdArea},
        {Elements::Ice, assets::kSfxIceArea},
        {Elements::Lightning, assets::kSfxLightningArea},
        {Elements::Arcane, assets::kSfxArcaneArea},
        {Elements::Life, assets::kSfxLifeArea},
        {Elements::Earth, assets::kSfxEarthArea},
        {Elements::Water, assets::kSfxWaterArea},
        {Elements::Steam, assets::kSfxSteamArea},
    };
    for (const auto& [el, sfx] : layers) {
        if (HasElement(elements, el) && sfx != primary) {
            play_sound(sfx);
            break;
        }
    }
}

void push_arc(const Point& start, const Point& end, std::uint32_t expires,
              std::uint32_t color, std::uint32_t startMs = 0,
              Elements elements = Elements::Lightning,
              shared::LightningArcKind kind = shared::LightningArcKind::Bolt,
              std::uint8_t flags = 0, std::uint8_t stacks = 1) {
    if (g_tick_new_arcs.size() >= shared::CastBridge::kArcCapacity) {
        g_tick_new_arcs.erase(g_tick_new_arcs.begin());
    }
    shared::LightningArcVisual arc{};
    arc.startX = start.x;
    arc.startY = start.y;
    arc.endX = end.x;
    arc.endY = end.y;
    arc.seed = next_random();
    arc.colorRgb = color;
    arc.expiresTickMs = expires;
    arc.startTickMs = startMs;
    arc.elements = elements;
    arc.kind = kind;
    arc.flags = flags;
    arc.stackCount = stacks;
    g_tick_new_arcs.push_back(TaggedArc{g_active_act_no, arc});
}

// Queues a transient cast-effect VFX delta for broadcast on this tick.
void push_cast_effect(shared::CastEffectKind kind, const Point& start,
                      const Point& end, Elements elements, float scale,
                      std::uint32_t startMs, std::uint32_t durationMs,
                      float charge = 0.0f, std::uint8_t stackCount = 1u) {
    if (g_tick_new_cast_effects.size() >=
        shared::CastBridge::kCastEffectCapacity) {
        g_tick_new_cast_effects.erase(g_tick_new_cast_effects.begin());
    }
    shared::CastEffectVisual effect{};
    effect.kind = kind;
    effect.startX = start.x;
    effect.startY = start.y;
    effect.endX = end.x;
    effect.endY = end.y;
    effect.elements = elements;
    effect.scale = scale;
    effect.charge = charge;
    effect.stackCount = stackCount;
    effect.startTickMs = startMs;
    effect.expiresTickMs = startMs + durationMs;
    effect.seed = g_effect_seed++;
    g_tick_new_cast_effects.push_back(TaggedCastEffect{g_active_act_no, effect});
}

// ------------------------------------------------------------------ damage

std::int64_t total_positive_damage(const D2DamageStrc& damage) {
    std::int64_t total = 0;
    const std::int32_t fields[] = {
        damage.dwPhysDamage, damage.dwFireDamage, damage.dwLtngDamage,
        damage.dwMagDamage,  damage.dwColdDamage, damage.dwPoisDamage};
    for (std::int32_t value : fields) {
        if (value > 0) total += value;
    }
    return total;
}

void scale_damage(D2DamageStrc& damage, double factor) {
    const auto apply = [factor](std::int32_t& field) {
        if (field <= 0) return;
        const double scaled = static_cast<double>(field) * factor;
        field = static_cast<std::int32_t>(
            std::lround(std::max(0.0, std::min<double>(INT32_MAX, scaled))));
    };
    apply(damage.dwPhysDamage);
    apply(damage.dwFireDamage);
    apply(damage.dwLtngDamage);
    apply(damage.dwMagDamage);
    apply(damage.dwColdDamage);
    apply(damage.dwPoisDamage);
}

void ensure_enemy_defenses(void* unit, world::UnitMagickaState& state,
                           const tactics::MonsterTacticsInfo& info) {
    if (state.enemyDefensesInitialized || unit == nullptr ||
        d2api::is_dead(unit)) {
        return;
    }
    state.enemyDefensesInitialized = true;
    std::int32_t current_hp = 0;
    std::int32_t max_hp = 0;
    d2api::get_hitpoints(unit, current_hp, max_hp);
    if (max_hp > 0) {
        state.lastObservedHpFixed = current_hp;
        auto plan = tactics::ComputeEliteInitialDefenses(
            info, static_cast<float>(max_hp) / 256.0f);
        state.wardElements = plan.wardElements;
        state.selfShieldType = plan.shieldType;
        state.shieldHp = plan.shieldMaxHp;
        state.shieldMaxHp = plan.shieldMaxHp;
    }
}

bool is_town_protected_ally(std::uint32_t ownerId, void* unit) {
    if (unit == nullptr) return false;
    if (d2api::read_u32(unit, d2api::kUnitType) != 0u) return false;
    const std::uint32_t unit_id = d2api::read_u32(unit, d2api::kUnitId);
    return unit_id != ownerId &&
           d2api::is_town_level(d2api::get_level_id(unit));
}

void apply_direct_hit(void* game, void* attacker, void* defender,
                      const SpellBlueprint& spell, float multiplier,
                      bool friendly_fire, std::uint32_t tickMs, bool isSelf,
                      std::optional<MagickType> magickDamage = std::nullopt,
                      bool applyStatus = true, bool isDot = false,
                      float overchargeBonus = 0.0f,
                      std::uint32_t trueOwnerId = 0u) {
    if (game == nullptr || attacker == nullptr || defender == nullptr ||
        d2api::is_dead(defender)) {
        return;
    }

    world::HitGuardScope guard;

    std::int32_t attacker_hp = 0;
    std::int32_t attacker_max_hp = 0;
    if (!d2api::get_hitpoints(attacker, attacker_hp, attacker_max_hp) ||
        attacker_max_hp <= 0) {
        attacker_max_hp = 25600;
    }
    const std::int32_t attacker_level = d2api::get_unit_level(attacker);
    std::int32_t defender_current_hp = 0;
    std::int32_t defender_max_hp = 0;
    if (!d2api::get_hitpoints(defender, defender_current_hp, defender_max_hp) ||
        defender_max_hp <= 0) {
        defender_max_hp = 25600;
    }
    const std::uint32_t attacker_type = d2api::read_u32(attacker, d2api::kUnitType);
    const std::uint32_t attacker_id = d2api::read_u32(attacker, d2api::kUnitId);
    const std::uint32_t defender_type = d2api::read_u32(defender, d2api::kUnitType);
    const std::uint32_t defender_id = d2api::read_u32(defender, d2api::kUnitId);
    const std::uint32_t ownerId = trueOwnerId != 0u ? trueOwnerId : attacker_id;
    const bool effectiveIsSelf =
        (trueOwnerId != 0u) ? (defender_type == 0u && defender_id == trueOwnerId)
                            : isSelf;
    const bool town_protected_ally =
        !effectiveIsSelf && is_town_protected_ally(ownerId, defender);
    const tactics::MonsterTacticsInfo m_info =
        (defender_type == 1u && !effectiveIsSelf)
            ? d2api::read_monster_tactics(defender)
            : tactics::MonsterTacticsInfo{};
    const bool upgrade_damage = !effectiveIsSelf && defender_type != 0u;
    const UpgradeProfile profile =
        attacker_type == 0u ? upgrades::profile_for(attacker_id)
                            : current_upgrade_profile();
    const GearCombatStats gear =
        attacker_type == 0u ? upgrades::gear_for(attacker_id)
                            : current_gear_stats();
    const float scale = effectiveIsSelf || defender_type == 0u
                            ? world::self_damage_scale(defender_max_hp)
                            : world::enemy_damage_scale(attacker_max_hp,
                                                       attacker_level);

    world::UnitMagickaState& state = world::get_unit_state(
        world::make_unit_key(static_cast<std::uint8_t>(defender_type & 0xFFu),
                             defender_id));

    if (defender_type == 1u && !effectiveIsSelf) {
        ensure_enemy_defenses(defender, state, m_info);
        state.lastSeenTickSeq = g_tick_sequence;
        state.lastActNo = g_active_act_no;
    }

    // Statuses are applied before the packet is built so freshly applied Wet /
    // Frozen / Greased already influence this very hit.
    const bool was_greased =
        HasStatus(state.caster.statuses, StatusEffects::Greased);
    if (applyStatus && !town_protected_ally) {
        Elements status_elements = spell.elements;
        if (m_info.IsUndead()) status_elements &= ~Elements::Life;
        world::apply_element_status(state, status_elements, effectiveIsSelf,
                                    tickMs, defender_type == 0u,
                                    defender_type == 0u ? defender_id : 0u);
    } else if (applyStatus && town_protected_ally &&
               HasElement(spell.elements, Elements::Life)) {
        world::apply_element_status(state, Elements::Life, false, tickMs, true,
                                    defender_id);
    }

    float mult = std::max(0.0f, multiplier) * scale;
    if (upgrade_damage) {
        if (magickDamage.has_value()) {
            mult *= ::magicka::MagickPowerMultiplier(
                profile, *magickDamage, gear);
        } else if (!isDot) {
            mult *= ::magicka::FormDamageMultiplier(
                        profile, spell.type, spell.castType, gear) *
                    (1.0f + std::max(0.0f, overchargeBonus));
        }
    }
    const auto element_scale = [&](Elements element) {
        return !isDot && upgrade_damage && !magickDamage.has_value()
                   ? ::magicka::ElementDamageMultiplier(profile, element, gear)
                   : 1.0f;
    };
    const float physical =
        (element_damage(spell, Elements::Earth) * element_scale(Elements::Earth) +
         element_damage(spell, Elements::Ice) * element_scale(Elements::Ice)) * mult;
    const float cold = element_damage(spell, Elements::Cold) *
                       element_scale(Elements::Cold) * mult;
    const auto steam_split = tactics::EvaluateSteamSplit(
        element_damage(spell, Elements::Steam) *
        element_scale(Elements::Steam) * mult);
    float fire = element_damage(spell, Elements::Fire) *
                     element_scale(Elements::Fire) * mult +
                 steam_split.fireDamage;
    const float lightning = element_damage(spell, Elements::Lightning) *
                            element_scale(Elements::Lightning) * mult;
    float magic = steam_split.magicDamage;
    const float poison = element_damage(spell, Elements::Poison) *
                         element_scale(Elements::Poison) * mult;
    const float arcane_scaled = element_damage(spell, Elements::Arcane) *
                                element_scale(Elements::Arcane) * mult;
    const float life_raw = element_damage(spell, Elements::Life);
    if (defender_type == 1u && !effectiveIsSelf) {
        auto ures =
            tactics::EvaluateUndeadModifiers(m_info, life_raw, arcane_scaled);
        if (ures.healLivingAmount > 0.0f) {
            state.allowNextHpIncrease = true;
            d2api::heal_unit(
                defender,
                ures.healLivingAmount * std::max(0.0f, multiplier) * scale *
                    ::magicka::ElementDamageMultiplier(profile, Elements::Life,
                                                       gear) *
                    (1.0f + std::max(0.0f, overchargeBonus)));
        }
        if (ures.undeadLifeDamage > 0.0f) {
            magic += ures.undeadLifeDamage * element_scale(Elements::Life) *
                     mult;
        }
        magic += ures.arcaneDamage;
        if (ures.undeadArcaneHeal > 0.0f) {
            state.allowNextHpIncrease = true;
            d2api::heal_unit(defender, ures.undeadArcaneHeal);
        }
    } else {
        magic += arcane_scaled;
        if (life_raw < 0.0f) {
            d2api::heal_unit(
                defender, -life_raw * std::max(0.0f, multiplier) * scale *
                              ::magicka::ElementDamageMultiplier(
                                  profile, Elements::Life, gear) *
                              (1.0f + std::max(0.0f, overchargeBonus)));
        }
        if (town_protected_ally) {
            return;
        }
    }

    D2DamageStrc damage{};
    damage.dwHitFlags = d2api::kHitActiveSpell |
                        ((friendly_fire || effectiveIsSelf)
                             ? d2api::kHitFriendlyFire
                             : 0u);
    damage.dwResultFlags = d2api::kSuccessfulHit;
    damage.dwPhysDamage = d2api::fixed_damage(physical);
    damage.dwColdDamage = d2api::fixed_damage(cold);
    damage.dwFireDamage = d2api::fixed_damage(fire);
    damage.dwLtngDamage = d2api::fixed_damage(lightning);
    damage.dwMagDamage = d2api::fixed_damage(magic);
    damage.dwPoisDamage = d2api::fixed_damage(poison);

    if (HasElement(spell.elements, Elements::Cold)) damage.dwColdLen = 75;
    if (upgrade_damage) {
        const float multiPierce = ::magicka::MultiElementPiercePct(
            profile, spell.elements);
        const auto pierce = [&](std::int32_t& field, std::uint32_t stat) {
            const float factor = resistance_factor(defender, stat, multiPierce);
            if (factor != 1.0f && field > 0) {
                field = d2api::fixed_damage(
                    static_cast<float>(field) / 256.0f * factor);
            }
        };
        pierce(damage.dwPhysDamage, 36u);
        pierce(damage.dwMagDamage, 37u);
        pierce(damage.dwFireDamage, 39u);
        pierce(damage.dwLtngDamage, 41u);
        pierce(damage.dwColdDamage, 43u);
        pierce(damage.dwPoisDamage, 45u);
    }
    const bool enemy_reaction_bonus = upgrade_damage;
    const float reaction = enemy_reaction_bonus
                               ? ::magicka::ReactionBonusMultiplier(profile)
                               : 1.0f;
    if (HasStatus(state.caster.statuses, StatusEffects::Frozen)) {
        damage.dwFrzLen = 75;
        const float factor = enemy_reaction_bonus ? 1.0f + 2.0f * reaction : 3.0f;
        damage.dwPhysDamage = d2api::fixed_damage(
            static_cast<float>(damage.dwPhysDamage) / 256.0f * factor);
        damage.dwMagDamage = d2api::fixed_damage(
            static_cast<float>(damage.dwMagDamage) / 256.0f * factor);
    }
    // Wet is intentionally NOT consumed here.
    if (HasStatus(state.caster.statuses, StatusEffects::Wet)) {
        const float factor = enemy_reaction_bonus ? 1.0f + reaction : 2.0f;
        damage.dwLtngDamage = d2api::fixed_damage(
            static_cast<float>(damage.dwLtngDamage) / 256.0f * factor);
    }
    if (was_greased && damage.dwFireDamage > 0) {
        const float factor =
            enemy_reaction_bonus ? (1.0f + reaction) : 2.0f;
        damage.dwFireDamage = d2api::fixed_damage(
            static_cast<float>(damage.dwFireDamage) / 256.0f * factor);
    }
    if (upgrade_damage) {
        const float coldDuration =
            ::magicka::ColdDurationMultiplier(profile);
        damage.dwColdLen = static_cast<std::uint32_t>(std::lround(
            static_cast<float>(damage.dwColdLen) * coldDuration));
        damage.dwFrzLen = static_cast<std::uint32_t>(std::lround(
            static_cast<float>(damage.dwFrzLen) * coldDuration));
    }

    if (defender_type == 1u && !effectiveIsSelf) {
        tactics::EnemyDamagePacket pkt{};
        pkt.phys = static_cast<float>(damage.dwPhysDamage) / 256.0f;
        pkt.fire = static_cast<float>(damage.dwFireDamage) / 256.0f;
        pkt.burn = static_cast<float>(damage.dwBurnDamage) / 256.0f;
        pkt.ltng = static_cast<float>(damage.dwLtngDamage) / 256.0f;
        pkt.mag = static_cast<float>(damage.dwMagDamage) / 256.0f;
        pkt.cold = static_cast<float>(damage.dwColdDamage) / 256.0f;
        pkt.pois = static_cast<float>(damage.dwPoisDamage) / 256.0f;

        tactics::EnemyDefenseState def{};
        def.wardElements = state.wardElements;
        def.wardSuppressed = state.wardSuppressedSec > 0.0f;
        def.shieldType = state.selfShieldType;
        def.shieldHp = state.shieldHp;
        def.shieldMaxHp = state.shieldMaxHp;
        def.targetFrozen =
            HasStatus(state.caster.statuses, StatusEffects::Frozen);
        const ShieldSubtype prevShieldType = state.selfShieldType;

        auto outcome = tactics::ApplyEnemyWardAndArmor(pkt, def);
        state.shieldHp = def.shieldHp;
        state.selfShieldType = def.shieldType;
        if (def.shieldHp <= 0.0f) state.shieldMaxHp = 0.0f;
        damage.dwPhysDamage = d2api::fixed_damage(pkt.phys);
        damage.dwFireDamage = d2api::fixed_damage(pkt.fire);
        damage.dwBurnDamage = d2api::fixed_damage(pkt.burn);
        damage.dwLtngDamage = d2api::fixed_damage(pkt.ltng);
        damage.dwMagDamage = d2api::fixed_damage(pkt.mag);
        damage.dwColdDamage = d2api::fixed_damage(pkt.cold);
        damage.dwPoisDamage = d2api::fixed_damage(pkt.pois);
        if (outcome.shieldBroken) {
            Point def_pos{};
            if (d2api::get_position(defender, def_pos)) {
                push_cast_effect(
                    shared::CastEffectKind::ImpactBurst, def_pos, def_pos,
                    prevShieldType == ShieldSubtype::StoneArmor
                        ? Elements::Earth
                        : Elements::Shield,
                    1.4f, tickMs, 420u);
            }
            play_sound(prevShieldType == ShieldSubtype::StoneArmor
                           ? assets::kSfxEarthBlast
                           : assets::kSfxShield);
        }
    }

    if (effectiveIsSelf) {
        if (state.wardTimerSec > 0.0f) {
            if (HasElement(state.wardElements, Elements::Lightning))
                damage.dwLtngDamage = 0;
            if (HasElement(state.wardElements, Elements::Fire))
                damage.dwFireDamage = 0;
            if (HasElement(state.wardElements, Elements::Cold)) {
                damage.dwColdDamage = 0;
                damage.dwColdLen = 0;
                damage.dwFrzLen = 0;
            }
            if (HasElement(state.wardElements, Elements::Arcane))
                damage.dwMagDamage = 0;
            if (HasElement(state.wardElements, Elements::Poison))
                damage.dwPoisDamage = 0;
            if (HasElement(state.wardElements, Elements::Water)) {
                damage.dwPhysDamage = 0;
                damage.dwColdDamage = 0;
                damage.dwColdLen = 0;
                damage.dwFrzLen = 0;
            }
            if (HasElement(state.wardElements, Elements::Fire) ||
                HasElement(state.wardElements, Elements::Steam) ||
                HasElement(state.wardElements, Elements::Life)) {
                damage.dwMagDamage = 0;
            }
        }
        if (state.selfShieldType == ShieldSubtype::IceArmor ||
            state.selfShieldType == ShieldSubtype::IcedEarthArmor) {
            const double fire_factor = 1.0 + state.iceArmorCount;
            damage.dwFireDamage = static_cast<std::int32_t>(std::min<double>(
                INT32_MAX, std::lround(damage.dwFireDamage * fire_factor)));
        }
        if (state.selfShieldType == ShieldSubtype::StoneArmor ||
            state.selfShieldType == ShieldSubtype::IcedEarthArmor) {
            const double phys_factor = std::max(
                0.25, 1.0 - 0.15 * static_cast<double>(state.earthArmorCount));
            damage.dwPhysDamage = static_cast<std::int32_t>(std::lround(
                damage.dwPhysDamage * phys_factor));
        }
        const std::int64_t total = total_positive_damage(damage);
        if (state.shieldHp > 0.0f && total > 0) {
            const float total_hp = static_cast<float>(total) / 256.0f;
            const float mana_absorbed = world::absorb_damage_with_mana(
                defender, defender_id, total_hp, profile);
            const float after_mana =
                std::max(0.0f, total_hp - mana_absorbed);
            double factor = 0.0;
            if (state.selfShieldType == ShieldSubtype::PersonalShield) {
                state.shieldHp = std::max(0.0f, state.shieldHp - after_mana);
                factor = 0.0;
            } else {
                const float absorbed = std::min(state.shieldHp, after_mana);
                state.shieldHp -= absorbed;
                factor = static_cast<double>(after_mana - absorbed) /
                         static_cast<double>(total_hp);
                if (state.shieldHp <= 0.0f && factor > 0.0) {
                    factor *= 1.0 - static_cast<double>(
                                        ::magicka::AegisOverkillMitigation(
                                            profile));
                }
            }
            if (factor <= 0.0) {
                scale_damage(damage, 0.0);
            } else {
                scale_damage(damage, factor);
            }
            if (state.shieldHp <= 0.0f) {
                state.shieldHp = 0.0f;
                state.shieldMaxHp = 0.0f;
                state.selfShieldType = ShieldSubtype::None;
            }
        }
    }

    const std::int64_t applied = total_positive_damage(damage);
    if (applied > 0 || damage.dwColdLen != 0 || damage.dwFrzLen != 0) {
        d2api::apply_d2_damage(game, attacker, defender, &damage);
    }

}

// --------------------------------------------------------------- missiles

std::int32_t missile_for_elements(Elements elements, SpellType type) {
    switch (type) {
        case SpellType::Spray:
            if (HasElement(elements, Elements::Cold) || HasElement(elements, Elements::Ice))
                return assets::kMissileSprayCold;
            if (HasElement(elements, Elements::Fire)) return assets::kMissileSprayFire;
            if (HasElement(elements, Elements::Poison)) return assets::kMissileNovaPoison;
            if (HasElement(elements, Elements::Steam)) return assets::kMissileSpraySteam;
            if (HasElement(elements, Elements::Water)) return assets::kMissileSprayWater;
            return assets::kMissileSprayFire;
        case SpellType::Projectile:
            if (HasElement(elements, Elements::Earth)) return assets::kMissileEarth;
            if (HasElement(elements, Elements::Ice)) return assets::kMissileIce;
            if (HasElement(elements, Elements::Lightning)) return assets::kMissileLightning;
            if (HasElement(elements, Elements::Arcane)) return assets::kMissileArcane;
            if (HasElement(elements, Elements::Life)) return assets::kMissileNovaLife;
            if (HasElement(elements, Elements::Fire)) return assets::kMissileFirebolt;
            return assets::kMissileSpark;
        default:
            return assets::kMissileSpark;
    }
}

std::int32_t nova_for_elements(Elements elements) {
    if (HasElement(elements, Elements::Fire)) return assets::kMissileNovaFire;
    if (HasElement(elements, Elements::Cold) || HasElement(elements, Elements::Ice))
        return assets::kMissileNovaCold;
    if (HasElement(elements, Elements::Lightning))
        return assets::kMissileNovaLightning;
    if (HasElement(elements, Elements::Life)) return assets::kMissileNovaLife;
    if (HasElement(elements, Elements::Poison)) return assets::kMissileNovaPoison;
    if (HasElement(elements, Elements::Arcane)) return assets::kMissileArcane;
    return assets::kMissileNovaFire;
}

void emit_ring(void* game, void* player, const Point& origin, float radius,
               int count, std::int32_t missile_id, int level) {
    if (game == nullptr || player == nullptr || count <= 0) return;
    for (int i = 0; i < count; ++i) {
        const float angle = kTwoPi * static_cast<float>(i) / static_cast<float>(count);
        const Point target = point_at(origin, angle, radius);
        d2api::create_missile(game, player, target, missile_id, level);
    }
}

// ------------------------------------------------------------ unit walking

template <typename Fn>
void visit_room_units(void* player, Fn&& fn) {
    const std::uintptr_t room_fn =
        d2api::common_fn(d2::v113c::d2common::GetRoomFromUnit);
    const std::uintptr_t adjacent_fn =
        d2api::common_fn(d2::v113c::d2common::GetAdjacentRoomsListFromRoom);
    if (player == nullptr || room_fn == 0 || adjacent_fn == 0) return;

    using RoomFn = void*(__attribute__((stdcall)) *)(void*);
    using AdjacentFn = void(__attribute__((stdcall)) *)(void*, void***, int*);

    void* room = reinterpret_cast<RoomFn>(room_fn)(player);
    if (room == nullptr) return;

    void** adjacent = nullptr;
    int adjacent_count = 0;
    reinterpret_cast<AdjacentFn>(adjacent_fn)(room, &adjacent, &adjacent_count);

    std::vector<void*> rooms;
    rooms.push_back(room);
    for (int i = 0; adjacent != nullptr && i < adjacent_count &&
                    static_cast<std::size_t>(i) < d2api::kRoomWalkLimit;
         ++i) {
        if (adjacent[i] != nullptr &&
            std::find(rooms.begin(), rooms.end(), adjacent[i]) == rooms.end()) {
            rooms.push_back(adjacent[i]);
        }
    }

    for (void* current_room : rooms) {
        std::size_t walked = 0;
        for (void* unit = static_cast<void*>(
                 d2api::read_ptr(current_room, d2api::kRoomUnitFirst));
             unit != nullptr && walked < d2api::kUnitWalkLimit;
             unit = static_cast<void*>(d2api::read_ptr(unit, d2api::kRoomNext)),
                      ++walked) {
            if (d2api::read_u32(unit, d2api::kUnitType) > 5u) continue;
            if (d2api::is_dead(unit)) continue;
            if (!fn(unit)) return;
        }
        if (walked >= d2api::kUnitWalkLimit) break;
    }
}

std::vector<void*> collect_living_units(void* player, const Point& center,
                                        float radius, bool include_caster) {
    std::vector<void*> out;
    visit_room_units(player, [&](void* unit) {
        const std::uint32_t type = d2api::read_u32(unit, d2api::kUnitType);
        if (type != 0u && type != 1u) return true;
        if (!include_caster && unit == player) return true;
        if (type == 1u && read_unit_stat(unit, 172u) == 2) return true;
        Point pos{};
        if (!d2api::get_position(unit, pos)) return true;
        if (d2api::within_radius(pos, center, radius) &&
            std::find(out.begin(), out.end(), unit) == out.end()) {
            out.push_back(unit);
        }
        return true;
    });
    if (include_caster && player != nullptr && !d2api::is_dead(player) &&
        std::find(out.begin(), out.end(), player) == out.end()) {
        Point pos{};
        if (d2api::get_position(player, pos) &&
            d2api::within_radius(pos, center, radius)) {
            out.push_back(player);
        }
    }
    return out;
}

std::vector<void*> collect_enemies(void* player, const Point& center,
                                   float radius) {
    return collect_living_units(player, center, radius, false);
}

std::vector<void*> collect_obstacles(void* player, const Point& center,
                                     float radius) {
    std::vector<void*> out;
    visit_room_units(player, [&](void* unit) {
        if (d2api::read_u32(unit, d2api::kUnitType) != 2u) return true;
        Point pos{};
        if (!d2api::get_position(unit, pos)) return true;
        if (d2api::within_radius(pos, center, radius)) out.push_back(unit);
        return true;
    });
    return out;
}

std::vector<void*> cone_enemies(void* player, const Point& origin, float angle,
                                float half_angle, float range) {
    std::vector<void*> out;
    for (void* unit : collect_enemies(player, origin, range)) {
        Point pos{};
        if (!d2api::get_position(unit, pos)) continue;
        if (angle_difference(angle_between(origin, pos), angle) <= half_angle) {
            out.push_back(unit);
        }
    }
    return out;
}

std::vector<void*> line_enemies(void* player, const Point& origin, float angle,
                                float length, float width) {
    std::vector<void*> out;
    for (void* unit : collect_enemies(player, origin, length + 2.0f)) {
        Point pos{};
        if (!d2api::get_position(unit, pos)) continue;
        float projection = 0.0f;
        if (near_segment(pos, origin, angle, length, width, projection)) {
            out.push_back(unit);
        }
    }
    return out;
}

// --------------------------------------------------------- world objects

void spawn_world_object(shared::WorldObjectKind kind, std::uint32_t owner_id,
                        const Point& pos, const Point& dir, float radius,
                        float hp, float decay, float ttl,
                        const SpellBlueprint& spell,
                        float overchargeBonus = 0.0f) {
    world::WorldObject object{};
    object.kind = kind;
    object.overchargeBonus = overchargeBonus;
    object.ownerId = owner_id;
    object.actNo = g_active_act_no;
    object.pos = pos;
    object.dir = dir;
    object.radius = radius;
    object.hp = hp;
    object.maxHp = hp;
    object.hpDecayPerSec = decay;
    object.ttlSec = ttl;
    object.spell = spell;
    if (kind == shared::WorldObjectKind::Mine) {
        // Authentic Magicka 1 (SpellMine.Initialize / SpawnNextMine): placing a
        // new mine on top of an existing mine detonates the old mine immediately.
        for (world::WorldObject& existing : world::world_objects()) {
            if (existing.actNo != g_active_act_no) continue;
            if (existing.destroyed || existing.ttlSec <= 0.0f || existing.hp <= 0.0f) continue;
            if (existing.kind != shared::WorldObjectKind::Mine) continue;
            const float dx = static_cast<float>(existing.pos.x - pos.x);
            const float dy = static_cast<float>(existing.pos.y - pos.y);
            if (dx * dx + dy * dy <= 1.85f * 1.85f) {
                existing.detonateArmed = true;
                existing.detonateTimerSec = 0.02f;
                existing.armDelaySec = 0.0f;
            }
        }
    } else if (kind == shared::WorldObjectKind::StoneWall ||
               kind == shared::WorldObjectKind::IceWall) {
        // Authentic Magicka 1 (Barrier.Initialize): spawning a wall over an
        // older wall kills the old wall (triggering Arcane/Life detonation if
        // present) and detonates overlapping mines. Skip freshly spawned
        // segments from the same cast (armDelaySec > 0).
        for (world::WorldObject& existing : world::world_objects()) {
            if (existing.actNo != g_active_act_no) continue;
            if (existing.destroyed || existing.ttlSec <= 0.0f || existing.hp <= 0.0f) continue;
            if (existing.armDelaySec > 0.0f) continue;
            const bool existing_wall =
                (existing.kind == shared::WorldObjectKind::StoneWall ||
                 existing.kind == shared::WorldObjectKind::IceWall);
            const bool existing_mine =
                (existing.kind == shared::WorldObjectKind::Mine);
            if (!existing_wall && !existing_mine) continue;
            const float dx = static_cast<float>(existing.pos.x - pos.x);
            const float dy = static_cast<float>(existing.pos.y - pos.y);
            if (dx * dx + dy * dy > 1.85f * 1.85f) continue;
            if (existing_mine) {
                existing.detonateArmed = true;
                existing.detonateTimerSec = 0.02f;
                existing.armDelaySec = 0.0f;
            } else {
                const bool has_beam =
                    HasElement(existing.spell.elements, Elements::Arcane) ||
                    HasElement(existing.spell.elements, Elements::Life);
                if (has_beam) {
                    existing.detonateArmed = true;
                    existing.detonateTimerSec = 0.02f;
                } else {
                    existing.hp = 0.0f;
                }
            }
        }
    }
    if (kind == shared::WorldObjectKind::Mine ||
        kind == shared::WorldObjectKind::StoneWall ||
        kind == shared::WorldObjectKind::IceWall ||
        kind == shared::WorldObjectKind::FireStorm ||
        kind == shared::WorldObjectKind::ColdStorm ||
        kind == shared::WorldObjectKind::LightningStorm ||
        kind == shared::WorldObjectKind::SteamStorm ||
        kind == shared::WorldObjectKind::WaterStorm) {
        object.armDelaySec = 0.35f;
    }
    world::add_world_object(object);
}

// Arms a spell mine for detonation (Magicka 1 SpellMine.InternalDamage sets
// mDetonationTimer = 0.1f on ANY damaging or status-applying spell hit;
// stepping on a mine uses a tuned 0.26s (~0.28s at 25Hz) fuse to match
// Magicka 1's ~0.25-0.35s visible swirl-to-blast window at D2 run speeds).
bool trigger_mine(world::WorldObject& mine, float fuse_sec,
                  std::uint32_t tickMs) {
    if (mine.kind != shared::WorldObjectKind::Mine || mine.ttlSec <= 0.0f ||
        mine.hp <= 0.0f || mine.armDelaySec > 0.0f) {
        return false;
    }
    if (!mine.detonateArmed) {
        mine.detonateArmed = true;
        mine.detonateTimerSec = fuse_sec;
        push_cast_effect(shared::CastEffectKind::ImpactBurst, mine.pos,
                         mine.pos, mine.spell.elements, 0.7f, tickMs, 160u);
        return true;
    }
    if (fuse_sec < mine.detonateTimerSec) {
        mine.detonateTimerSec = fuse_sec;
    }
    return false;
}

bool segment_blocked_by_shield(const Point& a, const Point& b);
void emit_ring_clipped(void* game, void* player, const Point& origin,
                       float radius, int count, std::int32_t missile_id,
                       int level);

int trigger_mines_in_radius(const Point& center, float radius, float fuse_sec,
                            std::uint32_t tickMs, bool check_shield,
                            const world::WorldObject* ignore_mine = nullptr) {
    int count = 0;
    const float r2 = radius * radius;
    for (world::WorldObject& obj : world::world_objects()) {
        if (&obj == ignore_mine || obj.actNo != g_active_act_no) continue;
        if (obj.kind != shared::WorldObjectKind::Mine || obj.ttlSec <= 0.0f ||
            obj.hp <= 0.0f || obj.armDelaySec > 0.0f) {
            continue;
        }
        const float dx = static_cast<float>(obj.pos.x - center.x);
        const float dy = static_cast<float>(obj.pos.y - center.y);
        if (dx * dx + dy * dy > r2) continue;
        if (check_shield && segment_blocked_by_shield(center, obj.pos)) continue;
        if (trigger_mine(obj, fuse_sec, tickMs)) ++count;
    }
    return count;
}

int trigger_mines_in_cone(const Point& origin, float aim_angle,
                          float half_angle, float range, float fuse_sec,
                          std::uint32_t tickMs) {
    int count = 0;
    const float r2 = range * range;
    for (world::WorldObject& obj : world::world_objects()) {
        if (obj.actNo != g_active_act_no) continue;
        if (obj.kind != shared::WorldObjectKind::Mine || obj.ttlSec <= 0.0f ||
            obj.hp <= 0.0f || obj.armDelaySec > 0.0f) {
            continue;
        }
        const float dx = static_cast<float>(obj.pos.x - origin.x);
        const float dy = static_cast<float>(obj.pos.y - origin.y);
        const float dist2 = dx * dx + dy * dy;
        if (dist2 > r2) continue;
        if (dist2 > 1.5f * 1.5f) {
            const float a = std::atan2(dy, dx);
            float diff = a - aim_angle;
            while (diff > kPi) diff -= kTwoPi;
            while (diff < -kPi) diff += kTwoPi;
            if (std::fabs(diff) > half_angle) continue;
        }
        if (segment_blocked_by_shield(origin, obj.pos)) continue;
        if (trigger_mine(obj, fuse_sec, tickMs)) ++count;
    }
    return count;
}

int trigger_mines_along_segment(const Point& start, float seg_angle,
                                float length, float width, float fuse_sec,
                                std::uint32_t tickMs) {
    int count = 0;
    for (world::WorldObject& obj : world::world_objects()) {
        if (obj.actNo != g_active_act_no) continue;
        if (obj.kind != shared::WorldObjectKind::Mine || obj.ttlSec <= 0.0f ||
            obj.hp <= 0.0f || obj.armDelaySec > 0.0f) {
            continue;
        }
        float proj = 0.0f;
        if (!near_segment(obj.pos, start, seg_angle, length + 0.8f, width,
                          proj) ||
            proj < 0.0f) {
            continue;
        }
        if (segment_blocked_by_shield(start, obj.pos)) continue;
        if (trigger_mine(obj, fuse_sec, tickMs)) ++count;
    }
    return count;
}

void interact_grease_puddles(const Point& center, float radius,
                             Elements elements, std::uint32_t tickMs) {
    const bool fire = HasElement(elements, Elements::Fire);
    const bool water = HasElement(elements, Elements::Water) ||
                       HasElement(elements, Elements::Cold);
    if (!fire && !water) return;
    for (world::WorldObject& obj : world::world_objects()) {
        if (obj.actNo != g_active_act_no) continue;
        if (obj.kind != shared::WorldObjectKind::GreasePuddle ||
            obj.ttlSec <= 0.0f || obj.hp <= 0.0f) {
            continue;
        }
        const float dx = static_cast<float>(obj.pos.x - center.x);
        const float dy = static_cast<float>(obj.pos.y - center.y);
        const float reach = radius + obj.radius;
        if (dx * dx + dy * dy > reach * reach) continue;
        if (fire) {
            if (!obj.greaseIgnited) {
                obj.greaseIgniteTickMs = tickMs;
                play_sound(assets::kSfxFireOnFire);
            }
            obj.greaseIgnited = true;
            obj.ttlSec = std::max(obj.ttlSec, 8.0f);
        }
        if (water) {
            obj.greaseIgnited = false;
            obj.greaseIgniteTickMs = 0u;
        }
    }
}

bool is_wall_object(const world::WorldObject& obj) {
    return (obj.kind == shared::WorldObjectKind::StoneWall ||
            obj.kind == shared::WorldObjectKind::IceWall) &&
           !obj.destroyed && obj.ttlSec > 0.0f && obj.hp > 0.0f;
}

void trigger_wall_explosion(void* game, void* player, world::WorldObject& wall,
                            std::uint32_t tickMs, bool from_expiry = false) {
    if ((wall.kind != shared::WorldObjectKind::StoneWall &&
         wall.kind != shared::WorldObjectKind::IceWall) ||
        wall.destroyed) {
        return;
    }
    const bool is_ice = (wall.kind == shared::WorldObjectKind::IceWall);
    const Point pos = wall.pos;
    const Elements els = wall.spell.elements;
    SpellBlueprint blast = wall.spell;
    blast.type = SpellType::Projectile;

    // Mark dead before cascading so chained triggers cannot double-detonate.
    wall.destroyed = true;
    wall.ttlSec = 0.0f;
    wall.hp = 0.0f;
    wall.detonateArmed = false;
    wall.detonateTimerSec = 0.0f;

    const bool has_arcane = HasElement(els, Elements::Arcane);
    const bool has_life = HasElement(els, Elements::Life);
    const bool has_fire = HasElement(els, Elements::Fire);
    const bool has_cold = HasElement(els, Elements::Cold);
    const bool has_lightning = HasElement(els, Elements::Lightning);
    const bool has_splash = HasElement(els, Elements::Water) ||
                            HasElement(els, Elements::Steam) ||
                            HasElement(els, Elements::Poison);

    // Base shatter debris + sound (Magicka 1 Barrier.DeathVisuals).
    push_cast_effect(shared::CastEffectKind::ImpactBurst, pos, pos,
                     is_ice ? Elements::Ice : Elements::Earth,
                     (has_arcane || has_life) ? 2.5f : 1.75f, tickMs, 520u);
    play_sound(is_ice ? assets::kSfxIceForce : assets::kSfxEarthBlast);

    // Authentic Magicka 1 Barrier.RunDeathAnimation() -> Detonate():
    // ANY solid barrier infused with Arcane or Life (Elements.Beams) detonates
    // with Blast.FullBlast (radius 5.0) both on timer/decay expiry AND on damage.
    if (has_arcane || has_life) {
        const auto& wall_profile = current_upgrade_profile();
        const float blast_r =
            std::max(5.0f, blast.blastRadius) *
            ::magicka::AreaRadiusMultiplier(wall_profile);
        // Detonation uses the barrier's shield blast damage (Arcane/Life +
        // non-physical impurities), never the physical spike damage (so
        // Ice+Life barriers heal cleanly without hurting the caster).
        blast.damageByElement[0] = 0.0f;
        blast.damageByElement[8] = 0.0f;
        if (has_arcane && blast.damageByElement[5] < 180.0f) {
            blast.damageByElement[5] = 225.0f;
        }
        if (has_life && blast.damageByElement[6] > -180.0f) {
            blast.damageByElement[6] = -600.0f;
        }

        push_cast_effect(shared::CastEffectKind::AreaNova, pos, pos, els,
                         blast_r, tickMs, 560u);
        push_cast_effect(shared::CastEffectKind::ImpactBurst, pos, pos, els,
                         2.4f, tickMs, 560u);
        emit_ring_clipped(game, player, pos, blast_r, 8,
                          nova_for_elements(els), kMissileLevel);
        int zaps = 0;
        for (void* unit : collect_living_units(player, pos, blast_r, true)) {
            Point upos{};
            if (!d2api::get_position(unit, upos)) continue;
            if (segment_blocked_by_shield(pos, upos)) continue;
            if (has_lightning && zaps < 3) {
                push_arc(pos, upos, tickMs + 220u,
                         color_for_elements(Elements::Lightning));
                ++zaps;
            }
            apply_direct_hit(game, player, unit, blast, 1.0f, true, tickMs,
                             unit == player, std::nullopt, true, false,
                             wall.overchargeBonus);
            if (has_arcane && unit != player &&
                !is_town_protected_ally(wall.ownerId, unit)) {
                d2api::knockback_unit(
                    game, unit, pos,
                    2.4f * ::magicka::KnockbackMultiplier(wall_profile, els));
            }
        }
        if (has_arcane) {
            trigger_mines_in_radius(pos, blast_r + 1.0f, 0.08f, tickMs, true);
        }
        // Cascade-detonate neighboring Arcane/Life walls with a crisp Magicka fuse.
        const float chain_r2 = (blast_r + 1.0f) * (blast_r + 1.0f);
        for (world::WorldObject& other : world::world_objects()) {
            if (&other == &wall || other.actNo != wall.actNo ||
                !is_wall_object(other)) continue;
            const float dx = static_cast<float>(other.pos.x - pos.x);
            const float dy = static_cast<float>(other.pos.y - pos.y);
            if (dx * dx + dy * dy > chain_r2) continue;
            if (segment_blocked_by_shield(pos, other.pos)) continue;
            const bool other_beam =
                HasElement(other.spell.elements, Elements::Arcane) ||
                HasElement(other.spell.elements, Elements::Life);
            if (other_beam) {
                other.armDelaySec = 0.0f;
                if (!other.detonateArmed || other.detonateTimerSec > 0.08f) {
                    other.detonateArmed = true;
                    other.detonateTimerSec = 0.08f;
                }
            } else if (has_arcane) {
                other.hp -= 240.0f;
                if (other.hp <= 0.0f) {
                    other.armDelaySec = 0.0f;
                    other.detonateArmed = true;
                    other.detonateTimerSec = 0.08f;
                }
            }
        }
        play_area_sounds(els);
        return;
    }

    // Pure stone/ice or non-Arcane/Life walls simply crumble when their timer
    // or self-decay expires (no extra explosion, matching Magicka 1).
    if (from_expiry) {
        return;
    }

    // Forced shatter by external damage on non-Beam elemental walls releases
    // their infused element (Fire / Lightning / Cold / Water-Steam-Poison).
    blast.damageByElement[0] = 0.0f;
    blast.damageByElement[8] = 0.0f;

    if (has_fire) {
        const float blast_r = 3.8f;
        if (blast.damageByElement[3] < 140.0f) blast.damageByElement[3] = 160.0f;
        push_cast_effect(shared::CastEffectKind::FirePillar, pos, pos,
                         Elements::Fire, 1.4f, tickMs, 520u);
        push_cast_effect(shared::CastEffectKind::AreaNova, pos, pos, els,
                         blast_r, tickMs, 460u);
        emit_ring_clipped(game, player, pos, blast_r, 6,
                          assets::kMissileNovaFire, kMissileLevel);
        for (void* unit : collect_living_units(player, pos, blast_r, true)) {
            Point upos{};
            if (!d2api::get_position(unit, upos)) continue;
            if (segment_blocked_by_shield(pos, upos)) continue;
            apply_direct_hit(game, player, unit, blast, 0.85f, true, tickMs,
                             unit == player, std::nullopt, true, false,
                             wall.overchargeBonus);
        }
        trigger_mines_in_radius(pos, blast_r, 0.10f, tickMs, true);
        play_area_sounds(els);
        return;
    }

    if (has_lightning) {
        const float blast_r = 5.0f;
        if (blast.damageByElement[4] < 120.0f) blast.damageByElement[4] = 140.0f;
        int zaps = 0;
        for (void* unit : collect_living_units(player, pos, blast_r, true)) {
            Point upos{};
            if (!d2api::get_position(unit, upos)) continue;
            if (segment_blocked_by_shield(pos, upos)) continue;
            push_arc(pos, upos, tickMs + 240u,
                     color_for_elements(Elements::Lightning));
            push_cast_effect(shared::CastEffectKind::LightningImpact, upos,
                             upos, Elements::Lightning, 1.1f, tickMs, 240u);
            apply_direct_hit(game, player, unit, blast, 0.75f, true, tickMs,
                             unit == player, std::nullopt, true, false,
                             wall.overchargeBonus);
            if (++zaps >= 3) break;
        }
        trigger_mines_in_radius(pos, blast_r, 0.10f, tickMs, true);
        play_area_sounds(Elements::Lightning);
        return;
    }

    if (has_cold) {
        const float blast_r = 3.8f;
        if (blast.damageByElement[2] < 100.0f) {
            blast.damageByElement[2] = 150.0f;
        }
        for (int i = 0; i < 6; ++i) {
            const float a = kTwoPi * static_cast<float>(i) / 6.0f;
            const Point outer = point_at(pos, a, blast_r);
            push_cast_effect(shared::CastEffectKind::IceShard, pos, outer,
                             Elements::Ice, 1.0f, tickMs, 260u, 0.6f, 2u);
        }
        push_cast_effect(shared::CastEffectKind::AreaNova, pos, pos, els,
                         blast_r, tickMs, 420u);
        emit_ring_clipped(game, player, pos, blast_r, 6,
                          assets::kMissileNovaCold, kMissileLevel);
        for (void* unit : collect_living_units(player, pos, blast_r, true)) {
            Point upos{};
            if (!d2api::get_position(unit, upos)) continue;
            if (segment_blocked_by_shield(pos, upos)) continue;
            apply_direct_hit(game, player, unit, blast, 0.85f, true, tickMs,
                             unit == player, std::nullopt, true, false,
                             wall.overchargeBonus);
        }
        play_area_sounds(els);
        return;
    }

    if (has_splash) {
        const float blast_r = 3.6f;
        push_cast_effect(shared::CastEffectKind::AreaNova, pos, pos, els,
                         blast_r, tickMs, 420u);
        emit_ring_clipped(game, player, pos, blast_r, 6,
                          nova_for_elements(els), kMissileLevel);
        for (void* unit : collect_living_units(player, pos, blast_r, true)) {
            Point upos{};
            if (!d2api::get_position(unit, upos)) continue;
            if (segment_blocked_by_shield(pos, upos)) continue;
            apply_direct_hit(game, player, unit, blast, 0.7f, true, tickMs,
                             unit == player, std::nullopt, true, false,
                             wall.overchargeBonus);
        }
        play_area_sounds(els);
    }
}

bool damage_wall(void* game, void* player, world::WorldObject& wall,
                 Elements hit_elements, float dmg, std::uint32_t tickMs) {
    if (!is_wall_object(wall) || wall.armDelaySec > 0.0f || dmg <= 0.0f) {
        return false;
    }
    const bool is_arcane_wall = HasElement(wall.spell.elements, Elements::Arcane);
    const bool is_beam_wall =
        is_arcane_wall || HasElement(wall.spell.elements, Elements::Life);
    const bool is_ice_wall = (wall.kind == shared::WorldObjectKind::IceWall);
    float eff = dmg;
    if (is_arcane_wall && (HasElement(hit_elements, Elements::Lightning) ||
                           HasElement(hit_elements, Elements::Arcane))) {
        eff *= 1.6f;
    } else if (is_ice_wall && (HasElement(hit_elements, Elements::Fire) ||
                               HasElement(hit_elements, Elements::Steam))) {
        eff *= 1.5f;
    }
    wall.hp -= eff;
    push_cast_effect(shared::CastEffectKind::ImpactBurst, wall.pos, wall.pos,
                     is_ice_wall ? Elements::Ice : Elements::Earth,
                     is_beam_wall ? 1.1f : 0.85f, tickMs, 220u);
    if (wall.hp <= 0.0f) {
        if (is_beam_wall) {
            wall.hp = 1.0f; // Keep alive for 0.02s fuse so tick_world_objects detonates it cleanly.
            wall.detonateArmed = true;
            wall.detonateTimerSec = 0.02f;
        } else {
            trigger_wall_explosion(game, player, wall, tickMs, false);
        }
        return true;
    }
    return false;
}

int damage_walls_in_radius(void* game, void* player, const Point& center,
                           float radius, Elements hit_elements, float dmg,
                           std::uint32_t tickMs, bool check_shield) {
    int hit = 0;
    const float r2 = radius * radius;
    for (world::WorldObject& obj : world::world_objects()) {
        if (obj.actNo != g_active_act_no || !is_wall_object(obj) ||
            obj.armDelaySec > 0.0f) continue;
        const float dx = static_cast<float>(obj.pos.x - center.x);
        const float dy = static_cast<float>(obj.pos.y - center.y);
        if (dx * dx + dy * dy > r2) continue;
        if (check_shield && segment_blocked_by_shield(center, obj.pos)) continue;
        damage_wall(game, player, obj, hit_elements, dmg, tickMs);
        ++hit;
    }
    return hit;
}

int damage_walls_in_cone(void* game, void* player, const Point& origin,
                         float aim_angle, float half_angle, float range,
                         Elements hit_elements, float dmg,
                         std::uint32_t tickMs) {
    int hit = 0;
    const float r2 = range * range;
    for (world::WorldObject& obj : world::world_objects()) {
        if (obj.actNo != g_active_act_no || !is_wall_object(obj) ||
            obj.armDelaySec > 0.0f) continue;
        const float dx = static_cast<float>(obj.pos.x - origin.x);
        const float dy = static_cast<float>(obj.pos.y - origin.y);
        const float dist2 = dx * dx + dy * dy;
        if (dist2 > r2) continue;
        if (dist2 > 1.5f * 1.5f) {
            const float a = std::atan2(dy, dx);
            float diff = a - aim_angle;
            while (diff > kPi) diff -= kTwoPi;
            while (diff < -kPi) diff += kTwoPi;
            if (std::fabs(diff) > half_angle) continue;
        }
        if (segment_blocked_by_shield(origin, obj.pos)) continue;
        damage_wall(game, player, obj, hit_elements, dmg, tickMs);
        ++hit;
    }
    return hit;
}

int damage_walls_along_segment(void* game, void* player, const Point& start,
                               float seg_angle, float length, float width,
                               Elements hit_elements, float dmg,
                               std::uint32_t tickMs) {
    int hit = 0;
    for (world::WorldObject& obj : world::world_objects()) {
        if (obj.actNo != g_active_act_no || !is_wall_object(obj) ||
            obj.armDelaySec > 0.0f) continue;
        float proj = 0.0f;
        if (!near_segment(obj.pos, start, seg_angle, length + 0.8f, width,
                          proj) ||
            proj < 0.0f) {
            continue;
        }
        if (segment_blocked_by_shield(start, obj.pos)) continue;
        damage_wall(game, player, obj, hit_elements, dmg, tickMs);
        ++hit;
    }
    return hit;
}

constexpr float kShieldDiscHalfArc = 0.92f; // ~53 deg each side

struct ShieldRayHit {
    world::WorldObject* shield = nullptr;
    float t = 0.0f;
    float hitX = 0.0f;
    float hitY = 0.0f;
    float normalX = 0.0f; // Unit normal facing the incoming ray side.
    float normalY = 0.0f;
};

// Raycasts a 2D ray against all active ShieldSphere and ShieldDisc shells
// (both outer and inner surfaces, matching Magicka's HollowSphere collision).
ShieldRayHit raycast_shields(float sx, float sy, float dir_x, float dir_y,
                             float max_dist, float min_t = 0.15f) {
    ShieldRayHit best{};
    best.t = max_dist;

    for (world::WorldObject& obj : world::world_objects()) {
        if (obj.actNo != g_active_act_no) continue;
        if (obj.ttlSec <= 0.0f || obj.hp <= 0.0f) continue;
        if (obj.kind != shared::WorldObjectKind::ShieldSphere &&
            obj.kind != shared::WorldObjectKind::ShieldDisc) {
            continue;
        }
        const float r = obj.radius;
        if (r <= 0.25f) continue;

        const float ox = sx - static_cast<float>(obj.pos.x);
        const float oy = sy - static_cast<float>(obj.pos.y);
        const float b = 2.0f * (ox * dir_x + oy * dir_y);
        const float c = ox * ox + oy * oy - r * r;
        const float disc = b * b - 4.0f * c;
        if (disc < 0.0f) continue;

        const float root = std::sqrt(disc);
        const float roots[2] = {(-b - root) * 0.5f, (-b + root) * 0.5f};
        const float disc_angle = std::atan2(static_cast<float>(obj.dir.y),
                                            static_cast<float>(obj.dir.x));

        for (float t : roots) {
            if (t < min_t || t > best.t) continue;
            const float hx = sx + dir_x * t;
            const float hy = sy + dir_y * t;
            const float rx = hx - static_cast<float>(obj.pos.x);
            const float ry = hy - static_cast<float>(obj.pos.y);

            if (obj.kind == shared::WorldObjectKind::ShieldDisc) {
                const float hit_angle = std::atan2(ry, rx);
                if (angle_difference(hit_angle, disc_angle) > kShieldDiscHalfArc) {
                    continue;
                }
            }

            float nx = rx / r;
            float ny = ry / r;
            // Flip normal for interior hits so dot(dir, normal) <= 0 always.
            if (dir_x * nx + dir_y * ny > 0.0f) {
                nx = -nx;
                ny = -ny;
            }

            best.shield = &obj;
            best.t = t;
            best.hitX = hx;
            best.hitY = hy;
            best.normalX = nx;
            best.normalY = ny;
            break;
        }
    }
    return best;
}

bool segment_blocked_by_shield(const Point& from, const Point& to) {
    const float dx = static_cast<float>(to.x - from.x);
    const float dy = static_cast<float>(to.y - from.y);
    const float dist = std::sqrt(dx * dx + dy * dy);
    if (dist < 0.25f) return false;
    const ShieldRayHit hit =
        raycast_shields(static_cast<float>(from.x), static_cast<float>(from.y),
                        dx / dist, dy / dist, dist, 0.10f);
    return hit.shield != nullptr;
}

bool segment_crosses_disc(const Point& from, const Point& to,
                          const world::WorldObject& disc) {
    const float dx = static_cast<float>(to.x - from.x);
    const float dy = static_cast<float>(to.y - from.y);
    const float dist = std::sqrt(dx * dx + dy * dy);
    if (dist < 0.05f || disc.radius <= 0.25f) return false;
    const float dir_x = dx / dist;
    const float dir_y = dy / dist;
    const float ox = static_cast<float>(from.x - disc.pos.x);
    const float oy = static_cast<float>(from.y - disc.pos.y);
    const float b = 2.0f * (ox * dir_x + oy * dir_y);
    const float c = ox * ox + oy * oy - disc.radius * disc.radius;
    const float d = b * b - 4.0f * c;
    if (d < 0.0f) return false;
    const float root = std::sqrt(d);
    const float roots[2] = {(-b - root) * 0.5f, (-b + root) * 0.5f};
    const float disc_angle = std::atan2(static_cast<float>(disc.dir.y),
                                        static_cast<float>(disc.dir.x));
    for (float t : roots) {
        if (t < 0.0f || t > dist) continue;
        const float rx = (static_cast<float>(from.x) + dir_x * t) -
                         static_cast<float>(disc.pos.x);
        const float ry = (static_cast<float>(from.y) + dir_y * t) -
                         static_cast<float>(disc.pos.y);
        if (angle_difference(std::atan2(ry, rx), disc_angle) <= kShieldDiscHalfArc) {
            return true;
        }
    }
    return false;
}

// Returns true if the shield survived, false if it shattered.
bool damage_world_shield(world::WorldObject* shield, float amount,
                         const Point& hit_pos, std::uint32_t tickMs,
                         bool play_sfx) {
    if (shield == nullptr || shield->ttlSec <= 0.0f || shield->hp <= 0.0f) {
        return false;
    }
    shield->hp -= std::max(0.0f, amount);
    push_cast_effect(shared::CastEffectKind::ImpactBurst, hit_pos, hit_pos,
                     Elements::Shield, 1.1f, tickMs, 240u);
    if (shield->hp <= 0.0f) {
        shield->hp = 0.0f;
        shield->ttlSec = 0.0f;
        play_sound(assets::kSfxEarthBlast);
        return false;
    }
    if (play_sfx) {
        play_sound(assets::kSfxShield);
    }
    return true;
}

// Exact 2D port of Magicka's Shield.CircleCircleIntersect: two shields only
// destroy each other when their barrier arcs/shells actually cross, allowing
// multiple non-intersecting domes and barrier discs to coexist in the world.
bool shields_intersect(const Point& centerA, float angleA, float radiusA,
                       float halfArcA, const Point& centerB, float angleB,
                       float radiusB, float halfArcB) {
    const float dx = static_cast<float>(centerB.x - centerA.x);
    const float dy = static_cast<float>(centerB.y - centerA.y);
    const float dist = std::sqrt(dx * dx + dy * dy);

    if (dist + std::fabs(radiusA - radiusB) <= 0.05f) {
        return angle_difference(angleA, angleB) < (halfArcA + halfArcB);
    }
    if (dist >= radiusA + radiusB || dist <= std::fabs(radiusA - radiusB)) {
        return false;
    }

    const float a =
        (radiusA * radiusA - radiusB * radiusB + dist * dist) / (2.0f * dist);
    const float h_sq = radiusA * radiusA - a * a;
    if (h_sq < 0.0f) {
        return false;
    }
    const float h = std::sqrt(h_sq);

    const float mid_x = static_cast<float>(centerA.x) + (a * dx) / dist;
    const float mid_y = static_cast<float>(centerA.y) + (a * dy) / dist;
    const float off_x = (h * dy) / dist;
    const float off_y = (h * dx) / dist;

    const float p1x = mid_x + off_x;
    const float p1y = mid_y - off_y;
    const float p2x = mid_x - off_x;
    const float p2y = mid_y + off_y;

    const auto point_on_both = [&](float px, float py) {
        const float angA =
            std::atan2(py - static_cast<float>(centerA.y),
                       px - static_cast<float>(centerA.x));
        const float angB =
            std::atan2(py - static_cast<float>(centerB.y),
                       px - static_cast<float>(centerB.x));
        return angle_difference(angA, angleA) <= halfArcA &&
               angle_difference(angB, angleB) <= halfArcB;
    };

    return point_on_both(p1x, p1y) || point_on_both(p2x, p2y);
}

bool cancel_overlapping_shields(const Point& center, float dir_angle,
                                float radius, float half_arc,
                                std::uint32_t tickMs) {
    bool cancelled = false;
    auto& objects = world::world_objects();
    for (world::WorldObject& existing : objects) {
        if (existing.actNo != g_active_act_no) continue;
        if (existing.ttlSec <= 0.0f || existing.hp <= 0.0f) continue;
        if (existing.kind != shared::WorldObjectKind::ShieldSphere &&
            existing.kind != shared::WorldObjectKind::ShieldDisc) {
            continue;
        }
        const float ex_angle =
            std::atan2(static_cast<float>(existing.dir.y),
                       static_cast<float>(existing.dir.x));
        const float ex_half_arc =
            existing.kind == shared::WorldObjectKind::ShieldSphere
                ? kPi
                : kShieldDiscHalfArc;
        if (shields_intersect(center, dir_angle, radius, half_arc,
                              existing.pos, ex_angle, existing.radius,
                              ex_half_arc)) {
            existing.hp = 0.0f;
            existing.ttlSec = 0.0f;
            push_cast_effect(shared::CastEffectKind::ImpactBurst, existing.pos,
                             existing.pos, Elements::Shield, 2.0f, tickMs, 320u);
            cancelled = true;
        }
    }
    if (cancelled) {
        play_sound(assets::kSfxEarthBlast);
    }
    return cancelled;
}

shared::WorldObjectKind wall_kind_for(Elements elements) {
    if (HasElement(elements, Elements::Ice) &&
        !HasElement(elements, Elements::Earth)) {
        return shared::WorldObjectKind::IceWall;
    }
    return shared::WorldObjectKind::StoneWall;
}

shared::WorldObjectKind storm_kind_for(Elements elements) {
    if (HasElement(elements, Elements::Fire)) return shared::WorldObjectKind::FireStorm;
    if (HasElement(elements, Elements::Cold) || HasElement(elements, Elements::Ice))
        return shared::WorldObjectKind::ColdStorm;
    if (HasElement(elements, Elements::Lightning))
        return shared::WorldObjectKind::LightningStorm;
    if (HasElement(elements, Elements::Steam))
        return shared::WorldObjectKind::SteamStorm;
    return shared::WorldObjectKind::WaterStorm;
}

void apply_wall_spawn_impact(void* game, void* player, const Point& pos,
                             const SpellBlueprint& spell, std::uint32_t tickMs,
                             std::vector<std::uint64_t>& hit_unit_ids,
                             float overchargeBonus = 0.0f) {
    if (game == nullptr || player == nullptr) return;
    const unsigned earth = element_count(spell, Elements::Earth);
    const unsigned ice = element_count(spell, Elements::Ice);
    if (earth == 0u && ice == 0u) return;

    SpellBlueprint spike = spell;
    spike.type = SpellType::Projectile;
    spike.damageByElement.fill(0.0f);
    spike.elements = (earth > 0u ? Elements::Earth : Elements::None) |
                     (ice > 0u ? Elements::Ice : Elements::None);
    if (earth > 0u) {
        spike.damageByElement[0] = 150.0f * std::sqrt(static_cast<float>(earth));
    }
    if (ice > 0u) {
        spike.damageByElement[8] = 275.0f * std::sqrt(static_cast<float>(ice));
    }
    for (void* unit : collect_enemies(player, pos, 2.2f)) {
        const std::uint32_t uid = d2api::read_u32(unit, d2api::kUnitId);
        const std::uint32_t utype = d2api::read_u32(unit, d2api::kUnitType);
        const std::uint64_t key =
            (static_cast<std::uint64_t>(utype) << 32) |
            static_cast<std::uint64_t>(uid);
        if (std::find(hit_unit_ids.begin(), hit_unit_ids.end(), key) !=
            hit_unit_ids.end()) {
            continue;
        }
        Point upos{};
        if (!d2api::get_position(unit, upos)) continue;
        if (segment_blocked_by_shield(pos, upos)) continue;
        hit_unit_ids.push_back(key);
        apply_direct_hit(game, player, unit, spike, 1.0f, true, tickMs, false,
                         std::nullopt, true, false, overchargeBonus);
    }
}

void spawn_shield_ring(void* game, void* player, std::uint32_t player_id,
                       const Point& origin, float start_angle,
                       const SpellBlueprint& spell, int count, float radius,
                       std::uint32_t tickMs,
                       float overchargeFactor = 0.0f,
                       float overchargeBonus = 0.0f) {
    const shared::WorldObjectKind kind =
        spell.shieldSubtype == ShieldSubtype::Mines
            ? shared::WorldObjectKind::Mine
            : (spell.shieldSubtype == ShieldSubtype::Storm
                   ? storm_kind_for(spell.elements)
                   : wall_kind_for(spell.elements));
    const bool is_ice_wall = (kind == shared::WorldObjectKind::IceWall);
    const bool is_stone_wall = (kind == shared::WorldObjectKind::StoneWall);
    const bool is_wall = is_ice_wall || is_stone_wall;
    const auto& profile = current_upgrade_profile();
    const auto& gear = current_gear_stats();
    const float base_hp = spell.hitPoints > 0.0f
                              ? spell.hitPoints
                              : (kind == shared::WorldObjectKind::Mine
                                     ? balance::MineHitPoints
                                     : (is_wall ? balance::WallHitPoints
                                                : balance::StormHitPoints));
    const float hp = kind == shared::WorldObjectKind::Mine
                         ? base_hp
                         : base_hp * ::magicka::ShieldHpMultiplier(
                                          profile, gear, overchargeFactor);
    const float decay = is_wall
                            ? (spell.hitPointDecayPerSecond > 0.0f
                                   ? spell.hitPointDecayPerSecond
                                   : balance::WallHpDecayPerSecond)
                            : 0.0f;
    const float base_ttl = spell.ttl > 0.0f
                               ? spell.ttl
                               : (kind == shared::WorldObjectKind::Mine
                                      ? balance::MineLifetime
                                      : balance::StormLifetime);
    const float ttl =
        is_ice_wall
            ? base_ttl
            : (is_stone_wall
                   ? (decay > 0.0f ? (hp / decay + 1.0f) : base_ttl)
                   : base_ttl * ::magicka::TrapLifetimeMultiplier(profile));
    std::vector<std::uint64_t> hit_unit_ids;
    for (int i = 0; i < count; ++i) {
        const float angle =
            start_angle + kTwoPi * static_cast<float>(i) / static_cast<float>(count);
        const Point pos = point_at(origin, angle, radius);
        const Point dir = point_at(
            Point{}, is_wall ? (angle + kPi * 0.5f) : angle, 100.0f);
        const float wave_delay =
            is_ice_wall ? static_cast<float>(std::min(i, count - i)) * 0.04f
                        : 0.0f;
        spawn_world_object(kind, player_id, pos, dir, 2.0f, hp, decay,
                           ttl + wave_delay, spell, overchargeBonus);
        if (is_wall) {
            apply_wall_spawn_impact(game, player, pos, spell, tickMs,
                                    hit_unit_ids, overchargeBonus);
        }
    }
}

void spawn_shield_arc(void* game, void* player, std::uint32_t player_id,
                      const Point& origin, float angle,
                      const SpellBlueprint& spell, int count,
                      std::uint32_t tickMs,
                      float overchargeFactor = 0.0f,
                      float overchargeBonus = 0.0f) {
    const shared::WorldObjectKind kind =
        spell.shieldSubtype == ShieldSubtype::Mines
            ? shared::WorldObjectKind::Mine
            : (spell.shieldSubtype == ShieldSubtype::Storm
                   ? storm_kind_for(spell.elements)
                   : wall_kind_for(spell.elements));
    const bool is_ice_wall = (kind == shared::WorldObjectKind::IceWall);
    const bool is_stone_wall = (kind == shared::WorldObjectKind::StoneWall);
    const bool is_wall = is_ice_wall || is_stone_wall;
    const auto& profile = current_upgrade_profile();
    const auto& gear = current_gear_stats();
    const float base_hp = spell.hitPoints > 0.0f
                              ? spell.hitPoints
                              : (kind == shared::WorldObjectKind::Mine
                                     ? balance::MineHitPoints
                                     : (is_wall ? balance::WallHitPoints
                                                : balance::StormHitPoints));
    const float hp = kind == shared::WorldObjectKind::Mine
                         ? base_hp
                         : base_hp * ::magicka::ShieldHpMultiplier(
                                          profile, gear, overchargeFactor);
    const float decay = is_wall
                            ? (spell.hitPointDecayPerSecond > 0.0f
                                   ? spell.hitPointDecayPerSecond
                                   : balance::WallHpDecayPerSecond)
                            : 0.0f;
    const float base_ttl = spell.ttl > 0.0f
                               ? spell.ttl
                               : (kind == shared::WorldObjectKind::Mine
                                      ? balance::MineLifetime
                                      : balance::StormLifetime);
    const float ttl =
        is_ice_wall
            ? base_ttl
            : (is_stone_wall
                   ? (decay > 0.0f ? (hp / decay + 1.0f) : base_ttl)
                   : base_ttl * ::magicka::TrapLifetimeMultiplier(profile));
    const float arc_radius = is_wall ? 4.5f : 5.0f;
    const float spread = kPi * 0.55f;
    std::vector<std::uint64_t> hit_unit_ids;
    for (int i = 0; i < count; ++i) {
        const float offset =
            count > 1 ? spread * (static_cast<float>(i) / static_cast<float>(count - 1) - 0.5f)
                      : 0.0f;
        const float seg_angle = angle + offset;
        const Point pos = point_at(origin, seg_angle, arc_radius);
        const Point dir = point_at(
            Point{}, is_wall ? (seg_angle + kPi * 0.5f) : seg_angle, 100.0f);
        const float wave_delay =
            is_ice_wall
                ? std::fabs(static_cast<float>(i) -
                            0.5f * static_cast<float>(count - 1)) *
                      0.05f
                : 0.0f;
        spawn_world_object(kind, player_id, pos, dir, 2.0f, hp, decay,
                           ttl + wave_delay, spell, overchargeBonus);
        if (is_wall) {
            apply_wall_spawn_impact(game, player, pos, spell, tickMs,
                                    hit_unit_ids, overchargeBonus);
        }
    }
}

// --------------------------------------------------------------- channels

float lightning_d2_range(const SpellBlueprint& spell, CastType cast_type,
                         const ::magicka::UpgradeProfile& profile) {
    const unsigned stacks = std::clamp(spell.elementCounts[4], 1u, 5u);
    const float stacks_f = static_cast<float>(stacks);
    if (cast_type == CastType::Area) {
        return (4.1f + 0.9f * stacks_f) *
               ::magicka::LightningRangeMultiplier(profile);
    }
    if (cast_type == CastType::Weapon) {
        return (6.6f + 1.45f * stacks_f) *
               ::magicka::LightningRangeMultiplier(profile) *
               ::magicka::WeaponRangeMultiplier(profile);
    }
    return (6.0f + 1.8f * stacks_f) *
           ::magicka::LightningRangeMultiplier(profile);
}

void fire_lightning_bolt_step(void* game, void* player, const Point& origin,
                              const SpellBlueprint& spell, bool isArea,
                              CastType castType, float range,
                              float hitMultiplier, float aimAngle,
                              int sectorIndex, float overchargeBonus,
                              std::uint32_t tickMs,
                              std::uint32_t trueOwnerId = 0u) {
    const std::uint8_t arc_stacks = static_cast<std::uint8_t>(
        std::clamp(spell.elementCounts[4], 1u, 5u));
    const bool forward_cone = !isArea && castType != CastType::Area;
    float cone_angle = aimAngle;
    if (forward_cone && cone_angle == 0.0f) {
        if (const PlayerSession* sess = active_session()) {
            const shared::ClientInputSnapshot& live = sess->input;
            if (live.hasLiveTarget) {
                cone_angle = angle_between(
                    origin, Point{live.liveTargetX, live.liveTargetY});
            }
        }
    }
    const float sector_angle =
        isArea
            ? kTwoPi * static_cast<float>(sectorIndex % 8) / 8.0f +
                  random_range(-0.22f, 0.22f)
            : cone_angle;
    const float cone_cos = std::cos(sector_angle);
    const float cone_sin = std::sin(sector_angle);
    const float sector_min_dot = isArea ? std::cos(kPi * 0.30f) : 0.0f;
    const bool use_sector = isArea || forward_cone;
    const auto in_sector = [&](const Point& p) {
        if (!use_sector) return true;
        const float dx = static_cast<float>(p.x - origin.x);
        const float dy = static_cast<float>(p.y - origin.y);
        const float len = std::sqrt(dx * dx + dy * dy);
        if (len <= 0.001f) return true;
        const float dot = (dx * cone_cos + dy * cone_sin) / len;
        return dot >= sector_min_dot;
    };

    const std::uint8_t first_arc_flags = static_cast<std::uint8_t>(
        shared::kArcFlagSourceGlow | shared::kArcFlagCasterOrigin |
        shared::kArcFlagTargetHit);

    // Lightning arcs also strike and detonate nearby armed spell mines.
    world::WorldObject* struck_mine = nullptr;
    {
        const float r2 = range * range;
        float best_d2 = r2;
        for (world::WorldObject& obj : world::world_objects()) {
            if (obj.actNo != g_active_act_no) continue;
            if (obj.kind != shared::WorldObjectKind::Mine ||
                obj.ttlSec <= 0.0f || obj.hp <= 0.0f ||
                obj.armDelaySec > 0.0f) {
                continue;
            }
            const float dx = static_cast<float>(obj.pos.x - origin.x);
            const float dy = static_cast<float>(obj.pos.y - origin.y);
            const float d2 = dx * dx + dy * dy;
            if (d2 > best_d2) continue;
            if (!in_sector(obj.pos)) continue;
            if (segment_blocked_by_shield(origin, obj.pos)) continue;
            best_d2 = d2;
            struck_mine = &obj;
        }
    }
    if (struck_mine != nullptr) {
        trigger_mine(*struck_mine, 0.10f, tickMs);
        push_arc(origin, struck_mine->pos, tickMs + 260u,
                 color_for_elements(spell.elements), tickMs, spell.elements,
                 shared::LightningArcKind::Bolt, first_arc_flags, arc_stacks);
        push_cast_effect(shared::CastEffectKind::LightningImpact,
                         struck_mine->pos, struck_mine->pos, spell.elements, 0.9f,
                         tickMs, 260u);
    }

    // Lightning also strikes StoneWall/IceWall pillars in range, shattering
    // regular stone walls and detonating explosive Arcane walls (EDS).
    world::WorldObject* struck_wall = nullptr;
    {
        const float r2 = range * range;
        float best_d2 = r2;
        for (world::WorldObject& obj : world::world_objects()) {
            if (obj.actNo != g_active_act_no || !is_wall_object(obj) ||
                obj.armDelaySec > 0.0f) continue;
            const float dx = static_cast<float>(obj.pos.x - origin.x);
            const float dy = static_cast<float>(obj.pos.y - origin.y);
            const float d2 = dx * dx + dy * dy;
            if (d2 > best_d2) continue;
            if (!in_sector(obj.pos)) continue;
            if (segment_blocked_by_shield(origin, obj.pos)) continue;
            best_d2 = d2;
            struck_wall = &obj;
        }
    }
    if (struck_wall != nullptr) {
        const Point wall_pos = struck_wall->pos;
        push_arc(origin, wall_pos, tickMs + 260u,
                 color_for_elements(spell.elements), tickMs, spell.elements,
                 shared::LightningArcKind::Bolt, first_arc_flags, arc_stacks);
        push_cast_effect(shared::CastEffectKind::LightningImpact, wall_pos,
                         wall_pos, spell.elements, 0.9f, tickMs, 260u);
        damage_wall(game, player, *struck_wall, Elements::Lightning, 155.0f,
                    tickMs);
    }

    const std::size_t max_hits =
        2u + static_cast<std::size_t>(arc_stacks) +
        ::magicka::LightningExtraJumps(current_upgrade_profile());
    struct LightningCandidate {
        void* unit;
        Point pos;
    };
    std::vector<LightningCandidate> pool;
    const std::vector<void*> candidates =
        collect_living_units(player, origin, range, false);
    for (void* unit : candidates) {
        const std::uint32_t id = d2api::read_u32(unit, d2api::kUnitId);
        const std::uint64_t unit_key = world::make_unit_key(
            static_cast<std::uint8_t>(
                d2api::read_u32(unit, d2api::kUnitType) & 0xFFu),
            id);
        world::UnitMagickaState* state = world::find_unit_state(unit_key);
        if (state != nullptr &&
            HasStatus(state->caster.statuses, StatusEffects::Frozen)) {
            continue;
        }
        Point pos{};
        if (!d2api::get_position(unit, pos)) continue;
        if (segment_blocked_by_shield(origin, pos)) continue;
        if (use_sector && !in_sector(pos)) continue;
        pool.push_back({unit, pos});
    }
    std::vector<void*> hits;
    if (forward_cone) {
        Point search_from{origin};
        const float search_range2 = range * range;
        while (hits.size() < max_hits && !pool.empty()) {
            std::size_t best = pool.size();
            float best_d2 = search_range2;
            for (std::size_t i = 0; i < pool.size(); ++i) {
                const float dx = static_cast<float>(pool[i].pos.x - search_from.x);
                const float dy = static_cast<float>(pool[i].pos.y - search_from.y);
                const float d2 = dx * dx + dy * dy;
                if (d2 <= best_d2) {
                    best_d2 = d2;
                    best = i;
                }
            }
            if (best == pool.size()) break;
            void* chosen = pool[best].unit;
            search_from = pool[best].pos;
            hits.push_back(chosen);
            pool.erase(pool.begin() + static_cast<std::ptrdiff_t>(best));
        }
    } else {
        for (const LightningCandidate& candidate : pool) {
            hits.push_back(candidate.unit);
            if (hits.size() >= max_hits) break;
        }
    }
    if (!hits.empty()) {
        Point previous{origin};
        bool first_hop = true;
        for (void* unit : hits) {
            Point pos{};
            if (!d2api::get_position(unit, pos)) continue;
            if (segment_blocked_by_shield(previous, pos)) continue;
            const bool is_first = first_hop;
            first_hop = false;
            push_arc(previous, pos, tickMs + 260u,
                     color_for_elements(spell.elements), tickMs, spell.elements,
                     is_first ? shared::LightningArcKind::Bolt
                              : shared::LightningArcKind::ChainJump,
                     is_first ? first_arc_flags : shared::kArcFlagTargetHit,
                     arc_stacks);
            previous = pos;
            d2api::create_missile(game, player, pos, assets::kMissileSpark,
                                  kMissileLevel);
            apply_direct_hit(game, player, unit, spell, hitMultiplier,
                             spell.hitsAllies, tickMs, unit == player,
                             std::nullopt, true, false, overchargeBonus,
                             trueOwnerId);
            push_cast_effect(shared::CastEffectKind::LightningImpact, pos, pos,
                             spell.elements, 0.9f, tickMs, 260u);
        }
    } else {
        // Still arc visibly into empty air (forward for Force, radial for Area),
        // stopping at any shield boundary and chipping the shield on contact.
        const float base_angle = isArea ? sector_angle : cone_angle;
        const float bolt_angle =
            isArea ? sector_angle : base_angle + random_range(-0.22f, 0.22f);
        const ShieldRayHit sh = raycast_shields(
            static_cast<float>(origin.x), static_cast<float>(origin.y),
            std::cos(bolt_angle), std::sin(bolt_angle), range, 0.20f);
        Point tip = point_at(origin, bolt_angle, range);
        const bool hit_shield = sh.shield != nullptr;
        if (hit_shield) {
            tip = {static_cast<std::int32_t>(std::lround(sh.hitX)),
                   static_cast<std::int32_t>(std::lround(sh.hitY))};
            damage_world_shield(sh.shield, 12.0f, tip, tickMs, false);
            push_cast_effect(shared::CastEffectKind::LightningImpact, tip, tip,
                             spell.elements, 0.9f, tickMs, 260u);
        } else if (arc_stacks >= 3u) {
            d2api::create_missile(game, player, tip, assets::kMissileSpark,
                                  kMissileLevel);
        }
        push_arc(origin, tip, tickMs + 260u, color_for_elements(spell.elements),
                 tickMs, spell.elements, shared::LightningArcKind::Bolt,
                 static_cast<std::uint8_t>(
                     shared::kArcFlagSourceGlow | shared::kArcFlagCasterOrigin |
                     (hit_shield ? shared::kArcFlagTargetHit : 0)),
                 arc_stacks);
    }
}

void tick_channel(void* game, void* player, PlayerSession& session,
                  const Point& origin, const shared::ClientInputSnapshot& input,
                  std::uint32_t tickMs) {
    ChannelState& g_channel = session.channel;
    if (!g_channel.active || game == nullptr || player == nullptr) return;

    g_channel.elapsedSec += kTickDt;
    g_channel.ttlSec -= kTickDt;
    const bool channel_should_end =
        (g_channel.isLightning &&
         ((g_channel.stopRequested &&
           g_channel.elapsedSec >= g_channel.minDurationSec) ||
          g_channel.ttlSec <= 0.0f)) ||
        (!g_channel.isLightning && g_channel.ttlSec <= 0.0f);
    if (channel_should_end) {
        const SpellType cd_type =
            g_channel.isLightning ? SpellType::Spray : g_channel.spell.type;
        g_channel.active = false;
        start_cast_cd(::magicka::SpellCastCooldownMs(
                          cd_type, CastType::Force, current_gear_stats()),
                      tickMs);
        return;
    }

    Point target = point_at(origin, g_channel.aimAngle, 10.0f);
    if (input.hasLiveTarget) {
        target.x = input.liveTargetX;
        target.y = input.liveTargetY;
    }
    const float desired = angle_between(origin, target);
    const auto& channel_profile = current_upgrade_profile();
    const float max_step =
        (g_channel.isBeam
             ? 1.8f * ::magicka::BeamTurnSpeedMultiplier(channel_profile)
             : (g_channel.isLightning ? 3.2f : 4.0f)) *
        kTickDt;
    g_channel.aimAngle = rotate_toward(g_channel.aimAngle, desired, max_step);
    ++g_channel.frameCounter;

    const Point direction = point_at(Point{}, g_channel.aimAngle, 1.0f);
    (void)direction;

    if (g_channel.isLightning) {
        if (g_channel.frameCounter == 1u || g_channel.frameCounter % 6u == 0u) {
            const float factor = spend_overcharge_factor(
                player, ::magicka::ManaSpendKind::ChannelTick,
                total_spell_slots(g_channel.spell), tickMs);
            g_channel.lastOverchargeBonus = overcharge_bonus_from_factor(factor);
        }
        g_channel.soundTimer -= kTickDt;
        if (g_channel.soundTimer <= 0.0f) {
            g_channel.soundTimer = 0.65f;
            play_sound(g_channel.isAreaLightning ? assets::kSfxLightningArea
                                                 : assets::kSfxLightningBeam);
        }
        if (g_channel.lightningFramesUntilNext > 0) {
            --g_channel.lightningFramesUntilNext;
        } else {
            g_channel.lightningFramesUntilNext =
                g_channel.isAreaLightning ? 0 : 2;
            const CastType ct =
                g_channel.isAreaLightning ? CastType::Area : CastType::Force;
            const float r =
                lightning_d2_range(g_channel.spell, ct, channel_profile);
            const float mult =
                g_channel.isAreaLightning ? (1.0f / 16.0f) : (1.0f / 8.0f);
            fire_lightning_bolt_step(
                game, player, origin, g_channel.spell,
                g_channel.isAreaLightning, ct, r, mult, g_channel.aimAngle,
                g_channel.lightningBoltsFired, g_channel.lastOverchargeBonus,
                tickMs);
            ++g_channel.lightningBoltsFired;
        }
        return;
    }

    if (g_channel.isBeam) {
        constexpr int kMaxBeamSegments = 6;
        const std::vector<void*> obstacles =
            collect_obstacles(player, origin, kBeamLength * 2.0f + 4.0f);

        float seg_x = static_cast<float>(origin.x);
        float seg_y = static_cast<float>(origin.y);
        float cur_angle = g_channel.aimAngle;
        const bool damage_tick = (g_channel.frameCounter % 6u == 0u);
        if (damage_tick) {
            const float factor = spend_overcharge_factor(
                player, ::magicka::ManaSpendKind::ChannelTick,
                total_spell_slots(g_channel.spell), tickMs);
            g_channel.lastOverchargeBonus = overcharge_bonus_from_factor(factor);
        }

        for (int seg = 0; seg < kMaxBeamSegments; ++seg) {
            // In Magicka 1, each reflected child beam gets a full beam length
            // rather than sharing a tiny leftover budget from the first bounce.
            const float seg_max_len =
                seg == 0 ? kBeamLength : (kBeamLength - 1.0f);
            const float dir_x = std::cos(cur_angle);
            const float dir_y = std::sin(cur_angle);
            const Point seg_start{static_cast<std::int32_t>(std::lround(seg_x)),
                                  static_cast<std::int32_t>(std::lround(seg_y))};

            const std::vector<void*> seg_units =
                collect_living_units(player, seg_start, seg_max_len + 3.0f, true);

            enum class HitKind { None, Shield, Wall, Unit, Obstacle };
            HitKind hit_kind = HitKind::None;
            float best_t = seg_max_len;
            void* hit_unit = nullptr;
            world::WorldObject* hit_wall = nullptr;

            const ShieldRayHit shield_hit =
                raycast_shields(seg_x, seg_y, dir_x, dir_y, best_t, 0.20f);
            if (shield_hit.shield != nullptr && shield_hit.t < best_t) {
                best_t = shield_hit.t;
                hit_kind = HitKind::Shield;
            }

            for (world::WorldObject& obj : world::world_objects()) {
                if (obj.actNo != g_active_act_no || !is_wall_object(obj) ||
                    obj.armDelaySec > 0.0f) continue;
                float proj = 0.0f;
                if (near_segment(obj.pos, seg_start, cur_angle, best_t, 1.4f,
                                 proj) &&
                    proj >= 0.35f && proj < best_t) {
                    best_t = proj;
                    hit_wall = &obj;
                    hit_kind = HitKind::Wall;
                }
            }

            for (void* unit : seg_units) {
                if (seg == 0 && unit == player) continue;
                Point pos{};
                if (!d2api::get_position(unit, pos)) continue;
                const float width = (unit == player) ? 2.35f : 2.2f;
                float projection = 0.0f;
                if (near_segment(pos, seg_start, cur_angle, best_t, width,
                                 projection) &&
                    projection >= 0.25f && projection < best_t) {
                    best_t = projection;
                    hit_unit = unit;
                    hit_kind = HitKind::Unit;
                }
            }

            for (void* obs : obstacles) {
                Point pos{};
                if (!d2api::get_position(obs, pos)) continue;
                float projection = 0.0f;
                if (near_segment(pos, seg_start, cur_angle, best_t, 1.2f,
                                 projection) &&
                    projection >= 0.25f && projection < best_t) {
                    best_t = projection;
                    hit_kind = HitKind::Obstacle;
                }
            }

            const float end_x = seg_x + dir_x * best_t;
            const float end_y = seg_y + dir_y * best_t;
            const Point end{static_cast<std::int32_t>(std::lround(end_x)),
                            static_cast<std::int32_t>(std::lround(end_y))};

            const unsigned total_stacks = std::clamp(
                element_count(g_channel.spell, Elements::Arcane) +
                    element_count(g_channel.spell, Elements::Life) +
                    element_count(g_channel.spell, Elements::Lightning) +
                    element_count(g_channel.spell, Elements::Fire) +
                    element_count(g_channel.spell, Elements::Cold) +
                    element_count(g_channel.spell, Elements::Water) +
                    element_count(g_channel.spell, Elements::Steam) +
                    element_count(g_channel.spell, Elements::Poison),
                1u, 5u);

            shared::ActiveBeamVisual beam{};
            beam.startX = seg_start.x;
            beam.startY = seg_start.y;
            beam.endX = end.x;
            beam.endY = end.y;
            beam.elements = g_channel.spell.elements;
            beam.colorRgb = color_for_elements(g_channel.spell.elements);
            beam.beamType = seg == 0 ? 0 : 1;
            beam.expiresTickMs = tickMs + 120u;
            beam.hasImpact = (hit_kind != HitKind::None);
            beam.width = static_cast<std::uint8_t>(4u + total_stacks);
            beam.totalStacks = static_cast<std::uint8_t>(total_stacks);
            beam.lightningStacks = static_cast<std::uint8_t>(
                element_count(g_channel.spell, Elements::Lightning));
            beam.fireStacks = static_cast<std::uint8_t>(
                element_count(g_channel.spell, Elements::Fire));
            beam.coldStacks = static_cast<std::uint8_t>(
                element_count(g_channel.spell, Elements::Cold));
            beam.waterStacks = static_cast<std::uint8_t>(
                element_count(g_channel.spell, Elements::Water));
            beam.steamStacks = static_cast<std::uint8_t>(
                element_count(g_channel.spell, Elements::Steam));
            beam.poisonStacks = static_cast<std::uint8_t>(
                element_count(g_channel.spell, Elements::Poison));
            g_last_beam_visuals.push_back(TaggedBeam{g_active_act_no, beam});

            trigger_mines_along_segment(seg_start, cur_angle, best_t, 1.6f,
                                        0.10f, tickMs);
            interact_grease_puddles(end, 1.5f, g_channel.spell.elements,
                                    tickMs);

            if (hit_kind == HitKind::Shield) {
                if (damage_tick) {
                    damage_world_shield(shield_hit.shield, 16.0f, end, tickMs,
                                        seg == 0);
                }
                const float dot =
                    dir_x * shield_hit.normalX + dir_y * shield_hit.normalY;
                if (dot < -0.99f) {
                    const Point blast_pt{
                        static_cast<std::int32_t>(std::lround(shield_hit.hitX)),
                        static_cast<std::int32_t>(std::lround(shield_hit.hitY))};
                    constexpr float kReflectBlastRadius = 5.0f;
                    push_cast_effect(shared::CastEffectKind::ImpactBurst, blast_pt,
                                     blast_pt, g_channel.spell.elements, 2.4f,
                                     tickMs, 420u);
                    push_cast_effect(shared::CastEffectKind::AreaNova, blast_pt,
                                     blast_pt, g_channel.spell.elements,
                                     kReflectBlastRadius, tickMs, 480u);
                    for (void* unit :
                         collect_enemies(player, blast_pt, kReflectBlastRadius)) {
                        Point upos{};
                        if (!d2api::get_position(unit, upos)) continue;
                        if (segment_blocked_by_shield(blast_pt, upos)) continue;
                        apply_direct_hit(game, player, unit, g_channel.spell, 1.0f,
                                         g_channel.spell.hitsAllies, tickMs,
                                         unit == player, std::nullopt, true, false,
                                         g_channel.lastOverchargeBonus);
                        if (unit != player &&
                            !is_town_protected_ally(g_active_player_id, unit)) {
                            d2api::knockback_unit(
                                game, unit, blast_pt,
                                2.2f * ::magicka::KnockbackMultiplier(
                                           current_upgrade_profile(),
                                           g_channel.spell.elements));
                        }
                    }
                    play_sound(area_sound_for(g_channel.spell.elements));
                    g_channel.active = false;
                    start_cast_cd(::magicka::SpellCastCooldownMs(
                                      g_channel.isLightning
                                          ? SpellType::Spray
                                          : g_channel.spell.type,
                                      CastType::Force, current_gear_stats()),
                                  tickMs);
                    return;
                }
                const float rx = dir_x - 2.0f * dot * shield_hit.normalX;
                const float ry = dir_y - 2.0f * dot * shield_hit.normalY;
                cur_angle = std::atan2(ry, rx);
                seg_x = shield_hit.hitX + shield_hit.normalX * 0.35f;
                seg_y = shield_hit.hitY + shield_hit.normalY * 0.35f;
                continue;
            }

            if (hit_kind == HitKind::Wall && hit_wall != nullptr) {
                if (damage_tick) {
                    damage_wall(game, player, *hit_wall,
                                g_channel.spell.elements, 140.0f, tickMs);
                }
                break;
            }

            if (hit_kind == HitKind::Unit && hit_unit != nullptr) {
                if (damage_tick) {
                    for (void* unit : seg_units) {
                        if (seg == 0 && unit == player) continue;
                        Point pos{};
                        if (!d2api::get_position(unit, pos)) continue;
                        const float width = (unit == player) ? 2.35f : 2.2f;
                        float projection = 0.0f;
                        const bool on_ray =
                            near_segment(pos, seg_start, cur_angle,
                                         best_t + 0.75f, width, projection) &&
                            projection >= 0.25f;
                        if (unit != hit_unit && !on_ray) {
                            continue;
                        }
                        apply_direct_hit(game, player, unit, g_channel.spell,
                                         0.25f, g_channel.spell.hitsAllies,
                                         tickMs, unit == player, std::nullopt,
                                         true, false,
                                         g_channel.lastOverchargeBonus);
                        if (unit == player) {
                            const std::uint32_t pid =
                                d2api::read_u32(player, d2api::kUnitId);
                            auto& pst = world::get_unit_state(pid);
                            pst.selfCastFlashUntilMs = tickMs + 220u;
                            pst.selfCastElements = g_channel.spell.elements;
                        }
                    }
                }
            }
            break;
        }

        g_channel.soundTimer += kTickDt;
        if (g_channel.soundTimer >= 0.75f) {
            g_channel.soundTimer = 0.0f;
            play_channel_sounds(g_channel.spell, false);
        }
        return;
    }

    // Spray channel: range, width and density scale with Magicka's spray stack
    // count (1x ~ 7.5 sub-tiles up to 5x ~ 15.5 sub-tiles), clipped against
    // active shields, and detonates any armed mines caught in the cone.
    unsigned spray_stacks =
        element_count(g_channel.spell, Elements::Fire) +
        element_count(g_channel.spell, Elements::Cold) +
        element_count(g_channel.spell, Elements::Water) +
        element_count(g_channel.spell, Elements::Steam) +
        element_count(g_channel.spell, Elements::Poison);
    if (spray_stacks == 0u) spray_stacks = 1u;
    const float spray_range =
        std::clamp(5.5f + 2.0f * static_cast<float>(spray_stacks), 7.5f, 15.5f) *
        ::magicka::SprayRangeMultiplier(channel_profile);
    const float spray_scale =
        0.90f + 0.28f * static_cast<float>(spray_stacks - 1u);
    const float cone_half = kPi / 10.0f;

    if (HasElement(g_channel.spell.elements, Elements::Fire)) {
        const std::uint32_t pid = d2api::read_u32(player, d2api::kUnitId);
        world::UnitMagickaState& caster_state = world::get_unit_state(pid);
        if (HasStatus(caster_state.caster.statuses, StatusEffects::Greased)) {
            world::apply_element_status(caster_state, Elements::Fire, true,
                                        tickMs, true, pid);
        }
    }

    const ShieldRayHit center_shield = raycast_shields(
        static_cast<float>(origin.x), static_cast<float>(origin.y),
        std::cos(g_channel.aimAngle), std::sin(g_channel.aimAngle),
        spray_range, 0.20f);

    const bool emit_vanilla_spray_missile =
        HasElement(g_channel.spell.elements, Elements::Fire) ||
        HasElement(g_channel.spell.elements, Elements::Cold) ||
        HasElement(g_channel.spell.elements, Elements::Ice);

    if (g_channel.frameCounter % 3u == 0u && center_shield.shield == nullptr) {
        if (emit_vanilla_spray_missile) {
            const std::int32_t missile =
                missile_for_elements(g_channel.spell.elements, SpellType::Spray);
            const int half_rays = (spray_stacks >= 3u) ? 2 : 1;
            const float ray_step = cone_half / static_cast<float>(half_rays);
            for (int i = -half_rays; i <= half_rays; ++i) {
                const float offset = static_cast<float>(i) * ray_step;
                const float ray_a = g_channel.aimAngle + offset;
                const ShieldRayHit sh = raycast_shields(
                    static_cast<float>(origin.x), static_cast<float>(origin.y),
                    std::cos(ray_a), std::sin(ray_a), spray_range * 0.85f,
                    0.20f);
                if (sh.shield != nullptr) continue;
                const Point shot = point_at(origin, ray_a, spray_range * 0.85f);
                d2api::create_missile(game, player, shot, missile,
                                      kMissileLevel);
            }
        }
        if (HasElement(g_channel.spell.elements, Elements::Lightning)) {
            const float bolt_a =
                g_channel.aimAngle + random_range(-cone_half * 0.85f, cone_half * 0.85f);
            const float bolt_r = spray_range * random_range(0.65f, 1.0f);
            const ShieldRayHit sh = raycast_shields(
                static_cast<float>(origin.x), static_cast<float>(origin.y),
                std::cos(bolt_a), std::sin(bolt_a), bolt_r, 0.20f);
            const float dist =
                sh.shield != nullptr ? std::max(0.5f, sh.t) : bolt_r;
            const Point tip = point_at(origin, bolt_a, dist);
            const std::uint8_t arc_stacks = static_cast<std::uint8_t>(
                std::min(spray_stacks, 5u));
            push_arc(origin, tip, tickMs + 160u,
                     color_for_elements(Elements::Lightning), tickMs,
                     g_channel.spell.elements,
                     shared::LightningArcKind::MicroArc,
                     shared::kArcFlagCasterOrigin, arc_stacks);
            d2api::create_missile(game, player, tip, assets::kMissileSpark,
                                  kMissileLevel);
        }
    }

    // Emit dense billowing SprayPuff stream every frame with organic angular
    // jitter so ALL spray elements (Fire, Cold, Water, Steam, Poison, combos)
    // read as continuous 3D Magicka torrents rather than sparse flat puffs.
    {
        const std::uint8_t clamped_stacks =
            static_cast<std::uint8_t>(std::min(spray_stacks, 5u));
        const int puff_rays = (spray_stacks >= 3u) ? 4 : 3;
        const std::uint32_t puff_ms = 340u + spray_stacks * 42u;
        for (int i = 0; i < puff_rays; ++i) {
            const float frac =
                puff_rays > 1
                    ? (static_cast<float>(i) / static_cast<float>(puff_rays - 1) -
                       0.5f)
                    : 0.0f;
            const float jitter = random_range(-0.07f, 0.07f);
            const float ray_a =
                g_channel.aimAngle + frac * (cone_half * 1.6f) + jitter;
            const float reach = spray_range * random_range(0.88f, 1.06f);
            const ShieldRayHit sh = raycast_shields(
                static_cast<float>(origin.x), static_cast<float>(origin.y),
                std::cos(ray_a), std::sin(ray_a), reach, 0.20f);
            const float dist =
                sh.shield != nullptr ? std::max(0.5f, sh.t) : reach;
            const Point puff = point_at(origin, ray_a, dist);
            push_cast_effect(shared::CastEffectKind::SprayPuff, origin, puff,
                             g_channel.spell.elements, spray_scale, tickMs,
                             puff_ms, 0.0f, clamped_stacks);
        }
    }

    if (g_channel.frameCounter % 2u == 0u) {
        trigger_mines_in_cone(origin, g_channel.aimAngle, cone_half,
                              spray_range + 1.0f, 0.10f, tickMs);
        interact_grease_puddles(
            point_at(origin, g_channel.aimAngle, spray_range * 0.5f),
            spray_range * 0.5f + 1.0f, g_channel.spell.elements, tickMs);
    }

    if (g_channel.frameCounter % 6u == 0u) {
        const float factor = spend_overcharge_factor(
            player, ::magicka::ManaSpendKind::ChannelTick,
            total_spell_slots(g_channel.spell), tickMs);
        g_channel.lastOverchargeBonus = overcharge_bonus_from_factor(factor);
        if (center_shield.shield != nullptr) {
            const Point hit_pt{
                static_cast<std::int32_t>(std::lround(center_shield.hitX)),
                static_cast<std::int32_t>(std::lround(center_shield.hitY))};
            damage_world_shield(center_shield.shield, 18.0f, hit_pt, tickMs,
                                true);
        }
        for (void* unit : cone_enemies(player, origin, g_channel.aimAngle,
                                       cone_half, spray_range)) {
            Point pos{};
            if (!d2api::get_position(unit, pos)) continue;
            if (segment_blocked_by_shield(origin, pos)) continue;
            apply_direct_hit(game, player, unit, g_channel.spell, 0.25f,
                             g_channel.spell.hitsAllies, tickMs, unit == player,
                             std::nullopt, true, false,
                             g_channel.lastOverchargeBonus);
            if (HasElement(g_channel.spell.elements, Elements::Water) &&
                !is_town_protected_ally(g_active_player_id, unit)) {
                const float water_kb =
                    (0.9f + 0.6f * static_cast<float>(element_count(
                                      g_channel.spell, Elements::Water))) *
                    ::magicka::KnockbackMultiplier(
                        channel_profile, g_channel.spell.elements);
                d2api::knockback_unit(game, unit, origin, water_kb);
            }
        }
        damage_walls_in_cone(game, player, origin, g_channel.aimAngle,
                             cone_half, spray_range + 1.0f,
                             g_channel.spell.elements, 70.0f, tickMs);
    }

    g_channel.soundTimer += kTickDt;
    if (g_channel.soundTimer >= 0.75f) {
        g_channel.soundTimer = 0.0f;
        play_channel_sounds(g_channel.spell, false);
    }
}

// ---------------------------------------------------------------- magicks

void clear_unit_statuses(std::uint8_t actNo) {
    for (auto& entry : world::all_unit_states()) {
        world::UnitMagickaState& state = entry.second;
        if (actNo != 0xFFu && state.lastActNo != actNo) continue;
        state.caster.statuses = StatusEffects::None;
        state.caster.frozenMagnitude = 0.0f;
        state.caster.burningMagnitude = 0.0f;
        state.caster.burningDpsMultiplier = 1.0f;
        state.caster.dryTimer = 0.0f;
        state.drySteamUntilMs = 0u;
        state.burningDps = 60.0f;
        state.burnTickAccum = 0.0f;
        state.healingTimerSec = 0.0f;
        state.healingTickAccum = 0.0f;
        state.healingOverchargeBonus = 0.0f;
        state.coldMagnitude = 0.0f;
        state.wardElements = Elements::None;
        state.wardTimerSec = 0.0f;
        state.wardMaxTimerSec = 0.0f;
        state.hasteActive = false;
        state.hasteTimerSec = 0.0f;
        state.invisibilityActive = false;
        state.invisibilityTimerSec = 0.0f;
        state.weaponImbued = false;
        state.selfShieldType = ShieldSubtype::None;
        state.shieldHp = 0.0f;
        state.shieldMaxHp = 0.0f;
    }
}

bool handle_magick(void* game, void* player, std::uint32_t player_id,
                   const Point& origin, const Point& target, MagickType magick,
                   const SpellBlueprint& spell, std::uint32_t tickMs) {
    const auto& profile = current_upgrade_profile();
    const auto& gear = current_gear_stats();
    const float duration = ::magicka::MagickDurationMultiplier(profile);
    if (!::magicka::IsMagickUnlocked(profile, magick)) {
        play_personal_sound(player_id, assets::kSfxMagickFail);
        return false;
    }
    world::UnitMagickaState& state =
        world::get_unit_state(world::make_unit_key(0u, player_id));
    PlayerSession* sess = find_session(player_id);
    ActWeatherState& weather = weather_for_act(g_active_act_no);
    const float angle = angle_between(origin, target);

    switch (magick) {
        case MagickType::Haste:
            state.hasteActive = true;
            state.hasteTimerSec = 10.0f * duration;
            play_sound(assets::kSfxMagickHaste);
            break;
        case MagickType::Teleport: {
            Point dest = target;
            const float dx = static_cast<float>(target.x - origin.x);
            const float dy = static_cast<float>(target.y - origin.y);
            const float dist = std::sqrt(dx * dx + dy * dy);
            if (dist > 18.0f) dest = point_at(origin, angle, 18.0f);
            if (d2api::teleport_unit(game, player, dest.x, dest.y)) {
                Point landed{};
                if (sess != nullptr) {
                    if (d2api::get_position(player, landed)) {
                        sess->prevPos = landed;
                        sess->hasPrevPos = true;
                    } else {
                        sess->prevPos = dest;
                        sess->hasPrevPos = true;
                    }
                }
            }
            push_arc(origin, dest, tickMs + 300u,
                     color_for_elements(Elements::Arcane), tickMs,
                     Elements::Arcane, shared::LightningArcKind::MicroArc,
                     shared::kArcFlagCasterOrigin);
            push_cast_effect(shared::CastEffectKind::TeleportFlash, origin, origin,
                             spell.elements, 1.5f, tickMs, 480u);
            push_cast_effect(shared::CastEffectKind::TeleportFlash, dest, dest,
                             spell.elements, 1.5f, tickMs, 480u);
            play_sound(assets::kSfxMagickTeleport);
            break;
        }
        case MagickType::Rain:
            weather.thunderstormSec = weather.blizzardSec = weather.meteorSec = 0.0f;
            weather.magickRainSec = 17.5f * duration;
            weather.casterPlayerId = player_id;
            weather.center = origin;
            weather.hasCenter = true;
            if (sess != nullptr) sess->rainWetAccum = 0.0f;
            play_sound(assets::kSfxMagickRain);
            break;
        case MagickType::Thunderbolt: {
            void* best_unit = nullptr;
            Point best_pos = target;
            std::int32_t best_hp = -1;
            float best_dist = 1e9f;
            for (void* unit : collect_enemies(player, target, 16.0f)) {
                Point pos{};
                if (!d2api::get_position(unit, pos)) continue;
                if (segment_blocked_by_shield(origin, pos)) continue;
                std::int32_t cur = 0;
                std::int32_t max = 0;
                if (!d2api::get_hitpoints(unit, cur, max)) cur = max;
                const float ddx = static_cast<float>(pos.x - target.x);
                const float ddy = static_cast<float>(pos.y - target.y);
                const float dist = ddx * ddx + ddy * ddy;
                if (cur > best_hp || (cur == best_hp && dist < best_dist)) {
                    best_unit = unit;
                    best_pos = pos;
                    best_hp = cur;
                    best_dist = dist;
                }
            }
            const Point strike{best_unit != nullptr ? best_pos.x : target.x,
                               best_unit != nullptr ? best_pos.y : target.y};
            push_arc(strike, strike, tickMs + 850u,
                     color_for_elements(Elements::Lightning), tickMs,
                     Elements::Lightning, shared::LightningArcKind::SkyBolt,
                     shared::kArcFlagTargetHit, 5);
            push_cast_effect(shared::CastEffectKind::LightningImpact, strike, strike,
                             Elements::Lightning, 2.0f, tickMs, 420u);
            if (best_unit != nullptr) {
                SpellBlueprint bolt{};
                bolt.type = SpellType::Lightning;
                bolt.elements = Elements::Lightning;
                bolt.damageByElement[4] = 2500.0f;
                apply_direct_hit(game, player, best_unit, bolt, 1.0f, true, tickMs,
                                 false, MagickType::Thunderbolt);
                if (!is_town_protected_ally(player_id, best_unit)) {
                    d2api::knockback_unit(game, best_unit, origin, 3.5f);
                }
            }
            emit_ring(game, player, strike, 3.0f, 6, assets::kMissileSpark,
                      kMissileLevel);
            play_sound(assets::kSfxMagickThunderbolt);
            break;
        }
        case MagickType::Thunderstorm:
            weather.magickRainSec = weather.blizzardSec = weather.meteorSec = 0.0f;
            weather.thunderstormSec = 15.0f * duration;
            weather.thunderBoltTimer = 0.0f;
            weather.casterPlayerId = player_id;
            weather.center = origin;
            weather.hasCenter = true;
            play_sound(assets::kSfxMagickThunderstorm);
            break;
        case MagickType::Blizzard:
            weather.magickRainSec = weather.thunderstormSec = weather.meteorSec = 0.0f;
            weather.blizzardSec = 12.0f * duration;
            weather.blizzardTimer = 0.0f;
            weather.casterPlayerId = player_id;
            weather.center = origin;
            weather.hasCenter = true;
            play_sound(assets::kSfxMagickBlizzard);
            break;
        case MagickType::Grease: {
            spawn_world_object(shared::WorldObjectKind::GreasePuddle, player_id,
                               target, Point{}, 4.0f, 1.0f, 0.0f,
                               12.0f * duration, spell);
            play_sound(assets::kSfxMagickGrease);
            break;
        }
        case MagickType::MeteorShower:
            weather.magickRainSec = weather.thunderstormSec = weather.blizzardSec = 0.0f;
            weather.meteorSec = 8.0f * duration;
            weather.meteorTimer = 0.0f;
            weather.casterPlayerId = player_id;
            weather.center = origin;
            weather.hasCenter = true;
            play_sound(assets::kSfxMagickMeteor);
            break;
        case MagickType::Conflagration: {
            for (int i = 0; i < 6; ++i) {
                const Point from = point_at(origin, angle, 3.0f + static_cast<float>(i) * 2.0f);
                const int missileLevel = std::max(
                    1, static_cast<int>(std::lround(
                           kMissileLevel *
                           ::magicka::MagickPowerMultiplier(
                               profile, MagickType::Conflagration, gear))));
                d2api::create_missile(game, player, from, assets::kMissileWallFire,
                                      missileLevel);
                push_cast_effect(shared::CastEffectKind::FirePillar, from, from,
                                 Elements::Fire, 1.0f, tickMs, 1400u);
            }
            for (void* unit : cone_enemies(player, origin, angle, kPi / 4.0f, 16.0f)) {
                Point pos{};
                if (!d2api::get_position(unit, pos)) continue;
                if (segment_blocked_by_shield(origin, pos)) continue;
                SpellBlueprint wave{};
                wave.type = SpellType::Magick;
                wave.elements = Elements::Fire;
                wave.damageByElement[3] = 600.0f;
                apply_direct_hit(game, player, unit, wave, 1.0f, true, tickMs,
                                 false, MagickType::Conflagration);
            }
            play_sound(assets::kSfxMagickConflagration);
            break;
        }
        case MagickType::Tornado: {
            const Point hit = point_at(origin, angle, 8.0f);
            const int missileLevel = std::max(
                1, static_cast<int>(std::lround(
                       kMissileLevel * ::magicka::MagickPowerMultiplier(
                                           profile, MagickType::Tornado, gear))));
            d2api::create_missile(game, player, hit, assets::kMissileTornado,
                                  missileLevel);
            push_cast_effect(shared::CastEffectKind::TornadoFunnel, origin, hit,
                             spell.elements, 2.0f, tickMs, 1200u);
            for (void* unit : collect_enemies(player, hit, 5.0f)) {
                if (is_town_protected_ally(player_id, unit)) continue;
                d2api::knockback_unit(
                    game, unit, origin,
                     3.0f * ::magicka::KnockbackMultiplier(
                               profile, Elements::Earth | Elements::Water));
            }
            play_sound(assets::kSfxMagickTornado);
            break;
        }
        case MagickType::Vortex:
            {
            auto& objects = world::world_objects();
            const std::uint8_t curAct = g_active_act_no;
            objects.erase(std::remove_if(objects.begin(), objects.end(),
                                         [curAct](const world::WorldObject& object) {
                                             return object.actNo == curAct &&
                                                    object.kind == shared::WorldObjectKind::Vortex;
                                         }),
                          objects.end());
            spawn_world_object(shared::WorldObjectKind::Vortex, player_id, target,
                               Point{}, 6.0f, 1.0f, 0.0f, 8.0f * duration, spell);
            play_sound(assets::kSfxMagickVortex);
            break;
            }
        case MagickType::Fear:
            for (void* unit : collect_enemies(player, origin, 8.0f)) {
                if (is_town_protected_ally(player_id, unit)) continue;
                d2api::knockback_unit(game, unit, origin, 3.5f);
            }
            push_cast_effect(shared::CastEffectKind::AreaNova, origin, origin,
                             spell.elements, 3.0f, tickMs, 550u);
            play_sound(assets::kSfxMagickFear);
            break;
        case MagickType::Invisibility:
            state.invisibilityActive = true;
            state.invisibilityTimerSec = 12.0f * duration;
            push_cast_effect(shared::CastEffectKind::ImpactBurst, origin, origin,
                             spell.elements, 1.5f, tickMs, 450u);
            play_sound(assets::kSfxMagickInvisibility);
            break;
        case MagickType::Nullify: {
            const std::uint8_t curAct = g_active_act_no;
            clear_unit_statuses(curAct);
            world::nullify_all(curAct);
            weather = ActWeatherState{};
            for (auto& entry : g_players) {
                if (entry.second.actNo == curAct) {
                    entry.second.channel.active = false;
                }
            }
            g_lightning_bursts.erase(
                std::remove_if(g_lightning_bursts.begin(),
                               g_lightning_bursts.end(),
                               [curAct](const LightningBurstState& b) {
                                   return b.actNo == curAct;
                               }),
                g_lightning_bursts.end());
            g_pending_impacts.erase(
                std::remove_if(g_pending_impacts.begin(),
                               g_pending_impacts.end(),
                               [curAct](const PendingImpact& p) {
                                   return p.actNo == curAct;
                               }),
                g_pending_impacts.end());
            push_cast_effect(shared::CastEffectKind::AreaNova, origin, origin,
                             Elements::Arcane, 3.0f, tickMs, 550u);
            play_sound(assets::kSfxMagickNullify);
            break;
        }
        default:
            play_personal_sound(player_id, assets::kSfxMagickFail);
            return false;
    }
    return true;
}

// -------------------------------------------------------------- cast types

void apply_self_shield(void* game, void* player, std::uint32_t player_id,
                       const Point& origin, const SpellBlueprint& spell,
                       std::uint32_t tickMs) {
    world::UnitMagickaState& state = world::get_unit_state(player_id);
    std::int32_t current_hp = 0;
    std::int32_t max_hp = 0;
    if (!d2api::get_hitpoints(player, current_hp, max_hp) || max_hp <= 0) {
        max_hp = 25600;
    }
    const auto& profile = current_upgrade_profile();
    const auto& gear = current_gear_stats();
    const Elements ward = spell.wardElements != Elements::None
                              ? spell.wardElements
                              : spell.elements;
    const bool personal_toggle_off =
        spell.shieldSubtype == ShieldSubtype::PersonalShield &&
        state.selfShieldType == ShieldSubtype::PersonalShield;
    const bool ward_without_hp =
        spell.shieldSubtype == ShieldSubtype::ElementalWard &&
        !HasElement(ward, Elements::Earth) &&
        !HasElement(ward, Elements::Ice);
    float overcharge_factor = 0.0f;
    float overcharge_bonus = 0.0f;
    if (!personal_toggle_off && !ward_without_hp) {
        overcharge_factor = spend_overcharge_factor(
            player, ::magicka::ManaSpendKind::SelfShield,
            total_spell_slots(spell), tickMs);
        overcharge_bonus = overcharge_bonus_from_factor(overcharge_factor);
    }
    const float shield_scale = world::self_damage_scale(max_hp) *
                               ::magicka::ShieldHpMultiplier(profile, gear,
                                                             overcharge_factor);
    const float shield_500 = 500.0f * shield_scale;
    const float shield_900 = 900.0f * shield_scale;
    const float shield_1500 = 1500.0f * shield_scale;
    const auto armor_ward = [&]() {
        if (!spell.hasWard) return;
        state.wardElements = spell.wardElements;
        state.wardTimerSec = (spell.ttl > 0.0f ? spell.ttl : 20.0f) +
                             ::magicka::WardDurationBonusSec(profile);
        state.wardMaxTimerSec = state.wardTimerSec;
    };
    const auto armor_cast_nova = [&]() {
        const unsigned earth = element_count(spell, Elements::Earth);
        const unsigned ice = element_count(spell, Elements::Ice);
        if (earth == 0u && ice == 0u) return;
        SpellBlueprint nova = spell;
        nova.type = SpellType::Push;
        nova.damageByElement.fill(0.0f);
        nova.elements = (earth > 0u ? Elements::Earth : Elements::None) |
                        (ice > 0u ? Elements::Ice : Elements::None);
        if (earth > 0u) {
            nova.damageByElement[0] = 275.0f * static_cast<float>(earth);
        }
        if (ice > 0u) {
            nova.damageByElement[8] = 275.0f * static_cast<float>(ice);
        }
        for (void* unit : collect_enemies(player, origin, 3.0f)) {
            apply_direct_hit(game, player, unit, nova, 1.0f, true, tickMs,
                             false, std::nullopt, true, false,
                             overcharge_bonus);
        }
    };

    switch (spell.shieldSubtype) {
        case ShieldSubtype::PersonalShield:
            if (state.selfShieldType == ShieldSubtype::PersonalShield) {
                state.selfShieldType = ShieldSubtype::None;
                state.shieldHp = 0.0f;
                state.shieldMaxHp = 0.0f;
            } else {
                state.selfShieldType = ShieldSubtype::PersonalShield;
                state.shieldHp = shield_500;
                state.shieldMaxHp = shield_500;
            }
            play_sound(assets::kSfxShieldSelf);
            break;
        case ShieldSubtype::StoneArmor:
            state.selfShieldType = ShieldSubtype::StoneArmor;
            state.shieldHp = shield_1500;
            state.shieldMaxHp = shield_1500;
            state.earthArmorCount =
                std::max(1u, element_count(spell, Elements::Earth));
            armor_ward();
            play_sound(assets::kSfxShieldEarth);
            break;
        case ShieldSubtype::IceArmor:
            state.selfShieldType = ShieldSubtype::IceArmor;
            state.shieldHp = shield_900;
            state.shieldMaxHp = shield_900;
            state.iceArmorCount =
                std::max(1u, element_count(spell, Elements::Ice));
            emit_ring(game, player, origin, 3.0f, 6, assets::kMissileNovaCold,
                      kMissileLevel);
            armor_cast_nova();
            armor_ward();
            play_sound(assets::kSfxShieldIce);
            break;
        case ShieldSubtype::IcedEarthArmor:
            state.selfShieldType = ShieldSubtype::IcedEarthArmor;
            state.shieldHp = shield_1500;
            state.shieldMaxHp = shield_1500;
            state.iceArmorCount =
                std::max(1u, element_count(spell, Elements::Ice));
            state.earthArmorCount =
                std::max(1u, element_count(spell, Elements::Earth));
            emit_ring(game, player, origin, 3.0f, 8, assets::kMissileNovaCold,
                      kMissileLevel);
            armor_cast_nova();
            armor_ward();
            play_sound(assets::kSfxShieldIce);
            break;
        case ShieldSubtype::ElementalWard:
            state.wardElements = ward;
            state.wardTimerSec = (spell.ttl > 0.0f ? spell.ttl : 20.0f) +
                                 ::magicka::WardDurationBonusSec(profile);
            state.wardMaxTimerSec = state.wardTimerSec;
            if (HasElement(ward, Elements::Earth) ||
                HasElement(ward, Elements::Ice)) {
                state.selfShieldType = ShieldSubtype::ElementalWard;
                state.shieldHp = shield_1500;
                state.shieldMaxHp = shield_1500;
                if (HasElement(ward, Elements::Earth)) {
                    state.earthArmorCount =
                        std::max(1u, element_count(spell, Elements::Earth));
                }
                if (HasElement(ward, Elements::Ice)) {
                    state.iceArmorCount =
                        std::max(1u, element_count(spell, Elements::Ice));
                }
            }
            play_sound(assets::kSfxShield);
            break;
        default:
            state.selfShieldType = spell.shieldSubtype;
            state.shieldHp = shield_500;
            state.shieldMaxHp = shield_500;
            play_sound(assets::kSfxShieldSelf);
            break;
    }

    state.selfCastFlashUntilMs = tickMs + 450u;
    state.selfCastElements = spell.elements;
}

void cast_self(void* game, void* player, std::uint32_t player_id,
               const Point& origin, const SpellBlueprint& spell,
               std::uint32_t tickMs) {
    world::UnitMagickaState& state = world::get_unit_state(player_id);
    const Elements elements = spell.elements;

    if (spell.type == SpellType::Shield) {
        apply_self_shield(game, player, player_id, origin, spell, tickMs);
        return;
    }

    const auto& profile = current_upgrade_profile();
    const auto& gear = current_gear_stats();
    Elements handled = Elements::None;
    const bool has_life = HasElement(elements, Elements::Life);
    if (has_life && !HasElement(elements, Elements::Arcane)) {
        std::int32_t current_hp = 0;
        std::int32_t max_hp = 0;
        if (!d2api::get_hitpoints(player, current_hp, max_hp) || max_hp <= 0) {
            max_hp = 25600;
        }
        float bonus = 0.0f;
        if (current_hp < max_hp) {
            const float factor = spend_overcharge_factor(
                player, ::magicka::ManaSpendKind::SelfHeal,
                total_spell_slots(spell), tickMs);
            bonus = overcharge_bonus_from_factor(factor);
        }
        state.healingOverchargeBonus = bonus;
        const float scale = world::self_damage_scale(max_hp);
        const float life_heal =
            std::max(0.0f, -element_damage(spell, Elements::Life));
        d2api::heal_unit(
            player,
            std::max(2.0f, life_heal * 0.4f * scale *
                               ::magicka::ElementDamageMultiplier(
                                   profile, Elements::Life, gear) *
                               (1.0f + bonus)));
        world::apply_element_status(state, Elements::Life, true, tickMs, true,
                                    player_id);
        emit_ring(game, player, origin, 3.0f, 6, assets::kMissileNovaLife,
                  kMissileLevel);
        play_sound(assets::kSfxLifeSelf);
        handled |= Elements::Life;
    }

    if (HasElement(elements, Elements::Fire) &&
        (HasStatus(state.caster.statuses, StatusEffects::Wet) ||
         HasStatus(state.caster.statuses, StatusEffects::Cold) ||
         HasStatus(state.caster.statuses, StatusEffects::Frozen))) {
        // Let the status engine turn the water into steam: no self damage.
        world::apply_element_status(state, Elements::Fire, true, tickMs, true,
                                    player_id);
        handled |= Elements::Fire;
    }

    if (HasElement(elements, Elements::Water)) {
        if (HasStatus(state.caster.statuses, StatusEffects::Burning)) {
            world::apply_element_status(state, Elements::Water, true, tickMs,
                                        true, player_id);
        } else {
            world::apply_element_status(state, Elements::Water, true, tickMs,
                                        true, player_id);
            emit_ring(game, player, origin, 3.0f, 6, assets::kMissileNovaCold,
                      kMissileLevel);
            play_sound(assets::kSfxWaterSelf);
        }
        handled |= Elements::Water;
    }

    const Elements remaining = elements & ~handled;
    if (remaining != Elements::None) {
        SpellBlueprint hit = spell;
        hit.elements = remaining;
        for (std::size_t i = 0; i < 11; ++i) {
            if (!HasElement(remaining, kElementOrder[i])) {
                hit.damageByElement[i] = 0.0f;
            }
        }
        apply_direct_hit(game, player, player, hit, 0.5f, true, tickMs, true);
        if (d2api::is_dead(player)) return;
        emit_ring(game, player, origin, 3.0f, 6, nova_for_elements(elements),
                  kMissileLevel);
        play_sound(self_sound_for(elements));
    }
    state.selfCastFlashUntilMs = tickMs + 450u;
    state.selfCastElements = elements;
    interact_grease_puddles(origin, 3.0f, elements, tickMs);
}

void emit_ring_clipped(void* game, void* player, const Point& origin,
                       float radius, int count, std::int32_t missile_id,
                       int level) {
    if (game == nullptr || player == nullptr || count <= 0) return;
    for (int i = 0; i < count; ++i) {
        const float a = kTwoPi * static_cast<float>(i) / static_cast<float>(count);
        const ShieldRayHit sh = raycast_shields(
            static_cast<float>(origin.x), static_cast<float>(origin.y),
            std::cos(a), std::sin(a), radius, 0.20f);
        if (sh.shield != nullptr) continue;
        const Point target = point_at(origin, a, radius);
        d2api::create_missile(game, player, target, missile_id, level);
    }
}

void cast_area(void* game, void* player, std::uint32_t player_id,
               const Point& origin, const Point& target,
               const SpellBlueprint& spell, std::uint32_t tickMs) {
    const float angle = angle_between(origin, target);
    const auto& profile = current_upgrade_profile();
    const auto& gear = current_gear_stats();

    if (spell.type == SpellType::Shield) {
        switch (spell.shieldSubtype) {
            case ShieldSubtype::Sphere: {
                constexpr float kSphereRadius = 5.5f;
                // In Magicka 1, casting a shield whose shell intersects an
                // existing shield shatters both; non-intersecting shields stay up.
                if (cancel_overlapping_shields(origin, angle, kSphereRadius,
                                               kPi, tickMs)) {
                    return;
                }
                const float factor = spend_overcharge_factor(
                    player, ::magicka::ManaSpendKind::DirectCast,
                    total_spell_slots(spell), tickMs);
                const float bonus = overcharge_bonus_from_factor(factor);
                const float shield_hp_mult =
                    ::magicka::ShieldHpMultiplier(profile, gear, factor);
                const float hp = (spell.hitPoints > 0.0f
                                      ? std::max(1000.0f, spell.hitPoints)
                                      : 1000.0f) *
                                 shield_hp_mult;
                spawn_world_object(shared::WorldObjectKind::ShieldSphere,
                                   player_id, origin,
                                   point_at(Point{}, angle, 100.0f),
                                   kSphereRadius, hp, 80.0f, 30.0f, spell,
                                   bonus);
                if (PlayerSession* s = find_session(player_id)) {
                    s->prevPos = origin;
                    s->hasPrevPos = true;
                }
                break;
            }
            case ShieldSubtype::Mines: {
                const float factor = spend_overcharge_factor(
                    player, ::magicka::ManaSpendKind::DirectCast,
                    total_spell_slots(spell), tickMs);
                const float bonus = overcharge_bonus_from_factor(factor);
                spawn_shield_ring(game, player, player_id, origin, angle, spell,
                                  8, 5.0f, tickMs, factor, bonus);
                push_cast_effect(shared::CastEffectKind::ImpactBurst, origin,
                                 origin, spell.elements, 1.5f, tickMs, 320u);
                break;
            }
            case ShieldSubtype::Barrier:
            case ShieldSubtype::Wall: {
                const float factor = spend_overcharge_factor(
                    player, ::magicka::ManaSpendKind::DirectCast,
                    total_spell_slots(spell), tickMs);
                const float bonus = overcharge_bonus_from_factor(factor);
                spawn_shield_ring(game, player, player_id, origin, angle, spell,
                                  8, 4.5f, tickMs, factor, bonus);
                break;
            }
            case ShieldSubtype::Storm: {
                const float factor = spend_overcharge_factor(
                    player, ::magicka::ManaSpendKind::DirectCast,
                    total_spell_slots(spell), tickMs);
                const float bonus = overcharge_bonus_from_factor(factor);
                spawn_shield_ring(game, player, player_id, origin, angle, spell,
                                  8, 5.0f, tickMs, factor, bonus);
                break;
            }
            default: {
                constexpr float kSphereRadius = 5.5f;
                if (cancel_overlapping_shields(origin, angle, kSphereRadius,
                                               kPi, tickMs)) {
                    return;
                }
                const float factor = spend_overcharge_factor(
                    player, ::magicka::ManaSpendKind::DirectCast,
                    total_spell_slots(spell), tickMs);
                const float bonus = overcharge_bonus_from_factor(factor);
                const float shield_hp_mult =
                    ::magicka::ShieldHpMultiplier(profile, gear, factor);
                spawn_world_object(shared::WorldObjectKind::ShieldSphere,
                                   player_id, origin,
                                   point_at(Point{}, angle, 100.0f),
                                   kSphereRadius, 1000.0f * shield_hp_mult,
                                   80.0f, 30.0f, spell, bonus);
                if (PlayerSession* s = find_session(player_id)) {
                    s->prevPos = origin;
                    s->hasPrevPos = true;
                }
                break;
            }
        }
        play_sound(assets::kSfxShield);
        return;
    }

    if (spell.type == SpellType::Lightning) {
        LightningBurstState burst{};
        burst.ownerPlayerId = player_id;
        burst.actNo = g_active_act_no;
        burst.isArea = true;
        burst.remainingBursts = 24;
        burst.framesUntilNext = 0;
        burst.range = lightning_d2_range(spell, CastType::Area, profile);
        burst.hitMultiplier = 1.0f / 16.0f;
        burst.castType = CastType::Area;
        burst.spell = spell;
        const float factor = spend_overcharge_factor(
            player, ::magicka::ManaSpendKind::DirectCast,
            total_spell_slots(spell), tickMs);
        burst.overchargeBonus = overcharge_bonus_from_factor(factor);
        g_lightning_bursts.push_back(burst);
        play_sound(assets::kSfxLightningArea);
        return;
    }

    if (spell.type == SpellType::Push) {
        const float charge = std::clamp(spell.charge, 0.0f, 1.0f);
        const float push_radius =
            7.5f * ::magicka::AreaRadiusMultiplier(profile);
        push_cast_effect(shared::CastEffectKind::PushArea, origin, origin,
                         Elements::None, push_radius, tickMs, 1080u, charge);
        for (void* unit : collect_enemies(player, origin, push_radius)) {
            Point pos{};
            if (!d2api::get_position(unit, pos)) continue;
            if (segment_blocked_by_shield(origin, pos)) continue;
            if (is_town_protected_ally(player_id, unit)) continue;
            d2api::knockback_unit(
                game, unit, origin,
                (1.6f + 2.4f * charge) *
                    ::magicka::KnockbackMultiplier(profile, spell.elements));
        }
        play_sound(assets::kSfxPushArea);
        return;
    }

    // All elemental Area casts originate from the caster (origin) and scale
    // with Magicka's blastRadius (1m ~ 1.6 D2 sub-tiles; 5x stack -> ~16 tiles,
    // covering half the screen outward from the player). Active shields clip
    // the blast wave and block damage across their boundary.
    const float base_m = spell.blastRadius > 0.0f ? spell.blastRadius : 5.0f;
    const float world_radius = std::clamp(base_m * 1.6f, 6.0f, 16.5f) *
                               ::magicka::AreaRadiusMultiplier(profile);
    float visual_radius = world_radius;
    world::WorldObject* hit_shield = nullptr;
    Point hit_shield_pt{origin};

    for (world::WorldObject& obj : world::world_objects()) {
        if (obj.actNo != g_active_act_no) continue;
        if (obj.ttlSec <= 0.0f || obj.hp <= 0.0f) continue;
        if (obj.kind != shared::WorldObjectKind::ShieldSphere) continue;
        const float dx = static_cast<float>(origin.x - obj.pos.x);
        const float dy = static_cast<float>(origin.y - obj.pos.y);
        const float dist = std::sqrt(dx * dx + dy * dy);
        if (dist < obj.radius) {
            visual_radius = std::min(visual_radius, std::max(2.5f, obj.radius - 0.3f));
            hit_shield = &obj;
            hit_shield_pt = point_at(obj.pos, angle, obj.radius);
        }
    }

    const int missile_count =
        std::clamp(static_cast<int>(std::lround(world_radius * 1.25f)), 8, 20);
    const std::uint32_t nova_ms =
        560u + static_cast<std::uint32_t>(visual_radius * 16.0f);

    emit_ring_clipped(game, player, origin, world_radius, missile_count,
                      nova_for_elements(spell.elements), kMissileLevel);
    push_cast_effect(shared::CastEffectKind::AreaNova, origin, origin,
                     spell.elements, visual_radius, tickMs, nova_ms);

    const int wave_rays =
        std::clamp(static_cast<int>(std::lround(world_radius * 1.1f)), 8, 18);
    const bool has_fire = HasElement(spell.elements, Elements::Fire);
    const bool has_ice = HasElement(spell.elements, Elements::Ice);
    const bool has_earth = HasElement(spell.elements, Elements::Earth);
    const bool is_ground_blast = has_earth || has_ice;
    const bool has_spray_el = has_fire ||
                              HasElement(spell.elements, Elements::Cold) ||
                              HasElement(spell.elements, Elements::Water) ||
                              HasElement(spell.elements, Elements::Steam) ||
                              HasElement(spell.elements, Elements::Poison);
    for (int i = 0; i < wave_rays; ++i) {
        const float ray_angle =
            angle + kTwoPi * static_cast<float>(i) / static_cast<float>(wave_rays);
        float ray_dist = world_radius * 0.92f;
        const ShieldRayHit sh = raycast_shields(
            static_cast<float>(origin.x), static_cast<float>(origin.y),
            std::cos(ray_angle), std::sin(ray_angle), ray_dist, 0.20f);
        if (sh.shield != nullptr) {
            ray_dist = std::max(0.5f, sh.t);
            if (hit_shield == nullptr) {
                hit_shield = sh.shield;
                hit_shield_pt = {static_cast<std::int32_t>(std::lround(sh.hitX)),
                                 static_cast<std::int32_t>(std::lround(sh.hitY))};
            }
        }
        const Point outer = point_at(origin, ray_angle, ray_dist);
        if (has_ice) {
            push_cast_effect(shared::CastEffectKind::IceShard, origin, outer,
                             spell.elements, 1.0f, tickMs, 420u);
        } else if (has_earth) {
            push_cast_effect(shared::CastEffectKind::ImpactBurst, outer, outer,
                             spell.elements, 1.6f, tickMs + 140u, 420u);
        } else if (has_spray_el) {
            push_cast_effect(shared::CastEffectKind::SprayPuff, origin, outer,
                             spell.elements, 1.4f, tickMs, 460u);
            if (has_fire && (i % 2 == 0) && ray_dist >= 6.0f) {
                const Point mid = point_at(origin, ray_angle, ray_dist * 0.55f);
                push_cast_effect(shared::CastEffectKind::FirePillar, mid, mid,
                                 Elements::Fire, 1.3f, tickMs + 80u, 520u);
            }
        } else {
            push_cast_effect(shared::CastEffectKind::ImpactBurst, origin, outer,
                             spell.elements, 1.5f, tickMs, 440u);
        }
    }

    if (hit_shield != nullptr) {
        damage_world_shield(hit_shield, 90.0f, hit_shield_pt, tickMs, true);
    }

    trigger_mines_in_radius(origin, world_radius, 0.10f, tickMs, true);
    interact_grease_puddles(origin, world_radius, spell.elements, tickMs);
    damage_walls_in_radius(game, player, origin, world_radius, spell.elements,
                           180.0f, tickMs, true);

    const bool push_out = HasElement(spell.elements, Elements::Water) || has_earth;
    const float blast_factor = spend_overcharge_factor(
        player, ::magicka::ManaSpendKind::DirectCast,
        total_spell_slots(spell), tickMs);
    const float blast_bonus = overcharge_bonus_from_factor(blast_factor);
    for (void* unit : collect_enemies(player, origin, world_radius)) {
        Point pos{};
        if (!d2api::get_position(unit, pos)) continue;
        if (!is_ground_blast && segment_blocked_by_shield(origin, pos)) continue;
        float falloff = 0.8f;
        if (!is_ground_blast && world_radius > 0.0f) {
            const float dx = static_cast<float>(pos.x - origin.x);
            const float dy = static_cast<float>(pos.y - origin.y);
            const float dist = std::sqrt(dx * dx + dy * dy);
            falloff = std::max(
                0.15f, 1.0f - std::pow(dist / world_radius, 3.0f));
        }
        apply_direct_hit(game, player, unit, spell, falloff, spell.hitsAllies,
                         tickMs, unit == player, std::nullopt, true, false,
                         blast_bonus);
        if (push_out && unit != player &&
            !is_town_protected_ally(player_id, unit)) {
            d2api::knockback_unit(
                game, unit, origin,
                2.2f * ::magicka::KnockbackMultiplier(profile, spell.elements));
        }
    }
    play_area_sounds(spell.elements);
}

void cast_force(void* game, void* player, std::uint32_t player_id,
                const Point& origin, const Point& target,
                const SpellBlueprint& spell, std::uint32_t tickMs) {
    const float angle = angle_between(origin, target);
    const float charge = std::clamp(spell.charge, 0.25f, 1.0f);
    const auto& profile = current_upgrade_profile();
    const auto& gear = current_gear_stats();

    if (spell.type == SpellType::Shield) {
        switch (spell.shieldSubtype) {
            case ShieldSubtype::Sphere: {
                constexpr float kSphereRadius = 5.5f;
                if (cancel_overlapping_shields(origin, angle, kSphereRadius,
                                               kPi, tickMs)) {
                    return;
                }
                const float factor = spend_overcharge_factor(
                    player, ::magicka::ManaSpendKind::DirectCast,
                    total_spell_slots(spell), tickMs);
                const float bonus = overcharge_bonus_from_factor(factor);
                const float shield_hp_mult =
                    ::magicka::ShieldHpMultiplier(profile, gear, factor);
                spawn_world_object(shared::WorldObjectKind::ShieldSphere,
                                   player_id, origin,
                                   point_at(Point{}, angle, 100.0f),
                                   kSphereRadius, 1000.0f * shield_hp_mult,
                                   80.0f, 30.0f, spell, bonus);
                if (PlayerSession* s = find_session(player_id)) {
                    s->prevPos = origin;
                    s->hasPrevPos = true;
                }
                break;
            }
            case ShieldSubtype::Mines: {
                // Force Mines form a defensive arc in front of the player
                // toward the mouse direction, never centered on the cursor.
                const float factor = spend_overcharge_factor(
                    player, ::magicka::ManaSpendKind::DirectCast,
                    total_spell_slots(spell), tickMs);
                const float bonus = overcharge_bonus_from_factor(factor);
                spawn_shield_arc(game, player, player_id, origin, angle, spell,
                                 5, tickMs, factor, bonus);
                push_cast_effect(shared::CastEffectKind::ImpactBurst,
                                 point_at(origin, angle, 5.0f),
                                 point_at(origin, angle, 5.0f),
                                 spell.elements, 1.2f, tickMs, 300u);
                break;
            }
            case ShieldSubtype::Barrier:
            case ShieldSubtype::Wall:
            case ShieldSubtype::Storm: {
                const float factor = spend_overcharge_factor(
                    player, ::magicka::ManaSpendKind::DirectCast,
                    total_spell_slots(spell), tickMs);
                const float bonus = overcharge_bonus_from_factor(factor);
                spawn_shield_arc(game, player, player_id, origin, angle, spell,
                                 5, tickMs, factor, bonus);
                break;
            }
            default: {
                // Magicka Force Shield (Disc): curved golden barrier arc placed
                // in front of the player facing the mouse direction.
                constexpr float kDiscRadius = 5.5f;
                const Point disc_center = point_at(origin, angle + kPi, 2.2f);
                const Point disc_dir = point_at(Point{}, angle, 100.0f);
                if (cancel_overlapping_shields(disc_center, angle, kDiscRadius,
                                               kShieldDiscHalfArc, tickMs)) {
                    return;
                }
                const float factor = spend_overcharge_factor(
                    player, ::magicka::ManaSpendKind::DirectCast,
                    total_spell_slots(spell), tickMs);
                const float bonus = overcharge_bonus_from_factor(factor);
                const float shield_hp_mult =
                    ::magicka::ShieldHpMultiplier(profile, gear, factor);
                spawn_world_object(shared::WorldObjectKind::ShieldDisc, player_id,
                                   disc_center, disc_dir, kDiscRadius,
                                   800.0f * shield_hp_mult, 80.0f, 30.0f, spell,
                                   bonus);
                if (PlayerSession* s = find_session(player_id)) {
                    s->prevPos = origin;
                    s->hasPrevPos = true;
                }
                break;
            }
        }
        play_sound(assets::kSfxShield);
        return;
    }

    if (spell.type == SpellType::Push) {
        constexpr float kPushRange = 10.0f;
        const Point aim_end = point_at(origin, angle, kPushRange);
        push_cast_effect(shared::CastEffectKind::PushForce, origin, aim_end,
                         Elements::None, kPushRange, tickMs, 980u, charge);
        for (void* unit : cone_enemies(player, origin, angle, kPi / 4.5f, kPushRange)) {
            Point pos{};
            if (!d2api::get_position(unit, pos)) continue;
            if (segment_blocked_by_shield(origin, pos)) continue;
            if (is_town_protected_ally(player_id, unit)) continue;
            d2api::knockback_unit(
                game, unit, origin,
                (1.4f + 2.6f * charge) *
                    ::magicka::KnockbackMultiplier(profile, spell.elements));
        }
        play_sound(assets::kSfxPushForce);
        return;
    }

    if (spell.type == SpellType::Projectile) {
        const float projectile_factor = spend_overcharge_factor(
            player, ::magicka::ManaSpendKind::DirectCast,
            total_spell_slots(spell), tickMs);
        const float projectile_bonus =
            overcharge_bonus_from_factor(projectile_factor);
        if (HasElement(spell.elements, Elements::Earth)) {
            unsigned earth_count = element_count(spell, Elements::Earth);
            if (earth_count == 0u) earth_count = 1u;
            const std::uint8_t earth_stacks =
                static_cast<std::uint8_t>(std::min(earth_count, 5u));
            const float raw_charge = std::clamp(spell.charge, 0.0f, 1.0f);
            // Authentic Magicka 1 ProjectileSpell ballistics:
            // tap (charge~0) lobs a stone ~7-8 tiles ahead of the wizard;
            // full charge launches it like a cannonball far off-screen (~45-50 tiles)
            // on a fast, nearly flat trajectory.
            const float mass_speed_factor =
                0.84f + 0.16f / static_cast<float>(earth_stacks);
            const float charge_curve =
                raw_charge * raw_charge * 0.55f + raw_charge * 0.45f;
            const float radius =
                1.9f + 0.70f * static_cast<float>(earth_stacks) + 1.4f * charge;
            const float total_range =
                (7.5f + 43.0f * charge_curve) * mass_speed_factor;
            const float speed =
                (15.5f + 54.0f * raw_charge) * mass_speed_factor;
            const float boulder_scale =
                0.50f + 0.32f * static_cast<float>(earth_stacks - 1u);
            shared::CastEffectKind boulder = shared::CastEffectKind::EarthBoulder;
            if (HasElement(spell.elements, Elements::Fire)) {
                boulder = shared::CastEffectKind::MagmaBoulder;
            } else if (HasElement(spell.elements, Elements::Cold) ||
                       HasElement(spell.elements, Elements::Ice)) {
                boulder = shared::CastEffectKind::IceBoulder;
            }

            const std::vector<void*> all_units =
                collect_living_units(player, origin, total_range + 4.0f, true);

            float cur_x = static_cast<float>(origin.x);
            float cur_y = static_cast<float>(origin.y);
            float cur_angle = angle;
            float rem = total_range;
            std::uint32_t cur_ms = tickMs;
            int bounces = 0;
            Point final_hit = point_at(origin, angle, total_range);
            Point knock_origin = origin;

            const bool pure_physical =
                !HasElement(spell.elements, Elements::Fire) &&
                !HasElement(spell.elements, Elements::Cold) &&
                !HasElement(spell.elements, Elements::Water) &&
                !HasElement(spell.elements, Elements::Steam) &&
                !HasElement(spell.elements, Elements::Lightning) &&
                !HasElement(spell.elements, Elements::Arcane) &&
                !HasElement(spell.elements, Elements::Life) &&
                !HasElement(spell.elements, Elements::Poison);
            // Magicka 1 MissileEntity.cs: physical boulders smash through a
            // limited number of killed enemies (losing momentum on each hit)
            // and stop on a surviving enemy or once the pierce budget is spent.
            const int max_boulder_hits =
                pure_physical
                    ? std::clamp(static_cast<int>(earth_stacks) +
                                     (raw_charge >= 0.65f ? 1 : 0),
                                 1, 5)
                    : 1;
            const bool rolls_through = pure_physical && max_boulder_hits >= 2;
            const std::uint32_t roll_group_id =
                rolls_through ? (++g_next_impact_group_id) : 0u;
            const float roll_radius =
                std::min(2.6f, 1.35f + 0.25f * static_cast<float>(earth_stacks));

            constexpr int kMaxBoulderBounces = 3;
            for (int leg = 0; leg <= kMaxBoulderBounces && rem > 0.4f; ++leg) {
                const float dir_x = std::cos(cur_angle);
                const float dir_y = std::sin(cur_angle);
                const Point seg_start{
                    static_cast<std::int32_t>(std::lround(cur_x)),
                    static_cast<std::int32_t>(std::lround(cur_y))};

                float best_t = rem;
                bool hit_shield = false;
                bool hit_unit = false;

                const ShieldRayHit sh =
                    raycast_shields(cur_x, cur_y, dir_x, dir_y, best_t, 0.25f);
                if (sh.shield != nullptr && sh.t < best_t) {
                    best_t = sh.t;
                    hit_shield = true;
                }

                if (!rolls_through) {
                    for (void* unit : all_units) {
                        if (leg == 0 && unit == player) continue;
                        Point pos{};
                        if (!d2api::get_position(unit, pos)) continue;
                        const float width =
                            (unit == player)
                                ? 1.5f
                                : (1.20f + 0.22f * static_cast<float>(earth_stacks));
                        float proj = 0.0f;
                        if (near_segment(pos, seg_start, cur_angle, best_t, width,
                                         proj) &&
                            proj >= 0.35f && proj < best_t) {
                            best_t = proj;
                            hit_shield = false;
                            hit_unit = true;
                        }
                    }
                } else {
                    // Truncate visual/roll path at the max_boulder_hits-th unit
                    // along this leg so the boulder never flies infinitely past
                    // the pack after spending its pierce budget.
                    std::vector<float> hit_projs;
                    for (void* unit : all_units) {
                        if (leg == 0 && unit == player) continue;
                        Point pos{};
                        if (!d2api::get_position(unit, pos)) continue;
                        float proj = 0.0f;
                        if (near_segment(pos, seg_start, cur_angle, best_t,
                                         roll_radius, proj) &&
                            proj >= 0.35f && proj < best_t) {
                            hit_projs.push_back(proj);
                        }
                    }
                    if (static_cast<int>(hit_projs.size()) >= max_boulder_hits) {
                        std::sort(hit_projs.begin(), hit_projs.end());
                        best_t = std::min(best_t,
                                          hit_projs[max_boulder_hits - 1] + 0.5f);
                        hit_shield = false;
                        hit_unit = true;
                    }
                }

                const float end_x = cur_x + dir_x * best_t;
                const float end_y = cur_y + dir_y * best_t;
                const Point seg_end{
                    static_cast<std::int32_t>(std::lround(end_x)),
                    static_cast<std::int32_t>(std::lround(end_y))};
                const std::uint32_t leg_start_ms = cur_ms;
                const std::uint32_t leg_ms = static_cast<std::uint32_t>(
                    std::clamp(std::lround((best_t / speed) * 1000.0f), 60L,
                               900L));

                push_cast_effect(boulder, seg_start, seg_end, spell.elements,
                                 boulder_scale, cur_ms, leg_ms, raw_charge,
                                 earth_stacks);
                if (rolls_through) {
                    // Schedule rolling crush checkpoints along the boulder's
                    // path so enemies are knocked back and crushed at the exact
                    // moment the boulder rolls over them (max 1 hit per unit).
                    constexpr float kRollStep = 2.0f;
                    for (float t = 1.0f; t <= best_t + 0.25f; t += kRollStep) {
                        const float clamped_t = std::min(t, best_t);
                        PendingImpact crush{};
                        crush.pos = {
                            static_cast<std::int32_t>(
                                std::lround(cur_x + dir_x * clamped_t)),
                            static_cast<std::int32_t>(
                                std::lround(cur_y + dir_y * clamped_t))};
                        crush.knockOrigin = seg_start;
                        crush.radius = roll_radius;
                        crush.damageMult = 0.35f + 0.65f * charge;
                        crush.knockback = true;
                        crush.detonateMs =
                            leg_start_ms +
                            static_cast<std::uint32_t>(std::lround(
                                (clamped_t / std::max(best_t, 0.01f)) *
                                static_cast<float>(leg_ms)));
                        crush.hitGroupId = roll_group_id;
                        crush.maxGroupHits = max_boulder_hits;
                        crush.skipCaster = (leg == 0);
                        crush.ownerPlayerId = player_id;
                        crush.actNo = g_active_act_no;
                        crush.spell = spell;
                        crush.overchargeBonus = projectile_bonus;
                        g_pending_impacts.push_back(crush);
                    }
                }
                trigger_mines_along_segment(
                    seg_start, cur_angle, best_t,
                    1.3f + 0.20f * static_cast<float>(earth_stacks), 0.10f,
                    cur_ms);
                damage_walls_along_segment(
                    game, player, seg_start, cur_angle, best_t,
                    1.3f + 0.20f * static_cast<float>(earth_stacks),
                    spell.elements, 220.0f, cur_ms);
                cur_ms += leg_ms;
                knock_origin = seg_start;
                final_hit = seg_end;

                if (hit_shield && sh.shield != nullptr) {
                    const float shield_dmg = 110.0f + 160.0f * charge;
                    const bool survived = damage_world_shield(
                        sh.shield, shield_dmg, seg_end, cur_ms, true);
                    ++bounces;
                    if (!survived || leg == kMaxBoulderBounces) {
                        break;
                    }
                    const float dot = dir_x * sh.normalX + dir_y * sh.normalY;
                    const float rx = dir_x - 2.0f * dot * sh.normalX;
                    const float ry = dir_y - 2.0f * dot * sh.normalY;
                    cur_angle = std::atan2(ry, rx);
                    cur_x = sh.hitX + sh.normalX * 0.35f;
                    cur_y = sh.hitY + sh.normalY * 0.35f;
                    rem = (rem - best_t) * 0.85f;
                    continue;
                }

                (void)hit_unit;
                break;
            }

            if (bounces == 0 && HasElement(spell.elements, Elements::Fire)) {
                d2api::create_missile(game, player, final_hit,
                                      assets::kMissileEarth, kMissileLevel);
            }
            const std::uint32_t impact_ms =
                420u + static_cast<std::uint32_t>(earth_stacks) * 120u;
            push_cast_effect(shared::CastEffectKind::ImpactBurst, final_hit,
                             final_hit, spell.elements, boulder_scale, cur_ms,
                             impact_ms, raw_charge, earth_stacks);
            interact_grease_puddles(final_hit, radius, spell.elements, cur_ms);

            if (rolls_through) {
                play_sound(assets::kSfxEarthForce);
                return;
            }

            PendingImpact impact{};
            impact.ownerPlayerId = player_id;
            impact.actNo = g_active_act_no;
            impact.pos = final_hit;
            impact.knockOrigin = knock_origin;
            impact.radius = pure_physical ? roll_radius : radius;
            impact.damageMult = 0.35f + 0.65f * charge;
            impact.knockback = true;
            impact.emitRing = HasElement(spell.elements, Elements::Fire) ||
                              HasElement(spell.elements, Elements::Cold) ||
                              HasElement(spell.elements, Elements::Ice);
            impact.ringMissile = (HasElement(spell.elements, Elements::Cold) ||
                                  HasElement(spell.elements, Elements::Ice))
                                     ? assets::kMissileNovaCold
                                     : assets::kMissileNovaFire;
            impact.detonateMs = cur_ms;
            impact.spell = spell;
            impact.overchargeBonus = projectile_bonus;
            g_pending_impacts.push_back(impact);

            play_sound(assets::kSfxEarthForce);
            return;
        }
        if (HasElement(spell.elements, Elements::Ice)) {
            unsigned ice_count = element_count(spell, Elements::Ice);
            if (ice_count == 0u) ice_count = spell.projectileCount;
            if (ice_count == 0u) ice_count = 1u;
            const std::uint8_t clamped_ice =
                static_cast<std::uint8_t>(std::min(ice_count, 5u));
            const float raw_charge = std::clamp(spell.charge, 0.0f, 1.0f);
            // Authentic Magicka 1 Ice Shards: full screen-crossing range EVEN
            // on a quick tap; holding charge tightens the shotgun spread into
            // a laser-like burst, boosts speed slightly, and increases damage.
            const float shard_range = 38.0f + 12.0f * raw_charge;
            const float shard_speed = 38.0f + 22.0f * raw_charge;
            const std::uint32_t shard_ms = static_cast<std::uint32_t>(
                std::clamp(std::lround((shard_range / shard_speed) * 1000.0f),
                           320L, 1200L));
            const int missiles = static_cast<int>(3u * ice_count);
            const float spread =
                (kPi / 2.2f) * (1.0f - 0.90f * raw_charge) *
                ::magicka::IceShardSpreadScale(gear);
            const float cone_half = std::max(spread * 0.52f, 0.14f);
            world::WorldObject* shield_hit_any = nullptr;
            Point shield_hit_pt{origin};
            int bounced_shards = 0;

            // Muzzle burst flash at the wizard's hand on release.
            push_cast_effect(shared::CastEffectKind::ImpactBurst, origin,
                             origin, Elements::Ice,
                             0.85f + 0.55f * raw_charge, tickMs, 180u,
                             raw_charge, clamped_ice);

            for (int i = 0; i < missiles; ++i) {
                const float t = missiles > 1
                                    ? static_cast<float>(i) /
                                              static_cast<float>(missiles - 1) -
                                          0.5f
                                    : 0.0f;
                const float shard_angle = angle + spread * t;
                const float dir_x = std::cos(shard_angle);
                const float dir_y = std::sin(shard_angle);
                const ShieldRayHit sh = raycast_shields(
                    static_cast<float>(origin.x), static_cast<float>(origin.y),
                    dir_x, dir_y, shard_range, 0.20f);
                if (sh.shield != nullptr) {
                    const Point p_hit{
                        static_cast<std::int32_t>(std::lround(sh.hitX)),
                        static_cast<std::int32_t>(std::lround(sh.hitY))};
                    const float dot = dir_x * sh.normalX + dir_y * sh.normalY;
                    const float rx = dir_x - 2.0f * dot * sh.normalX;
                    const float ry = dir_y - 2.0f * dot * sh.normalY;
                    const float refl_angle = std::atan2(ry, rx);
                    const float rem_dist = std::max(3.0f, shard_range - sh.t);
                    const Point p_refl = point_at(p_hit, refl_angle, rem_dist);
                    const std::uint32_t leg1_ms = static_cast<std::uint32_t>(
                        std::clamp(std::lround((sh.t / shard_speed) * 1000.0f),
                                   60L, 600L));
                    const std::uint32_t leg2_ms = static_cast<std::uint32_t>(
                        std::clamp(std::lround((rem_dist / shard_speed) * 1000.0f),
                                   80L, 700L));
                    push_cast_effect(shared::CastEffectKind::IceShard, origin,
                                     p_hit, spell.elements, 1.0f, tickMs,
                                     leg1_ms, raw_charge, clamped_ice);
                    push_cast_effect(shared::CastEffectKind::IceShard, p_hit,
                                     p_refl, spell.elements, 1.0f,
                                     tickMs + leg1_ms, leg2_ms, raw_charge,
                                     clamped_ice);
                    shield_hit_any = sh.shield;
                    shield_hit_pt = p_hit;
                    ++bounced_shards;
                } else {
                    const Point shot = point_at(origin, shard_angle, shard_range);
                    d2api::create_missile(game, player, shot, assets::kMissileIce,
                                          kMissileLevel);
                    push_cast_effect(shared::CastEffectKind::IceShard, origin,
                                     shot, spell.elements, 1.0f, tickMs,
                                     shard_ms, raw_charge, clamped_ice);
                }
            }
            if (shield_hit_any != nullptr) {
                damage_world_shield(
                    shield_hit_any,
                    static_cast<float>(bounced_shards) * 14.0f, shield_hit_pt,
                    tickMs, true);
            }
            for (void* unit :
                 cone_enemies(player, origin, angle, cone_half, shard_range)) {
                Point pos{};
                if (!d2api::get_position(unit, pos)) continue;
                if (segment_blocked_by_shield(origin, pos)) continue;
                const float dx = static_cast<float>(pos.x - origin.x);
                const float dy = static_cast<float>(pos.y - origin.y);
                const float dist = std::sqrt(dx * dx + dy * dy);
                const float shotgun_mult = std::clamp(
                    (0.35f + 0.65f * raw_charge) *
                        (2.5f / std::max(2.5f, dist * 0.35f)),
                    0.25f, 1.0f);
                apply_direct_hit(game, player, unit, spell,
                                 (0.65f + 0.55f * raw_charge) *
                                     shotgun_mult,
                                 spell.hitsAllies, tickMs, unit == player,
                                 std::nullopt, true, false, projectile_bonus);
            }
            trigger_mines_in_cone(origin, angle, cone_half, shard_range, 0.10f,
                                  tickMs);
            interact_grease_puddles(
                point_at(origin, angle, shard_range * 0.5f),
                shard_range * 0.5f, spell.elements, tickMs);
            damage_walls_in_cone(game, player, origin, angle, cone_half,
                                 shard_range, spell.elements,
                                 40.0f * static_cast<float>(ice_count) *
                                     (0.6f + 0.8f * raw_charge),
                                 tickMs);
            play_sound(assets::kSfxIceProjectile);
            return;
        }

        const float dir_x = std::cos(angle);
        const float dir_y = std::sin(angle);
        const ShieldRayHit sh = raycast_shields(
            static_cast<float>(origin.x), static_cast<float>(origin.y), dir_x,
            dir_y, 8.0f, 0.20f);
        Point shot = point_at(origin, angle, 8.0f);
        if (sh.shield != nullptr) {
            shot = {static_cast<std::int32_t>(std::lround(sh.hitX)),
                    static_cast<std::int32_t>(std::lround(sh.hitY))};
            damage_world_shield(sh.shield, 85.0f, shot, tickMs, true);
            push_cast_effect(shared::CastEffectKind::ElementBolt, origin, shot,
                             spell.elements, 1.0f, tickMs, 180u);
            push_cast_effect(shared::CastEffectKind::ImpactBurst, shot, shot,
                             spell.elements, 2.5f, tickMs + 140u, 360u);
        } else {
            d2api::create_missile(game, player, shot,
                                  missile_for_elements(spell.elements,
                                                       SpellType::Projectile),
                                  kMissileLevel);
            push_cast_effect(shared::CastEffectKind::ElementBolt, origin, shot,
                             spell.elements, 1.0f, tickMs, 300u);
            push_cast_effect(shared::CastEffectKind::ImpactBurst, shot, shot,
                             spell.elements, 3.0f, tickMs + 200u, 420u);
        }
        trigger_mines_along_segment(origin, angle,
                                    sh.shield != nullptr ? sh.t : 8.0f, 1.8f,
                                    0.10f, tickMs);
        trigger_mines_in_radius(shot, 3.2f, 0.10f, tickMs, true);
        interact_grease_puddles(shot, 3.2f, spell.elements, tickMs);
        for (void* unit : collect_living_units(player, shot, 3.0f, true)) {
            Point pos{};
            if (!d2api::get_position(unit, pos)) continue;
            if (segment_blocked_by_shield(origin, pos)) continue;
            apply_direct_hit(game, player, unit, spell, 0.8f, true, tickMs,
                             unit == player, std::nullopt, true, false,
                             projectile_bonus);
        }
        play_sound(area_sound_for(spell.elements));
        return;
    }

    if (spell.type == SpellType::Lightning) {
        LightningBurstState burst{};
        burst.ownerPlayerId = player_id;
        burst.actNo = g_active_act_no;
        burst.isArea = false;
        burst.remainingBursts = 8;
        burst.framesUntilNext = 0;
        burst.range = lightning_d2_range(spell, CastType::Force, profile);
        burst.hitMultiplier = 1.0f / 8.0f;
        burst.angle = angle;
        burst.castType = spell.castType;
        burst.spell = spell;
        const float factor = spend_overcharge_factor(
            player, ::magicka::ManaSpendKind::DirectCast,
            total_spell_slots(spell), tickMs);
        burst.overchargeBonus = overcharge_bonus_from_factor(factor);
        g_lightning_bursts.push_back(burst);
        play_sound(assets::kSfxLightningBeam);
        return;
    }

    if (spell.type == SpellType::Spray || spell.type == SpellType::Beam) {
        if (PlayerSession* s = find_session(player_id)) {
            s->channel = ChannelState{};
            s->channel.active = true;
            s->channel.isBeam = spell.type == SpellType::Beam;
            s->channel.spell = spell;
            s->channel.aimAngle = angle;
            s->channel.ttlSec =
                0.5f + (s->channel.isBeam
                            ? ::magicka::BeamDurationBonusSec(profile)
                            : 0.0f);
        }
        play_channel_sounds(spell, true);
        return;
    }

    play_sound(assets::kSfxMagickFail);
}

void unleash_weapon(void* game, void* player, std::uint32_t player_id,
                    const Point& origin, const Point& target,
                    const SpellBlueprint& spell, std::uint32_t tickMs) {
    const float angle = angle_between(origin, target);
    const Elements elements = spell.elements;
    const auto& profile = current_upgrade_profile();
    const auto& gear = current_gear_stats();
    const float range_mult = ::magicka::WeaponRangeMultiplier(profile);
    interact_grease_puddles(point_at(origin, angle, 5.0f * range_mult),
                            5.0f * range_mult, elements, tickMs);

    if (spell.type == SpellType::Shield ||
        HasElement(elements, Elements::Shield)) {
        if (elements == Elements::Shield) {
            constexpr float kDiscRadius = 5.5f;
            constexpr float kDiscHp = 800.0f;
            constexpr float kDiscDecay = 100.0f;
            const Point disc_center = point_at(origin, angle + kPi, 2.2f);
            const Point disc_dir = point_at(Point{}, angle, 100.0f);
            if (!cancel_overlapping_shields(disc_center, angle, kDiscRadius,
                                            kShieldDiscHalfArc, tickMs)) {
                const float factor = spend_overcharge_factor(
                    player, ::magicka::ManaSpendKind::DirectCast,
                    total_spell_slots(spell), tickMs);
                const float bonus = overcharge_bonus_from_factor(factor);
                const float disc_hp =
                    kDiscHp * ::magicka::ShieldHpMultiplier(profile, gear, factor);
                spawn_world_object(
                    shared::WorldObjectKind::ShieldDisc, player_id, disc_center,
                    disc_dir, kDiscRadius, disc_hp, kDiscDecay,
                    disc_hp / kDiscDecay + 1.0f, spell, bonus);
            }
            push_cast_effect(shared::CastEffectKind::WeaponWave, origin,
                             point_at(origin, angle, 8.0f * range_mult),
                             elements, 2.0f, tickMs, 360u);
            play_sound(unleash_sound_for(elements));
            return;
        }
        const float factor = spend_overcharge_factor(
            player, ::magicka::ManaSpendKind::DirectCast,
            total_spell_slots(spell), tickMs);
        const float bonus = overcharge_bonus_from_factor(factor);
        const bool mines = spell.shieldSubtype == ShieldSubtype::Mines;
        const bool storm = spell.shieldSubtype == ShieldSubtype::Storm;
        const shared::WorldObjectKind kind =
            mines ? shared::WorldObjectKind::Mine
                  : (storm ? storm_kind_for(elements)
                           : wall_kind_for(elements));
        const bool is_ice_wall = (kind == shared::WorldObjectKind::IceWall);
        const bool is_stone_wall = (kind == shared::WorldObjectKind::StoneWall);
        const bool is_wall = is_ice_wall || is_stone_wall;
        const int count = mines ? static_cast<int>(std::max(2u, spell.mineCount)) : 4;
        const float base_hp = spell.hitPoints > 0.0f
                                  ? spell.hitPoints
                                  : (kind == shared::WorldObjectKind::Mine
                                         ? balance::MineHitPoints
                                         : (is_wall
                                                ? balance::WallHitPoints
                                                : balance::StormHitPoints));
        const float hp = mines
                             ? base_hp
                             : base_hp * ::magicka::ShieldHpMultiplier(profile,
                                                                       gear, factor);
        const float decay = is_wall
                                ? (spell.hitPointDecayPerSecond > 0.0f
                                       ? spell.hitPointDecayPerSecond
                                       : balance::WallHpDecayPerSecond)
                                : 0.0f;
        const float base_ttl = spell.ttl > 0.0f
                                   ? spell.ttl
                                   : (kind == shared::WorldObjectKind::Mine
                                          ? balance::MineLifetime
                                          : balance::StormLifetime);
        const float ttl =
            is_ice_wall
                ? base_ttl
                : (is_stone_wall
                       ? (decay > 0.0f ? (hp / decay + 1.0f) : base_ttl)
                       : base_ttl * ::magicka::TrapLifetimeMultiplier(profile));
        std::vector<std::uint64_t> hit_unit_ids;
        for (int i = 0; i < count; ++i) {
            const Point pos = point_at(
                origin, angle, (3.0f + static_cast<float>(i) * 2.0f) * range_mult);
            const float wave_delay =
                is_ice_wall ? static_cast<float>(i) * 0.05f : 0.0f;
            spawn_world_object(kind, player_id, pos, Point{}, 2.0f, hp, decay,
                               ttl + wave_delay, spell, bonus);
            if (is_wall) {
                apply_wall_spawn_impact(game, player, pos, spell, tickMs,
                                        hit_unit_ids, bonus);
            }
        }
        push_cast_effect(shared::CastEffectKind::WeaponWave, origin,
                         point_at(origin, angle, 8.0f * range_mult), elements,
                         2.0f, tickMs, 360u);
    } else {
        const float factor = spend_overcharge_factor(
            player, ::magicka::ManaSpendKind::DirectCast,
            total_spell_slots(spell), tickMs);
        const float bonus = overcharge_bonus_from_factor(factor);
        if (HasElement(elements, Elements::Arcane) ||
            HasElement(elements, Elements::Life)) {
        const float half = (162.0f * 0.5f) * (kPi / 180.0f);
        const float cone_r = 9.0f * range_mult;
        for (void* unit : cone_enemies(player, origin, angle, half, cone_r)) {
            Point pos{};
            if (!d2api::get_position(unit, pos)) continue;
            if (segment_blocked_by_shield(origin, pos)) continue;
            apply_direct_hit(game, player, unit, spell, 1.0f, spell.hitsAllies,
                             tickMs, unit == player, std::nullopt, true, false,
                             bonus);
        }
        const std::int32_t missile = HasElement(elements, Elements::Life)
                                         ? assets::kMissileNovaLife
                                         : assets::kMissileArcane;
        for (int i = 0; i < 5; ++i) {
            const float t = static_cast<float>(i) / 4.0f - 0.5f;
            const float a = angle + half * t;
            const ShieldRayHit sh = raycast_shields(
                static_cast<float>(origin.x), static_cast<float>(origin.y),
                std::cos(a), std::sin(a), 6.0f * range_mult, 0.20f);
            if (sh.shield != nullptr) continue;
            const Point shot = point_at(origin, a, 6.0f * range_mult);
            d2api::create_missile(game, player, shot, missile, kMissileLevel);
        }
        const ShieldRayHit wsh = raycast_shields(
            static_cast<float>(origin.x), static_cast<float>(origin.y),
            std::cos(angle), std::sin(angle), cone_r, 0.20f);
        const float wdist = wsh.shield != nullptr ? std::max(0.5f, wsh.t) : cone_r;
        push_cast_effect(shared::CastEffectKind::WeaponWave, origin,
                         point_at(origin, angle, wdist), elements, 2.0f, tickMs,
                         360u);
    } else if (HasElement(elements, Elements::Ice)) {
        const float shard_r = 9.0f * range_mult;
        for (int i = 0; i < 5; ++i) {
            const float t = static_cast<float>(i) / 4.0f - 0.5f;
            const float a = angle + t * 0.18f;
            const ShieldRayHit sh = raycast_shields(
                static_cast<float>(origin.x), static_cast<float>(origin.y),
                std::cos(a), std::sin(a), shard_r, 0.20f);
            if (sh.shield != nullptr) {
                const Point p_hit{
                    static_cast<std::int32_t>(std::lround(sh.hitX)),
                    static_cast<std::int32_t>(std::lround(sh.hitY))};
                push_cast_effect(shared::CastEffectKind::IceShard, origin,
                                 p_hit, elements, 1.0f, tickMs, 160u);
                continue;
            }
            const Point shot = point_at(origin, a, shard_r);
            d2api::create_missile(game, player, shot, assets::kMissileIce,
                                  kMissileLevel);
            push_cast_effect(shared::CastEffectKind::IceShard, origin, shot,
                             elements, 1.0f, tickMs, 280u);
        }
        for (void* unit : line_enemies(player, origin, angle, 14.0f * range_mult, 2.0f)) {
            Point pos{};
            if (!d2api::get_position(unit, pos)) continue;
            if (segment_blocked_by_shield(origin, pos)) continue;
            apply_direct_hit(game, player, unit, spell, 1.0f, spell.hitsAllies,
                             tickMs, unit == player, std::nullopt, true, false,
                             bonus);
        }
    } else if (HasElement(elements, Elements::Earth)) {
        const float rock_r = 8.0f * range_mult;
        for (int i = 0; i < 4; ++i) {
            const float t = static_cast<float>(i) / 3.0f - 0.5f;
            const float a = angle + t * 0.2f;
            const ShieldRayHit sh = raycast_shields(
                static_cast<float>(origin.x), static_cast<float>(origin.y),
                std::cos(a), std::sin(a), rock_r, 0.20f);
            if (sh.shield != nullptr) {
                const Point p_hit{
                    static_cast<std::int32_t>(std::lround(sh.hitX)),
                    static_cast<std::int32_t>(std::lround(sh.hitY))};
                push_cast_effect(shared::CastEffectKind::EarthBoulder, origin,
                                 p_hit, elements, 1.0f, tickMs, 160u);
                continue;
            }
            const Point shot = point_at(origin, a, rock_r);
            d2api::create_missile(game, player, shot, assets::kMissileEarth,
                                  kMissileLevel);
            push_cast_effect(shared::CastEffectKind::EarthBoulder, origin, shot,
                             elements, 1.0f, tickMs, 320u);
        }
        for (void* unit : line_enemies(player, origin, angle, 12.0f * range_mult, 2.5f)) {
            Point pos{};
            if (!d2api::get_position(unit, pos)) continue;
            if (segment_blocked_by_shield(origin, pos)) continue;
            apply_direct_hit(game, player, unit, spell, 1.0f, spell.hitsAllies,
                             tickMs, unit == player, std::nullopt, true, false,
                             bonus);
            if (unit != player && !is_town_protected_ally(player_id, unit)) {
                d2api::knockback_unit(
                    game, unit, origin,
                    2.0f * ::magicka::KnockbackMultiplier(profile, elements));
            }
        }
    } else if (HasElement(elements, Elements::Fire) ||
               HasElement(elements, Elements::Cold) ||
               HasElement(elements, Elements::Water) ||
               HasElement(elements, Elements::Steam) ||
               HasElement(elements, Elements::Poison)) {
        const float spray_half = kPi * 0.25f;
        const float spray_r = 9.0f * range_mult;
        for (void* unit : cone_enemies(player, origin, angle, spray_half, spray_r)) {
            Point pos{};
            if (!d2api::get_position(unit, pos)) continue;
            if (segment_blocked_by_shield(origin, pos)) continue;
            apply_direct_hit(game, player, unit, spell, 1.0f, spell.hitsAllies,
                             tickMs, unit == player, std::nullopt, true, false,
                             bonus);
        }
        const ShieldRayHit sh = raycast_shields(
            static_cast<float>(origin.x), static_cast<float>(origin.y),
            std::cos(angle), std::sin(angle), spray_r, 0.20f);
        const std::int32_t missile =
            missile_for_elements(elements, SpellType::Spray);
        for (int i = 0; i < 5; ++i) {
            const float dist = (5.0f + static_cast<float>(i)) * range_mult;
            if (sh.shield != nullptr && dist > sh.t) {
                const Point p_hit = point_at(origin, angle, std::max(0.5f, sh.t));
                push_cast_effect(shared::CastEffectKind::SprayPuff, origin,
                                 p_hit, elements, 1.0f, tickMs, 240u);
                continue;
            }
            const Point shot = point_at(origin, angle, dist);
            d2api::create_missile(game, player, shot, missile, kMissileLevel);
            push_cast_effect(shared::CastEffectKind::SprayPuff, origin, shot,
                             elements, 1.0f, tickMs, 320u);
        }
    } else if (HasElement(elements, Elements::Lightning)) {
        const float ltng_r =
            lightning_d2_range(spell, CastType::Weapon, profile);
        LightningBurstState burst{};
        burst.ownerPlayerId = player_id;
        burst.actNo = g_active_act_no;
        burst.isArea = false;
        burst.remainingBursts = 4;
        burst.framesUntilNext = 0;
        burst.range = ltng_r;
        burst.hitMultiplier = 1.0f / 4.0f;
        burst.angle = angle;
        burst.castType = CastType::Weapon;
        burst.spell = spell;
        burst.overchargeBonus = bonus;
        g_lightning_bursts.push_back(burst);
        const ShieldRayHit sh = raycast_shields(
            static_cast<float>(origin.x), static_cast<float>(origin.y),
            std::cos(angle), std::sin(angle), ltng_r, 0.20f);
        const float wdist = sh.shield != nullptr ? std::max(0.5f, sh.t) : ltng_r;
        push_cast_effect(shared::CastEffectKind::WeaponWave, origin,
                         point_at(origin, angle, wdist), elements, 2.0f, tickMs,
                         360u);
    } else {
        const float slash_r = 10.0f * range_mult;
        for (void* unit : line_enemies(player, origin, angle, slash_r, 2.0f)) {
            Point pos{};
            if (!d2api::get_position(unit, pos)) continue;
            if (segment_blocked_by_shield(origin, pos)) continue;
            apply_direct_hit(game, player, unit, spell, 1.0f, spell.hitsAllies,
                             tickMs, unit == player, std::nullopt, true, false,
                             bonus);
        }
        const ShieldRayHit sh = raycast_shields(
            static_cast<float>(origin.x), static_cast<float>(origin.y),
            std::cos(angle), std::sin(angle), slash_r, 0.20f);
        const float wdist = sh.shield != nullptr ? std::max(0.5f, sh.t) : slash_r;
        push_cast_effect(shared::CastEffectKind::WeaponWave, origin,
                         point_at(origin, angle, wdist), elements, 2.0f, tickMs,
                         360u);
        }
    }

    if (!(spell.type == SpellType::Shield ||
          HasElement(elements, Elements::Shield))) {
        trigger_mines_in_cone(origin, angle, kPi / 3.0f, 10.5f * range_mult,
                              0.10f, tickMs);
    }

    play_sound(unleash_sound_for(elements));
}

// ---------------------------------------------------------------- commands

void handle_command(void* game, void* player, PlayerSession& session,
                    const Point& origin, const shared::CastCommand& command,
                    std::uint32_t tickMs) {
    const std::uint32_t player_id = session.unitId;
    ChannelState& g_channel = session.channel;
    Point target{origin};
    if (command.hasTarget) {
        target.x = command.targetX;
        target.y = command.targetY;
    } else {
        target = point_at(origin, 0.0f, 8.0f);
    }

    world::UnitMagickaState& player_state =
        world::get_unit_state(world::make_unit_key(0u, player_id));

    const auto break_invisibility = [&player_state]() {
        player_state.invisibilityActive = false;
        player_state.invisibilityTimerSec = 0.0f;
    };

    const auto end_active_channel = [&]() {
        if (!g_channel.active) return;
        const SpellType cd_type = g_channel.isLightning
                                      ? SpellType::Spray
                                      : g_channel.spell.type;
        g_channel.active = false;
        start_cast_cd(::magicka::SpellCastCooldownMs(
                          cd_type, CastType::Force, current_gear_stats()),
                      tickMs);
    };

    const auto build_auth_spell = [&]() -> std::optional<SpellBlueprint> {
        ElementQueue rebuilt;
        const std::size_t slot_count =
            std::min<std::size_t>(command.queueCount, 5u);
        if (slot_count > 0u) {
            for (std::size_t i = 0; i < slot_count; ++i) {
                rebuilt.TryAddToQueue(command.queueSlots[i], nullptr);
            }
        } else {
            static constexpr std::array<Elements, 11> kCanonical{{
                Elements::Earth, Elements::Water, Elements::Cold,
                Elements::Fire, Elements::Lightning, Elements::Arcane,
                Elements::Life, Elements::Shield, Elements::Ice,
                Elements::Steam, Elements::Poison}};
            for (std::size_t i = 0;
                 i < kCanonical.size() && rebuilt.Count() < 5u; ++i) {
                const unsigned remaining =
                    static_cast<unsigned>(5u - rebuilt.Count());
                const unsigned count = std::min<unsigned>(
                    command.spell.elementCounts[i], remaining);
                for (unsigned k = 0; k < count; ++k) {
                    rebuilt.TryAddToQueue(kCanonical[i], nullptr);
                }
            }
        }
        if (command.magick.has_value()) {
            if (command.queueCount == 0u ||
                TryMatchMagick(rebuilt) != command.magick) {
                return std::nullopt;
            }
        }
        SpellBlueprint auth_spell = EvaluateSpell(
            rebuilt, command.spell.castType, player_state.caster,
            std::clamp(command.spell.charge, 0.0f, 1.0f));
        auth_spell.mineCount = std::min<unsigned>(auth_spell.mineCount, 8u);
        auth_spell.projectileCount =
            std::min<unsigned>(auth_spell.projectileCount, 32u);
        auth_spell.ttl = std::min(auth_spell.ttl, 30.0f);
        auth_spell.hitPoints = std::min(auth_spell.hitPoints, 50000.0f);
        auth_spell.blastRadius = std::min(auth_spell.blastRadius, 20.0f);
        return auth_spell;
    };

    switch (command.kind) {
        case shared::CommandKind::SelfElectrocute: {
            if (is_cd_active(session.selfHazardCdUntilMs, tickMs)) break;
            if (!HasStatus(player_state.caster.statuses, StatusEffects::Wet)) break;
            session.selfHazardCdUntilMs = tickMs + 250u;
            break_invisibility();
            SpellBlueprint shock{};
            shock.type = SpellType::Lightning;
            shock.elements = Elements::Lightning;
            shock.damageByElement[4] = 125.0f;
            apply_direct_hit(game, player, player, shock, 1.0f, false, tickMs, true);
            player_state.zapFlashUntilMs = tickMs + 450u;
            play_sound(assets::kSfxLightningSelf);
            emit_ring(game, player, origin, 3.0f, 4, assets::kMissileSpark,
                      kMissileLevel);
            for (int i = 0; i < 4; ++i) {
                const float start_angle = random_range(0.0f, kTwoPi);
                const Point from = point_at(origin, start_angle, random_range(0.5f, 1.5f));
                const Point to = point_at(origin, start_angle + random_range(-1.0f, 1.0f),
                                          random_range(2.0f, 4.0f));
                push_arc(from, to, tickMs + 350u,
                         color_for_elements(Elements::Lightning), tickMs,
                         Elements::Lightning,
                         shared::LightningArcKind::MicroArc, 0);
            }
            if (d2api::is_dead(player)) break;
            break;
        }
        case shared::CommandKind::SelfIgnite: {
            if (is_cd_active(session.selfHazardCdUntilMs, tickMs)) break;
            if (!HasStatus(player_state.caster.statuses,
                           StatusEffects::Greased)) {
                break;
            }
            session.selfHazardCdUntilMs = tickMs + 250u;
            break_invisibility();
            world::apply_element_status(player_state, Elements::Fire, true,
                                        tickMs, true, player_id);
            SpellBlueprint burn{};
            burn.type = SpellType::Projectile;
            burn.elements = Elements::Fire;
            burn.damageByElement[3] = 240.0f;
            apply_direct_hit(game, player, player, burn, 1.0f, false, tickMs,
                             true, std::nullopt, false);
            if (d2api::is_dead(player)) break;
            emit_ring(game, player, origin, 3.0f, 6, assets::kMissileNovaFire,
                      kMissileLevel);
            play_sound(assets::kSfxFireSelf);
            player_state.selfCastFlashUntilMs = tickMs + 450u;
            player_state.selfCastElements = Elements::Fire;
            break;
        }
        case shared::CommandKind::BoostShield:
            if (!is_cd_active(session.boostCdUntilMs, tickMs) &&
                world::has_boostable_shield(player_id, session.actNo, origin)) {
                const float bonus = overcharge_bonus_from_factor(
                    spend_overcharge_factor(
                        player, ::magicka::ManaSpendKind::ShieldBoost, 1u,
                        tickMs));
                world::boost_shields(player_id, session.actNo, origin,
                                     1.0f + bonus);
                session.boostCdUntilMs =
                    tickMs + ::magicka::ShieldBoostCooldownMs();
            }
            break;
        case shared::CommandKind::ImbueWeapon: {
            if (is_cd_active(session.castCdUntilMs, tickMs)) break;
            const auto auth = build_auth_spell();
            if (!auth.has_value()) break;
            const SpellBlueprint& auth_spell = *auth;
            break_invisibility();
            player_state.imbuedSpell = auth_spell;
            player_state.weaponImbued = true;
            player_state.selfCastFlashUntilMs = tickMs + 350u;
            player_state.selfCastElements = auth_spell.elements;
            play_sound(assets::kSfxShieldSelf);
            start_cast_cd(::magicka::WeaponImbueCooldownMs(current_gear_stats()),
                          tickMs);
            break;
        }
        case shared::CommandKind::UnleashWeapon:
            if (is_cd_active(session.castCdUntilMs, tickMs)) break;
            if (player_state.weaponImbued) {
                const SpellBlueprint imbued = player_state.imbuedSpell;
                player_state.weaponImbued = false;
                break_invisibility();
                unleash_weapon(game, player, player_id, origin, target, imbued,
                               tickMs);
                start_cast_cd(::magicka::SpellCastCooldownMs(
                                  imbued.type, CastType::Weapon,
                                  current_gear_stats()),
                              tickMs);
            }
            break;
        case shared::CommandKind::StartChannel: {
            if (g_channel.active) break;
            if (is_cd_active(session.castCdUntilMs, tickMs)) break;
            const auto auth = build_auth_spell();
            if (!auth.has_value()) break;
            const SpellBlueprint& auth_spell = *auth;
            break_invisibility();
            g_channel = ChannelState{};
            g_channel.active = true;
            g_channel.isBeam = auth_spell.type == SpellType::Beam;
            g_channel.isLightning = auth_spell.type == SpellType::Lightning;
            g_channel.isAreaLightning =
                g_channel.isLightning && auth_spell.castType == CastType::Area;
            g_channel.stopRequested = false;
            g_channel.elapsedSec = 0.0f;
            g_channel.lightningFramesUntilNext = 0;
            g_channel.lightningBoltsFired = 0;
            g_channel.spell = auth_spell;
            g_channel.aimAngle = angle_between(origin, target);
            if (g_channel.isLightning) {
                g_channel.minDurationSec = 0.23f;
                g_channel.ttlSec = 0.99f;
                g_channel.soundTimer = 0.65f;
                play_sound(g_channel.isAreaLightning ? assets::kSfxLightningArea
                                                     : assets::kSfxLightningBeam);
            } else {
                g_channel.ttlSec =
                    auth_spell.type == SpellType::Beam
                        ? std::max(1.0f, auth_spell.ttl) +
                              ::magicka::BeamDurationBonusSec(
                                  current_upgrade_profile())
                        : 4.0f;
                g_channel.frameCounter = 0;
                g_channel.soundTimer = 0.0f;
                g_channel.lastOverchargeBonus = 0.0f;
                play_channel_sounds(auth_spell, true);
            }
            break;
        }
        case shared::CommandKind::StopChannel:
            if (g_channel.active) {
                if (g_channel.isLightning &&
                    g_channel.elapsedSec < g_channel.minDurationSec) {
                    g_channel.stopRequested = true;
                } else {
                    const SpellType cd_type =
                        g_channel.isLightning ? SpellType::Spray
                                              : g_channel.spell.type;
                    g_channel.active = false;
                    start_cast_cd(::magicka::SpellCastCooldownMs(
                                      cd_type, CastType::Force,
                                      current_gear_stats()),
                                  tickMs);
                }
            }
            break;
        case shared::CommandKind::AllocateUpgrade:
            upgrades::try_allocate(player_id, player, command.upgradeCategory,
                                   command.upgradeIndex);
            break;
        case shared::CommandKind::RespecUpgrades:
            upgrades::try_respec(player_id, player);
            break;
        case shared::CommandKind::CastSpell:
        default: {
            if (g_channel.active) {
                end_active_channel();
                break;
            }
            const auto auth = build_auth_spell();
            if (!auth.has_value()) break;
            const SpellBlueprint& auth_spell = *auth;
            if (command.magick.has_value()) {
                const MagickType magick = *command.magick;
                if (is_cd_active(session.castCdUntilMs, tickMs)) break;
                const std::size_t magick_idx =
                    static_cast<std::size_t>(magick);
                if (magick_idx < session.magickCdUntilMs.size() &&
                    is_cd_active(session.magickCdUntilMs[magick_idx], tickMs)) {
                    play_personal_sound(player_id, assets::kSfxMagickFail);
                    break;
                }
                if (handle_magick(game, player, player_id, origin, target,
                                  magick, auth_spell, tickMs)) {
                    if (magick != MagickType::Invisibility) {
                        break_invisibility();
                    }
                    start_cast_cd(::magicka::MagickCastCooldownMs(
                                      magick, current_gear_stats()),
                                  tickMs);
                    const std::uint32_t mcd =
                        ::magicka::MagickIndividualCooldownMs(magick);
                    if (mcd > 0u &&
                        magick_idx < session.magickCdUntilMs.size()) {
                        session.magickCdUntilMs[magick_idx] = tickMs + mcd;
                    }
                }
                break;
            }
            if (auth_spell.castType == CastType::Weapon) {
                if (is_cd_active(session.castCdUntilMs, tickMs)) break;
                break_invisibility();
                player_state.imbuedSpell = auth_spell;
                player_state.weaponImbued = true;
                player_state.selfCastFlashUntilMs = tickMs + 350u;
                player_state.selfCastElements = auth_spell.elements;
                play_sound(assets::kSfxShieldSelf);
                start_cast_cd(::magicka::WeaponImbueCooldownMs(
                                  current_gear_stats()),
                              tickMs);
                break;
            }
            {
                const bool frozen_self =
                    auth_spell.castType == CastType::Self &&
                    HasStatus(player_state.caster.statuses,
                              StatusEffects::Frozen);
                if (!frozen_self &&
                    is_cd_active(session.castCdUntilMs, tickMs)) {
                    break;
                }
                break_invisibility();
                switch (auth_spell.castType) {
                    case CastType::Self:
                        cast_self(game, player, player_id, origin, auth_spell,
                                  tickMs);
                        break;
                    case CastType::Area:
                        cast_area(game, player, player_id, origin, target,
                                  auth_spell, tickMs);
                        break;
                    case CastType::Force:
                    default:
                        cast_force(game, player, player_id, origin, target,
                                   auth_spell, tickMs);
                        break;
                }
                start_cast_cd(::magicka::SpellCastCooldownMs(
                                  auth_spell.type, auth_spell.castType,
                                  current_gear_stats()),
                              tickMs);
            }
            break;
        }
    }
}

// ----------------------------------------------------------------- ticking

PlayerSession* find_any_player_in_act(std::uint8_t actNo,
                                      std::uint32_t preferId = 0u) {
    if (preferId != 0u) {
        if (PlayerSession* s = find_session(preferId)) {
            if (s->pPlayer != nullptr && s->actNo == actNo) {
                return s;
            }
        }
    }
    for (auto& entry : g_players) {
        if (entry.second.pPlayer != nullptr && entry.second.actNo == actNo) {
            return &entry.second;
        }
    }
    return nullptr;
}

void tick_unit_states(void* game, std::uint32_t tickMs) {
    for (auto& entry : world::all_unit_states()) {
        const std::uint64_t unit_key = entry.first;
        const std::uint8_t unit_type = world::unit_key_type(unit_key);
        const std::uint32_t unit_id = world::unit_key_id(unit_key);
        const bool is_player_unit = (unit_type == 0u);
        world::UnitMagickaState& state = entry.second;
        StatusEffects& statuses = state.caster.statuses;

        if (state.caster.dryTimer > 0.0f) {
            state.caster.dryTimer =
                std::max(0.0f, state.caster.dryTimer - kTickDt);
        }
        state.wardSuppressedSec =
            std::max(0.0f, state.wardSuppressedSec - kTickDt);

        void* unit = nullptr;
        PlayerSession* player_sess =
            is_player_unit ? find_session(unit_id) : nullptr;
        if (player_sess != nullptr) {
            unit = player_sess->pPlayer;
        } else {
            auto it = g_unit_ptr_cache.find(unit_key);
            if (it != g_unit_ptr_cache.end()) unit = it->second;
        }
        if (unit != nullptr && d2api::is_dead(unit)) {
            statuses = StatusEffects::None;
            state.caster.burningMagnitude = 0.0f;
            state.caster.burningDpsMultiplier = 1.0f;
            state.caster.frozenMagnitude = 0.0f;
            state.caster.dryTimer = 0.0f;
            state.drySteamUntilMs = 0u;
            state.coldMagnitude = 0.0f;
            state.burningDps = 60.0f;
            state.burnTickAccum = 0.0f;
            state.healingTimerSec = 0.0f;
            state.healingTickAccum = 0.0f;
            state.healingOverchargeBonus = 0.0f;
            state.wardElements = Elements::None;
            state.wardSuppressedSec = 0.0f;
            state.selfShieldType = ShieldSubtype::None;
            state.shieldHp = 0.0f;
            state.shieldMaxHp = 0.0f;
            state.regenAccumSec = 0.0f;
            state.lastObservedHpFixed = 0;
            continue;
        }

        if (unit != nullptr && !is_player_unit &&
            d2api::read_u32(unit, d2api::kUnitType) == 1u) {
            std::int32_t cur_hp = 0;
            std::int32_t max_hp = 0;
            d2api::get_hitpoints(unit, cur_hp, max_hp);
            if (max_hp > 0) {
                if (HasStatus(statuses, StatusEffects::Burning)) {
                    if (state.lastObservedHpFixed > 0 &&
                        cur_hp > state.lastObservedHpFixed &&
                        !state.allowNextHpIncrease) {
                        d2api::set_hitpoints(unit, state.lastObservedHpFixed);
                        cur_hp = state.lastObservedHpFixed;
                    }
                    state.regenAccumSec = 0.0f;
                } else if (cur_hp > 0 && cur_hp < max_hp) {
                    const auto m_info = d2api::read_monster_tactics(unit);
                    const float regen = tactics::EvaluateMonsterRegenPerSec(
                        m_info, false, static_cast<float>(max_hp) / 256.0f);
                    if (regen > 0.0f) {
                        state.regenAccumSec += kTickDt;
                        if (state.regenAccumSec >= 0.25f) {
                            state.regenAccumSec -= 0.25f;
                            d2api::heal_unit(unit, regen * 0.25f);
                            d2api::get_hitpoints(unit, cur_hp, max_hp);
                        }
                    }
                }
                state.lastObservedHpFixed = cur_hp;
                state.allowNextHpIncrease = false;
            }
        }

        if (HasStatus(statuses, StatusEffects::Cold)) {
            state.coldMagnitude -= 0.1f * kTickDt;
            if (state.coldMagnitude <= 0.0f) {
                state.coldMagnitude = 0.0f;
                statuses &= ~StatusEffects::Cold;
            }
        } else {
            state.coldMagnitude = 0.0f;
        }

        if (HasStatus(statuses, StatusEffects::Frozen)) {
            state.caster.frozenMagnitude -= 0.25f * kTickDt;
            if (state.caster.frozenMagnitude <= 0.0f) {
                state.caster.frozenMagnitude = 0.0f;
                statuses &= ~StatusEffects::Frozen;
            }
            if (player_sess != nullptr) {
                player_sess->channel.active = false;
            }
        }

        if (HasStatus(statuses, StatusEffects::Burning)) {
            state.caster.burningMagnitude = std::max(
                0.0f, state.caster.burningMagnitude - 0.2f * kTickDt);
            if (state.caster.burningMagnitude <= 0.0f) {
                statuses &= ~StatusEffects::Burning;
                state.caster.burningMagnitude = 0.0f;
                state.caster.burningDpsMultiplier = 1.0f;
                state.burningDps = 60.0f;
                state.burnTickAccum = 0.0f;
            } else {
                const float dps_cap = 500.0f * state.caster.burningDpsMultiplier;
                state.burningDps = std::min(
                    dps_cap, state.burningDps +
                                 state.burningDps * 0.25f * kTickDt);
                state.burnTickAccum += kTickDt;
                if (state.burnTickAccum >= kStatusInterval) {
                    state.burnTickAccum -= kStatusInterval;
                    if (unit != nullptr) {
                        void* attacker = nullptr;
                        std::uint32_t attacker_id = 0u;
                        if (is_player_unit) {
                            attacker = unit;
                            attacker_id = unit_id;
                        } else if (PlayerSession* actP =
                                       find_any_player_in_act(state.lastActNo)) {
                            attacker = actP->pPlayer;
                            attacker_id = actP->unitId;
                        }
                        if (attacker != nullptr) {
                            const std::uint8_t burn_act =
                                (is_player_unit && player_sess != nullptr)
                                    ? player_sess->actNo
                                    : state.lastActNo;
                            Point burn_pos{};
                            const bool has_burn_pos =
                                d2api::get_position(unit, burn_pos);
                            ActiveCasterScope scope(attacker_id, burn_act,
                                                    burn_pos, has_burn_pos);
                            SpellBlueprint burn{};
                            burn.type = SpellType::Projectile;
                            burn.elements = Elements::Fire;
                            const float burn_mult =
                                (!is_player_unit)
                                    ? ::magicka::BurningDotMultiplier(
                                          upgrades::profile_for(attacker_id))
                                    : 1.0f;
                            burn.damageByElement[3] =
                                state.burningDps * kStatusInterval * burn_mult;
                            apply_direct_hit(game, attacker, unit, burn, 1.0f,
                                             true, tickMs, is_player_unit,
                                             std::nullopt, false, true);
                        }
                    }
                }
            }
        } else {
            state.caster.burningMagnitude = 0.0f;
            state.caster.burningDpsMultiplier = 1.0f;
            state.burningDps = 60.0f;
            state.burnTickAccum = 0.0f;
        }

        if (HasStatus(statuses, StatusEffects::Healing)) {
            state.healingTimerSec -= kTickDt;
            std::int32_t current_hp = 0;
            std::int32_t max_hp = 0;
            const bool has_hp = unit != nullptr &&
                                d2api::get_hitpoints(unit, current_hp, max_hp);
            if ((has_hp && current_hp >= max_hp) || state.healingTimerSec <= 0.0f) {
                statuses &= ~StatusEffects::Healing;
                state.healingTimerSec = 0.0f;
                state.healingTickAccum = 0.0f;
                state.healingOverchargeBonus = 0.0f;
            } else {
                state.healingTickAccum += kTickDt;
                if (state.healingTickAccum >= kStatusInterval) {
                    state.healingTickAccum -= kStatusInterval;
                    if (unit != nullptr) {
                        if (!has_hp || max_hp <= 0) max_hp = 25600;
                        const float scale = world::self_damage_scale(max_hp);
                        d2api::heal_unit(
                            unit,
                            80.0f * kStatusInterval * scale *
                                (1.0f + std::max(
                                            0.0f,
                                            state.healingOverchargeBonus)));
                    }
                }
            }
        } else {
            state.healingTimerSec = 0.0f;
            state.healingTickAccum = 0.0f;
            state.healingOverchargeBonus = 0.0f;
        }

        if (state.wardTimerSec > 0.0f) {
            state.wardTimerSec -= kTickDt;
            if (state.wardTimerSec <= 0.0f) {
                state.wardTimerSec = 0.0f;
                state.wardMaxTimerSec = 0.0f;
                state.wardElements = Elements::None;
            }
        }

        if (state.hasteActive) {
            state.hasteTimerSec -= kTickDt;
            if (state.hasteTimerSec <= 0.0f) {
                state.hasteTimerSec = 0.0f;
                state.hasteActive = false;
            }
        }

        if (state.aegisBuffTimerSec > 0.0f) {
            state.aegisBuffTimerSec -= kTickDt;
            if (state.aegisBuffTimerSec <= 0.0f) {
                state.aegisBuffTimerSec = 0.0f;
            }
        }

        if (state.invisibilityActive) {
            state.invisibilityTimerSec -= kTickDt;
            if (state.invisibilityTimerSec <= 0.0f) {
                state.invisibilityTimerSec = 0.0f;
                state.invisibilityActive = false;
            }
        }

        if (state.selfShieldType == ShieldSubtype::PersonalShield &&
            state.shieldHp > 0.0f) {
            float decay_rate = 0.20f;
            if (is_player_unit && state.overchargeEnabled && unit != nullptr) {
                const float cost =
                    ::magicka::OverchargeManaCost(
                        upgrades::profile_for(unit_id),
                        static_cast<std::uint8_t>(d2api::get_unit_level(unit)),
                        static_cast<std::uint8_t>(1u),
                        ::magicka::ManaSpendKind::PersonalShieldTick) *
                    kTickDt;
                if (d2api::spend_exact_mana(unit, cost)) {
                    decay_rate = 0.10f;
                }
            }
            state.shieldHp -= state.shieldMaxHp * decay_rate * kTickDt;
            if (state.shieldHp <= 0.0f) {
                state.shieldHp = 0.0f;
                state.shieldMaxHp = 0.0f;
                state.selfShieldType = ShieldSubtype::None;
            }
        }

        if (is_player_unit && player_sess != nullptr) {
            if (HasStatus(statuses, StatusEffects::Wet)) {
                state.dripSoundTimer += kTickDt;
                if (state.dripSoundTimer >= 4.5f) {
                    state.dripSoundTimer = 0.0f;
                    play_personal_sound(unit_id, assets::kSfxWaterDrip);
                }
            } else {
                state.dripSoundTimer = 0.0f;
            }
            if (HasStatus(statuses, StatusEffects::Burning)) {
                state.fireSoundTimer += kTickDt;
                if (state.fireSoundTimer >= 2.5f) {
                    state.fireSoundTimer = 0.0f;
                    play_personal_sound(unit_id, assets::kSfxFireOnFire);
                }
            } else {
                state.fireSoundTimer = 0.0f;
            }
        }
    }
}

void apply_rain_wet(world::UnitMagickaState& state, std::uint32_t tickMs,
                    bool isPlayer, std::uint32_t playerId = 0u) {
    if (HasStatus(state.caster.statuses, StatusEffects::Burning)) {
        // Magicka 1: rain douses Burning first, leaving the unit briefly dry
        // (~0.25s) before applying Wet on the next rain tick.
        state.caster.statuses &= ~StatusEffects::Burning;
        state.caster.burningMagnitude = 0.0f;
        state.caster.burningDpsMultiplier = 1.0f;
        state.burningDps = 60.0f;
        state.burnTickAccum = 0.0f;
        state.drySteamUntilMs = tickMs + 900u;
        state.caster.dryTimer = std::max(state.caster.dryTimer, 0.22f);
        if (isPlayer) {
            play_personal_sound(playerId, assets::kSfxSteamSelf);
        }
        return;
    }
    if (state.caster.dryTimer <= 0.0f) {
        world::apply_element_status(state, Elements::Water, false, tickMs,
                                    isPlayer, playerId);
    }
}

void tick_weather_all(void* game, std::uint32_t tickMs) {
    for (std::uint8_t actNo = 0u; actNo < g_act_weather.size(); ++actNo) {
        ActWeatherState& w = g_act_weather[actNo];
        w.magickRainSec = std::max(0.0f, w.magickRainSec - kTickDt);
        w.thunderstormSec = std::max(0.0f, w.thunderstormSec - kTickDt);
        w.blizzardSec = std::max(0.0f, w.blizzardSec - kTickDt);
        w.meteorSec = std::max(0.0f, w.meteorSec - kTickDt);

        PlayerSession* caster = find_any_player_in_act(actNo, w.casterPlayerId);
        if (caster == nullptr || caster->pPlayer == nullptr) continue;
        if (caster->unitId == w.casterPlayerId && caster->hasPos) {
            w.center = caster->pos;
            w.hasCenter = true;
        }
        if (!w.hasCenter) continue;

        ActiveCasterScope scope(caster->unitId, actNo, w.center, true);
        void* player = caster->pPlayer;
        const Point origin = w.center;

        if (w.thunderstormSec > 0.0f) {
            w.thunderBoltTimer -= kTickDt;
            if (w.thunderBoltTimer <= 0.0f) {
                w.thunderBoltTimer = 1.2f;
                std::vector<void*> targets;
                for (void* unit : collect_living_units(player, origin, 18.0f, true)) {
                    Point upos{};
                    if (!d2api::get_position(unit, upos)) continue;
                    const std::uint32_t id = d2api::read_u32(unit, d2api::kUnitId);
                    const std::uint64_t unit_key = world::make_unit_key(
                        static_cast<std::uint8_t>(
                            d2api::read_u32(unit, d2api::kUnitType) & 0xFFu),
                        id);
                    if (world::is_protected_from_rain(unit_key, actNo, upos)) continue;
                    if (segment_blocked_by_shield(origin, upos)) continue;
                    targets.push_back(unit);
                }
                if (!targets.empty()) {
                    void* unit = targets[next_random() % targets.size()];
                    Point pos{};
                    if (d2api::get_position(unit, pos)) {
                        push_arc(pos, pos, tickMs + 550u,
                                 color_for_elements(Elements::Lightning), tickMs,
                                 Elements::Lightning,
                                 shared::LightningArcKind::SkyBolt,
                                 shared::kArcFlagTargetHit, 5);
                        push_cast_effect(shared::CastEffectKind::LightningImpact, pos,
                                         pos, Elements::Lightning, 1.5f, tickMs,
                                         400u);
                        SpellBlueprint bolt{};
                        bolt.type = SpellType::Lightning;
                        bolt.elements = Elements::Lightning;
                        bolt.damageByElement[4] = 1200.0f;
                        apply_direct_hit(game, player, unit, bolt, 1.0f, true, tickMs,
                                         unit == player, MagickType::Thunderstorm,
                                         true, false, 0.0f, w.casterPlayerId);
                        if (unit != player &&
                            !is_town_protected_ally(w.casterPlayerId, unit)) {
                            d2api::knockback_unit(
                                game, unit, origin,
                                2.5f * ::magicka::KnockbackMultiplier(
                                           current_upgrade_profile(),
                                           Elements::Lightning));
                        }
                        emit_ring(game, player, pos, 2.0f, 4, assets::kMissileSpark,
                                  kMissileLevel);
                    }
                }
            }
        }

        if (w.blizzardSec > 0.0f) {
            w.blizzardTimer -= kTickDt;
            if (w.blizzardTimer <= 0.0f) {
                w.blizzardTimer = 0.4f;
                const float angle = random_range(0.0f, kTwoPi);
                const Point spot = point_at(origin, angle, random_range(3.0f, 13.0f));
                d2api::create_missile(game, player, spot, assets::kMissileBlizzard,
                                      kMissileLevel);
                const Point shard_from{spot.x - 2, spot.y - 8};
                push_cast_effect(shared::CastEffectKind::BlizzardShard, shard_from,
                                 spot, Elements::Cold, 1.0f, tickMs, 380u);
                push_cast_effect(shared::CastEffectKind::ImpactBurst, spot, spot,
                                 Elements::Cold, 2.0f, tickMs + 260u, 350u);
                SpellBlueprint cold{};
                cold.type = SpellType::Projectile;
                cold.elements = Elements::Cold;
                cold.damageByElement[2] = 40.0f;
                for (void* unit : collect_living_units(player, spot, 3.0f, true)) {
                    Point upos{};
                    if (!d2api::get_position(unit, upos)) continue;
                    const std::uint32_t id = d2api::read_u32(unit, d2api::kUnitId);
                    const std::uint64_t unit_key = world::make_unit_key(
                        static_cast<std::uint8_t>(
                            d2api::read_u32(unit, d2api::kUnitType) & 0xFFu),
                        id);
                    if (world::is_protected_from_rain(unit_key, actNo, upos)) continue;
                    if (segment_blocked_by_shield(spot, upos)) continue;
                    apply_direct_hit(game, player, unit, cold, 1.0f, true, tickMs,
                                     unit == player, MagickType::Blizzard, true,
                                     false, 0.0f, w.casterPlayerId);
                }
            }
        }

        if (w.meteorSec > 0.0f) {
            w.meteorTimer -= kTickDt;
            if (w.meteorTimer <= 0.0f) {
                w.meteorTimer = 0.6f;
                const float angle = random_range(0.0f, kTwoPi);
                const Point spot = point_at(origin, angle, random_range(3.0f, 13.0f));
                d2api::create_missile(game, player, spot, assets::kMissileMeteor,
                                      kMissileLevel);
                const Point meteor_from{spot.x - 4, spot.y - 12};
                push_cast_effect(shared::CastEffectKind::MeteorFall, meteor_from,
                                 spot, Elements::Fire, 1.5f, tickMs, 420u);
                push_cast_effect(shared::CastEffectKind::ImpactBurst, spot, spot,
                                 Elements::Fire, 3.0f, tickMs + 340u, 550u);
                SpellBlueprint meteor{};
                meteor.type = SpellType::Projectile;
                meteor.elements = Elements::Earth | Elements::Fire;
                meteor.damageByElement[0] = 200.0f;
                meteor.damageByElement[3] = 180.0f;
                for (void* unit : collect_living_units(player, spot, 3.5f, true)) {
                    Point upos{};
                    if (!d2api::get_position(unit, upos)) continue;
                    const std::uint32_t id = d2api::read_u32(unit, d2api::kUnitId);
                    const std::uint64_t unit_key = world::make_unit_key(
                        static_cast<std::uint8_t>(
                            d2api::read_u32(unit, d2api::kUnitType) & 0xFFu),
                        id);
                    if (world::is_protected_from_rain(unit_key, actNo, upos)) continue;
                    if (segment_blocked_by_shield(spot, upos)) continue;
                    apply_direct_hit(game, player, unit, meteor, 1.0f, true, tickMs,
                                     unit == player, MagickType::MeteorShower,
                                     true, false, 0.0f, w.casterPlayerId);
                    if (unit != player &&
                        !is_town_protected_ally(w.casterPlayerId, unit)) {
                        d2api::knockback_unit(
                            game, unit, spot,
                            2.2f * ::magicka::KnockbackMultiplier(
                                       current_upgrade_profile(),
                                       Elements::Earth | Elements::Fire));
                    }
                }
                emit_ring(game, player, spot, 3.0f, 6, assets::kMissileNovaFire,
                          kMissileLevel);
            }
        }
    }

    // Rain wetting per player + nearby enemies (deduplicated per tick).
    std::vector<std::uint64_t> wetted_units;
    for (auto& entry : g_players) {
        PlayerSession& sess = entry.second;
        if (sess.pPlayer == nullptr || !sess.hasPos ||
            d2api::is_dead(sess.pPlayer)) {
            sess.rainWetAccum = 0.0f;
            continue;
        }
        const ActWeatherState& w = weather_for_act(sess.actNo);
        const bool raining = w.magickRainSec > 0.0f || w.thunderstormSec > 0.0f ||
                             sess.input.d2WeatherRaining;
        if (!raining) {
            sess.rainWetAccum = 0.0f;
            continue;
        }
        sess.rainWetAccum += kTickDt;
        if (sess.rainWetAccum < kStatusInterval) continue;
        sess.rainWetAccum -= kStatusInterval;

        ActiveCasterScope scope(sess.unitId, sess.actNo, sess.pos, true);
        const std::uint64_t player_key = world::make_unit_key(0u, sess.unitId);
        if (std::find(wetted_units.begin(), wetted_units.end(), player_key) ==
            wetted_units.end()) {
            wetted_units.push_back(player_key);
            if (!world::is_protected_from_rain(player_key, sess.actNo, sess.pos)) {
                apply_rain_wet(world::get_unit_state(player_key), tickMs, true,
                               sess.unitId);
            }
        }
        for (void* unit : collect_enemies(sess.pPlayer, sess.pos, kRainWetRadius)) {
            Point epos{};
            if (!d2api::get_position(unit, epos)) continue;
            const std::uint8_t utype = static_cast<std::uint8_t>(
                d2api::read_u32(unit, d2api::kUnitType) & 0xFFu);
            const std::uint32_t id = d2api::read_u32(unit, d2api::kUnitId);
            const std::uint64_t unit_key = world::make_unit_key(utype, id);
            if (std::find(wetted_units.begin(), wetted_units.end(), unit_key) !=
                wetted_units.end()) {
                continue;
            }
            wetted_units.push_back(unit_key);
            if (world::is_protected_from_rain(unit_key, sess.actNo, epos)) continue;
            world::UnitMagickaState& est = world::get_unit_state(unit_key);
            est.lastActNo = sess.actNo;
            apply_rain_wet(est, tickMs, utype == 0u, utype == 0u ? id : 0u);
        }
    }
}

void tick_pending_impacts(void* game, std::uint32_t tickMs) {
    if (g_pending_impacts.empty()) return;

    std::vector<PendingImpact> remaining;
    remaining.reserve(g_pending_impacts.size());

    for (const PendingImpact& impact : g_pending_impacts) {
        if (static_cast<std::int32_t>(tickMs - impact.detonateMs) < 0) {
            remaining.push_back(impact);
            continue;
        }
        PlayerSession* owner =
            find_any_player_in_act(impact.actNo, impact.ownerPlayerId);
        if (owner == nullptr || owner->pPlayer == nullptr) continue;
        void* player = owner->pPlayer;
        ActiveCasterScope scope(owner->unitId, impact.actNo, impact.pos, true);

        if (impact.hitGroupId != 0u) {
            auto it = g_impact_hit_groups.find(impact.hitGroupId);
            if (it != g_impact_hit_groups.end() && it->second.stopped) {
                continue;
            }
        }
        for (void* unit : collect_living_units(player, impact.pos,
                                               impact.radius, !impact.skipCaster)) {
            ImpactHitGroup* grp = nullptr;
            float momentum = 1.0f;
            if (impact.hitGroupId != 0u) {
                grp = &g_impact_hit_groups[impact.hitGroupId];
                if (grp->stopped) break;
                const std::uint64_t ukey = world::make_unit_key(
                    static_cast<std::uint8_t>(
                        d2api::read_u32(unit, d2api::kUnitType) & 0xFFu),
                    d2api::read_u32(unit, d2api::kUnitId));
                if (std::find(grp->seenUnits.begin(), grp->seenUnits.end(), ukey) !=
                    grp->seenUnits.end()) {
                    continue;
                }
                grp->seenUnits.push_back(ukey);
                momentum = std::pow(0.88f, static_cast<float>(grp->hits));
            }
            Point pos{};
            if (!d2api::get_position(unit, pos)) continue;
            if (segment_blocked_by_shield(impact.pos, pos)) continue;
            apply_direct_hit(game, player, unit, impact.spell,
                             impact.damageMult * momentum, true, tickMs,
                             unit == player, std::nullopt, true, false,
                             impact.overchargeBonus, impact.ownerPlayerId);
            if (impact.knockback && unit != player &&
                !is_town_protected_ally(impact.ownerPlayerId, unit)) {
                d2api::knockback_unit(
                    game, unit, impact.knockOrigin,
                    2.0f * momentum * ::magicka::KnockbackMultiplier(
                               current_upgrade_profile(), impact.spell.elements));
            }
            if (grp != nullptr) {
                ++grp->hits;
                const bool survived = !d2api::is_dead(unit);
                if (survived || (impact.maxGroupHits > 0 &&
                                 grp->hits >= impact.maxGroupHits)) {
                    grp->stopped = true;
                    break;
                }
            }
        }
        trigger_mines_in_radius(impact.pos, impact.radius, 0.10f, tickMs, true);
        interact_grease_puddles(impact.pos, impact.radius, impact.spell.elements,
                                tickMs);
        damage_walls_in_radius(game, player, impact.pos, impact.radius,
                               impact.spell.elements,
                               160.0f + 80.0f * impact.damageMult, tickMs,
                               true);
        if (impact.emitRing && impact.ringMissile > 0) {
            emit_ring_clipped(game, player, impact.pos, impact.radius, 6,
                              impact.ringMissile, kMissileLevel);
        }
    }

    g_pending_impacts.swap(remaining);
    if (g_pending_impacts.empty()) {
        g_impact_hit_groups.clear();
    }
}

void tick_lightning_bursts(void* game, std::uint32_t tickMs) {
    for (LightningBurstState& burst : g_lightning_bursts) {
        if (burst.remainingBursts <= 0) continue;
        PlayerSession* owner = find_session(burst.ownerPlayerId);
        if (owner == nullptr || owner->pPlayer == nullptr || !owner->hasPos ||
            owner->actNo != burst.actNo || d2api::is_dead(owner->pPlayer)) {
            burst.remainingBursts = 0;
            continue;
        }
        if (burst.framesUntilNext > 0) {
            --burst.framesUntilNext;
            continue;
        }
        burst.framesUntilNext = burst.isArea ? 0 : 2;
        ActiveCasterScope scope(owner->unitId, owner->actNo, owner->pos, true);
        fire_lightning_bolt_step(game, owner->pPlayer, owner->pos, burst.spell,
                                 burst.isArea, burst.castType, burst.range,
                                 burst.hitMultiplier, burst.angle,
                                 burst.remainingBursts, burst.overchargeBonus,
                                 tickMs, burst.ownerPlayerId);
        --burst.remainingBursts;
    }
    g_lightning_bursts.erase(
        std::remove_if(g_lightning_bursts.begin(), g_lightning_bursts.end(),
                       [](const LightningBurstState& burst) {
                           return burst.remainingBursts <= 0;
                       }),
        g_lightning_bursts.end());
}

// Sends native D2 S2C 0x15 (ReassignPlayer / ReassignUnit, 11 bytes) so the
// owning client immediately cancels local walk prediction and snaps to pos,
// and nearby allies in the same Act stay visually in sync without a teleport
// flash (bBool = 0).
void send_reassign_unit_packet(std::uint8_t actNo, std::uint8_t unitType,
                               std::uint32_t unitId, const Point& pos,
                               std::uint32_t ownerClientId,
                               bool hasOwnerClient) {
    if (unitId == 0u || pos.x <= 0 || pos.y <= 0 || pos.x > 65535 ||
        pos.y > 65535) {
        return;
    }
    net::Packet pkt(11u, 0u);
    pkt[0] = 0x15u;
    pkt[1] = unitType;
    pkt[2] = static_cast<std::uint8_t>(unitId & 0xFFu);
    pkt[3] = static_cast<std::uint8_t>((unitId >> 8u) & 0xFFu);
    pkt[4] = static_cast<std::uint8_t>((unitId >> 16u) & 0xFFu);
    pkt[5] = static_cast<std::uint8_t>((unitId >> 24u) & 0xFFu);
    const std::uint16_t wx = static_cast<std::uint16_t>(pos.x);
    const std::uint16_t wy = static_cast<std::uint16_t>(pos.y);
    pkt[6] = static_cast<std::uint8_t>(wx & 0xFFu);
    pkt[7] = static_cast<std::uint8_t>((wx >> 8u) & 0xFFu);
    pkt[8] = static_cast<std::uint8_t>(wy & 0xFFu);
    pkt[9] = static_cast<std::uint8_t>((wy >> 8u) & 0xFFu);
    pkt[10] = 0u;

    constexpr float kReassignRangeSq = 40.0f * 40.0f;
    for (const auto& entry : g_players) {
        const PlayerSession& peer = entry.second;
        if (peer.actNo != actNo || peer.pPlayer == nullptr) continue;
        if (!hasOwnerClient || peer.clientId != ownerClientId) {
            if (!peer.hasPos) continue;
            const float dx = static_cast<float>(peer.pos.x - pos.x);
            const float dy = static_cast<float>(peer.pos.y - pos.y);
            if (dx * dx + dy * dy > kReassignRangeSq) continue;
        }
        (void)net::server_send_packet(peer.clientId, pkt);
    }
}

// Synchronizes D2Game Room1->Coll (0x0009) with all active solid barriers so
// native D2 pathfinding stops and slides players/monsters smoothly around
// shields and walls without teleport rubberbanding.
void sync_server_barrier_collision() {
    std::vector<shared::BarrierSpec> specs;
    const auto& objects = world::world_objects();
    specs.reserve(objects.size());
    for (const world::WorldObject& obj : objects) {
        if (obj.destroyed || obj.ttlSec <= 0.0f || obj.hp <= 0.0f) continue;
        if (!shared::is_solid_barrier_kind(obj.kind)) continue;
        shared::BarrierSpec spec{};
        spec.kind = obj.kind;
        spec.actNo = obj.actNo;
        spec.x = obj.pos.x;
        spec.y = obj.pos.y;
        spec.dirX = obj.dir.x;
        spec.dirY = obj.dir.y;
        spec.radius = obj.radius;
        specs.push_back(spec);
    }

    shared::D2RoomCollisionOps ops;
    ops.hintRooms.reserve(g_players.size());
    for (const auto& entry : g_players) {
        if (entry.second.pPlayer == nullptr) continue;
        void* room = d2api::get_room(entry.second.pPlayer);
        if (room != nullptr) {
            ops.hintRooms.push_back({entry.second.actNo, room});
        }
    }
    g_server_barrier_coll.sync(specs, ops);
}

// Finds the nearest open tile (neither a map wall nor a stamped barrier tile)
// radially off a circular/pillar barrier, preferring the requested side and
// falling back to the opposite side if pinned against a real map wall.
Point find_open_radial_point(void* unitRoom, const Point& center, float angle,
                             float baseRadius, bool preferInward,
                             const Point& fallbackPrev) {
    static constexpr float kOffsets[] = {1.25f, 1.75f, 2.25f, 2.85f};
    for (int pass = 0; pass < 2; ++pass) {
        const bool inward = (pass == 0) ? preferInward : !preferInward;
        for (float step : kOffsets) {
            const float targetR =
                inward ? std::max(0.5f, baseRadius - step) : (baseRadius + step);
            const Point cand = point_at(center, angle, targetR);
            if (shared::D2RoomCollisionOps::is_tile_open(unitRoom, cand.x,
                                                         cand.y)) {
                return cand;
            }
        }
    }
    return fallbackPrev;
}

// Moves a unit cleanly onto an open (non-wall, non-barrier) tile using
// bSkipWalkCheck=1 so FindFreeCoords(0x1C09) never collides with the unit's own
// 0x0400/0x0800 footprint and displaces it across the barrier.
bool push_unit_back_safe(void* game, void* unit, const Point& clamped,
                         const Point& prev, Point& outLanded) {
    void* unitRoom = d2api::get_room(unit);
    bool moved = false;
    if (shared::D2RoomCollisionOps::is_tile_open(unitRoom, clamped.x,
                                                 clamped.y)) {
        moved = d2api::teleport_unit_exact(game, unit, clamped.x, clamped.y);
    }
    if (!moved &&
        shared::D2RoomCollisionOps::is_tile_open(unitRoom, prev.x, prev.y)) {
        moved = d2api::teleport_unit_exact(game, unit, prev.x, prev.y);
    }
    if (!moved) {
        moved = d2api::teleport_unit(game, unit, prev.x, prev.y);
    }
    if (!d2api::get_position(unit, outLanded)) {
        outLanded = moved ? clamped : prev;
    }
    return moved;
}

// Safety-net enforcement for players: native Room1->Coll prevents normal
// walking from entering or crossing shields, so this only fires when a player
// actually crossed the barrier (e.g. high-latency packet) or stood directly on
// a stamped barrier tile at cast time.
void enforce_shield_barrier_on_player(void* game, PlayerSession& session,
                                      const world::WorldObject& object,
                                      std::uint32_t /*tickMs*/) {
    void* player = session.pPlayer;
    if (player == nullptr || d2api::is_dead(player)) return;
    Point cur{};
    if (!d2api::get_position(player, cur)) return;
    const Point prev = session.hasPrevPos ? session.prevPos : cur;
    const float r = object.radius;
    if (r <= 0.5f) return;

    const float cdx = static_cast<float>(cur.x - object.pos.x);
    const float cdy = static_cast<float>(cur.y - object.pos.y);
    const float cur_dist = std::sqrt(cdx * cdx + cdy * cdy);
    const float pdx = static_cast<float>(prev.x - object.pos.x);
    const float pdy = static_cast<float>(prev.y - object.pos.y);
    const float prev_dist = std::sqrt(pdx * pdx + pdy * pdy);

    const bool on_barrier =
        g_server_barrier_coll.is_barrier_tile(session.actNo, cur.x, cur.y);

    bool blocked = false;
    bool prefer_inward = (prev_dist < r);
    float push_angle = cur_dist > 0.01f
                           ? std::atan2(cdy, cdx)
                           : (prev_dist > 0.01f ? std::atan2(pdy, pdx) : 0.0f);

    if (object.kind == shared::WorldObjectKind::ShieldSphere) {
        const bool crossed =
            session.hasPrevPos && ((prev_dist < r) != (cur_dist < r));
        if (crossed || (on_barrier && std::fabs(cur_dist - r) <= 1.5f)) {
            blocked = true;
        }
    } else if (object.kind == shared::WorldObjectKind::ShieldDisc) {
        const float disc_angle = std::atan2(static_cast<float>(object.dir.y),
                                            static_cast<float>(object.dir.x));
        const float cur_angle = std::atan2(cdy, cdx);
        const bool on_this_disc =
            on_barrier && std::fabs(cur_dist - r) <= 1.2f &&
            angle_difference(cur_angle, disc_angle) <=
                kShieldDiscHalfArc + 0.12f;
        const bool crossed =
            session.hasPrevPos && segment_crosses_disc(prev, cur, object);
        if (crossed || on_this_disc) {
            push_angle = cur_dist > 0.01f ? cur_angle : disc_angle;
            blocked = true;
        }
    }

    if (!blocked) return;

    void* playerRoom = d2api::get_room(player);
    const Point clamped = find_open_radial_point(playerRoom, object.pos,
                                                 push_angle, r, prefer_inward,
                                                 prev);
    Point landed = prev;
    if (push_unit_back_safe(game, player, clamped, prev, landed)) {
        session.pos = landed;
        session.hasPos = true;
        send_reassign_unit_packet(session.actNo, 0u, session.unitId, landed,
                                  session.clientId, true);
    } else {
        session.barrierFailedThisTick = true;
    }
    if (session.shieldBumpCd <= 0.0f) {
        session.shieldBumpCd = 0.55f;
        play_sound(assets::kSfxShield);
    }
}

void enforce_wall_barrier_on_player(void* game, PlayerSession& session,
                                    const world::WorldObject& object) {
    void* player = session.pPlayer;
    if (player == nullptr || d2api::is_dead(player)) return;
    Point cur{};
    if (!d2api::get_position(player, cur)) return;
    if (!g_server_barrier_coll.is_barrier_tile(session.actNo, cur.x, cur.y)) {
        return;
    }
    const std::int32_t adx = std::abs(cur.x - object.pos.x);
    const std::int32_t ady = std::abs(cur.y - object.pos.y);
    if (adx > 1 || ady > 1) return;

    const Point prev = session.hasPrevPos ? session.prevPos : cur;
    const float dx = static_cast<float>(cur.x - object.pos.x);
    const float dy = static_cast<float>(cur.y - object.pos.y);
    const float dist = std::sqrt(dx * dx + dy * dy);
    const float pdx = static_cast<float>(prev.x - object.pos.x);
    const float pdy = static_cast<float>(prev.y - object.pos.y);
    const float pdist = std::sqrt(pdx * pdx + pdy * pdy);
    const float push_angle =
        (pdist > 0.05f) ? std::atan2(pdy, pdx)
                        : (dist > 0.05f ? std::atan2(dy, dx) : 0.0f);
    void* playerRoom = d2api::get_room(player);
    const Point clamped = find_open_radial_point(playerRoom, object.pos,
                                                 push_angle, 1.0f, false, prev);
    Point landed = prev;
    if (push_unit_back_safe(game, player, clamped, prev, landed)) {
        session.pos = landed;
        session.hasPos = true;
        send_reassign_unit_packet(session.actNo, 0u, session.unitId, landed,
                                  session.clientId, true);
    } else {
        session.barrierFailedThisTick = true;
    }
}

void tick_world_objects(void* game, std::uint32_t tickMs) {
    for (auto& entry : g_players) {
        entry.second.barrierFailedThisTick = false;
        entry.second.shieldBumpCd =
            std::max(0.0f, entry.second.shieldBumpCd - kTickDt);
    }
    sync_server_barrier_collision();
    std::vector<world::WorldObject>& objects = world::world_objects();

    for (world::WorldObject& object : objects) {
        PlayerSession* owner =
            find_any_player_in_act(object.actNo, object.ownerId);
        void* player = owner != nullptr ? owner->pPlayer : nullptr;
        ActiveCasterScope scope(owner != nullptr ? owner->unitId : object.ownerId,
                                object.actNo, object.pos, true);

        const bool was_alive =
            !object.destroyed && object.ttlSec > 0.0f && object.hp > 0.0f;
        object.ttlSec -= kTickDt;
        object.hp -= object.hpDecayPerSec * kTickDt;
        object.pulseAccum += kTickDt;
        object.armDelaySec = std::max(0.0f, object.armDelaySec - kTickDt);
        if (object.destroyed || object.ttlSec <= 0.0f || object.hp <= 0.0f) {
            if (was_alive && player != nullptr &&
                (object.kind == shared::WorldObjectKind::StoneWall ||
                 object.kind == shared::WorldObjectKind::IceWall)) {
                trigger_wall_explosion(game, player, object, tickMs,
                                       !object.detonateArmed);
            }
            continue;
        }
        if (player == nullptr) continue;

        switch (object.kind) {
            case shared::WorldObjectKind::ShieldSphere: {
                for (auto& pEntry : g_players) {
                    if (pEntry.second.actNo == object.actNo) {
                        enforce_shield_barrier_on_player(game, pEntry.second,
                                                         object, tickMs);
                    }
                }
                const bool can_chip = object.pulseAccum >= 0.36f;
                bool repelled_any = false;
                for (void* unit : collect_enemies(player, object.pos, object.radius + 1.8f)) {
                    if (d2api::read_u32(unit, d2api::kUnitType) == 0u) continue;
                    Point pos{};
                    if (!d2api::get_position(unit, pos)) continue;
                    const std::uint64_t ukey = world::make_unit_key(
                        static_cast<std::uint8_t>(
                            d2api::read_u32(unit, d2api::kUnitType) & 0xFFu),
                        d2api::read_u32(unit, d2api::kUnitId));
                    const auto prev_it = g_prev_unit_pos.find(ukey);
                    const bool has_prev = prev_it != g_prev_unit_pos.end();
                    const Point prev = has_prev ? prev_it->second : pos;
                    const float dx = static_cast<float>(pos.x - object.pos.x);
                    const float dy = static_cast<float>(pos.y - object.pos.y);
                    const float dist = std::sqrt(dx * dx + dy * dy);
                    const float pdx = static_cast<float>(prev.x - object.pos.x);
                    const float pdy = static_cast<float>(prev.y - object.pos.y);
                    const float prev_dist = std::sqrt(pdx * pdx + pdy * pdy);
                    const bool was_inside = prev_dist < object.radius;
                    const bool crossed = has_prev && (was_inside != (dist < object.radius));
                    const bool on_barrier = g_server_barrier_coll.is_barrier_tile(
                        object.actNo, pos.x, pos.y);
                    const bool pressing_shell =
                        std::fabs(dist - object.radius) <= 1.75f;
                    if (!crossed && !on_barrier && !pressing_shell) continue;

                    const float push_angle =
                        dist > 0.01f ? std::atan2(dy, dx) : 0.0f;
                    if (crossed || on_barrier) {
                        void* unitRoom = d2api::get_room(unit);
                        const Point pushed = find_open_radial_point(
                            unitRoom, object.pos, push_angle, object.radius,
                            was_inside, prev);
                        Point landed = prev;
                        if (push_unit_back_safe(game, unit, pushed, prev, landed)) {
                            send_reassign_unit_packet(
                                object.actNo, 1u,
                                d2api::read_u32(unit, d2api::kUnitId), landed, 0u,
                                false);
                        }
                    }
                    if (can_chip) {
                        const Point contact = point_at(object.pos, push_angle, object.radius);
                        push_cast_effect(shared::CastEffectKind::ImpactBurst, contact, contact,
                                         Elements::Shield, 1.0f, tickMs, 240u);
                    }
                    repelled_any = true;
                }
                if (repelled_any && can_chip) {
                    object.pulseAccum = 0.0f;
                    object.hp -= 12.0f;
                    play_sound(assets::kSfxShield);
                }
                break;
            }
            case shared::WorldObjectKind::ShieldDisc: {
                for (auto& pEntry : g_players) {
                    if (pEntry.second.actNo == object.actNo) {
                        enforce_shield_barrier_on_player(game, pEntry.second,
                                                         object, tickMs);
                    }
                }
                const float disc_angle = std::atan2(
                    static_cast<float>(object.dir.y),
                    static_cast<float>(object.dir.x));
                const bool can_chip = object.pulseAccum >= 0.36f;
                bool repelled_any = false;
                for (void* unit : collect_enemies(player, object.pos, object.radius + 2.0f)) {
                    if (d2api::read_u32(unit, d2api::kUnitType) == 0u) continue;
                    Point pos{};
                    if (!d2api::get_position(unit, pos)) continue;
                    const std::uint64_t ukey = world::make_unit_key(
                        static_cast<std::uint8_t>(
                            d2api::read_u32(unit, d2api::kUnitType) & 0xFFu),
                        d2api::read_u32(unit, d2api::kUnitId));
                    const auto prev_it = g_prev_unit_pos.find(ukey);
                    const bool has_prev = prev_it != g_prev_unit_pos.end();
                    const Point prev = has_prev ? prev_it->second : pos;
                    const float dx = static_cast<float>(pos.x - object.pos.x);
                    const float dy = static_cast<float>(pos.y - object.pos.y);
                    const float dist = std::sqrt(dx * dx + dy * dy);
                    const float unit_angle = std::atan2(dy, dx);
                    const bool in_arc =
                        angle_difference(unit_angle, disc_angle) <=
                        kShieldDiscHalfArc + 0.12f;
                    const bool on_barrier =
                        in_arc && std::fabs(dist - object.radius) <= 1.2f &&
                        g_server_barrier_coll.is_barrier_tile(object.actNo,
                                                              pos.x, pos.y);
                    const bool crossed =
                        has_prev && segment_crosses_disc(prev, pos, object);
                    const bool pressing_arc =
                        in_arc && std::fabs(dist - object.radius) <= 1.75f;
                    if (!crossed && !on_barrier && !pressing_arc) continue;

                    if (crossed || on_barrier) {
                        const float pdx = static_cast<float>(prev.x - object.pos.x);
                        const float pdy = static_cast<float>(prev.y - object.pos.y);
                        const float prev_dist = std::sqrt(pdx * pdx + pdy * pdy);
                        void* unitRoom = d2api::get_room(unit);
                        const Point pushed = find_open_radial_point(
                            unitRoom, object.pos, unit_angle, object.radius,
                            prev_dist < object.radius, prev);
                        Point landed = prev;
                        if (push_unit_back_safe(game, unit, pushed, prev, landed)) {
                            send_reassign_unit_packet(
                                object.actNo, 1u,
                                d2api::read_u32(unit, d2api::kUnitId), landed, 0u,
                                false);
                        }
                    }
                    if (can_chip) {
                        const Point contact = point_at(object.pos, unit_angle, object.radius);
                        push_cast_effect(shared::CastEffectKind::ImpactBurst, contact, contact,
                                         Elements::Shield, 1.0f, tickMs, 240u);
                    }
                    repelled_any = true;
                }
                if (repelled_any && can_chip) {
                    object.pulseAccum = 0.0f;
                    object.hp -= 12.0f;
                    play_sound(assets::kSfxShield);
                }
                break;
            }
            case shared::WorldObjectKind::Mine: {
                if (object.detonateArmed) {
                    object.detonateTimerSec -= kTickDt;
                } else if (object.armDelaySec <= 0.0f &&
                           !collect_living_units(player, object.pos, 2.5f, true)
                                .empty()) {
                    // Tuned step-on fuse: 0.26s (7 ticks = 0.28s) + 2.5-tile
                    // rim trigger so visible trigger-to-blast matches Magicka 1
                    // (~0.25-0.35s) and catches faster-moving D2 units.
                    trigger_mine(object, 0.26f, tickMs);
                }

                if (object.detonateArmed && object.detonateTimerSec <= 0.0f) {
                    SpellBlueprint blast = object.spell;
                    blast.type = SpellType::Projectile;
                    const bool has_damage = std::any_of(
                        blast.damageByElement.begin(), blast.damageByElement.end(),
                        [](float damage) { return damage != 0.0f; });
                    if (!has_damage) blast.damageByElement[5] = 225.0f;
                    const auto& mine_profile = current_upgrade_profile();
                    const float blast_r =
                        std::max(3.8f, blast.blastRadius) *
                        ::magicka::AreaRadiusMultiplier(mine_profile);
                    for (void* unit : collect_living_units(
                             player, object.pos, blast_r, true)) {
                        Point pos{};
                        if (!d2api::get_position(unit, pos)) continue;
                        if (segment_blocked_by_shield(object.pos, pos)) continue;
                        apply_direct_hit(game, player, unit, blast, 1.0f, true,
                                         tickMs, unit == player, std::nullopt,
                                         true, false, object.overchargeBonus,
                                         object.ownerId);
                        if (unit != player &&
                            !HasElement(blast.elements, Elements::Life) &&
                            !is_town_protected_ally(object.ownerId, unit)) {
                            d2api::knockback_unit(
                                game, unit, object.pos,
                                2.2f * ::magicka::KnockbackMultiplier(
                                           mine_profile, blast.elements));
                        }
                    }
                    // Chain-reaction: blast triggers neighboring mines with a
                    // 0.10s cascading fuse (Magicka 1 SpellMine.Detonate).
                    trigger_mines_in_radius(object.pos, blast_r + 1.0f, 0.10f,
                                            tickMs, true, &object);
                    damage_walls_in_radius(game, player, object.pos,
                                           blast_r + 1.0f, blast.elements,
                                           210.0f, tickMs, true);
                    emit_ring_clipped(game, player, object.pos, blast_r, 8,
                                      nova_for_elements(blast.elements),
                                      kMissileLevel);
                    push_cast_effect(shared::CastEffectKind::AreaNova,
                                     object.pos, object.pos,
                                     object.spell.elements, blast_r, tickMs,
                                     520u);
                    push_cast_effect(shared::CastEffectKind::ImpactBurst,
                                     object.pos, object.pos,
                                     object.spell.elements, 2.4f, tickMs, 520u);
                    play_area_sounds(blast.elements);
                    object.ttlSec = 0.0f;
                }
                break;
            }
            case shared::WorldObjectKind::GreasePuddle: {
                const bool fire_tick =
                    object.greaseIgnited && object.pulseAccum >= kStatusInterval;
                if (fire_tick) {
                    object.pulseAccum -= kStatusInterval;
                }
                for (void* unit : collect_living_units(
                         player, object.pos, object.radius, true)) {
                    const std::uint8_t utype = static_cast<std::uint8_t>(
                        d2api::read_u32(unit, d2api::kUnitType) & 0xFFu);
                    const std::uint32_t id = d2api::read_u32(unit, d2api::kUnitId);
                    world::UnitMagickaState& state =
                        world::get_unit_state(world::make_unit_key(utype, id));
                    if (object.greaseIgnited) {
                        if (fire_tick) {
                            SpellBlueprint fire{};
                            fire.type = SpellType::Spray;
                            fire.elements = Elements::Fire;
                            fire.damageByElement[3] = 240.0f * kStatusInterval;
                            apply_direct_hit(game, player, unit, fire, 1.0f,
                                             true, tickMs, unit == player,
                                             std::nullopt, true, false, 0.0f,
                                             object.ownerId);
                        }
                    } else if (!is_town_protected_ally(object.ownerId, unit)) {
                        state.caster.statuses |= StatusEffects::Greased;
                    }
                }
                break;
            }
            case shared::WorldObjectKind::Vortex: {
                if (object.pulseAccum >= kStatusInterval) {
                    object.pulseAccum -= kStatusInterval;
                    for (void* unit : collect_living_units(
                             player, object.pos, object.radius, true)) {
                        Point pos{};
                        if (!d2api::get_position(unit, pos)) continue;
                        const float d = std::hypot(
                            static_cast<float>(pos.x - object.pos.x),
                            static_cast<float>(pos.y - object.pos.y));
                        if (d > 0.6f &&
                            !is_town_protected_ally(object.ownerId, unit)) {
                            const float angle = angle_between(pos, object.pos);
                            const float step = (unit == player) ? 0.65f : 1.15f;
                            const Point pull = point_at(pos, angle, step);
                            d2api::teleport_unit(game, unit, pull.x, pull.y);
                        }
                        const bool in_core = (d <= 1.25f);
                        SpellBlueprint arcane{};
                        arcane.type = SpellType::Projectile;
                        arcane.elements = Elements::Arcane;
                        arcane.damageByElement[5] = in_core ? 350.0f : 50.0f;
                        const bool was_alive_unit = !d2api::is_dead(unit);
                        apply_direct_hit(game, player, unit, arcane, 1.0f, true,
                                         tickMs, unit == player,
                                         MagickType::Vortex, true, false, 0.0f,
                                         object.ownerId);
                        if (was_alive_unit && unit != player &&
                            d2api::is_dead(unit)) {
                            object.radius = std::min(10.0f, object.radius + 0.6f);
                            object.ttlSec += 1.5f;
                        }
                    }
                }
                break;
            }
            case shared::WorldObjectKind::StoneWall:
            case shared::WorldObjectKind::IceWall:
            case shared::WorldObjectKind::FireStorm:
            case shared::WorldObjectKind::ColdStorm:
            case shared::WorldObjectKind::LightningStorm:
            case shared::WorldObjectKind::SteamStorm:
            case shared::WorldObjectKind::WaterStorm: {
                const bool is_wall =
                    (object.kind == shared::WorldObjectKind::StoneWall ||
                     object.kind == shared::WorldObjectKind::IceWall);
                if (is_wall) {
                    if (object.detonateArmed) {
                        object.detonateTimerSec -= kTickDt;
                        if (object.detonateTimerSec <= 0.0f) {
                            trigger_wall_explosion(game, player, object, tickMs);
                            break;
                        }
                    }
                    for (auto& pEntry : g_players) {
                        if (pEntry.second.actNo == object.actNo) {
                            enforce_wall_barrier_on_player(game, pEntry.second,
                                                           object);
                        }
                    }
                    constexpr float kWallEnemyRadius = 2.0f;
                    for (void* unit : collect_enemies(player, object.pos,
                                                      kWallEnemyRadius + 0.5f)) {
                        if (d2api::read_u32(unit, d2api::kUnitType) == 0u) continue;
                        Point pos{};
                        if (!d2api::get_position(unit, pos)) continue;
                        if (!g_server_barrier_coll.is_barrier_tile(
                                object.actNo, pos.x, pos.y)) {
                            continue;
                        }
                        if (std::abs(pos.x - object.pos.x) > 1 ||
                            std::abs(pos.y - object.pos.y) > 1) {
                            continue;
                        }
                        const float dx = static_cast<float>(pos.x - object.pos.x);
                        const float dy = static_cast<float>(pos.y - object.pos.y);
                        const float dist = std::sqrt(dx * dx + dy * dy);
                        const float a = dist > 0.01f ? std::atan2(dy, dx) : 0.0f;
                        void* unitRoom = d2api::get_room(unit);
                        const Point pushed = find_open_radial_point(
                            unitRoom, object.pos, a, 1.0f, false, pos);
                        Point landed = pos;
                        if (push_unit_back_safe(game, unit, pushed, pos, landed)) {
                            send_reassign_unit_packet(
                                object.actNo, 1u,
                                d2api::read_u32(unit, d2api::kUnitId), landed,
                                0u, false);
                        }
                    }
                }
                const Elements els = object.spell.elements;
                const bool wall_has_beam =
                    HasElement(els, Elements::Arcane) ||
                    HasElement(els, Elements::Life);
                const bool wall_has_geyser =
                    !wall_has_beam &&
                    (HasElement(els, Elements::Fire) ||
                     HasElement(els, Elements::Cold) ||
                     HasElement(els, Elements::Lightning) ||
                     HasElement(els, Elements::Steam) ||
                     HasElement(els, Elements::Water) ||
                     HasElement(els, Elements::Poison));
                if (object.armDelaySec > 0.0f || (is_wall && !wall_has_geyser)) {
                    break;
                }
                if (object.pulseAccum < kStatusInterval) break;
                object.pulseAccum -= kStatusInterval;
                SpellBlueprint pulse = object.spell;
                pulse.type = SpellType::Projectile;
                if (is_wall) {
                    pulse.damageByElement[0] = 0.0f;
                    pulse.damageByElement[8] = 0.0f;
                    pulse.elements = static_cast<Elements>(
                        static_cast<std::uint16_t>(els) &
                        ~static_cast<std::uint16_t>(Elements::Shield |
                                                    Elements::Earth |
                                                    Elements::Ice));
                }
                const bool has_lightning_wall =
                    is_wall && HasElement(pulse.elements, Elements::Lightning);
                int wall_zaps = 0;
                for (void* unit : collect_living_units(
                         player, object.pos, object.radius, true)) {
                    Point upos{};
                    if (!d2api::get_position(unit, upos)) continue;
                    if (segment_blocked_by_shield(object.pos, upos)) continue;
                    if (has_lightning_wall && wall_zaps < 2) {
                        push_arc(object.pos, upos, tickMs + 180u,
                                 color_for_elements(Elements::Lightning), tickMs,
                                 Elements::Lightning,
                                 shared::LightningArcKind::MicroArc,
                                 shared::kArcFlagTargetHit);
                        ++wall_zaps;
                    }
                    apply_direct_hit(game, player, unit, pulse, 0.35f, true,
                                     tickMs, unit == player, std::nullopt, true,
                                     false, object.overchargeBonus,
                                     object.ownerId);
                }
                if (!has_lightning_wall) {
                    d2api::create_missile(game, player, object.pos,
                                          nova_for_elements(pulse.elements),
                                          kMissileLevel);
                }
                break;
            }
            default:
                break;
        }
    }

    objects.erase(
        std::remove_if(objects.begin(), objects.end(),
                       [](const world::WorldObject& object) {
                           return object.destroyed || object.ttlSec <= 0.0f ||
                                  object.hp <= 0.0f;
                       }),
        objects.end());
    sync_server_barrier_collision();
}

std::uint64_t fnv1a_mix(std::uint64_t h, std::uint64_t v) noexcept {
    for (int i = 0; i < 8; ++i) {
        h ^= (v >> (i * 8)) & 0xFFull;
        h *= 1099511628211ull;
    }
    return h;
}

// Hashes discrete HUD state while ignoring smooth per-tick millisecond decay of
// already-active timers/cooldowns (which the client interpolates locally at
// 60 FPS and the server periodically refreshes at ~6 Hz).
std::uint64_t compute_hud_discrete_hash(const shared::PlayerHudSnapshot& hud,
                                        std::uint32_t tickMs,
                                        bool& outContinuousActive) noexcept {
    std::uint64_t h = 14695981039346656037ull;
    const std::uint64_t flags =
        (hud.hasPlayerPos ? 1ull : 0ull) |
        (hud.aegisBuffActive ? (1ull << 1) : 0ull) |
        (hud.hasteActive ? (1ull << 2) : 0ull) |
        (hud.invisibilityActive ? (1ull << 3) : 0ull) |
        (hud.magickRainActive ? (1ull << 4) : 0ull) |
        (hud.naturalRainActive ? (1ull << 5) : 0ull) |
        (hud.weaponImbued ? (1ull << 6) : 0ull) |
        (hud.channelingActive ? (1ull << 7) : 0ull) |
        (hud.hasTargetVelocity ? (1ull << 8) : 0ull) |
        (hud.overchargeEnabled ? (1ull << 9) : 0ull) |
        (hud.overchargeActive ? (1ull << 10) : 0ull) |
        (hud.drySteamUntilMs != 0u ? (1ull << 11) : 0ull) |
        (hud.castCooldownUntilMs != 0u ? (1ull << 12) : 0ull);
    h = fnv1a_mix(h, flags);
    h = fnv1a_mix(h, static_cast<std::uint64_t>(hud.casterState.statuses));
    h = fnv1a_mix(h, static_cast<std::uint64_t>(hud.selfShieldType) |
                         (static_cast<std::uint64_t>(hud.wardElements) << 8) |
                         (static_cast<std::uint64_t>(hud.weaponElements) << 24) |
                         (static_cast<std::uint64_t>(hud.channelingElements) << 40));
    h = fnv1a_mix(h, static_cast<std::uint64_t>(hud.selfCastElements) |
                         (static_cast<std::uint64_t>(hud.selfCastFlashUntilMs) << 16) |
                         (static_cast<std::uint64_t>(hud.zapFlashUntilMs) << 48));
    h = fnv1a_mix(h, static_cast<std::uint64_t>(hud.overchargeFlashUntilMs) |
                         (static_cast<std::uint64_t>(hud.castCooldownStartMs) << 32));
    h = fnv1a_mix(h, static_cast<std::uint64_t>(hud.castCooldownUntilMs));
    const std::uint32_t shieldRatioBin =
        (hud.shieldMaxHp > 0.0f && hud.shieldHp > 0.0f)
            ? static_cast<std::uint32_t>(
                  std::clamp(hud.shieldHp / hud.shieldMaxHp, 0.0f, 1.0f) * 50.0f)
            : 0u;
    const std::uint32_t ocBin = static_cast<std::uint32_t>(
        std::clamp(hud.overchargeBonusPct, 0.0f, 500.0f));
    const std::uint32_t msBin = static_cast<std::uint32_t>(
        std::clamp(hud.manaShieldAbsorbPct, 0.0f, 100.0f));
    const std::uint32_t burnBin = static_cast<std::uint32_t>(
        std::clamp(hud.casterState.burningMagnitude, 0.0f, 20.0f) * 2.0f);
    h = fnv1a_mix(h, static_cast<std::uint64_t>(shieldRatioBin) |
                         (static_cast<std::uint64_t>(ocBin) << 16) |
                         (static_cast<std::uint64_t>(msBin) << 32) |
                         (static_cast<std::uint64_t>(burnBin) << 48));
    h = fnv1a_mix(h, static_cast<std::uint64_t>(
                         static_cast<std::uint32_t>(hud.targetVelocityPercent)));
    const std::int32_t qx = hud.hasteActive ? hud.playerX : (hud.playerX >> 1);
    const std::int32_t qy = hud.hasteActive ? hud.playerY : (hud.playerY >> 1);
    h = fnv1a_mix(h, static_cast<std::uint64_t>(static_cast<std::uint32_t>(qx)) |
                         (static_cast<std::uint64_t>(
                              static_cast<std::uint32_t>(qy))
                          << 32));
    bool anyMagickCd = false;
    for (std::size_t i = 0; i < hud.magickCooldownUntilMs.size(); ++i) {
        const std::uint32_t until = hud.magickCooldownUntilMs[i];
        if (until != 0u && static_cast<std::int32_t>(until - tickMs) > 0) {
            anyMagickCd = true;
            h = fnv1a_mix(h, (static_cast<std::uint64_t>(i) << 32) | until);
        }
    }
    outContinuousActive = hud.shieldHp > 0.0f || hud.wardTimerSec > 0.0f ||
                          hud.hasteActive || hud.magickRainActive ||
                          hud.castCooldownUntilMs != 0u || anyMagickCd;
    return h;
}

bool point_within_range(const Point& a, const Point& b, float maxDist) noexcept {
    const float dx = static_cast<float>(a.x - b.x);
    const float dy = static_cast<float>(a.y - b.y);
    return (dx * dx + dy * dy) <= maxDist * maxDist;
}

void publish_client_state(PlayerSession& session, std::uint32_t tickMs) {
    void* player = session.pPlayer;
    if (player == nullptr) return;
    const std::uint32_t player_id = session.unitId;
    const std::uint32_t client_id = session.clientId;
    const std::uint8_t act_no = session.actNo;
    const Point origin = session.pos;
    const bool has_origin = session.hasPos;

    // 1. Upgrades (sent only on join/level/gear/allocation/respec).
    shared::UpgradeSnapshot up_snap{};
    bool req_save = false;
    if (upgrades::pop_snapshot_if_dirty(player_id, up_snap, req_save,
                                        session.forceFullSync)) {
        (void)net::server_send_packet(
            client_id, net::encode_s2c_upgrade_state(up_snap, req_save));
    }

    // 2. Player HUD snapshot (sent immediately on change, or 12-tick heartbeat).
    const std::uint64_t player_key = world::make_unit_key(0u, player_id);
    world::UnitMagickaState& state = world::get_unit_state(player_key);
    const ActWeatherState& act_weather = weather_for_act(act_no);

    shared::PlayerHudSnapshot hud{};
    hud.casterState = state.caster;
    hud.selfShieldType = state.selfShieldType;
    hud.shieldHp = state.shieldHp;
    hud.shieldMaxHp = state.shieldMaxHp;
    hud.wardElements = state.wardElements;
    hud.aegisBuffActive = (state.aegisBuffTimerSec > 0.0f);
    hud.wardTimerSec = state.wardTimerSec;
    hud.wardMaxTimerSec = state.wardMaxTimerSec;
    hud.hasteActive = state.hasteActive;
    hud.hasteTimerSec = state.hasteTimerSec;
    hud.invisibilityActive = state.invisibilityActive;
    hud.magickRainActive =
        act_weather.magickRainSec > 0.0f || act_weather.thunderstormSec > 0.0f;
    hud.magickRainTimerSec = act_weather.magickRainSec;
    hud.naturalRainActive = session.input.d2WeatherRaining;
    hud.weaponImbued = state.weaponImbued;
    hud.weaponElements = state.imbuedSpell.elements;
    hud.channelingActive = session.channel.active &&
                           !(session.channel.isLightning &&
                             session.channel.stopRequested);
    hud.channelingElements = session.channel.spell.elements;
    hud.zapFlashUntilMs = state.zapFlashUntilMs;
    hud.drySteamUntilMs =
        (state.drySteamUntilMs != 0u &&
         static_cast<std::int32_t>(state.drySteamUntilMs - tickMs) > 0)
            ? state.drySteamUntilMs
            : 0u;
    hud.selfCastFlashUntilMs = state.selfCastFlashUntilMs;
    hud.selfCastElements = state.selfCastElements;
    hud.playerX = origin.x;
    hud.playerY = origin.y;
    hud.hasPlayerPos = has_origin;
    std::int32_t target_vel = 0;
    hud.hasTargetVelocity =
        world::get_last_target_velocity(player_id, target_vel);
    hud.targetVelocityPercent = target_vel;

    std::int32_t curMana = 0;
    std::int32_t maxMana = 0;
    d2api::get_mana(player, curMana, maxMana);
    const float curManaFloat =
        static_cast<float>(std::max<std::int32_t>(0, curMana)) / 256.0f;
    const bool overcharge_enabled = session.input.overchargeEnabled;
    hud.overchargeEnabled = overcharge_enabled;
    if (!overcharge_enabled) {
        session.overchargeFlashUntilMs = 0u;
        hud.overchargeActive = false;
        hud.overchargeBonusPct = 0.0f;
        hud.overchargeFlashUntilMs = 0u;
        hud.manaShieldAbsorbPct = 0.0f;
    } else {
        const UpgradeProfile hudProfile = upgrades::profile_for(player_id);
        const GearCombatStats hudGear = upgrades::gear_for(player_id);
        const float refCost = ::magicka::OverchargeManaCost(
            hudProfile,
            static_cast<std::uint8_t>(d2api::get_unit_level(player)), 1u,
            ::magicka::ManaSpendKind::DirectCast);
        const float liveFactor =
            ::magicka::OverchargeSpendFraction(curManaFloat, refCost);
        const float bonusPct =
            ::magicka::OverchargeBonus(hudProfile, hudGear) * liveFactor * 100.0f;
        const bool hasOverchargeMana =
            curManaFloat >= std::max(1.0f, refCost * 0.25f);
        hud.overchargeActive = hasOverchargeMana && bonusPct >= 1.0f;
        hud.overchargeBonusPct = bonusPct;
        hud.overchargeFlashUntilMs =
            is_cd_active(session.overchargeFlashUntilMs, tickMs)
                ? session.overchargeFlashUntilMs
                : 0u;
        hud.manaShieldAbsorbPct =
            (state.shieldHp > 0.0f && curManaFloat >= 1.0f)
                ? ::magicka::ManaShieldAbsorbRatio(hudProfile) * 100.0f
                : 0.0f;
    }
    hud.castCooldownStartMs =
        is_cd_active(session.castCdUntilMs, tickMs) ? session.castCdStartMs : 0u;
    hud.castCooldownUntilMs =
        is_cd_active(session.castCdUntilMs, tickMs) ? session.castCdUntilMs : 0u;
    for (std::size_t i = 0; i < hud.magickCooldownUntilMs.size(); ++i) {
        hud.magickCooldownUntilMs[i] =
            is_cd_active(session.magickCdUntilMs[i], tickMs)
                ? session.magickCdUntilMs[i]
                : 0u;
    }

    bool continuousHud = false;
    const std::uint64_t hudHash =
        compute_hud_discrete_hash(hud, tickMs, continuousHud);
    const bool hudChanged = (hudHash != session.lastHudHash);
    const std::uint32_t refreshTicks = continuousHud ? 4u : 12u;
    if (session.forceFullSync || hudChanged ||
        (g_tick_sequence - session.lastHudSentTick) >= refreshTicks) {
        (void)net::server_send_packet(
            client_id, net::encode_s2c_hud_state(hud, tickMs));
        session.lastHudHash = hudHash;
        session.lastHudSentTick = g_tick_sequence;
    }

    // 3. World objects (Act-filtered, distance-culled, 12.5 Hz when non-empty,
    //    plus immediate 0-tick push whenever solid barrier geometry changes).
    if (has_origin) {
        constexpr float kVfxCullRadius = 65.0f;
        const auto world_vis = world::build_world_object_visuals(
            tickMs, act_no, origin, kVfxCullRadius);
        const bool non_empty = !world_vis.empty();
        std::uint64_t barrierSig = 14695981039346656037ull;
        for (const auto& o : world_vis) {
            if (o.kind == shared::WorldObjectKind::GreasePuddle) {
                const std::uint64_t ignited =
                    HasElement(o.elements, Elements::Fire) ? 1ull : 0ull;
                barrierSig = fnv1a_mix(
                    barrierSig,
                    0x4752ull |
                        (static_cast<std::uint64_t>(static_cast<std::uint32_t>(o.x))
                         << 16) |
                        (ignited << 48));
                barrierSig = fnv1a_mix(
                    barrierSig,
                    static_cast<std::uint64_t>(static_cast<std::uint32_t>(o.y)));
                continue;
            }
            if (!shared::is_solid_barrier_kind(o.kind)) continue;
            barrierSig = fnv1a_mix(
                barrierSig,
                static_cast<std::uint64_t>(static_cast<std::uint8_t>(o.kind)) |
                    (static_cast<std::uint64_t>(static_cast<std::uint32_t>(o.x))
                     << 8) |
                    (static_cast<std::uint64_t>(static_cast<std::uint16_t>(o.dirX))
                     << 40));
            barrierSig = fnv1a_mix(
                barrierSig,
                static_cast<std::uint64_t>(static_cast<std::uint32_t>(o.y)) |
                    (static_cast<std::uint64_t>(static_cast<std::uint16_t>(o.dirY))
                     << 32) |
                    (static_cast<std::uint64_t>(
                         static_cast<std::uint16_t>(std::lround(o.radius * 10.0f)))
                     << 48));
        }
        const bool barriersChanged = (barrierSig != session.lastBarrierSig);
        if (session.forceFullSync || barriersChanged ||
            (non_empty && (g_tick_sequence - session.lastWorldSentTick) >= 2u) ||
            (non_empty != session.hadNonEmptyWorld)) {
            ++session.worldSeq;
            const auto pkts = net::encode_s2c_world_snapshots(
                world_vis, tickMs, session.worldSeq);
            for (const auto& pkt : pkts) {
                (void)net::server_send_packet(client_id, pkt);
            }
            session.hadNonEmptyWorld = non_empty;
            session.lastBarrierSig = barrierSig;
            session.lastWorldSentTick = g_tick_sequence;
        }

        // 4. Active beams (every tick while non-empty, plus 1 clear packet).
        std::vector<shared::ActiveBeamVisual> visible_beams;
        for (const auto& tb : g_last_beam_visuals) {
            if (tb.actNo != act_no) continue;
            const Point s{tb.beam.startX, tb.beam.startY};
            const Point e{tb.beam.endX, tb.beam.endY};
            if (point_within_range(origin, s, kVfxCullRadius) ||
                point_within_range(origin, e, kVfxCullRadius)) {
                visible_beams.push_back(tb.beam);
            }
        }
        const bool has_beams = !visible_beams.empty();
        if (has_beams || session.hadNonEmptyBeams || session.forceFullSync) {
            (void)net::server_send_packet(
                client_id, net::encode_s2c_beams_snapshot(visible_beams, tickMs));
            session.hadNonEmptyBeams = has_beams;
        }

        // 5. One-shot delta LightningArc & CastEffect events from THIS tick.
        if (!g_tick_new_arcs.empty()) {
            std::vector<shared::LightningArcVisual> local_arcs;
            for (const auto& ta : g_tick_new_arcs) {
                if (ta.actNo != act_no) continue;
                const Point s{ta.arc.startX, ta.arc.startY};
                const Point e{ta.arc.endX, ta.arc.endY};
                if (point_within_range(origin, s, kVfxCullRadius) ||
                    point_within_range(origin, e, kVfxCullRadius)) {
                    local_arcs.push_back(ta.arc);
                }
            }
            for (const auto& pkt : net::encode_s2c_arc_events(local_arcs, tickMs)) {
                (void)net::server_send_packet(client_id, pkt);
            }
        }
        if (!g_tick_new_cast_effects.empty()) {
            std::vector<shared::CastEffectVisual> local_fx;
            for (const auto& tfx : g_tick_new_cast_effects) {
                if (tfx.actNo != act_no) continue;
                const Point s{tfx.effect.startX, tfx.effect.startY};
                const Point e{tfx.effect.endX, tfx.effect.endY};
                if (point_within_range(origin, s, kVfxCullRadius) ||
                    point_within_range(origin, e, kVfxCullRadius)) {
                    local_fx.push_back(tfx.effect);
                }
            }
            for (const auto& pkt :
                 net::encode_s2c_cast_effect_events(local_fx, tickMs)) {
                (void)net::server_send_packet(client_id, pkt);
            }
        }

        // 6. Visible non-local unit statuses (other players + monsters, 12.5 Hz).
        if (session.forceFullSync ||
            (g_tick_sequence - session.lastStatusSentTick) >= 2u) {
            constexpr float kMonsterStatusRadius = 35.0f;
            constexpr float kAllyStatusRadius = 48.0f;
            std::vector<shared::UnitStatusVisual> unit_statuses;

            // Other connected players first so allies never get dropped by cap.
            for (const auto& otherEntry : g_players) {
                const PlayerSession& other = otherEntry.second;
                if (other.unitId == player_id || other.actNo != act_no ||
                    other.pPlayer == nullptr || !other.hasPos ||
                    d2api::is_dead(other.pPlayer)) {
                    continue;
                }
                if (!point_within_range(origin, other.pos, kAllyStatusRadius)) {
                    continue;
                }
                const world::UnitMagickaState* ust = world::find_unit_state(
                    world::make_unit_key(0u, other.unitId));
                if (ust == nullptr) continue;
                const bool has_steam =
                    ust->drySteamUntilMs != 0u &&
                    static_cast<std::int32_t>(ust->drySteamUntilMs - tickMs) > 0;
                const bool has_defense = ust->wardElements != Elements::None ||
                                         ust->shieldHp > 0.0f;
                if (ust->caster.statuses == StatusEffects::None && !has_steam &&
                    !has_defense && !ust->hasteActive) {
                    continue;
                }
                shared::UnitStatusVisual vis{};
                vis.x = other.pos.x;
                vis.y = other.pos.y;
                vis.unitId = other.unitId;
                vis.unitType = 0u;
                vis.statuses = ust->caster.statuses;
                vis.drySteamUntilMs = has_steam ? ust->drySteamUntilMs : 0u;
                vis.burningMagnitude = ust->caster.burningMagnitude;
                vis.wardElements = ust->wardElements;
                vis.wardSuppressed = ust->wardSuppressedSec > 0.0f;
                vis.hasteActive = ust->hasteActive;
                vis.shieldType = ust->selfShieldType;
                vis.shieldHpRatio =
                    (ust->shieldMaxHp > 0.0f && ust->shieldHp > 0.0f)
                        ? std::clamp(ust->shieldHp / ust->shieldMaxHp, 0.0f, 1.0f)
                        : 0.0f;
                unit_statuses.push_back(vis);
            }

            // Nearby monsters/NPCs.
            for (const auto& entry : world::all_unit_states()) {
                if (unit_statuses.size() >= shared::CastBridge::kUnitStatusCapacity) {
                    break;
                }
                const std::uint64_t unit_key = entry.first;
                if (world::unit_key_type(unit_key) != 1u) continue;
                const world::UnitMagickaState& ust = entry.second;
                if (ust.lastActNo != act_no) continue;
                const bool has_steam =
                    ust.drySteamUntilMs != 0u &&
                    static_cast<std::int32_t>(ust.drySteamUntilMs - tickMs) > 0;
                const bool has_defense = ust.wardElements != Elements::None ||
                                         ust.shieldHp > 0.0f;
                if (ust.caster.statuses == StatusEffects::None && !has_steam &&
                    !has_defense) {
                    continue;
                }
                auto it = g_unit_ptr_cache.find(unit_key);
                if (it == g_unit_ptr_cache.end() || it->second == nullptr) continue;
                void* unit = it->second;
                if (d2api::is_dead(unit)) continue;
                Point upos{};
                if (!d2api::get_position(unit, upos)) continue;
                if (!point_within_range(origin, upos, kMonsterStatusRadius)) {
                    continue;
                }
                shared::UnitStatusVisual vis{};
                vis.x = upos.x;
                vis.y = upos.y;
                vis.unitId = world::unit_key_id(unit_key);
                vis.unitType = 1u;
                vis.statuses = ust.caster.statuses;
                vis.drySteamUntilMs = has_steam ? ust.drySteamUntilMs : 0u;
                vis.burningMagnitude = ust.caster.burningMagnitude;
                vis.wardElements = ust.wardElements;
                vis.wardSuppressed = ust.wardSuppressedSec > 0.0f;
                vis.shieldType = ust.selfShieldType;
                vis.shieldHpRatio =
                    (ust.shieldMaxHp > 0.0f && ust.shieldHp > 0.0f)
                        ? std::clamp(ust.shieldHp / ust.shieldMaxHp, 0.0f, 1.0f)
                        : 0.0f;
                unit_statuses.push_back(vis);
            }

            const bool has_statuses = !unit_statuses.empty();
            if (has_statuses || session.hadNonEmptyStatuses ||
                session.forceFullSync) {
                ++session.statusSeq;
                const auto pkts = net::encode_s2c_unit_statuses(
                    unit_statuses, tickMs, session.statusSeq);
                for (const auto& pkt : pkts) {
                    (void)net::server_send_packet(client_id, pkt);
                }
                session.hadNonEmptyStatuses = has_statuses;
            }
            session.lastStatusSentTick = g_tick_sequence;
        }
    }

    // 7. Sounds (personal + nearby world sounds, deduplicated per tick).
    std::vector<shared::SoundEvent> sounds;
    sounds.swap(session.pendingSounds);
    constexpr float kSoundRadius = 45.0f;
    for (const auto& ws : g_tick_world_sounds) {
        if (ws.actNo != act_no) continue;
        if (has_origin && ws.hasPos &&
            !point_within_range(origin, ws.pos, kSoundRadius)) {
            continue;
        }
        bool dup = false;
        for (const auto& existing : sounds) {
            if (existing.soundId == ws.soundId) {
                dup = true;
                break;
            }
        }
        if (!dup && sounds.size() < shared::CastBridge::kSoundCapacity) {
            sounds.push_back(shared::SoundEvent{ws.soundId, true});
        }
    }
    if (!sounds.empty()) {
        (void)net::server_send_packet(client_id, net::encode_s2c_sounds(sounds));
    }

    session.forceFullSync = false;
}

void clear_player_state_on_death(PlayerSession& session) {
    const std::uint32_t player_id = session.unitId;
    world::get_unit_state(world::make_unit_key(0u, player_id)) =
        world::UnitMagickaState{};
    session.channel = ChannelState{};
    g_lightning_bursts.erase(
        std::remove_if(g_lightning_bursts.begin(), g_lightning_bursts.end(),
                       [player_id](const LightningBurstState& b) {
                           return b.ownerPlayerId == player_id;
                       }),
        g_lightning_bursts.end());
    g_pending_impacts.erase(
        std::remove_if(g_pending_impacts.begin(), g_pending_impacts.end(),
                       [player_id](const PendingImpact& p) {
                           return p.ownerPlayerId == player_id;
                       }),
        g_pending_impacts.end());
    session.hasPrevPos = false;
    session.castCdStartMs = 0u;
    session.castCdUntilMs = 0u;
    session.boostCdUntilMs = 0u;
    session.overchargeFlashUntilMs = 0u;
    world::revert_player_speed(session.pPlayer, player_id);
}

// ------------------------------------------------------------- entry points

void on_tick(const ServerTickContext& context) {
    if (context.pGame == nullptr || context.clients.empty()) return;
    ensure_damage_hook_installed();
    g_last_game = context.pGame;

    // 1. Reconcile active players with context.clients; clean up leavers.
    std::vector<std::uint64_t> active_player_keys;
    active_player_keys.reserve(context.clients.size());
    for (const auto& c : context.clients) {
        active_player_keys.push_back(world::make_unit_key(0u, c.unitId));
    }
    for (auto it = g_players.begin(); it != g_players.end();) {
        const std::uint64_t key = world::make_unit_key(0u, it->first);
        if (std::find(active_player_keys.begin(), active_player_keys.end(),
                      key) == active_player_keys.end()) {
            const std::uint32_t leaver_id = it->first;
            g_lightning_bursts.erase(
                std::remove_if(g_lightning_bursts.begin(),
                               g_lightning_bursts.end(),
                               [leaver_id](const LightningBurstState& b) {
                                   return b.ownerPlayerId == leaver_id;
                               }),
                g_lightning_bursts.end());
            std::vector<std::uint32_t> leaver_hit_groups;
            for (const PendingImpact& p : g_pending_impacts) {
                if (p.ownerPlayerId == leaver_id && p.hitGroupId != 0u) {
                    leaver_hit_groups.push_back(p.hitGroupId);
                }
            }
            g_pending_impacts.erase(
                std::remove_if(g_pending_impacts.begin(),
                               g_pending_impacts.end(),
                               [leaver_id](const PendingImpact& p) {
                                   return p.ownerPlayerId == leaver_id;
                               }),
                g_pending_impacts.end());
            for (std::uint32_t gid : leaver_hit_groups) {
                g_impact_hit_groups.erase(gid);
            }
            world::clear_player_speed_tracking(leaver_id);
            upgrades::remove_player(leaver_id);
            net::server_remove_player_inbox(leaver_id);
            it = g_players.erase(it);
        } else {
            ++it;
        }
    }

    // 2. Refresh each connected player's session & drain C2S inbox commands.
    for (const auto& client : context.clients) {
        if (client.pPlayer == nullptr || client.unitId == 0u) continue;
        PlayerSession& sess = g_players[client.unitId];
        const bool act_changed =
            (sess.unitId == client.unitId && sess.actNo != client.actNo);
        sess.unitId = client.unitId;
        sess.clientId = client.clientId;
        sess.pPlayer = client.pPlayer;
        sess.actNo = client.actNo;
        sess.hasPos = d2api::get_position(client.pPlayer, sess.pos);
        if (act_changed) {
            sess.hasPrevPos = false;
            sess.channel.active = false;
            sess.forceFullSync = true;
        }

        const std::uint64_t pkey = world::make_unit_key(0u, client.unitId);
        world::UnitMagickaState& pst = world::get_unit_state(pkey);
        pst.lastActNo = client.actNo;
        pst.lastSeenTickSeq = g_tick_sequence;

        net::ServerPlayerInbox inbox{};
        if (net::server_drain_player_inbox(context.pGame, client.unitId, inbox)) {
            if (inbox.hasProfileHello) {
                upgrades::apply_client_hello(client.unitId, client.pPlayer,
                                             inbox.helloProfile,
                                             context.gameFrame);
                sess.forceFullSync = true;
            }
            if (inbox.hasInput) {
                sess.input = inbox.input;
                pst.overchargeEnabled = sess.input.overchargeEnabled;
            }
            if (inbox.stopChannel && sess.channel.active) {
                if (sess.channel.isLightning &&
                    sess.channel.elapsedSec < sess.channel.minDurationSec) {
                    sess.channel.stopRequested = true;
                } else {
                    ActiveCasterScope scope(sess.unitId, sess.actNo, sess.pos,
                                            sess.hasPos);
                    const SpellType cd_type = sess.channel.isLightning
                                                  ? SpellType::Spray
                                                  : sess.channel.spell.type;
                    sess.channel.active = false;
                    start_cast_cd(::magicka::SpellCastCooldownMs(
                                      cd_type, CastType::Force,
                                      current_gear_stats()),
                                  context.tickMs);
                }
            }
            upgrades::ensure_loaded_and_sync(client.unitId, client.pPlayer,
                                             context.gameFrame);
            if (!d2api::is_dead(client.pPlayer) && sess.hasPos) {
                for (std::size_t i = 0; i < inbox.commands.size() && i < 8u; ++i) {
                    if (d2api::is_dead(client.pPlayer)) break;
                    if (!d2api::get_position(client.pPlayer, sess.pos)) break;
                    ActiveCasterScope scope(sess.unitId, sess.actNo, sess.pos,
                                            true);
                    handle_command(context.pGame, client.pPlayer, sess,
                                   sess.pos, inbox.commands[i], context.tickMs);
                }
            }
        } else {
            upgrades::ensure_loaded_and_sync(client.unitId, client.pPlayer,
                                             context.gameFrame);
        }
        pst.overchargeEnabled = sess.input.overchargeEnabled;
    }

    ++g_tick_sequence;
    if (g_tick_sequence % 25u == 0u) {
        world::prune_stale_unit_states(active_player_keys, g_tick_sequence);
    }

    // 3. Advance authoritative world simulation once per D2 server frame (25 Hz).
    if (context.gameFrame != g_last_frame) {
        g_last_frame = context.gameFrame;

        g_unit_ptr_cache.clear();
        for (const auto& client : context.clients) {
            if (client.pPlayer == nullptr) continue;
            const std::uint64_t pkey = world::make_unit_key(0u, client.unitId);
            g_unit_ptr_cache[pkey] = client.pPlayer;
            if (d2api::is_dead(client.pPlayer)) {
                if (PlayerSession* sess = find_session(client.unitId)) {
                    clear_player_state_on_death(*sess);
                }
                continue;
            }
            visit_room_units(client.pPlayer, [&](void* unit) {
                const std::uint32_t type = d2api::read_u32(unit, d2api::kUnitType);
                if (type > 1u) return true;
                const std::uint32_t id = d2api::read_u32(unit, d2api::kUnitId);
                const std::uint64_t ukey = world::make_unit_key(
                    static_cast<std::uint8_t>(type), id);
                g_unit_ptr_cache[ukey] = unit;
                if (type == 1u) {
                    if (auto* existing = world::find_unit_state(ukey)) {
                        existing->lastSeenTickSeq = g_tick_sequence;
                        existing->lastActNo = client.actNo;
                    }
                    const auto m_info = d2api::read_monster_tactics(unit);
                    if (m_info.IsElite() || m_info.IsRegenBrute()) {
                        auto& ust = world::get_unit_state(ukey);
                        ust.lastSeenTickSeq = g_tick_sequence;
                        ust.lastActNo = client.actNo;
                        ensure_enemy_defenses(unit, ust, m_info);
                    }
                }
                return true;
            });
        }

        tick_unit_states(context.pGame, context.tickMs);

        for (auto& entry : g_players) {
            PlayerSession& sess = entry.second;
            if (sess.pPlayer != nullptr && !d2api::is_dead(sess.pPlayer)) {
                world::update_player_speed(sess.pPlayer, sess.unitId,
                                           sess.input.queueCount);
            }
        }

        g_last_beam_visuals.clear();
        tick_world_objects(context.pGame, context.tickMs);

        // Refresh post-barrier positions for all living players & nearby mobs.
        g_prev_unit_pos.clear();
        for (auto& entry : g_players) {
            PlayerSession& sess = entry.second;
            if (sess.pPlayer == nullptr || d2api::is_dead(sess.pPlayer)) continue;
            sess.hasPos = d2api::get_position(sess.pPlayer, sess.pos);
            if (sess.hasPos && !sess.barrierFailedThisTick) {
                sess.prevPos = sess.pos;
                sess.hasPrevPos = true;
            }
            visit_room_units(sess.pPlayer, [&](void* unit) {
                if (d2api::read_u32(unit, d2api::kUnitType) != 1u) return true;
                Point upos{};
                if (d2api::get_position(unit, upos)) {
                    g_prev_unit_pos[world::make_unit_key(
                        1u, d2api::read_u32(unit, d2api::kUnitId))] = upos;
                }
                return true;
            });
        }

        tick_weather_all(context.pGame, context.tickMs);

        for (auto& entry : g_players) {
            PlayerSession& sess = entry.second;
            if (sess.pPlayer == nullptr || !sess.hasPos ||
                d2api::is_dead(sess.pPlayer)) {
                continue;
            }
            if (sess.channel.active) {
                ActiveCasterScope scope(sess.unitId, sess.actNo, sess.pos, true);
                tick_channel(context.pGame, sess.pPlayer, sess, sess.pos,
                             sess.input, context.tickMs);
            }
        }

        tick_lightning_bursts(context.pGame, context.tickMs);
        tick_pending_impacts(context.pGame, context.tickMs);
    }

    // 4. Broadcast tailored S2C snapshots & delta events to every client.
    for (const auto& client : context.clients) {
        if (PlayerSession* sess = find_session(client.unitId)) {
            publish_client_state(*sess, context.tickMs);
        }
    }

    g_tick_new_arcs.clear();
    g_tick_new_cast_effects.clear();
    g_tick_world_sounds.clear();
}

void on_reset() {
    world::clear_all_states();

    g_players.clear();
    g_act_weather = std::array<ActWeatherState, 5>{};
    g_lightning_bursts.clear();
    g_pending_impacts.clear();
    g_impact_hit_groups.clear();
    g_tick_new_arcs.clear();
    g_tick_new_cast_effects.clear();
    g_tick_world_sounds.clear();
    g_last_beam_visuals.clear();
    g_unit_ptr_cache.clear();
    g_prev_unit_pos.clear();
    g_server_barrier_coll.clear_tracking_only();
    g_tick_sequence = 0u;
    g_active_player_id = 0u;
    g_active_act_no = 0u;
    g_active_has_origin = false;
    g_effect_seed = 1u;

    g_last_game = nullptr;
    g_last_frame = 0xFFFFFFFFu;

    net::server_clear_all_inboxes();
    upgrades::on_reset();
}

} // namespace

// ---------------------------------------------------------------- exports

void register_spell_executor() {
    world::set_sound_callback(&play_personal_sound);
    ServerSpellCallbacks callbacks{};
    callbacks.on_tick = &on_tick;
    callbacks.on_reset = &on_reset;
    register_spell_callbacks(callbacks);
}

void reset_spell_executor() {
    on_reset();
}

} // namespace magicka::server
