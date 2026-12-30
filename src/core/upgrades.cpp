#include "core/upgrades.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>

namespace magicka {
namespace {

constexpr std::uint64_t kValidMagickMask = (std::uint64_t{1} << kMagickCount) - 1;
constexpr int kMaxJsonDepth = 32;

std::uint8_t Rank(const std::array<std::uint8_t, kElementSkillCount>& ranks, ElementSkill skill) noexcept {
    const auto i = static_cast<std::size_t>(skill);
    return i < ranks.size() ? ranks[i] : 0;
}
std::uint8_t Rank(const std::array<std::uint8_t, kFormSkillCount>& ranks, FormSkill skill) noexcept {
    const auto i = static_cast<std::size_t>(skill);
    return i < ranks.size() ? ranks[i] : 0;
}
std::uint8_t Rank(const UpgradeProfile& p, ArcanumPassive passive) noexcept {
    const auto i = static_cast<std::size_t>(passive);
    return i < p.passiveRanks.size() ? p.passiveRanks[i] : 0;
}

std::int32_t ElementSoftSkills(ElementSkill skill, const GearCombatStats& gear) noexcept {
    std::int32_t result = std::max(0, gear.allSkills);
    switch (skill) {
    case ElementSkill::Fire: result += std::max(0, gear.fireSkills); break;
    case ElementSkill::Cold: result += std::max(0, gear.coldSkills); break;
    case ElementSkill::Lightning: result += std::max(0, gear.ltngSkills); break;
    default: break;
    }
    return result;
}

float ElemBonus(const UpgradeProfile& p, ElementSkill skill, const GearCombatStats& gear) noexcept {
    return SoftSkillBonus(Rank(p.elementRanks, skill), ElementSoftSkills(skill, gear), 0.08f) - 1.0f;
}

float MasteryMultiplier(ElementSkill skill, const GearCombatStats& gear) noexcept {
    std::int32_t pct = 0;
    switch (skill) {
    case ElementSkill::Fire: pct = gear.fireMasteryPct; break;
    case ElementSkill::Cold: pct = gear.coldMasteryPct; break;
    case ElementSkill::Lightning: pct = gear.ltngMasteryPct; break;
    default: break;
    }
    return 1.0f + static_cast<float>(std::max(0, pct)) / 100.0f;
}

std::uint8_t FcrBreakpoint(std::int32_t fcr) noexcept {
    if (fcr >= 105) return 5;
    if (fcr >= 63) return 4;
    if (fcr >= 37) return 3;
    if (fcr >= 20) return 2;
    if (fcr >= 10) return 1;
    return 0;
}

bool MagickBit(MagickType type, std::uint64_t& bit) noexcept {
    const auto index = static_cast<std::uint8_t>(type);
    if (index >= kMagickCount) return false;
    bit = std::uint64_t{1} << index;
    return true;
}

class JsonReader {
public:
    explicit JsonReader(const std::string& text) : text_(text) {}

