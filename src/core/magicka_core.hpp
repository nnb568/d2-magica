#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace magicka {

enum class Elements : std::uint16_t {
    None = 0x000,
    Earth = 0x001,
    Physical = Earth,
    Water = 0x002,
    Cold = 0x004,
    Fire = 0x008,
    Lightning = 0x010,
    Arcane = 0x020,
    Life = 0x040,
    Shield = 0x080,
    Ice = 0x100,
    Steam = 0x200,
    Poison = 0x400,
    PhysicalElements = Earth | Ice,
    Beams = Arcane | Life,
    StatusEffects = Water | Cold | Fire | Life | Steam | Poison,
    Instant = Earth | Lightning | Arcane | Life | Ice | Steam,
    InstantNonPhysical = Lightning | Arcane | Life | Steam,
    All = 0x7ff
};

constexpr Elements operator|(Elements lhs, Elements rhs) noexcept {
    return static_cast<Elements>(static_cast<std::uint16_t>(lhs) | static_cast<std::uint16_t>(rhs));
}
constexpr Elements operator&(Elements lhs, Elements rhs) noexcept {
    return static_cast<Elements>(static_cast<std::uint16_t>(lhs) & static_cast<std::uint16_t>(rhs));
}
constexpr Elements operator^(Elements lhs, Elements rhs) noexcept {
    return static_cast<Elements>(static_cast<std::uint16_t>(lhs) ^ static_cast<std::uint16_t>(rhs));
}
constexpr Elements operator~(Elements value) noexcept {
    return static_cast<Elements>(~static_cast<std::uint16_t>(value) & 0x7ffu);
}
constexpr Elements& operator|=(Elements& lhs, Elements rhs) noexcept { return lhs = lhs | rhs; }
constexpr Elements& operator&=(Elements& lhs, Elements rhs) noexcept { return lhs = lhs & rhs; }
constexpr Elements& operator^=(Elements& lhs, Elements rhs) noexcept { return lhs = lhs ^ rhs; }
constexpr bool HasElement(Elements value, Elements element) noexcept { return (value & element) != Elements::None; }

enum class StatusEffects : std::uint16_t {
    None = 0,
    Burning = 1u << 0,
    Cold = 1u << 1,
    Wet = 1u << 2,
    Frozen = 1u << 3,
    Poisoned = 1u << 4,
    Greased = 1u << 5,
    Healing = 1u << 6,
    Steamed = 1u << 7,
    Bleeding = 1u << 8
};
constexpr StatusEffects operator|(StatusEffects lhs, StatusEffects rhs) noexcept {
    return static_cast<StatusEffects>(static_cast<std::uint16_t>(lhs) | static_cast<std::uint16_t>(rhs));
}
constexpr StatusEffects operator&(StatusEffects lhs, StatusEffects rhs) noexcept {
    return static_cast<StatusEffects>(static_cast<std::uint16_t>(lhs) & static_cast<std::uint16_t>(rhs));
}
constexpr StatusEffects operator~(StatusEffects value) noexcept {
    return static_cast<StatusEffects>(~static_cast<std::uint16_t>(value));
}
constexpr StatusEffects& operator|=(StatusEffects& lhs, StatusEffects rhs) noexcept { return lhs = lhs | rhs; }
constexpr StatusEffects& operator&=(StatusEffects& lhs, StatusEffects rhs) noexcept { return lhs = lhs & rhs; }
constexpr bool HasStatus(StatusEffects value, StatusEffects status) noexcept { return (value & status) != StatusEffects::None; }

namespace balance {
// Wall durability & decay match Magicka 1 Barrier.cs:
// Solid HP = (1 + Earth) * 500, self-decay = 10 HP / 0.2s (50 HP/s),
// pure Ice barrier TTL = IceMagnitude * 1.0s.
constexpr float WallHitPoints = 500.0f;
constexpr float WallHpDecayPerSecond = 50.0f;
constexpr float IceWallLifetimePerStack = 1.0f;
constexpr float MineHitPoints = 250.0f;
constexpr float MineLifetime = 15.0f;
constexpr float StormHitPoints = 500.0f;
constexpr float StormLifetime = 15.0f;
} // namespace balance

struct CasterState {
    StatusEffects statuses = StatusEffects::None;
    float frozenMagnitude = 0.0f;
    float burningMagnitude = 0.0f;
    float burningDpsMultiplier = 1.0f;
    float dryTimer = 0.0f;
};

