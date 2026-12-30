#include "core/monster_tactics.hpp"

#include <algorithm>

namespace magicka {
namespace tactics {

bool MonsterTacticsInfo::IsUndead() const noexcept {
    return (monFlags & (kMonFlagUndead | kMonFlagHighUndead)) != 0;
}
bool MonsterTacticsInfo::IsHighUndead() const noexcept { return (monFlags & kMonFlagHighUndead) != 0; }
bool MonsterTacticsInfo::IsBoss() const noexcept { return (monFlags & kMonFlagBoss) != 0; }
bool MonsterTacticsInfo::IsElite() const noexcept { return isChampion || isUnique || IsBoss(); }
bool MonsterTacticsInfo::IsWaterDweller() const noexcept { return (monFlags & kMonFlagWaterDweller) != 0; }
bool MonsterTacticsInfo::IsArmoredType() const noexcept { return (monFlags & kMonFlagArmoredType) != 0; }
bool MonsterTacticsInfo::IsRegenBrute() const noexcept { return (monFlags & kMonFlagRegenBrute) != 0; }

bool MonsterTacticsInfo::HasEnchant(std::uint8_t id) const noexcept {
    if (id == 0) {
        return false;
    }
    for (std::uint8_t enchant : enchants) {
        if (enchant == id) {
            return true;
        }
    }
    return false;
}

SteamDamageSplit EvaluateSteamSplit(float steamRawDamage) noexcept {
    const float raw = std::max(0.0f, steamRawDamage);
    SteamDamageSplit split;
    split.fireDamage = raw * 0.5f;
    split.magicDamage = raw * 0.5f;
    return split;
}

UndeadDamageResult EvaluateUndeadModifiers(const MonsterTacticsInfo& info,
                                           float lifeRawAmount,
                                           float arcaneRawDamage) noexcept {
    UndeadDamageResult result;
    const float lifeMagnitude = std::max(0.0f, -lifeRawAmount);
    const float arcaneMagnitude = std::max(0.0f, arcaneRawDamage);

    if (!info.IsUndead()) {
        result.healLivingAmount = lifeMagnitude;
        result.arcaneDamage = arcaneMagnitude;
        return result;
    }

    result.healLivingAmount = 0.0f;
    result.undeadLifeDamage = lifeMagnitude * (info.IsHighUndead() ? 1.25f : 1.15f);
    if (info.IsHighUndead() || info.IsElite()) {
        result.arcaneDamage = arcaneMagnitude * 0.15f;
        result.undeadArcaneHeal = arcaneMagnitude * 0.25f;
    } else {
        result.arcaneDamage = arcaneMagnitude * 0.35f;
        result.undeadArcaneHeal = 0.0f;
    }
    return result;
}

EliteDefensePlan ComputeEliteInitialDefenses(const MonsterTacticsInfo& info,
                                             float monsterMaxHp) noexcept {
    EliteDefensePlan plan;
    if (!info.IsElite() || info.isMinion || monsterMaxHp <= 0.0f) {
        return plan;
    }

    if (info.HasEnchant(kEnchantFire)) {
        plan.wardElements |= Elements::Fire;
    }
    if (info.HasEnchant(kEnchantCold)) {
        plan.wardElements |= Elements::Cold;
    }
    if (info.HasEnchant(kEnchantLightning)) {
        plan.wardElements |= Elements::Lightning;
    }
    if (info.HasEnchant(kEnchantMagicResistant) || info.HasEnchant(kEnchantSpectralHit) ||
        info.HasEnchant(kEnchantGhostly)) {
        plan.wardElements |= Elements::Arcane;
    }

    if (info.HasEnchant(kEnchantStoneSkin)) {
        plan.shieldType = ShieldSubtype::StoneArmor;
        plan.shieldMaxHp = 0.65f * monsterMaxHp;
    } else if (info.isChampion &&
               (info.HasEnchant(kEnchantPossessed) || info.IsArmoredType())) {
        plan.shieldType = ShieldSubtype::StoneArmor;
        plan.shieldMaxHp = 0.40f * monsterMaxHp;
    } else if (info.IsBoss()) {
        plan.shieldType = ShieldSubtype::StoneArmor;
        plan.shieldMaxHp = 0.35f * monsterMaxHp;
    } else if (info.isUnique && plan.wardElements == Elements::None) {
        if (info.IsArmoredType() || info.IsRegenBrute() || info.HasEnchant(kEnchantExtraStrong)) {
            plan.shieldType = ShieldSubtype::StoneArmor;
            plan.shieldMaxHp = 0.45f * monsterMaxHp;
        } else {
            plan.shieldType = ShieldSubtype::PersonalShield;
            plan.shieldMaxHp = 0.35f * monsterMaxHp;
        }
    }

    return plan;
}

EnemyDefenseOutcome ApplyEnemyWardAndArmor(EnemyDamagePacket& dmg,
                                         EnemyDefenseState& def) noexcept {
    EnemyDefenseOutcome outcome;

    const bool wardActive =
        def.wardElements != Elements::None && !def.wardSuppressed;
    if (wardActive) {
        if (HasElement(def.wardElements, Elements::Fire)) {
            if (dmg.fire > 0.0f || dmg.burn > 0.0f) {
                outcome.wardResisted = true;
            }
            dmg.fire *= 0.20f;
            dmg.burn *= 0.20f;
            if (!HasElement(def.wardElements, Elements::Cold)) {
                if (dmg.cold > 0.0f) {
                    outcome.wardCountered = true;
                }
                dmg.cold *= 1.50f;
            }
        }
        if (HasElement(def.wardElements, Elements::Cold)) {
            if (dmg.cold > 0.0f) {
                outcome.wardResisted = true;
            }
            dmg.cold *= 0.20f;
            if (!HasElement(def.wardElements, Elements::Fire)) {
                if (dmg.fire > 0.0f || dmg.burn > 0.0f) {
                    outcome.wardCountered = true;
                }
                dmg.fire *= 1.50f;
                dmg.burn *= 1.50f;
            }
        }
        if (HasElement(def.wardElements, Elements::Lightning)) {
            if (dmg.ltng > 0.0f) {
                outcome.wardResisted = true;
            }
            if (dmg.phys > 0.0f) {
                outcome.wardCountered = true;
            }
            dmg.ltng *= 0.20f;
            dmg.phys *= 1.45f;
        }
        if (HasElement(def.wardElements, Elements::Arcane)) {
            if (dmg.mag > 0.0f) {
                outcome.wardResisted = true;
            }
            if (dmg.phys > 0.0f) {
                outcome.wardCountered = true;
            }
            dmg.mag *= 0.20f;
            dmg.phys *= 1.45f;
        }
    }

    const bool shellActive =
        def.shieldHp > 0.0f &&
        (def.shieldType == ShieldSubtype::StoneArmor ||
         def.shieldType == ShieldSubtype::PersonalShield);
    if (shellActive) {
        if (def.shieldType == ShieldSubtype::StoneArmor) {
            if (dmg.ltng > 0.0f) {
                dmg.ltng *= 1.25f;
                outcome.lightningBypassed = true;
            }
            const float physWeight = def.targetFrozen ? 2.8f : 2.2f;
            const float weightedShellDmg =
                dmg.phys * physWeight +
                (dmg.fire + dmg.burn + dmg.mag + dmg.cold + dmg.pois) * 0.65f;
            if (weightedShellDmg > 0.0f) {
                const float absorbedRatio =
                    std::min(1.0f, def.shieldHp / weightedShellDmg);
                def.shieldHp = std::max(0.0f, def.shieldHp - weightedShellDmg);
                const float remainingScale = 1.0f - absorbedRatio;
                dmg.phys *= remainingScale;
                dmg.fire *= remainingScale;
                dmg.burn *= remainingScale;
                dmg.mag *= remainingScale;
                dmg.cold *= remainingScale;
                dmg.pois *= remainingScale;
                outcome.armorAbsorbed = true;
                if (def.shieldHp <= 0.001f) {
                    def.shieldHp = 0.0f;
                    def.shieldType = ShieldSubtype::None;
                    outcome.shieldBroken = true;
                }
            }
        } else {
            const float weightedShellDmg =
                dmg.mag * 1.5f +
                dmg.phys + dmg.fire + dmg.burn + dmg.cold + dmg.ltng + dmg.pois;
            if (weightedShellDmg > 0.0f) {
                const float absorbedRatio =
                    std::min(1.0f, def.shieldHp / weightedShellDmg);
                def.shieldHp = std::max(0.0f, def.shieldHp - weightedShellDmg);
                const float remainingScale = 1.0f - absorbedRatio;
                dmg.phys *= remainingScale;
                dmg.fire *= remainingScale;
                dmg.burn *= remainingScale;
                dmg.ltng *= remainingScale;
                dmg.mag *= remainingScale;
                dmg.cold *= remainingScale;
                dmg.pois *= remainingScale;
                outcome.armorAbsorbed = true;
                if (def.shieldHp <= 0.001f) {
                    def.shieldHp = 0.0f;
                    def.shieldType = ShieldSubtype::None;
                    outcome.shieldBroken = true;
                }
            }
        }
    }

    return outcome;
}

StatusEffects DetermineIncomingPlayerStatus(const IncomingPlayerHit& hit) noexcept {
    if (hit.fullyBlocked) {
        return StatusEffects::None;
    }

    const float threshold = std::max(1.0f, hit.playerMaxHp * 0.02f);
    StatusEffects statuses = StatusEffects::None;

    if ((hit.fire >= threshold || hit.burn > 0.0f || hit.burnLen > 0) &&
        !HasElement(hit.playerWardElements, Elements::Fire)) {
        statuses |= StatusEffects::Burning;
    }
    if ((hit.cold >= threshold || hit.coldLen > 0) &&
        !HasElement(hit.playerWardElements, Elements::Cold)) {
        statuses |= StatusEffects::Cold;
    }
    if ((hit.pois >= threshold || hit.poisLen > 0) &&
        !HasElement(hit.playerWardElements, Elements::Poison)) {
        statuses |= StatusEffects::Poisoned;
    }
    if ((hit.attackerFlags & kMonFlagWaterDweller) != 0 &&
        (hit.phys + hit.cold + hit.fire + hit.ltng + hit.pois) > 0.0f &&
        !HasElement(hit.playerWardElements, Elements::Water)) {
        statuses |= StatusEffects::Wet;
    }

    return statuses;
}

float EvaluateMonsterRegenPerSec(const MonsterTacticsInfo& info,
                                 bool isBurning,
                                 float maxHp) noexcept {
    if (isBurning || maxHp <= 0.0f) {
        return 0.0f;
    }
    if (info.IsRegenBrute() && info.IsElite()) {
        return maxHp * 0.03f;
    }
    if (info.IsElite() && !info.isMinion) {
        return maxHp * 0.02f;
    }
    if (info.IsRegenBrute()) {
        return maxHp * 0.015f;
    }
    return 0.0f;
}

} // namespace tactics
} // namespace magicka