    bool Parse(UpgradeProfile& result) {
        bool haveE = false, haveF = false, haveP = false, haveM = false;
        Skip();
        if (!Take('{')) return false;
        Skip();
        if (Take('}')) return false;
        while (true) {
            std::string key;
            if (!String(key)) return false;
            Skip();
            if (!Take(':')) return false;
            Skip();
            bool* seen = nullptr;
            if (key == "e") seen = &haveE;
            else if (key == "f") seen = &haveF;
            else if (key == "p") seen = &haveP;
            else if (key == "m") seen = &haveM;
            if (seen) {
                if (*seen) return false;
                *seen = true;
                if (key == "e") {
                    if (!Array(result.elementRanks, kMaxElementRank)) return false;
                } else if (key == "f") {
                    if (!Array(result.formRanks, kMaxFormRank)) return false;
                } else if (key == "p") {
                    if (!Array(result.passiveRanks, kMaxPassiveRank)) return false;
                } else {
                    if (!Unsigned(result.unlockedMagicksMask)) return false;
                }
            } else {
                if (!SkipValue()) return false;
            }
            Skip();
            if (Take('}')) break;
            if (!Take(',')) return false;
            Skip();
        }
        Skip();
        return position_ == text_.size() && haveE && haveF && haveP && haveM;
    }

private:
    void Skip() noexcept {
        while (position_ < text_.size() && std::isspace(static_cast<unsigned char>(text_[position_]))) ++position_;
    }
    bool Take(char c) noexcept {
        if (position_ >= text_.size() || text_[position_] != c) return false;
        ++position_;
        return true;
    }
    bool String(std::string& value) {
        if (!Take('"')) return false;
        const std::size_t start = position_;
        while (position_ < text_.size() && text_[position_] != '"') {
            const unsigned char c = static_cast<unsigned char>(text_[position_]);
            if (c < 0x20 || c == '\\') return false;
            ++position_;
        }
        if (!Take('"')) return false;
        value.assign(text_, start, position_ - start - 1);
        return true;
    }
    bool Unsigned(std::uint64_t& value) noexcept {
        if (position_ >= text_.size() || text_[position_] < '0' || text_[position_] > '9') return false;
        value = 0;
        do {
            const unsigned digit = static_cast<unsigned>(text_[position_] - '0');
            if (value > (std::numeric_limits<std::uint64_t>::max() - digit) / 10) return false;
            value = value * 10 + digit;
            ++position_;
        } while (position_ < text_.size() && text_[position_] >= '0' && text_[position_] <= '9');
        return true;
    }
    template <std::size_t N>
    bool Array(std::array<std::uint8_t, N>& output, std::uint8_t cap) noexcept {
        if (!Take('[')) return false;
        for (std::size_t i = 0; i < N; ++i) {
            Skip();
            std::uint64_t value = 0;
            if (!Unsigned(value)) return false;
            output[i] = static_cast<std::uint8_t>(std::min<std::uint64_t>(value, cap));
            Skip();
            if (i + 1 < N) {
                if (!Take(',')) return false;
            } else if (!Take(']')) return false;
        }
        return true;
    }
    bool Number() noexcept {
        if (position_ < text_.size() && text_[position_] == '-') ++position_;
        if (position_ >= text_.size() || text_[position_] < '0' || text_[position_] > '9') return false;
        while (position_ < text_.size() && text_[position_] >= '0' && text_[position_] <= '9') ++position_;
        if (position_ < text_.size() && text_[position_] == '.') {
            ++position_;
            if (position_ >= text_.size() || text_[position_] < '0' || text_[position_] > '9') return false;
            while (position_ < text_.size() && text_[position_] >= '0' && text_[position_] <= '9') ++position_;
        }
        if (position_ < text_.size() && (text_[position_] == 'e' || text_[position_] == 'E')) {
            ++position_;
            if (position_ < text_.size() && (text_[position_] == '+' || text_[position_] == '-')) ++position_;
            if (position_ >= text_.size() || text_[position_] < '0' || text_[position_] > '9') return false;
            while (position_ < text_.size() && text_[position_] >= '0' && text_[position_] <= '9') ++position_;
        }
        return true;
    }
    bool Literal(const char* word) noexcept {
        for (const char* p = word; *p; ++p) {
            if (!Take(*p)) return false;
        }
        return true;
    }
    bool SkipValue(int depth = 0) {
        if (depth > kMaxJsonDepth) return false;
        if (position_ >= text_.size()) return false;
        const char c = text_[position_];
        if (c == '"') {
            std::string ignored;
            return String(ignored);
        }
        if (c == '{') {
            ++position_;
            Skip();
            if (Take('}')) return true;
            while (true) {
                std::string key;
                if (!String(key)) return false;
                Skip();
                if (!Take(':')) return false;
                Skip();
                if (!SkipValue(depth + 1)) return false;
                Skip();
                if (Take('}')) return true;
                if (!Take(',')) return false;
                Skip();
            }
        }
        if (c == '[') {
            ++position_;
            Skip();
            if (Take(']')) return true;
            while (true) {
                if (!SkipValue(depth + 1)) return false;
                Skip();
                if (Take(']')) return true;
                if (!Take(',')) return false;
                Skip();
            }
        }
        if (c == 't') return Literal("true");
        if (c == 'f') return Literal("false");
        if (c == 'n') return Literal("null");
        return Number();
    }