enum class AddResultCode : std::uint8_t {
    Added,
    Ignored,
    SelfElectrocuted,
    SelfIgnited
};

struct AddResult {
    AddResultCode code = AddResultCode::Ignored;
    float rawDamage = 0.0f;
    constexpr bool ElementAdded() const noexcept { return code == AddResultCode::Added; }
};

class ElementQueue {
public:
    static constexpr std::size_t Capacity = 5;

    AddResult TryAddToQueue(Elements element, CasterState* caster = nullptr) noexcept;
    std::size_t Count() const noexcept { return count_; }
    bool Empty() const noexcept { return count_ == 0; }
    bool Full() const noexcept { return count_ == Capacity; }
    Elements At(std::size_t index) const noexcept;
    Elements Combined() const noexcept;
    float SpeedMultiplier() const noexcept;
    void Clear() noexcept;

private:
    std::array<Elements, Capacity> slots_{};
    std::size_t count_ = 0;
};

enum class MagickType : std::uint8_t {
    Revive, Grease, Haste, Invisibility, Teleport, Fear, Charm, Thunderbolt,
    Rain, Tornado, Blizzard, MeteorShower, Conflagration, Thunderstorm,
    TimeWarp, Vortex, SummonUndead, SummonElemental, SummonDeath,
    SummonPhoenix, Nullify, Corporealize, CrashToDesktop,
    Napalm, Portal, TractorPull, ProppsPartyPlasma, Levitate, ChainLightning,
    Confuse, Wave, PerformanceEnchantment, JudgementSpray, Amalgameddon
};

std::optional<MagickType> TryMatchMagick(const ElementQueue& queue, bool includeDlc = false) noexcept;

// Human-readable name for a magick, e.g. "Rain" or "Thunderbolt".
const char* MagickDisplayName(MagickType type) noexcept;

struct MagickSequence {
    std::array<Elements, 5> elements{};
    std::size_t length = 0;
};
MagickSequence GetMagickSequence(MagickType type) noexcept;

enum class CastType : std::uint8_t { Force, Area, Self, Weapon };
enum class SpellType : std::uint8_t { Magick, Push, Shield, Projectile, Beam, Lightning, Spray };
enum class ShieldSubtype : std::uint8_t {
    None, Disc, Sphere, Wall, PersonalShield, StoneArmor, IceArmor,
    IcedEarthArmor, ElementalWard, Mines, Barrier, Storm
};

// A spell must be charged before release (Projectile Force, Push Force/Area).
bool RequiresCharge(SpellType type, CastType castType) noexcept;
// A spell keeps channeling while the cast button is held (Beam/Spray Force).
bool IsChanneled(SpellType type, CastType castType) noexcept;

struct StatusReaction {
    bool statusApplied = false;
    bool statusRemoved = false;
    bool becameFrozen = false;
};

StatusReaction ApplyStatusReaction(CasterState& caster, Elements element, bool selfCast = false) noexcept;
float GetDamageMultiplierForStatus(StatusEffects statuses, Elements damageElement) noexcept;
float GetDamageMultiplierForStatus(StatusEffects statuses, StatusEffects incomingStatus) noexcept;

struct SpellBlueprint {
    SpellType type = SpellType::Push;
    CastType castType = CastType::Force;
    ShieldSubtype shieldSubtype = ShieldSubtype::None;
    Elements elements = Elements::None;
    Elements wardElements = Elements::None;
    std::array<unsigned, 11> elementCounts{};
    std::array<float, 11> damageByElement{};
    float charge = 1.0f;
    float scaleAmount = 0.0f;
    float blastSize = 0.0f;
    float blastRadius = 0.0f;
    float ttl = 0.0f;
    float damage = 0.0f;
    float force = 0.0f;
    float mass = 0.0f;
    float hitPoints = 0.0f;
    float hitPointDecayPerSecond = 0.0f;
    float statusDpsMultiplier = 1.0f;
    unsigned projectileCount = 0;
    unsigned mineCount = 0;
    bool hitsAllies = false;
    bool hitsCaster = false;
    bool hasWard = false;
};

SpellBlueprint EvaluateSpell(const ElementQueue& queue, CastType castType,
                             const CasterState& caster, float charge = 1.0f) noexcept;

} // namespace magicka
