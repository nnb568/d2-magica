#pragma once

#include "core/magicka_core.hpp"

#include <array>
#include <cstdint>
#include <string>

namespace magicka {

enum class ElementSkill : std::uint8_t { Fire = 0, Cold, Lightning, Earth, Arcane, Water, Life, Shield, Count };
enum class FormSkill : std::uint8_t { Beam = 0, Projectile, Spray, Lightning, Area, Weapon, Count };
enum class ArcanumPassive : std::uint8_t {
    ElementalConvergence = 0, CatalystMastery, SwiftInvocation, AegisReflex,
    GrimoireSavant, ArcaneChanneling, Count
};
enum class UpgradeCategory : std::uint8_t { Element = 0, Form, Magick, Arcanum };
enum class ManaSpendKind : std::uint8_t {
    DirectCast = 0, ChannelTick, SelfHeal, SelfShield, ShieldBoost, PersonalShieldTick
};

constexpr std::size_t kElementSkillCount = 8;
constexpr std::size_t kFormSkillCount = 6;
constexpr std::size_t kArcanumPassiveCount = 6;
constexpr std::size_t kMagickCount = 34;
constexpr std::uint8_t kMaxElementRank = 10;
constexpr std::uint8_t kMaxFormRank = 10;
constexpr std::uint8_t kMaxPassiveRank = 5;

struct UpgradeProfile {
    std::array<std::uint8_t, kElementSkillCount> elementRanks{};
    std::array<std::uint8_t, kFormSkillCount> formRanks{};
    std::array<std::uint8_t, kArcanumPassiveCount> passiveRanks{};
    std::uint64_t unlockedMagicksMask = 0;
};

struct GearCombatStats {
    std::int32_t allSkills = 0, fireSkills = 0, ltngSkills = 0, coldSkills = 0;
    std::int32_t fcr = 0, maxMana = 0, strength = 0, dexterity = 0;
    std::int32_t fireMasteryPct = 0, ltngMasteryPct = 0, coldMasteryPct = 0, poisMasteryPct = 0;
    std::int32_t firePiercePct = 0, ltngPiercePct = 0, coldPiercePct = 0, poisPiercePct = 0;
};

std::uint32_t TotalSpentPoints(const UpgradeProfile& profile) noexcept;
bool IsMagickUnlocked(const UpgradeProfile& profile, MagickType type) noexcept;
bool IsMagickImplemented(MagickType type) noexcept;
std::uint8_t MagickRequiredLevel(MagickType type) noexcept;
std::uint8_t ArcanumRequiredLevel(ArcanumPassive passive) noexcept;

const char* ElementSkillName(ElementSkill skill) noexcept;
char ElementSkillKey(ElementSkill skill) noexcept;
const char* FormSkillName(FormSkill skill) noexcept;
const char* ArcanumPassiveName(ArcanumPassive passive) noexcept;
const char* MagickRecipeKeys(MagickType type) noexcept;

bool CanAllocateUpgrade(const UpgradeProfile& profile, UpgradeCategory category, std::size_t index,
                        std::uint8_t playerLevel, std::uint32_t unspentPoints) noexcept;
bool ApplyUpgradeAllocation(UpgradeProfile& profile, UpgradeCategory category, std::size_t index,
                            std::uint8_t playerLevel, std::uint32_t unspentPoints) noexcept;

float SoftSkillBonus(std::uint8_t hard, std::int32_t soft, float perHard,
                     float perSoftOverCap = 0.03f, std::uint8_t cap = 10) noexcept;
float ElementDamageMultiplier(const UpgradeProfile& profile, Elements element,
                              const GearCombatStats& gear = {}) noexcept;
float FormDamageMultiplier(const UpgradeProfile& profile, SpellType spellType, CastType castType,
                           const GearCombatStats& gear = {}) noexcept;
float OverchargeBonus(const UpgradeProfile& profile, const GearCombatStats& gear = {}) noexcept;
float ArcaneChannelingBonus(const UpgradeProfile& profile, const GearCombatStats& gear = {}) noexcept;
float ShieldHpMultiplier(const UpgradeProfile& profile, const GearCombatStats& gear = {},
                         float overchargeFactor = 0.0f) noexcept;
float OverchargeManaCost(const UpgradeProfile& profile, std::uint8_t playerLevel,
                         std::uint8_t slotCount, ManaSpendKind kind) noexcept;
float OverchargeSpendFraction(float currentMana, float cost) noexcept;
float ManaShieldAbsorbRatio(const UpgradeProfile& profile) noexcept;
float ManaShieldCostPerHp(const UpgradeProfile& profile) noexcept;
float CastCooldownScale(const GearCombatStats& gear = {}) noexcept;
std::uint32_t SpellCastCooldownMs(SpellType spellType, CastType castType,
                                  const GearCombatStats& gear = {}) noexcept;
std::uint32_t WeaponImbueCooldownMs(const GearCombatStats& gear = {}) noexcept;
std::uint32_t ShieldBoostCooldownMs() noexcept;
std::uint32_t MagickCastCooldownMs(MagickType type, const GearCombatStats& gear = {}) noexcept;
std::uint32_t MagickIndividualCooldownMs(MagickType type) noexcept;
float ShieldBoostMultiplier(const UpgradeProfile& profile) noexcept;
float WardDurationBonusSec(const UpgradeProfile& profile) noexcept;
float ChargeTimeScale(const UpgradeProfile& profile, const GearCombatStats& gear = {}) noexcept;
float BeamTurnSpeedMultiplier(const UpgradeProfile& profile) noexcept;
float BeamDurationBonusSec(const UpgradeProfile& profile) noexcept;
float SprayRangeMultiplier(const UpgradeProfile& profile) noexcept;
float LightningRangeMultiplier(const UpgradeProfile& profile) noexcept;
std::uint8_t LightningExtraJumps(const UpgradeProfile& profile) noexcept;
float AreaRadiusMultiplier(const UpgradeProfile& profile) noexcept;
float TrapLifetimeMultiplier(const UpgradeProfile& profile) noexcept;
float WeaponRangeMultiplier(const UpgradeProfile& profile) noexcept;
float KnockbackMultiplier(const UpgradeProfile& profile, Elements elements) noexcept;
float BurningDotMultiplier(const UpgradeProfile& profile) noexcept;
float ColdDurationMultiplier(const UpgradeProfile& profile) noexcept;
float QueueSpeedPenaltyPerSlotPct(const UpgradeProfile& profile) noexcept;
float MultiElementPiercePct(const UpgradeProfile& profile, Elements elements) noexcept;
float ReactionBonusMultiplier(const UpgradeProfile& profile) noexcept;
float AegisOverkillMitigation(const UpgradeProfile& profile) noexcept;
float MagickPowerMultiplier(const UpgradeProfile& profile, MagickType type,
                            const GearCombatStats& gear = {}) noexcept;
float MagickDurationMultiplier(const UpgradeProfile& profile) noexcept;
float IceShardSpreadScale(const GearCombatStats& gear = {}) noexcept;

std::string SerializeUpgradeProfile(const UpgradeProfile& profile);
bool DeserializeUpgradeProfile(const std::string& text, UpgradeProfile& out);

} // namespace magicka
