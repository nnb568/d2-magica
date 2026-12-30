#include "core/magicka_core.hpp"

#include <algorithm>
#include <cmath>

namespace magicka {
namespace {

constexpr std::array<Elements, 11> kElementOrder{{
    Elements::Earth, Elements::Water, Elements::Cold, Elements::Fire,
    Elements::Lightning, Elements::Arcane, Elements::Life, Elements::Shield,
    Elements::Ice, Elements::Steam, Elements::Poison
}};

constexpr std::array<float, 11> kDamage{{150.0f, 0.0f, 25.0f, 60.0f, 250.0f,
                                         225.0f, -180.0f, 0.0f, 180.0f, 280.0f, 50.0f}};
constexpr std::array<float, 11> kSelfDamage{{100.0f, 0.0f, 25.0f, 60.0f, 80.0f,
                                             200.0f, -180.0f, 0.0f, 120.0f, 80.0f, 50.0f}};
constexpr std::array<float, 11> kBarrierDamage{{0.0f, 0.0f, 0.0f, 225.0f, 130.0f,
                                                225.0f, -600.0f, 0.0f, 275.0f, 225.0f, 225.0f}};

constexpr std::size_t IndexOf(Elements element) noexcept {
    switch (element) {
    case Elements::Earth: return 0;
    case Elements::Water: return 1;
    case Elements::Cold: return 2;
    case Elements::Fire: return 3;
    case Elements::Lightning: return 4;
    case Elements::Arcane: return 5;
    case Elements::Life: return 6;
    case Elements::Shield: return 7;
    case Elements::Ice: return 8;
    case Elements::Steam: return 9;
    case Elements::Poison: return 10;
    default: return kElementOrder.size();
    }
}

bool IsSingleElement(Elements element) noexcept { return IndexOf(element) < kElementOrder.size(); }

bool Opposites(Elements lhs, Elements rhs) noexcept {
    return (lhs == Elements::Water && rhs == Elements::Lightning) ||
           (lhs == Elements::Lightning && rhs == Elements::Water) ||
           (lhs == Elements::Earth && rhs == Elements::Lightning) ||
           (lhs == Elements::Lightning && rhs == Elements::Earth) ||
           (lhs == Elements::Fire && rhs == Elements::Cold) ||
           (lhs == Elements::Cold && rhs == Elements::Fire) ||
           (lhs == Elements::Life && rhs == Elements::Arcane) ||
           (lhs == Elements::Arcane && rhs == Elements::Life) ||
           (lhs == Elements::Shield && rhs == Elements::Shield);
}

bool Revertable(Elements lhs, Elements rhs) noexcept {
    return (lhs == Elements::Ice && rhs == Elements::Fire) ||
           (lhs == Elements::Fire && rhs == Elements::Ice) ||
           (lhs == Elements::Steam && rhs == Elements::Cold) ||
           (lhs == Elements::Cold && rhs == Elements::Steam);
}

bool Combinable(Elements lhs, Elements rhs) noexcept {
    return (lhs == Elements::Water && (rhs == Elements::Fire || rhs == Elements::Cold)) ||
           (rhs == Elements::Water && (lhs == Elements::Fire || lhs == Elements::Cold));
}

Elements Combine(Elements lhs, Elements rhs) noexcept {
    if (Revertable(lhs, rhs)) return Elements::Water;
    if ((lhs == Elements::Water && rhs == Elements::Fire) ||
        (rhs == Elements::Water && lhs == Elements::Fire)) return Elements::Steam;
    if ((lhs == Elements::Water && rhs == Elements::Cold) ||
        (rhs == Elements::Water && lhs == Elements::Cold)) return Elements::Ice;
    return Elements::None;
}

struct MagickEntry {
    MagickType type;
    std::array<Elements, 5> sequence;
    std::size_t length;
    bool dlc;
};

constexpr MagickEntry kMagicks[] = {
    {MagickType::Revive, {{Elements::Life, Elements::Lightning}}, 2, false},
    {MagickType::Grease, {{Elements::Water, Elements::Earth, Elements::Life}}, 3, false},
    {MagickType::Haste, {{Elements::Lightning, Elements::Arcane, Elements::Fire}}, 3, false},
    {MagickType::Invisibility, {{Elements::Arcane, Elements::Shield, Elements::Steam, Elements::Arcane}}, 4, false},
    {MagickType::Teleport, {{Elements::Lightning, Elements::Arcane, Elements::Lightning}}, 3, false},
    {MagickType::Fear, {{Elements::Cold, Elements::Arcane, Elements::Shield}}, 3, false},
    {MagickType::Charm, {{Elements::Life, Elements::Shield, Elements::Earth}}, 3, false},
    {MagickType::Thunderbolt, {{Elements::Steam, Elements::Lightning, Elements::Arcane, Elements::Lightning}}, 4, false},
    {MagickType::Rain, {{Elements::Water, Elements::Steam}}, 2, false},
    {MagickType::Tornado, {{Elements::Earth, Elements::Steam, Elements::Water, Elements::Steam}}, 4, false},
    {MagickType::Blizzard, {{Elements::Cold, Elements::Ice, Elements::Cold}}, 3, false},
    {MagickType::MeteorShower, {{Elements::Fire, Elements::Earth, Elements::Steam, Elements::Earth, Elements::Fire}}, 5, false},
    {MagickType::Conflagration, {{Elements::Steam, Elements::Fire, Elements::Steam, Elements::Fire, Elements::Steam}}, 5, false},
    {MagickType::Thunderstorm, {{Elements::Steam, Elements::Steam, Elements::Lightning, Elements::Arcane, Elements::Lightning}}, 5, false},
    {MagickType::TimeWarp, {{Elements::Cold, Elements::Shield}}, 2, false},
    {MagickType::Vortex, {{Elements::Ice, Elements::Arcane, Elements::Ice, Elements::Shield, Elements::Ice}}, 5, false},
    {MagickType::SummonUndead, {{Elements::Ice, Elements::Earth, Elements::Arcane, Elements::Cold}}, 4, false},
    {MagickType::SummonElemental, {{Elements::Arcane, Elements::Shield, Elements::Earth, Elements::Steam, Elements::Arcane}}, 5, false},
    {MagickType::SummonDeath, {{Elements::Arcane, Elements::Cold, Elements::Ice, Elements::Cold, Elements::Arcane}}, 5, false},
    {MagickType::SummonPhoenix, {{Elements::Life, Elements::Lightning, Elements::Fire}}, 3, false},
    {MagickType::Nullify, {{Elements::Arcane, Elements::Shield}}, 2, false},
    {MagickType::Corporealize, {{Elements::Arcane, Elements::Steam, Elements::Lightning, Elements::Shield, Elements::Arcane}}, 5, false},
    {MagickType::CrashToDesktop, {{Elements::Lightning, Elements::Lightning, Elements::Fire, Elements::Life}}, 4, false},
    {MagickType::Napalm, {{Elements::Steam, Elements::Earth, Elements::Life, Elements::Fire, Elements::Fire}}, 5, true},
    {MagickType::Portal, {{Elements::Steam, Elements::Lightning, Elements::Shield}}, 3, true},
    {MagickType::TractorPull, {{Elements::Earth, Elements::Arcane}}, 2, true},
    {MagickType::ProppsPartyPlasma, {{Elements::Fire, Elements::Steam, Elements::Arcane}}, 3, true},
    {MagickType::Levitate, {{Elements::Steam, Elements::Arcane, Elements::Steam}}, 3, true},
    {MagickType::ChainLightning, {{Elements::Lightning, Elements::Lightning, Elements::Lightning}}, 3, true},
    {MagickType::Confuse, {{Elements::Arcane, Elements::Shield, Elements::Lightning}}, 3, true},
    {MagickType::Wave, {{Elements::Earth, Elements::Steam, Elements::Earth, Elements::Steam, Elements::Earth}}, 5, true},
    {MagickType::PerformanceEnchantment, {{Elements::Life, Elements::Fire, Elements::Lightning, Elements::Fire, Elements::Life}}, 5, true},
    {MagickType::JudgementSpray, {{Elements::Ice, Elements::Ice, Elements::Arcane, Elements::Shield}}, 4, true},
    {MagickType::Amalgameddon, {{Elements::Arcane, Elements::Water, Elements::Lightning}}, 3, true}
};

float ScaleAmount(float base, unsigned count) noexcept {
    return base * std::sqrt(static_cast<float>(count));
}

} // namespace

AddResult ElementQueue::TryAddToQueue(Elements element, CasterState* caster) noexcept {
    if (!IsSingleElement(element)) return {};

    if (caster != nullptr && element == Elements::Lightning && HasStatus(caster->statuses, StatusEffects::Wet)) {
        return {AddResultCode::SelfElectrocuted, 250.0f};
    }
    if (caster != nullptr && element == Elements::Fire && HasStatus(caster->statuses, StatusEffects::Greased)) {
        caster->statuses &= ~StatusEffects::Greased;
        caster->statuses |= StatusEffects::Burning;
        caster->burningMagnitude = std::max(caster->burningMagnitude, 1.0f);
        caster->burningDpsMultiplier = 4.0f;
        return {AddResultCode::SelfIgnited, 0.0f};
    }

    if (count_ == Capacity) {
        for (std::size_t i = count_; i > 0; --i) {
            const std::size_t j = i - 1;
            if (Opposites(slots_[j], element)) {
                for (std::size_t k = j + 1; k < count_; ++k) slots_[k - 1] = slots_[k];
                --count_;
                return {AddResultCode::Added, 0.0f};
            }
        }
        for (int pass = 0; pass < 2; ++pass) {
            for (std::size_t i = count_; i > 0; --i) {
                const std::size_t j = i - 1;
                const bool match = pass == 0 ? Revertable(slots_[j], element) : Combinable(slots_[j], element);
                if (match) {
                    slots_[j] = Combine(slots_[j], element);
                    return {AddResultCode::Added, 0.0f};
                }
            }
        }
        return {};
    }

    slots_[count_++] = element;

    // Each pass is right-to-left; an opposite created during a later pass is
    // intentionally not reconsidered until the next element is added.
    for (std::size_t i = count_; i > 0;) {
        --i;
        for (std::size_t j = i; j > 0;) {
            --j;
            if (Opposites(slots_[i], slots_[j])) {
                for (std::size_t k = j + 1; k < count_; ++k) slots_[k - 1] = slots_[k];
                --count_;
                --i;
                for (std::size_t k = i + 1; k < count_; ++k) slots_[k - 1] = slots_[k];
                --count_;
                break;
            }
        }
    }

    for (std::size_t i = count_; i > 0; --i) {
        const std::size_t current = i - 1;
        for (std::size_t j = current; j > 0;) {
            --j;
            if (Revertable(slots_[current], slots_[j])) {
                slots_[j] = Combine(slots_[current], slots_[j]);
                for (std::size_t k = current + 1; k < count_; ++k) slots_[k - 1] = slots_[k];
                --count_;
                break;
            }
        }
    }

    for (std::size_t i = count_; i > 0; --i) {
        const std::size_t current = i - 1;
        for (std::size_t j = current; j > 0;) {
            --j;
            if (Combinable(slots_[current], slots_[j])) {
                slots_[j] = Combine(slots_[current], slots_[j]);
                for (std::size_t k = current + 1; k < count_; ++k) slots_[k - 1] = slots_[k];
                --count_;
                break;
            }
        }
    }
    return {AddResultCode::Added, 0.0f};
}

Elements ElementQueue::At(std::size_t index) const noexcept {
    return index < count_ ? slots_[index] : Elements::None;
}

Elements ElementQueue::Combined() const noexcept {
    Elements result = Elements::None;
    for (std::size_t i = 0; i < count_; ++i) result |= slots_[i];
    return result;
}

float ElementQueue::SpeedMultiplier() const noexcept {
    return 1.0f - (static_cast<float>(count_) / 5.0f) * 0.6f;
}

void ElementQueue::Clear() noexcept {
    slots_.fill(Elements::None);
    count_ = 0;
}

std::optional<MagickType> TryMatchMagick(const ElementQueue& queue, bool includeDlc) noexcept {
    for (const MagickEntry& entry : kMagicks) {
        if (entry.dlc && !includeDlc) continue;
        if (queue.Count() != entry.length) continue;
        bool matches = true;
        for (std::size_t i = 0; i < entry.length; ++i) {
            if (queue.At(i) != entry.sequence[i]) {
                matches = false;
                break;
            }
        }
        if (matches) return entry.type;
    }
    return std::nullopt;
}

const char* MagickDisplayName(MagickType type) noexcept {
    switch (type) {
    case MagickType::Revive: return "Revive";
    case MagickType::Grease: return "Grease";
    case MagickType::Haste: return "Haste";
    case MagickType::Invisibility: return "Invisibility";
    case MagickType::Teleport: return "Teleport";
    case MagickType::Fear: return "Fear";
    case MagickType::Charm: return "Charm";
    case MagickType::Thunderbolt: return "Thunderbolt";
    case MagickType::Rain: return "Rain";
    case MagickType::Tornado: return "Tornado";
    case MagickType::Blizzard: return "Blizzard";
    case MagickType::MeteorShower: return "Meteor Shower";
    case MagickType::Conflagration: return "Conflagration";
    case MagickType::Thunderstorm: return "Thunderstorm";
    case MagickType::TimeWarp: return "Time Warp";
    case MagickType::Vortex: return "Vortex";
    case MagickType::SummonUndead: return "Summon Undead";
    case MagickType::SummonElemental: return "Summon Elemental";
    case MagickType::SummonDeath: return "Summon Death";
    case MagickType::SummonPhoenix: return "Summon Phoenix";
    case MagickType::Nullify: return "Nullify";
    case MagickType::Corporealize: return "Corporealize";
    case MagickType::CrashToDesktop: return "Crash To Desktop";
    case MagickType::Napalm: return "Napalm";
    case MagickType::Portal: return "Portal";
    case MagickType::TractorPull: return "Tractor Pull";
    case MagickType::ProppsPartyPlasma: return "Propp's Party Plasma";
    case MagickType::Levitate: return "Levitate";
    case MagickType::ChainLightning: return "Chain Lightning";
    case MagickType::Confuse: return "Confuse";
    case MagickType::Wave: return "Wave";
    case MagickType::PerformanceEnchantment: return "Performance Enchantment";
    case MagickType::JudgementSpray: return "Judgement Spray";
    case MagickType::Amalgameddon: return "Amalgameddon";
    }
    return "Unknown";
}

MagickSequence GetMagickSequence(MagickType type) noexcept {
    MagickSequence out{};
    for (const MagickEntry& entry : kMagicks) {
        if (entry.type == type) {
            out.elements = entry.sequence;
            out.length = entry.length;
            return out;
        }
    }
    return out;
}

bool RequiresCharge(SpellType type, CastType castType) noexcept {
    if (type == SpellType::Projectile && castType == CastType::Force) return true;
    if (type == SpellType::Push &&
        (castType == CastType::Force || castType == CastType::Area)) return true;
    return false;
}

bool IsChanneled(SpellType type, CastType castType) noexcept {
    if (type == SpellType::Lightning &&
        (castType == CastType::Force || castType == CastType::Area)) return true;
    return (type == SpellType::Beam || type == SpellType::Spray) && castType == CastType::Force;
}

StatusReaction ApplyStatusReaction(CasterState& caster, Elements element, bool selfCast) noexcept {
    StatusReaction result;
    const StatusEffects before = caster.statuses;
    const bool dryBlocked = caster.dryTimer > 0.0f;
    auto remove = [&caster, &result](StatusEffects status) {
        if (HasStatus(caster.statuses, status)) {
            caster.statuses &= ~status;
            result.statusRemoved = true;
        }
    };
    auto apply = [&caster, &result](StatusEffects status) {
        caster.statuses |= status;
        result.statusApplied = true;
    };

    if (element == Elements::Fire) {
        const bool hadWet = HasStatus(before, StatusEffects::Wet);
        const bool hadCold = HasStatus(before, StatusEffects::Cold);
        const bool hadFrozen = HasStatus(before, StatusEffects::Frozen);
        const bool hadGreased = HasStatus(before, StatusEffects::Greased);
        remove(StatusEffects::Wet);
        remove(StatusEffects::Cold);
        if (HasStatus(caster.statuses, StatusEffects::Frozen)) {
            if (hadGreased) {
                remove(StatusEffects::Frozen);
                caster.frozenMagnitude = 0.0f;
            } else {
                caster.frozenMagnitude = std::max(0.0f, caster.frozenMagnitude -
                    std::max(caster.burningMagnitude, 1.0f));
                if (caster.frozenMagnitude <= 0.0f) remove(StatusEffects::Frozen);
            }
        }
        // Fire dries/melts Wet, Cold and Frozen, leaving the caster briefly dry.
        if (hadWet || hadCold || hadFrozen) caster.dryTimer = 0.9f;
        if ((hadCold || hadFrozen) && hadGreased) {
            // Chilled/frozen grease strips without igniting on that hit.
            remove(StatusEffects::Greased);
        } else if (!hadWet && hadGreased) {
            remove(StatusEffects::Greased);
            apply(StatusEffects::Burning);
            caster.burningDpsMultiplier = 4.0f;
        } else if (!(hadWet || hadCold || hadFrozen)) {
            // Dry Fire ignites even on a self-cast; Wet/Cold/Frozen only dry.
            apply(StatusEffects::Burning);
        }
    } else if (element == Elements::Cold) {
        const bool wasBurning = HasStatus(before, StatusEffects::Burning);
        remove(StatusEffects::Burning);
        if (wasBurning) {
            caster.dryTimer = 0.9f;
        } else if (HasStatus(before, StatusEffects::Frozen)) {
            caster.frozenMagnitude = 1.0f;
        } else if (!dryBlocked) {
            if (HasStatus(caster.statuses, StatusEffects::Wet)) {
                remove(StatusEffects::Wet);
                remove(StatusEffects::Cold);
                apply(StatusEffects::Frozen);
                caster.frozenMagnitude = 1.0f;
                result.becameFrozen = true;
            } else {
                apply(StatusEffects::Cold);
            }
        }
    } else if (element == Elements::Water) {
        const bool wasBurning = HasStatus(before, StatusEffects::Burning);
        remove(StatusEffects::Burning);
        remove(StatusEffects::Greased);
        if (wasBurning) {
            caster.dryTimer = 0.9f;
        } else if (!dryBlocked) {
            apply(StatusEffects::Wet);
        }
    } else if (element == Elements::Steam) {
        const bool wasBurning = HasStatus(before, StatusEffects::Burning);
        remove(StatusEffects::Burning);
        remove(StatusEffects::Greased);
        if (wasBurning) {
            caster.dryTimer = 0.9f;
        } else if (!dryBlocked) {
            apply(StatusEffects::Wet);
            if (selfCast) caster.dryTimer = 0.9f;
        }
    } else if (element == Elements::Life) {
        remove(StatusEffects::Poisoned);
        remove(StatusEffects::Bleeding);
        apply(StatusEffects::Healing);
    } else if (element == Elements::Poison) {
        apply(StatusEffects::Poisoned);
    }
    (void)selfCast;
    return result;
}

float GetDamageMultiplierForStatus(StatusEffects statuses, Elements damageElement) noexcept {
    if (HasStatus(statuses, StatusEffects::Wet) && damageElement == Elements::Lightning) return 2.0f;
    if (HasStatus(statuses, StatusEffects::Greased) && damageElement == Elements::Fire) return 2.0f;
    if (HasStatus(statuses, StatusEffects::Frozen) &&
        (damageElement == Elements::Earth || damageElement == Elements::Ice || damageElement == Elements::Arcane)) return 3.0f;
    return 1.0f;
}

float GetDamageMultiplierForStatus(StatusEffects statuses, StatusEffects incomingStatus) noexcept {
    return HasStatus(statuses, StatusEffects::Greased) && incomingStatus == StatusEffects::Burning ? 4.0f : 1.0f;
}

SpellBlueprint EvaluateSpell(const ElementQueue& queue, CastType castType,
                             const CasterState& caster, float charge) noexcept {
    SpellBlueprint result;
    result.castType = castType;
    result.elements = queue.Combined();
    result.charge = std::max(0.0f, charge);
    for (std::size_t i = 0; i < queue.Count(); ++i) {
        const std::size_t index = IndexOf(queue.At(i));
        if (index < result.elementCounts.size()) ++result.elementCounts[index];
    }
    const auto count = [&result](Elements e) { return result.elementCounts[IndexOf(e)]; };
    const unsigned earth = count(Elements::Earth);
    const unsigned water = count(Elements::Water);
    const unsigned cold = count(Elements::Cold);
    const unsigned fire = count(Elements::Fire);
    const unsigned lightning = count(Elements::Lightning);
    const unsigned arcane = count(Elements::Arcane);
    const unsigned life = count(Elements::Life);
    const unsigned shields = count(Elements::Shield);
    const unsigned ice = count(Elements::Ice);
    const unsigned steam = count(Elements::Steam);
    const unsigned poison = count(Elements::Poison);

    if (result.elements == Elements::All) result.type = SpellType::Magick;
    else if (result.elements == Elements::None) result.type = SpellType::Push;
    else if (HasElement(result.elements, Elements::Shield)) result.type = SpellType::Shield;
    else if (earth != 0 || ice != 0) result.type = SpellType::Projectile;
    else if (arcane != 0 || life != 0) result.type = SpellType::Beam;
    else if (lightning != 0 && steam == 0) result.type = SpellType::Lightning;
    else result.type = SpellType::Spray;

    unsigned maximum = 0;
    if (result.type == SpellType::Spray) {
        maximum = std::max({fire, cold, steam, water, poison});
    } else if (result.type == SpellType::Projectile) {
        maximum = std::max(earth, ice);
    } else if (result.type == SpellType::Beam) {
        maximum = std::max(arcane, life);
    }

    result.scaleAmount = std::sqrt(static_cast<float>(queue.Count()));
    result.blastSize = std::sqrt(static_cast<float>(maximum) / 5.0f);
    result.blastRadius = result.blastSize * 10.0f;
    result.hitsAllies = result.type != SpellType::Magick;

    const std::array<unsigned, 11> counts{{earth, water, cold, fire, lightning, arcane, life,
                                          shields, ice, steam, poison}};
    for (std::size_t i = 0; i < counts.size(); ++i) {
        const float base = castType == CastType::Self ? kSelfDamage[i] : kDamage[i];
        result.damageByElement[i] = ScaleAmount(base, counts[i]);
        if (castType == CastType::Self && counts[i] != 0) {
            result.damageByElement[i] *= GetDamageMultiplierForStatus(caster.statuses, kElementOrder[i]);
        }
        result.damage += result.damageByElement[i];
    }

    switch (result.type) {
    case SpellType::Magick:
        break;
    case SpellType::Push:
        result.force = 50.0f + 500.0f * result.charge;
        result.blastRadius = castType == CastType::Area ? 3.5f : 10.0f;
        result.ttl = 0.25f;
        if (castType == CastType::Self || castType == CastType::Weapon) result.force = 0.0f;
        break;
    case SpellType::Shield: {
        const bool physical = earth != 0 || ice != 0;
        const bool warding = arcane != 0 || life != 0;
        const bool hasStatusImpurity = water != 0 || cold != 0 || fire != 0 || lightning != 0 || steam != 0 || poison != 0;
        if (castType == CastType::Self) {
            if (physical) {
                if (earth != 0 && ice != 0) {
                    result.shieldSubtype = ShieldSubtype::IcedEarthArmor;
                    result.hitPoints = 1500.0f;
                } else if (earth != 0) {
                    result.shieldSubtype = ShieldSubtype::StoneArmor;
                    result.hitPoints = 1500.0f;
                } else {
                    result.shieldSubtype = ShieldSubtype::IceArmor;
                    result.hitPoints = 900.0f;
                }
                result.hasWard = warding || hasStatusImpurity;
            } else if (warding || hasStatusImpurity) {
                result.shieldSubtype = ShieldSubtype::ElementalWard;
                result.hasWard = true;
            } else {
                result.shieldSubtype = ShieldSubtype::PersonalShield;
                result.hitPoints = 500.0f;
                result.hitPointDecayPerSecond = 100.0f;
            }
            result.wardElements = result.hasWard ? static_cast<Elements>(static_cast<std::uint16_t>(result.elements) &
                ~static_cast<std::uint16_t>(Elements::Shield | Elements::Earth | Elements::Ice)) : Elements::None;
            if (result.hasWard) {
                const unsigned maxElement = std::max({water, cold, fire, lightning, arcane, life, steam, poison});
                result.ttl = 15.0f + 5.0f * static_cast<float>(maxElement);
                result.blastRadius = 1.5f * static_cast<float>(maxElement);
            }
            result.damageByElement.fill(0.0f);
        } else if (physical) {
            result.shieldSubtype = ShieldSubtype::Barrier;
            // Magicka 1 Barrier.cs: Solid HP = (1 + Earth) * 500, self-decay = 50 HP/s;
            // pure Ice barriers (Earth == 0) melt after IceMagnitude * 1.0s.
            result.hitPoints = (1.0f + static_cast<float>(earth)) * balance::WallHitPoints;
            result.hitPointDecayPerSecond = balance::WallHpDecayPerSecond;
            if (earth == 0 && ice != 0) {
                result.ttl = static_cast<float>(ice) * balance::IceWallLifetimePerStack;
            } else {
                result.ttl = (result.hitPoints / balance::WallHpDecayPerSecond) + 1.0f;
            }
        } else if (warding) {
            result.shieldSubtype = ShieldSubtype::Mines;
            result.hitPoints = balance::MineHitPoints;
            result.ttl = balance::MineLifetime;
            result.mineCount = castType == CastType::Weapon
                ? 2u + std::max(1u, static_cast<unsigned>(queue.Count() / 2)) : 1u;
            result.blastRadius = 3.0f;
        } else if (hasStatusImpurity) {
            result.shieldSubtype = ShieldSubtype::Storm;
            result.hitPoints = static_cast<float>(queue.Count()) * 100.0f;
            result.hitPointDecayPerSecond = 50.0f;
            result.ttl = balance::StormLifetime;
        } else if (castType == CastType::Force) {
            result.shieldSubtype = ShieldSubtype::Disc;
            result.hitPoints = 800.0f;
            result.hitPointDecayPerSecond = 100.0f;
        } else if (castType == CastType::Area) {
            result.shieldSubtype = ShieldSubtype::Sphere;
            result.hitPoints = 1000.0f;
            result.hitPointDecayPerSecond = 100.0f;
        } else {
            result.shieldSubtype = ShieldSubtype::Wall;
            result.hitPoints = 800.0f;
            result.hitPointDecayPerSecond = 100.0f;
            result.ttl = balance::StormLifetime;
        }
        if (result.shieldSubtype == ShieldSubtype::Mines && castType == CastType::Area) result.blastRadius = 3.0f;
        if (result.shieldSubtype == ShieldSubtype::Mines ||
            result.shieldSubtype == ShieldSubtype::Barrier ||
            result.shieldSubtype == ShieldSubtype::Storm) {
            result.damageByElement.fill(0.0f);
            result.damageByElement[4] = ScaleAmount(130.0f, lightning);
            result.damageByElement[5] = arcane != 0 ? 225.0f : 0.0f;
            result.damageByElement[6] = life != 0 ? -600.0f : 0.0f;
            if (fire != 0) result.damageByElement[3] = ScaleAmount(kBarrierDamage[3], fire);
            if (cold != 0) result.damageByElement[2] = ScaleAmount(kDamage[2], cold);
            if (steam != 0) result.damageByElement[9] = ScaleAmount(kBarrierDamage[9], steam);
            if (poison != 0) result.damageByElement[10] = ScaleAmount(kBarrierDamage[10], poison);
        }
        result.hitsAllies = result.shieldSubtype == ShieldSubtype::Mines ||
                            result.shieldSubtype == ShieldSubtype::Barrier ||
                            result.shieldSubtype == ShieldSubtype::Storm;
        break;
    }
    case SpellType::Projectile:
        if (castType == CastType::Force && earth != 0) {
            float otherDamage = 0.0f;
            for (std::size_t i = 0; i < counts.size(); ++i) {
                if (i == 0 || i == 8) continue;
                otherDamage += result.damageByElement[i];
            }
            result.damage = 150.0f * static_cast<float>(earth * earth) +
                            275.0f * static_cast<float>(ice * ice) + otherDamage;
            result.damageByElement[0] = 150.0f * static_cast<float>(earth * earth);
            result.damageByElement[8] = 275.0f * static_cast<float>(ice * ice);
            result.force = (25.0f + 85.0f * result.charge) * (0.5f + 0.5f / static_cast<float>(earth));
            result.mass = 1.0f + 50.0f * static_cast<float>(earth);
            result.projectileCount = 1;
        } else if (castType == CastType::Force && earth == 0 && ice != 0) {
            result.projectileCount = 3u * ice;
            result.damageByElement.fill(0.0f);
            result.damageByElement[8] = ScaleAmount(275.0f, ice);
            result.damageByElement[4] = ScaleAmount(250.0f, lightning);
            result.damageByElement[5] = ScaleAmount(225.0f, arcane);
            result.damageByElement[6] = -ScaleAmount(180.0f, life);
        } else if (castType == CastType::Area) {
            result.damageByElement[0] = 0.0f;
            result.damageByElement[8] = ScaleAmount(275.0f, ice);
            result.damageByElement[10] = 0.0f;
        } else if (castType == CastType::Weapon && ice != 0) {
            result.projectileCount = 1;
            result.blastRadius = 3.75f + 1.25f * static_cast<float>(ice);
            if (earth == 0) result.damageByElement[8] = ScaleAmount(275.0f, ice) * 2.0f;
        }
        break;
    case SpellType::Beam: {
        const float arcaneBase = castType == CastType::Self ? kSelfDamage[5] : kDamage[5];
        const float lifeBase = castType == CastType::Self ? kSelfDamage[6] : kDamage[6];
        result.damageByElement[5] = arcane == 0 ? 0.0f
            : arcaneBase * static_cast<float>(std::min(1u, arcane)) *
                (castType == CastType::Self
                    ? GetDamageMultiplierForStatus(caster.statuses, Elements::Arcane) : 1.0f);
        result.damageByElement[6] = life == 0 ? 0.0f
            : lifeBase * static_cast<float>(std::min(1u, life));
        if (castType != CastType::Self) result.damageByElement[4] *= 0.5f;
        result.damageByElement[10] = 0.0f;
        if (castType == CastType::Self) {
            result.ttl = 1.0f;
        } else {
            result.ttl = 1.0f + 2.0f * static_cast<float>(arcane + life);
        }
        if (castType == CastType::Area) result.ttl = 0.0f;
        if (castType == CastType::Weapon) result.blastRadius = 1.5f + 0.5f * static_cast<float>(queue.Count());
        break;
    }
    case SpellType::Lightning:
        if (castType == CastType::Self) {
            result.projectileCount = 1u;
            result.damageByElement[4] = ScaleAmount(250.0f, lightning) *
                GetDamageMultiplierForStatus(caster.statuses, Elements::Lightning);
        } else {
            result.projectileCount = castType == CastType::Area ? 32u : 8u;
        }
        for (std::size_t i : {std::size_t{0}, std::size_t{1}, std::size_t{2}, std::size_t{3},
                              std::size_t{7}, std::size_t{8}, std::size_t{9}, std::size_t{10}}) {
            result.damageByElement[i] = 0.0f;
        }
        result.ttl = 1.0f;
        result.blastRadius = castType == CastType::Area
            ? 2.0f + (static_cast<float>(lightning) / 5.0f) * 2.0f
            : 4.0f + (static_cast<float>(lightning) / 5.0f) * 4.0f;
        break;
    case SpellType::Spray:
        result.damageByElement[4] = 0.0f;
        result.damageByElement[10] = 0.0f;
        if (castType == CastType::Force) {
            result.ttl = 4.0f;
            result.blastRadius = 5.0f + static_cast<float>(fire + cold + steam + water + poison);
            for (float& damage : result.damageByElement) damage *= 0.25f;
        }
        if (water > 0) result.force = 70.0f * static_cast<float>(water);
        break;
    }

    if (result.type == SpellType::Shield) {
        result.hitsCaster = result.shieldSubtype == ShieldSubtype::Mines ||
                            result.shieldSubtype == ShieldSubtype::Barrier ||
                            result.shieldSubtype == ShieldSubtype::Storm;
    } else {
        result.hitsCaster = castType == CastType::Self &&
                            result.type != SpellType::Push &&
                            result.type != SpellType::Magick;
    }
    if (castType == CastType::Self) {
        if (caster.statuses == StatusEffects::None) result.statusDpsMultiplier = 1.0f;
        else if (HasStatus(caster.statuses, StatusEffects::Greased) && fire != 0) result.statusDpsMultiplier = 4.0f;
        else if (HasStatus(caster.statuses, StatusEffects::Wet) && lightning != 0) result.statusDpsMultiplier = 2.0f;
    }
    result.damage = 0.0f;
    for (const float elementDamage : result.damageByElement) result.damage += elementDamage;
    return result;
}

} // namespace magicka
