#pragma once

#include "core/magicka_core.hpp"

#include <array>
#include <cstdint>

namespace magicka {
namespace tactics {

constexpr std::uint8_t kMonFlagUndead = 0x01;
constexpr std::uint8_t kMonFlagHighUndead = 0x02;
constexpr std::uint8_t kMonFlagDemon = 0x04;
constexpr std::uint8_t kMonFlagBoss = 0x08;
constexpr std::uint8_t kMonFlagWaterDweller = 0x10;
constexpr std::uint8_t kMonFlagArmoredType = 0x20;
constexpr std::uint8_t kMonFlagRegenBrute = 0x40;

constexpr std::uint8_t kEnchantExtraStrong = 5;
constexpr std::uint8_t kEnchantMagicResistant = 8;
constexpr std::uint8_t kEnchantFire = 9;
constexpr std::uint8_t kEnchantLightning = 17;
constexpr std::uint8_t kEnchantCold = 18;
constexpr std::uint8_t kEnchantSpectralHit = 27;
constexpr std::uint8_t kEnchantStoneSkin = 28;
constexpr std::uint8_t kEnchantGhostly = 36;
constexpr std::uint8_t kEnchantPossessed = 38;

struct MonsterTacticsInfo {
    std::uint8_t monFlags = 0;
    bool isChampion = false;
    bool isUnique = false;
    bool isMinion = false;
    std::array<std::uint8_t, 9> enchants{};

    bool IsUndead() const noexcept;
    bool IsHighUndead() const noexcept;
    bool IsBoss() const noexcept;
    bool IsElite() const noexcept;
    bool IsWaterDweller() const noexcept;
    bool IsArmoredType() const noexcept;
    bool IsRegenBrute() const noexcept;
    bool HasEnchant(std::uint8_t id) const noexcept;
};

struct SteamDamageSplit {
    float fireDamage = 0.0f;
    float magicDamage = 0.0f;
};

SteamDamageSplit EvaluateSteamSplit(float steamRawDamage) noexcept;

struct UndeadDamageResult {
    float undeadLifeDamage = 0.0f;
    float healLivingAmount = 0.0f;
    float arcaneDamage = 0.0f;
    float undeadArcaneHeal = 0.0f;
};

UndeadDamageResult EvaluateUndeadModifiers(const MonsterTacticsInfo& info,
                                           float lifeRawAmount,
                                           float arcaneRawDamage) noexcept;

struct EliteDefensePlan {
    Elements wardElements = Elements::None;
    ShieldSubtype shieldType = ShieldSubtype::None;
    float shieldMaxHp = 0.0f;
};

EliteDefensePlan ComputeEliteInitialDefenses(const MonsterTacticsInfo& info,
                                             float monsterMaxHp) noexcept;

struct EnemyDamagePacket {
    float phys = 0.0f;
    float fire = 0.0f;
    float burn = 0.0f;
    float ltng = 0.0f;
    float mag = 0.0f;
    float cold = 0.0f;
    float pois = 0.0f;
};

struct EnemyDefenseState {
    Elements wardElements = Elements::None;
    bool wardSuppressed = false;
    ShieldSubtype shieldType = ShieldSubtype::None;
    float shieldHp = 0.0f;
    float shieldMaxHp = 0.0f;
    bool targetFrozen = false;
};

struct EnemyDefenseOutcome {
    bool wardResisted = false;
    bool wardCountered = false;
    bool armorAbsorbed = false;
    bool lightningBypassed = false;
    bool shieldBroken = false;
};

EnemyDefenseOutcome ApplyEnemyWardAndArmor(EnemyDamagePacket& dmg,
                                         EnemyDefenseState& def) noexcept;

struct IncomingPlayerHit {
    float phys = 0.0f;
    float fire = 0.0f;
    float burn = 0.0f;
    float cold = 0.0f;
    float ltng = 0.0f;
    float pois = 0.0f;
    int coldLen = 0;
    int poisLen = 0;
    int burnLen = 0;
    std::uint8_t attackerFlags = 0;
    float playerMaxHp = 100.0f;
    bool fullyBlocked = false;
    Elements playerWardElements = Elements::None;
};

StatusEffects DetermineIncomingPlayerStatus(const IncomingPlayerHit& hit) noexcept;

float EvaluateMonsterRegenPerSec(const MonsterTacticsInfo& info,
                                 bool isBurning,
                                 float maxHp) noexcept;

} // namespace tactics
} // namespace magicka