    const std::string& text_;
    std::size_t position_ = 0;
};

} // namespace

std::uint32_t TotalSpentPoints(const UpgradeProfile& p) noexcept {
    std::uint32_t total = 0;
    for (const auto rank : p.elementRanks) total += rank;
    for (const auto rank : p.formRanks) total += rank;
    for (const auto rank : p.passiveRanks) total += rank;
    std::uint64_t mask = p.unlockedMagicksMask & kValidMagickMask;
    while (mask) { total += static_cast<std::uint32_t>(mask & 1u); mask >>= 1; }
    return total;
}

bool IsMagickUnlocked(const UpgradeProfile& p, MagickType type) noexcept {
    std::uint64_t bit = 0;
    return MagickBit(type, bit) && (p.unlockedMagicksMask & bit) != 0;
}

bool IsMagickImplemented(MagickType type) noexcept {
    switch (type) {
    case MagickType::Haste: case MagickType::Grease: case MagickType::Rain:
    case MagickType::Nullify: case MagickType::Fear: case MagickType::Invisibility:
    case MagickType::Thunderbolt: case MagickType::Blizzard: case MagickType::Tornado:
    case MagickType::Teleport: case MagickType::Conflagration: case MagickType::Thunderstorm:
    case MagickType::MeteorShower: case MagickType::Vortex: return true;
    default: return false;
    }
}

std::uint8_t MagickRequiredLevel(MagickType type) noexcept {
    switch (type) {
    case MagickType::Haste: case MagickType::Grease: case MagickType::Rain: case MagickType::Revive: return 1;
    case MagickType::Nullify: case MagickType::Fear: case MagickType::Invisibility: case MagickType::Charm:
    case MagickType::TractorPull: return 6;
    case MagickType::Thunderbolt: case MagickType::Blizzard: case MagickType::Tornado:
    case MagickType::SummonUndead: case MagickType::ChainLightning: case MagickType::Confuse: return 12;
    case MagickType::Teleport: case MagickType::Conflagration: case MagickType::TimeWarp:
    case MagickType::Corporealize: case MagickType::Portal: case MagickType::Levitate:
    case MagickType::ProppsPartyPlasma: return 18;
    case MagickType::Thunderstorm: case MagickType::SummonElemental: case MagickType::SummonPhoenix:
    case MagickType::Wave: case MagickType::JudgementSpray: case MagickType::PerformanceEnchantment: return 24;
    case MagickType::MeteorShower: case MagickType::Vortex: case MagickType::SummonDeath:
    case MagickType::Napalm: case MagickType::Amalgameddon: case MagickType::CrashToDesktop: return 30;
    }
    return 255;
}

std::uint8_t ArcanumRequiredLevel(ArcanumPassive passive) noexcept {
    switch (passive) {
    case ArcanumPassive::ElementalConvergence: case ArcanumPassive::CatalystMastery: return 1;
    case ArcanumPassive::SwiftInvocation: case ArcanumPassive::AegisReflex: return 6;
    case ArcanumPassive::GrimoireSavant: case ArcanumPassive::ArcaneChanneling: return 12;
    default: return 255;
    }
}

const char* ElementSkillName(ElementSkill skill) noexcept {
    switch (skill) {
    case ElementSkill::Fire: return "Fire"; case ElementSkill::Cold: return "Cold";
    case ElementSkill::Lightning: return "Lightning"; case ElementSkill::Earth: return "Earth";
    case ElementSkill::Arcane: return "Arcane"; case ElementSkill::Water: return "Water";
    case ElementSkill::Life: return "Life"; case ElementSkill::Shield: return "Shield";
    default: return "Unknown";
    }
}
char ElementSkillKey(ElementSkill skill) noexcept {
    switch (skill) {
    case ElementSkill::Fire: return 'F'; case ElementSkill::Cold: return 'R';
    case ElementSkill::Lightning: return 'A'; case ElementSkill::Earth: return 'D';
    case ElementSkill::Arcane: return 'S'; case ElementSkill::Water: return 'Q';
    case ElementSkill::Life: return 'W'; case ElementSkill::Shield: return 'E';
    default: return '?';
    }
}
const char* FormSkillName(FormSkill skill) noexcept {
    switch (skill) {
    case FormSkill::Beam: return "Beam"; case FormSkill::Projectile: return "Projectile";
    case FormSkill::Spray: return "Spray"; case FormSkill::Lightning: return "Lightning";
    case FormSkill::Area: return "Area"; case FormSkill::Weapon: return "Weapon";
    default: return "Unknown";
    }
}
const char* ArcanumPassiveName(ArcanumPassive passive) noexcept {
    switch (passive) {
    case ArcanumPassive::ElementalConvergence: return "Elemental Convergence";
    case ArcanumPassive::CatalystMastery: return "Catalyst Mastery";
    case ArcanumPassive::SwiftInvocation: return "Swift Invocation";
    case ArcanumPassive::AegisReflex: return "Aegis Reflex";
    case ArcanumPassive::GrimoireSavant: return "Grimoire Savant";
    case ArcanumPassive::ArcaneChanneling: return "Arcane Channeling";
    default: return "Unknown";
    }
}

const char* MagickRecipeKeys(MagickType type) noexcept {
    switch (type) {
    case MagickType::Revive: return "W-A";
    case MagickType::Grease: return "Q-D-W";
    case MagickType::Haste: return "A-S-F";
    case MagickType::Invisibility: return "S-E-QF-S";
    case MagickType::Teleport: return "A-S-A";
    case MagickType::Fear: return "R-S-E";
    case MagickType::Charm: return "W-E-D";
    case MagickType::Thunderbolt: return "QF-A-S-A";
    case MagickType::Rain: return "Q-QF";
    case MagickType::Tornado: return "D-QF-Q-QF";
    case MagickType::Blizzard: return "R-QR-R";
    case MagickType::MeteorShower: return "F-D-QF-D-F";
    case MagickType::Conflagration: return "QF-F-QF-F-QF";
    case MagickType::Thunderstorm: return "QF-QF-A-S-A";
    case MagickType::TimeWarp: return "R-E";
    case MagickType::Vortex: return "QR-S-QR-E-QR";
    case MagickType::SummonUndead: return "QR-D-S-R";
    case MagickType::SummonElemental: return "S-E-D-QF-S";
    case MagickType::SummonDeath: return "S-R-QR-R-S";
    case MagickType::SummonPhoenix: return "W-A-F";
    case MagickType::Nullify: return "S-E";
    case MagickType::Corporealize: return "S-QF-A-E-S";
    case MagickType::CrashToDesktop: return "A-A-F-W";
    case MagickType::Napalm: return "QF-D-W-F-F";
    case MagickType::Portal: return "QF-A-E";
    case MagickType::TractorPull: return "D-S";
    case MagickType::ProppsPartyPlasma: return "F-QF-S";
    case MagickType::Levitate: return "QF-S-QF";
    case MagickType::ChainLightning: return "A-A-A";
    case MagickType::Confuse: return "S-E-A";
    case MagickType::Wave: return "D-QF-D-QF-D";
    case MagickType::PerformanceEnchantment: return "W-F-A-F-W";
    case MagickType::JudgementSpray: return "QR-QR-S-E";
    case MagickType::Amalgameddon: return "S-Q-A";
    }
    return "";
}

bool CanAllocateUpgrade(const UpgradeProfile& p, UpgradeCategory category, std::size_t index,
                        std::uint8_t playerLevel, std::uint32_t unspentPoints) noexcept {
    if (unspentPoints == 0) return false;
    switch (category) {
    case UpgradeCategory::Element: return index < kElementSkillCount && p.elementRanks[index] < kMaxElementRank;
    case UpgradeCategory::Form: return index < kFormSkillCount && p.formRanks[index] < kMaxFormRank;
    case UpgradeCategory::Arcanum:
        return index < kArcanumPassiveCount && p.passiveRanks[index] < kMaxPassiveRank &&
               playerLevel >= ArcanumRequiredLevel(static_cast<ArcanumPassive>(index));
    case UpgradeCategory::Magick: {
        if (index >= kMagickCount) return false;
        const auto type = static_cast<MagickType>(index);
        return IsMagickImplemented(type) && playerLevel >= MagickRequiredLevel(type) && !IsMagickUnlocked(p, type);
    }
    }
    return false;
}

bool ApplyUpgradeAllocation(UpgradeProfile& p, UpgradeCategory category, std::size_t index,
                            std::uint8_t playerLevel, std::uint32_t unspentPoints) noexcept {
    if (!CanAllocateUpgrade(p, category, index, playerLevel, unspentPoints)) return false;
    switch (category) {
    case UpgradeCategory::Element: ++p.elementRanks[index]; break;
    case UpgradeCategory::Form: ++p.formRanks[index]; break;
    case UpgradeCategory::Arcanum: ++p.passiveRanks[index]; break;
    case UpgradeCategory::Magick: p.unlockedMagicksMask |= std::uint64_t{1} << index; break;
    }
    return true;
}

float SoftSkillBonus(std::uint8_t hard, std::int32_t soft, float perHard,
                     float perSoftOverCap, std::uint8_t cap) noexcept {
    const std::uint32_t total = static_cast<std::uint32_t>(hard) + static_cast<std::uint32_t>(std::max(0, soft));
    const std::uint32_t full = std::min<std::uint32_t>(total, cap);
    const std::uint32_t over = total > cap ? total - cap : 0;
    return 1.0f + static_cast<float>(full) * perHard + static_cast<float>(over) * perSoftOverCap;
}

float ElementDamageMultiplier(const UpgradeProfile& p, Elements element, const GearCombatStats& gear) noexcept {
    if (element == Elements::Steam) {
        const float water = ElemBonus(p, ElementSkill::Water, gear);
        const float fire = ElemBonus(p, ElementSkill::Fire, gear);
        return (1.0f + 0.5f * (water + fire)) *
               (1.0f + 0.005f * static_cast<float>(std::max(0, gear.fireMasteryPct)));
    }
    if (element == Elements::Ice) {
        const float water = ElemBonus(p, ElementSkill::Water, gear);
        const float cold = ElemBonus(p, ElementSkill::Cold, gear);
        return (1.0f + 0.5f * (water + cold)) *
               (1.0f + 0.005f * static_cast<float>(std::max(0, gear.coldMasteryPct)));
    }
    if (element == Elements::Poison) {
        return 1.0f + 0.01f * static_cast<float>(std::max(0, gear.poisMasteryPct));
    }
    ElementSkill skill = ElementSkill::Count;
    switch (element) {
    case Elements::Fire: skill = ElementSkill::Fire; break;
    case Elements::Cold: skill = ElementSkill::Cold; break;
    case Elements::Lightning: skill = ElementSkill::Lightning; break;
    case Elements::Earth: skill = ElementSkill::Earth; break;
    case Elements::Arcane: skill = ElementSkill::Arcane; break;
    case Elements::Water: skill = ElementSkill::Water; break;
    case Elements::Life: skill = ElementSkill::Life; break;
    case Elements::Shield: skill = ElementSkill::Shield; break;
    default: return 1.0f;
    }
    float multiplier = SoftSkillBonus(Rank(p.elementRanks, skill), ElementSoftSkills(skill, gear), 0.08f);
    if (skill == ElementSkill::Fire || skill == ElementSkill::Cold || skill == ElementSkill::Lightning)
        multiplier *= MasteryMultiplier(skill, gear);
    return multiplier;
}

float FormDamageMultiplier(const UpgradeProfile& p, SpellType spellType, CastType castType,
                           const GearCombatStats& gear) noexcept {
    if (castType == CastType::Self) return 1.0f;
    FormSkill form = FormSkill::Count;
    if (castType == CastType::Weapon) form = FormSkill::Weapon;
    else if (castType == CastType::Area || (spellType == SpellType::Shield && castType == CastType::Force))
        form = FormSkill::Area;
    else {
        switch (spellType) {
        case SpellType::Beam: form = FormSkill::Beam; break;
        case SpellType::Projectile: form = FormSkill::Projectile; break;
        case SpellType::Spray: form = FormSkill::Spray; break;
        case SpellType::Lightning: form = FormSkill::Lightning; break;
        default: break;
        }
    }
    if (form == FormSkill::Count) return 1.0f;
    const float perRank = form == FormSkill::Weapon ? 0.08f : 0.07f;
    float multiplier = SoftSkillBonus(Rank(p.formRanks, form), gear.allSkills, perRank, perRank * 0.375f);
    if (form == FormSkill::Weapon)
        multiplier *= 1.0f + std::min(0.25f, std::max(0, gear.strength) * 0.0015f);
    return multiplier;
}

float OverchargeBonus(const UpgradeProfile& p, const GearCombatStats& gear) noexcept {
    const float mana = static_cast<float>(std::max(0, gear.maxMana));
    const float rank = static_cast<float>(std::min(Rank(p, ArcanumPassive::ArcaneChanneling), kMaxPassiveRank));
    const float base = 0.12f + 0.28f * (mana / (mana + 700.0f));
    return base * (1.0f + 0.08f * rank);
}
float ArcaneChannelingBonus(const UpgradeProfile& p, const GearCombatStats& gear) noexcept {
    return OverchargeBonus(p, gear);
}
float ShieldHpMultiplier(const UpgradeProfile& p, const GearCombatStats& gear,
                         float overchargeFactor) noexcept {
    const float factor = std::min(1.0f, std::max(0.0f, overchargeFactor));
    return (1.0f + ElemBonus(p, ElementSkill::Shield, gear)) *
           (1.0f + OverchargeBonus(p, gear) * factor);
}
float OverchargeManaCost(const UpgradeProfile& p, std::uint8_t playerLevel, std::uint8_t slotCount,
                         ManaSpendKind kind) noexcept {
    const float level = static_cast<float>(std::min<std::uint8_t>(99, std::max<std::uint8_t>(1, playerLevel)));
    const float lvlFactor = 1.0f + 0.03f * (level - 1.0f);
    const float rank = static_cast<float>(std::min(Rank(p, ArcanumPassive::ArcaneChanneling), kMaxPassiveRank));
    const float efficiency = 1.0f - 0.06f * rank;
    const float slots = static_cast<float>(std::min<std::uint8_t>(5, std::max<std::uint8_t>(1, slotCount)));
    float base = 0.0f;
    switch (kind) {
    case ManaSpendKind::DirectCast: base = 3.0f + 1.5f * slots; break;
    case ManaSpendKind::ChannelTick: base = 1.2f + 0.55f * slots; break;
    case ManaSpendKind::SelfHeal: base = 3.0f + 1.2f * slots; break;
    case ManaSpendKind::SelfShield: base = 4.0f + 1.0f * slots; break;
    case ManaSpendKind::ShieldBoost: base = 2.5f; break;
    case ManaSpendKind::PersonalShieldTick: base = 2.5f; break;
    }
    return base * lvlFactor * efficiency;
}
float OverchargeSpendFraction(float currentMana, float cost) noexcept {
    if (cost <= 0.0f || currentMana < 1.0f || currentMana < cost * 0.25f) return 0.0f;
    if (currentMana >= cost) return 1.0f;
    return currentMana / cost;
}
float ManaShieldAbsorbRatio(const UpgradeProfile& p) noexcept {
    const float rank = static_cast<float>(std::min(Rank(p, ArcanumPassive::ArcaneChanneling), kMaxPassiveRank));
    return 0.20f + 0.06f * rank;
}
float ManaShieldCostPerHp(const UpgradeProfile& p) noexcept {
    const float rank = static_cast<float>(std::min(Rank(p, ArcanumPassive::ArcaneChanneling), kMaxPassiveRank));
    return 1.0f - 0.06f * rank;
}
float CastCooldownScale(const GearCombatStats& gear) noexcept {
    constexpr float fcrScale[] = {1.00f, 0.95f, 0.90f, 0.85f, 0.80f, 0.75f};
    return fcrScale[FcrBreakpoint(gear.fcr)];
}
std::uint32_t SpellCastCooldownMs(SpellType spellType, CastType castType,
                                  const GearCombatStats& gear) noexcept {
    std::uint32_t ms = 0;
    switch (castType) {
    case CastType::Self: ms = 180; break;
    case CastType::Weapon: ms = 600; break;
    case CastType::Area: ms = spellType == SpellType::Lightning ? 1250 : 650; break;
    case CastType::Force:
        switch (spellType) {
        case SpellType::Projectile:
        case SpellType::Push: ms = 330; break;
        case SpellType::Shield: ms = 650; break;
        case SpellType::Lightning: ms = 1150; break;
        case SpellType::Beam:
        case SpellType::Spray: ms = 200; break;
        default: ms = 330; break;
        }
        break;
    }
    const auto scaled = static_cast<std::uint32_t>(std::lround(ms * CastCooldownScale(gear)));
    return std::max(120u, scaled);
}
std::uint32_t WeaponImbueCooldownMs(const GearCombatStats& gear) noexcept {
    const auto scaled = static_cast<std::uint32_t>(std::lround(250.0f * CastCooldownScale(gear)));
    return std::max(120u, scaled);
}
std::uint32_t ShieldBoostCooldownMs() noexcept { return 250u; }
std::uint32_t MagickCastCooldownMs(MagickType type, const GearCombatStats& gear) noexcept {
    std::uint32_t ms = 1400;
    switch (type) {
    case MagickType::Teleport: ms = 250; break;
    case MagickType::Haste:
    case MagickType::Fear:
    case MagickType::Invisibility:
    case MagickType::Nullify:
    case MagickType::Revive:
    case MagickType::Charm:
    case MagickType::TimeWarp: ms = 550; break;
    case MagickType::Thunderbolt:
    case MagickType::Tornado:
    case MagickType::Conflagration:
    case MagickType::Grease: ms = 850; break;
    case MagickType::Rain:
    case MagickType::Blizzard:
    case MagickType::MeteorShower:
    case MagickType::Thunderstorm:
    case MagickType::Vortex:
    default: ms = 1400; break;
    }
    const auto scaled = static_cast<std::uint32_t>(std::lround(ms * CastCooldownScale(gear)));
    return std::max(150u, scaled);
}
std::uint32_t MagickIndividualCooldownMs(MagickType type) noexcept {
    switch (type) {
    case MagickType::Thunderbolt: return 1500;
    case MagickType::Grease: return 2000;
    case MagickType::Conflagration:
    case MagickType::Fear: return 3000;
    case MagickType::Tornado: return 4000;
    case MagickType::Rain:
    case MagickType::Blizzard:
    case MagickType::MeteorShower:
    case MagickType::Thunderstorm:
    case MagickType::Vortex: return 5000;
    case MagickType::Teleport:
    case MagickType::Haste:
    case MagickType::Invisibility:
    case MagickType::Nullify:
    default: return 0;
    }
}
float ShieldBoostMultiplier(const UpgradeProfile& p) noexcept {
    return 1.0f + Rank(p.elementRanks, ElementSkill::Shield) * 0.05f;
}
float WardDurationBonusSec(const UpgradeProfile& p) noexcept {
    return static_cast<float>(Rank(p.elementRanks, ElementSkill::Shield));
}
float ChargeTimeScale(const UpgradeProfile& p, const GearCombatStats& gear) noexcept {
    constexpr float fcrScale[] = {1.0f, 0.96f, 0.93f, 0.89f, 0.84f, 0.80f};
    return std::max(0.0f, (1.0f - Rank(p.formRanks, FormSkill::Projectile) * 0.03f) *
                              fcrScale[FcrBreakpoint(gear.fcr)]);
}
float BeamTurnSpeedMultiplier(const UpgradeProfile& p) noexcept {
    return 1.0f + Rank(p.formRanks, FormSkill::Beam) * 0.04f;
}
float BeamDurationBonusSec(const UpgradeProfile& p) noexcept { return Rank(p.formRanks, FormSkill::Beam) * 0.2f; }
float SprayRangeMultiplier(const UpgradeProfile& p) noexcept { return 1.0f + Rank(p.formRanks, FormSkill::Spray) * 0.03f; }
float LightningRangeMultiplier(const UpgradeProfile& p) noexcept { return 1.0f + Rank(p.formRanks, FormSkill::Lightning) * 0.03f; }
std::uint8_t LightningExtraJumps(const UpgradeProfile& p) noexcept {
    const auto rank = Rank(p.elementRanks, ElementSkill::Lightning);
    return static_cast<std::uint8_t>((rank >= 5 ? 1 : 0) + (rank >= 10 ? 1 : 0));
}
float AreaRadiusMultiplier(const UpgradeProfile& p) noexcept { return 1.0f + Rank(p.formRanks, FormSkill::Area) * 0.025f; }
float TrapLifetimeMultiplier(const UpgradeProfile& p) noexcept { return 1.0f + Rank(p.formRanks, FormSkill::Area) * 0.05f; }
float WeaponRangeMultiplier(const UpgradeProfile& p) noexcept { return 1.0f + Rank(p.formRanks, FormSkill::Weapon) * 0.03f; }
float KnockbackMultiplier(const UpgradeProfile& p, Elements elements) noexcept {
    float bonus = 0.0f;
    if (HasElement(elements, Elements::Earth)) bonus += Rank(p.elementRanks, ElementSkill::Earth) * 0.04f;
    if (HasElement(elements, Elements::Water)) bonus += Rank(p.elementRanks, ElementSkill::Water) * 0.05f;
    return 1.0f + bonus;
}
float BurningDotMultiplier(const UpgradeProfile& p) noexcept {
    return 1.0f + Rank(p.elementRanks, ElementSkill::Fire) * 0.06f;
}
float ColdDurationMultiplier(const UpgradeProfile& p) noexcept {
    return 1.0f + Rank(p.elementRanks, ElementSkill::Cold) * 0.04f +
           Rank(p, ArcanumPassive::CatalystMastery) * 0.05f;
}
float QueueSpeedPenaltyPerSlotPct(const UpgradeProfile& p) noexcept {
    return 12.0f - static_cast<float>(std::min(Rank(p, ArcanumPassive::SwiftInvocation), kMaxPassiveRank));
}
float MultiElementPiercePct(const UpgradeProfile& p, Elements elements) noexcept {
    constexpr Elements base[] = {Elements::Earth, Elements::Water, Elements::Cold, Elements::Fire,
                                 Elements::Lightning, Elements::Arcane, Elements::Life, Elements::Ice,
                                 Elements::Steam, Elements::Poison};
    unsigned distinct = 0;
    for (Elements element : base) if (HasElement(elements, element)) ++distinct;
    const unsigned rank = Rank(p, ArcanumPassive::ElementalConvergence);
    return distinct >= 2 ? static_cast<float>((distinct - 1) * 2 * rank) : 0.0f;
}
float ReactionBonusMultiplier(const UpgradeProfile& p) noexcept {
    return 1.0f + Rank(p, ArcanumPassive::CatalystMastery) * 0.06f;
}
float AegisOverkillMitigation(const UpgradeProfile& p) noexcept {
    return std::min(Rank(p, ArcanumPassive::AegisReflex), kMaxPassiveRank) * 0.15f;
}

float MagickPowerMultiplier(const UpgradeProfile& p, MagickType type, const GearCombatStats& gear) noexcept {
    float elemental = 1.0f;
    switch (type) {
    case MagickType::Thunderbolt: case MagickType::Thunderstorm: case MagickType::ChainLightning:
        elemental = ElementDamageMultiplier(p, Elements::Lightning, gear); break;
    case MagickType::Conflagration: case MagickType::Napalm:
        elemental = ElementDamageMultiplier(p, Elements::Fire, gear); break;
    case MagickType::Blizzard: case MagickType::JudgementSpray:
        elemental = ElementDamageMultiplier(p, Elements::Ice, gear); break;
    case MagickType::MeteorShower:
        elemental = 0.5f * (ElementDamageMultiplier(p, Elements::Fire, gear) +
                            ElementDamageMultiplier(p, Elements::Earth, gear)); break;
    case MagickType::Tornado: case MagickType::Wave:
        elemental = 0.5f * (ElementDamageMultiplier(p, Elements::Earth, gear) +
                            ElementDamageMultiplier(p, Elements::Water, gear)); break;
    case MagickType::Vortex: case MagickType::ProppsPartyPlasma:
        elemental = ElementDamageMultiplier(p, Elements::Arcane, gear); break;
    default: break;
    }
    const float savant = 1.0f + Rank(p, ArcanumPassive::GrimoireSavant) * 0.04f;
    return elemental * savant;
}
float MagickDurationMultiplier(const UpgradeProfile& p) noexcept {
    return 1.0f + Rank(p, ArcanumPassive::GrimoireSavant) * 0.04f;
}
float IceShardSpreadScale(const GearCombatStats& gear) noexcept {
    return std::max(0.75f, 1.0f - std::max(0, gear.dexterity) * 0.001f);
}

std::string SerializeUpgradeProfile(const UpgradeProfile& p) {
    std::string text = "{\"e\":[";
    auto append = [&text](const auto& values, std::uint8_t cap) {
        for (std::size_t i = 0; i < values.size(); ++i) {
            if (i) text += ',';
            text += std::to_string(std::min<std::uint8_t>(values[i], cap));
        }
    };
    append(p.elementRanks, kMaxElementRank);
    text += "],\"f\":["; append(p.formRanks, kMaxFormRank);
    text += "],\"p\":["; append(p.passiveRanks, kMaxPassiveRank);
    text += "],\"m\":" + std::to_string(p.unlockedMagicksMask & kValidMagickMask) + "}";
    return text;
}
bool DeserializeUpgradeProfile(const std::string& text, UpgradeProfile& out) {
    try {
        UpgradeProfile parsed{};
        JsonReader reader(text);
        if (!reader.Parse(parsed)) return false;
        std::uint64_t implementedMask = 0;
        for (std::size_t i = 0; i < kMagickCount; ++i) {
            const auto type = static_cast<MagickType>(i);
            if (IsMagickImplemented(type)) implementedMask |= std::uint64_t{1} << i;
        }
        parsed.unlockedMagicksMask &= kValidMagickMask & implementedMask;
        out = parsed;
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace magicka
