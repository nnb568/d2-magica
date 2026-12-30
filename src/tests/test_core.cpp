#include "core/magicka_core.hpp"
#include "core/monster_tactics.hpp"
#include "core/upgrades.hpp"
#include "shared/barrier_collision.hpp"
#include "shared/enemy_stone_sprites.hpp"
#include "shared/ground_fire_sprites.hpp"
#include "shared/magicka_assets.hpp"
#include "shared/monster_flags.hpp"
#include "shared/net_protocol.hpp"

#include <cmath>
#include <functional>
#include <iostream>
#include <limits>
#include <queue>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace magicka;

struct TestCase {
    std::string name;
    std::function<void()> run;
};

std::vector<TestCase> tests;

void AddTest(std::string name, std::function<void()> run) {
    tests.push_back({std::move(name), std::move(run)});
}

#define CHECK(condition) do { \
    if (!(condition)) throw std::runtime_error("check failed: " #condition); \
} while (false)

bool Near(float actual, float expected, float epsilon = 0.001f) {
    return std::fabs(actual - expected) <= epsilon;
}

ElementQueue Queue(std::initializer_list<Elements> elements) {
    ElementQueue queue;
    for (Elements element : elements) {
        const AddResult result = queue.TryAddToQueue(element);
        if (result.code != AddResultCode::Added) throw std::runtime_error("failed to construct queue");
    }
    return queue;
}

SpellBlueprint Spell(std::initializer_list<Elements> elements, CastType castType = CastType::Force,
                     const CasterState& caster = CasterState{}, float charge = 1.0f) {
    return EvaluateSpell(Queue(elements), castType, caster, charge);
}

void RegisterTests() {
    AddTest("QFASA queue", [] {
        const ElementQueue queue = Queue({Elements::Steam, Elements::Lightning, Elements::Arcane, Elements::Lightning});
        CHECK(queue.Count() == 4);
        CHECK(queue.At(0) == Elements::Steam && queue.At(1) == Elements::Lightning);
        CHECK(queue.At(2) == Elements::Arcane && queue.At(3) == Elements::Lightning);
    });
    AddTest("full queue combines sixth element", [] {
        const ElementQueue queue = Queue({Elements::Water, Elements::Water, Elements::Water,
                                          Elements::Water, Elements::Water, Elements::Fire});
        CHECK(queue.Count() == 5 && queue.Full());
        CHECK(queue.At(4) == Elements::Steam);
    });
    AddTest("Ice plus Fire reverts to Water", [] {
        const ElementQueue queue = Queue({Elements::Ice, Elements::Fire});
        CHECK(queue.Count() == 1 && queue.At(0) == Elements::Water);
    });
    AddTest("Steam plus Cold reverts to Water", [] {
        const ElementQueue queue = Queue({Elements::Steam, Elements::Cold});
        CHECK(queue.Count() == 1 && queue.At(0) == Elements::Water);
    });
    AddTest("Earth and Lightning annihilate", [] {
        const ElementQueue queue = Queue({Elements::Earth, Elements::Lightning});
        CHECK(queue.Empty());
    });
    AddTest("two Shields annihilate", [] {
        const ElementQueue queue = Queue({Elements::Shield, Elements::Shield});
        CHECK(queue.Empty());
    });
    AddTest("Amalgameddon queue through revert", [] {
        const ElementQueue queue = Queue({Elements::Arcane, Elements::Ice, Elements::Lightning, Elements::Fire});
        CHECK(queue.Count() == 3);
        CHECK(queue.At(0) == Elements::Arcane && queue.At(1) == Elements::Water && queue.At(2) == Elements::Lightning);
    });
    AddTest("Water and Lightning coexist until next add", [] {
        ElementQueue queue = Queue({Elements::Lightning, Elements::Ice, Elements::Fire});
        CHECK(queue.Count() == 2 && queue.At(0) == Elements::Lightning && queue.At(1) == Elements::Water);
        CHECK(queue.TryAddToQueue(Elements::Earth).ElementAdded());
        CHECK(queue.Count() == 1 && queue.At(0) == Elements::Water);
    });
    AddTest("queue speed multiplier at zero", [] { CHECK(Near(ElementQueue{}.SpeedMultiplier(), 1.0f)); });
    AddTest("queue speed multiplier at one", [] { CHECK(Near(Queue({Elements::Fire}).SpeedMultiplier(), 0.88f)); });
    AddTest("queue speed multiplier at two", [] { CHECK(Near(Queue({Elements::Fire, Elements::Fire}).SpeedMultiplier(), 0.76f)); });
    AddTest("queue speed multiplier at three", [] { CHECK(Near(Queue({Elements::Fire, Elements::Fire, Elements::Fire}).SpeedMultiplier(), 0.64f)); });
    AddTest("queue speed multiplier at four", [] { CHECK(Near(Queue({Elements::Fire, Elements::Fire, Elements::Fire, Elements::Fire}).SpeedMultiplier(), 0.52f)); });
    AddTest("queue speed multiplier at five", [] { CHECK(Near(Queue({Elements::Fire, Elements::Fire, Elements::Fire, Elements::Fire, Elements::Fire}).SpeedMultiplier(), 0.4f)); });
    AddTest("Wet Lightning self-hit preserves queue", [] {
        ElementQueue queue = Queue({Elements::Fire, Elements::Fire});
        CasterState caster;
        caster.statuses = StatusEffects::Wet;
        const AddResult result = queue.TryAddToQueue(Elements::Lightning, &caster);
        CHECK(result.code == AddResultCode::SelfElectrocuted && Near(result.rawDamage, 250.0f));
        CHECK(!result.ElementAdded() && queue.Count() == 2);
        CHECK(queue.At(0) == Elements::Fire && queue.At(1) == Elements::Fire);
    });
    AddTest("Greased Fire self-hit ignites and removes grease", [] {
        ElementQueue queue = Queue({Elements::Water, Elements::Earth});
        CasterState caster;
        caster.statuses = StatusEffects::Greased;
        const AddResult result = queue.TryAddToQueue(Elements::Fire, &caster);
        CHECK(result.code == AddResultCode::SelfIgnited && Near(result.rawDamage, 0.0f));
        CHECK(!result.ElementAdded() && queue.Count() == 2);
        CHECK(!HasStatus(caster.statuses, StatusEffects::Greased));
        CHECK(HasStatus(caster.statuses, StatusEffects::Burning));
        CHECK(Near(caster.burningDpsMultiplier, 4.0f));
    });
    AddTest("Steam plus Lightning is Spray", [] {
        CHECK(Spell({Elements::Steam, Elements::Lightning}).type == SpellType::Spray);
    });

    const std::vector<std::pair<std::string, Elements>> forms{
        {"Push", Elements::None}, {"Shield", Elements::Shield}, {"Projectile", Elements::Earth},
        {"Beam", Elements::Arcane}, {"Lightning", Elements::Lightning}, {"Spray", Elements::Fire}
    };
    const std::vector<std::pair<std::string, CastType>> casts{
        {"Force", CastType::Force}, {"Area", CastType::Area}, {"Self", CastType::Self}, {"Weapon", CastType::Weapon}
    };
    for (const auto& form : forms) {
        for (const auto& cast : casts) {
            AddTest(form.first + " " + cast.first + " cast", [form, cast] {
                const ElementQueue queue = form.second == Elements::None ? ElementQueue{} : Queue({form.second});
                const SpellBlueprint spell = EvaluateSpell(queue, cast.second, CasterState{});
                const SpellType expected = form.first == "Push" ? SpellType::Push :
                    form.first == "Shield" ? SpellType::Shield :
                    form.first == "Projectile" ? SpellType::Projectile :
                    form.first == "Beam" ? SpellType::Beam :
                    form.first == "Lightning" ? SpellType::Lightning : SpellType::Spray;
                CHECK(spell.type == expected && spell.castType == cast.second);
            });
        }
    }

    AddTest("Disc shield subtype", [] { CHECK(Spell({Elements::Shield}).shieldSubtype == ShieldSubtype::Disc); });
    AddTest("Sphere shield subtype", [] { CHECK(Spell({Elements::Shield}, CastType::Area).shieldSubtype == ShieldSubtype::Sphere); });
    AddTest("Wall shield subtype", [] { CHECK(Spell({Elements::Shield}, CastType::Weapon).shieldSubtype == ShieldSubtype::Wall); });
    AddTest("PersonalShield subtype", [] { CHECK(Spell({Elements::Shield}, CastType::Self).shieldSubtype == ShieldSubtype::PersonalShield); });
    AddTest("StoneArmor subtype", [] { CHECK(Spell({Elements::Shield, Elements::Earth}, CastType::Self).shieldSubtype == ShieldSubtype::StoneArmor); });
    AddTest("IceArmor subtype", [] { CHECK(Spell({Elements::Shield, Elements::Ice}, CastType::Self).shieldSubtype == ShieldSubtype::IceArmor); });
    AddTest("IcedEarthArmor subtype", [] { CHECK(Spell({Elements::Shield, Elements::Earth, Elements::Ice}, CastType::Self).shieldSubtype == ShieldSubtype::IcedEarthArmor); });
    AddTest("ElementalWard subtype", [] { CHECK(Spell({Elements::Shield, Elements::Arcane}, CastType::Self).shieldSubtype == ShieldSubtype::ElementalWard); });
    AddTest("Mines subtype", [] { CHECK(Spell({Elements::Shield, Elements::Arcane}).shieldSubtype == ShieldSubtype::Mines); });
    AddTest("Barrier subtype", [] { CHECK(Spell({Elements::Shield, Elements::Earth}).shieldSubtype == ShieldSubtype::Barrier); });
    AddTest("Ice barrier lifetime scales with Ice stacks", [] {
        const SpellBlueprint one = Spell({Elements::Shield, Elements::Ice});
        const SpellBlueprint two = Spell({Elements::Shield, Elements::Ice, Elements::Ice});
        const SpellBlueprint three = Spell({Elements::Shield, Elements::Ice, Elements::Ice, Elements::Ice});
        const SpellBlueprint arcane = Spell({Elements::Shield, Elements::Ice, Elements::Arcane});
        CHECK(one.shieldSubtype == ShieldSubtype::Barrier);
        CHECK(Near(one.ttl, 1.0f) && Near(one.hitPoints, 500.0f) && Near(one.hitPointDecayPerSecond, 50.0f));
        CHECK(Near(two.ttl, 2.0f));
        CHECK(Near(three.ttl, 3.0f));
        CHECK(arcane.shieldSubtype == ShieldSubtype::Barrier && Near(arcane.ttl, 1.0f));
    });
    AddTest("Earth and Ice-Earth barriers scale HP with Earth stacks", [] {
        const SpellBlueprint earth1 = Spell({Elements::Shield, Elements::Earth});
        const SpellBlueprint earth2 = Spell({Elements::Shield, Elements::Earth, Elements::Earth});
        const SpellBlueprint iceEarth = Spell({Elements::Shield, Elements::Earth, Elements::Ice});
        CHECK(Near(earth1.hitPoints, 1000.0f) && Near(earth1.hitPointDecayPerSecond, 50.0f) && earth1.ttl >= 20.0f);
        CHECK(Near(earth2.hitPoints, 1500.0f) && earth2.ttl >= 30.0f);
        CHECK(Near(iceEarth.hitPoints, 1000.0f) && iceEarth.ttl >= 20.0f);
    });
    AddTest("Storm subtype", [] { CHECK(Spell({Elements::Shield, Elements::Fire}).shieldSubtype == ShieldSubtype::Storm); });
    AddTest("Mines hit allies and caster", [] {
        const SpellBlueprint spell = Spell({Elements::Shield, Elements::Arcane});
        CHECK(spell.shieldSubtype == ShieldSubtype::Mines);
        CHECK(spell.hitsAllies && spell.hitsCaster);
    });
    AddTest("Storm hits allies and caster", [] {
        const SpellBlueprint spell = Spell({Elements::Shield, Elements::Fire});
        CHECK(spell.shieldSubtype == ShieldSubtype::Storm);
        CHECK(spell.hitsAllies && spell.hitsCaster);
    });
    AddTest("Self physical armor also applies ward", [] {
        const SpellBlueprint spell = Spell({Elements::Shield, Elements::Earth, Elements::Fire}, CastType::Self);
        CHECK(spell.shieldSubtype == ShieldSubtype::StoneArmor && spell.hasWard);
        CHECK(spell.wardElements == Elements::Fire);
    });
    AddTest("boulder uses quadratic Earth and Ice damage", [] {
        const SpellBlueprint spell = Spell({Elements::Earth, Elements::Earth, Elements::Ice, Elements::Ice, Elements::Ice});
        CHECK(Near(spell.damage, 150.0f * 4.0f + 275.0f * 9.0f));
    });
    AddTest("boulder adds non-physical element damage", [] {
        const SpellBlueprint spell = Spell({Elements::Earth, Elements::Fire});
        CHECK(Near(spell.damage, 150.0f + 60.0f));
    });
    AddTest("ScaleAmount uses square root of element count", [] {
        const SpellBlueprint spell = Spell({Elements::Fire, Elements::Fire, Elements::Fire, Elements::Fire});
        CHECK(Near(spell.scaleAmount, 2.0f));
        CHECK(Near(spell.damageByElement[3], 60.0f * 2.0f * 0.25f));
    });
    AddTest("BlastSize uses largest count over five", [] {
        const SpellBlueprint spell = Spell({Elements::Fire, Elements::Fire, Elements::Fire});
        CHECK(Near(spell.blastSize, std::sqrt(3.0f / 5.0f)));
    });
    AddTest("Beam TTL counts Arcane slots", [] {
        const SpellBlueprint spell = Spell({Elements::Arcane, Elements::Arcane});
        CHECK(spell.type == SpellType::Beam && Near(spell.ttl, 5.0f));
    });
    AddTest("Beam TTL counts Life slots", [] {
        const SpellBlueprint spell = Spell({Elements::Life, Elements::Life});
        CHECK(spell.type == SpellType::Beam && Near(spell.ttl, 5.0f));
    });
    AddTest("Ice shard Life damage is not double-counted", [] {
        const SpellBlueprint spell = Spell({Elements::Ice, Elements::Life, Elements::Life});
        const float expected = 275.0f + (-180.0f * std::sqrt(2.0f));
        CHECK(spell.type == SpellType::Projectile && Near(spell.damage, expected));
    });
    AddTest("IceBlade sets reach without overwriting damage", [] {
        const SpellBlueprint spell = Spell({Elements::Ice}, CastType::Weapon);
        CHECK(spell.type == SpellType::Projectile && spell.projectileCount == 1);
        CHECK(Near(spell.blastRadius, 5.0f));
        CHECK(spell.damage > 100.0f);
    });
    AddTest("Beam Area keeps scaled damage", [] {
        const SpellBlueprint spell = Spell({Elements::Arcane, Elements::Arcane}, CastType::Area);
        CHECK(spell.type == SpellType::Beam);
        CHECK(Near(spell.damageByElement[5], 225.0f));
        CHECK(Near(spell.ttl, 0.0f));
    });
    AddTest("Beam Self uses self damage and one-second TTL", [] {
        const SpellBlueprint spell = Spell({Elements::Arcane, Elements::Arcane}, CastType::Self);
        CHECK(spell.type == SpellType::Beam && spell.hitsCaster);
        CHECK(Near(spell.ttl, 1.0f));
        CHECK(Near(spell.damage, 200.0f));
    });
    AddTest("Wet caster does not double Force Lightning", [] {
        CasterState caster;
        caster.statuses = StatusEffects::Wet;
        const SpellBlueprint spell = Spell({Elements::Lightning}, CastType::Force, caster);
        CHECK(Near(spell.damageByElement[4], 250.0f));
        CHECK(Near(spell.statusDpsMultiplier, 1.0f));
    });
    AddTest("Life mines deal barrier Life damage", [] {
        const SpellBlueprint spell = Spell({Elements::Shield, Elements::Life});
        CHECK(spell.shieldSubtype == ShieldSubtype::Mines);
        CHECK(Near(spell.damage, -600.0f));
    });
    AddTest("Force flags allies and caster", [] {
        const SpellBlueprint spell = Spell({Elements::Fire}, CastType::Force);
        CHECK(spell.hitsAllies && !spell.hitsCaster);
    });
    AddTest("Area flags allies but not caster", [] {
        const SpellBlueprint spell = Spell({Elements::Fire}, CastType::Area);
        CHECK(spell.hitsAllies && !spell.hitsCaster);
    });
    AddTest("Self flags caster", [] {
        const SpellBlueprint spell = Spell({Elements::Fire}, CastType::Self);
        CHECK(spell.hitsAllies && spell.hitsCaster);
    });
    AddTest("Weapon flags allies but not caster", [] {
        const SpellBlueprint spell = Spell({Elements::Fire}, CastType::Weapon);
        CHECK(spell.hitsAllies && !spell.hitsCaster);
    });
    AddTest("shield excludes caster and ordinary ally hits", [] {
        const SpellBlueprint spell = Spell({Elements::Shield});
        CHECK(!spell.hitsAllies && !spell.hitsCaster);
    });

    AddTest("Self Fire removes Wet and dries caster", [] {
        CasterState caster;
        caster.statuses = StatusEffects::Wet;
        const StatusReaction reaction = ApplyStatusReaction(caster, Elements::Fire, true);
        CHECK(reaction.statusRemoved && !HasStatus(caster.statuses, StatusEffects::Wet));
        CHECK(Near(caster.dryTimer, 0.9f) && !HasStatus(caster.statuses, StatusEffects::Burning));
    });
    AddTest("Self Fire removes Cold", [] {
        CasterState caster;
        caster.statuses = StatusEffects::Cold;
        ApplyStatusReaction(caster, Elements::Fire, true);
        CHECK(!HasStatus(caster.statuses, StatusEffects::Cold));
    });
    AddTest("Self Fire melts Frozen", [] {
        CasterState caster;
        caster.statuses = StatusEffects::Frozen;
        caster.frozenMagnitude = 1.0f;
        caster.burningMagnitude = 1.0f;
        ApplyStatusReaction(caster, Elements::Fire, true);
        CHECK(!HasStatus(caster.statuses, StatusEffects::Frozen));
    });
    AddTest("Self Fire ignites a dry caster", [] {
        CasterState caster;
        const StatusReaction reaction = ApplyStatusReaction(caster, Elements::Fire, true);
        CHECK(reaction.statusApplied);
        CHECK(HasStatus(caster.statuses, StatusEffects::Burning));
        CHECK(Near(caster.dryTimer, 0.0f));
    });
    AddTest("Self Fire on Wet dries without igniting", [] {
        CasterState caster;
        caster.statuses = StatusEffects::Wet;
        const StatusReaction reaction = ApplyStatusReaction(caster, Elements::Fire, true);
        CHECK(reaction.statusRemoved);
        CHECK(!HasStatus(caster.statuses, StatusEffects::Wet));
        CHECK(!HasStatus(caster.statuses, StatusEffects::Burning));
        CHECK(Near(caster.dryTimer, 0.9f));
    });
    AddTest("Self Fire on Cold dries without igniting", [] {
        CasterState caster;
        caster.statuses = StatusEffects::Cold;
        ApplyStatusReaction(caster, Elements::Fire, true);
        CHECK(!HasStatus(caster.statuses, StatusEffects::Cold));
        CHECK(!HasStatus(caster.statuses, StatusEffects::Burning));
        CHECK(Near(caster.dryTimer, 0.9f));
    });
    AddTest("Greased Self Fire ignites at quadruple DPS", [] {
        CasterState caster;
        caster.statuses = StatusEffects::Greased;
        ApplyStatusReaction(caster, Elements::Fire, true);
        CHECK(!HasStatus(caster.statuses, StatusEffects::Greased));
        CHECK(HasStatus(caster.statuses, StatusEffects::Burning));
        CHECK(Near(caster.burningDpsMultiplier, 4.0f));
    });
    AddTest("RequiresCharge and IsChanneled truth table", [] {
        struct Row {
            SpellType type;
            bool chargeForce, chargeArea, chargeSelf, chargeWeapon;
            bool channelForce, channelArea, channelSelf, channelWeapon;
        };
        const Row rows[] = {
            {SpellType::Projectile, true,  false, false, false, false, false, false, false},
            {SpellType::Beam,       false, false, false, false, true,  false, false, false},
            {SpellType::Spray,      false, false, false, false, true,  false, false, false},
            {SpellType::Lightning,  false, false, false, false, true,  true,  false, false},
            {SpellType::Shield,     false, false, false, false, false, false, false, false},
            {SpellType::Push,       true,  true,  false, false, false, false, false, false}
        };
        for (const Row& row : rows) {
            CHECK(RequiresCharge(row.type, CastType::Force) == row.chargeForce);
            CHECK(RequiresCharge(row.type, CastType::Area) == row.chargeArea);
            CHECK(RequiresCharge(row.type, CastType::Self) == row.chargeSelf);
            CHECK(RequiresCharge(row.type, CastType::Weapon) == row.chargeWeapon);
            CHECK(IsChanneled(row.type, CastType::Force) == row.channelForce);
            CHECK(IsChanneled(row.type, CastType::Area) == row.channelArea);
            CHECK(IsChanneled(row.type, CastType::Self) == row.channelSelf);
            CHECK(IsChanneled(row.type, CastType::Weapon) == row.channelWeapon);
        }
    });
    AddTest("Lightning 1-stack vs 5-stack range and damage scaling", [] {
        const SpellBlueprint force1 = Spell({Elements::Lightning}, CastType::Force);
        const SpellBlueprint force5 = Spell({Elements::Lightning, Elements::Lightning, Elements::Lightning,
                                             Elements::Lightning, Elements::Lightning}, CastType::Force);
        CHECK(Near(force1.blastRadius, 4.8f) && Near(force1.damageByElement[4], 250.0f) && Near(force1.ttl, 1.0f));
        CHECK(Near(force5.blastRadius, 8.0f) && Near(force5.damageByElement[4], 250.0f * std::sqrt(5.0f)));

        const SpellBlueprint area1 = Spell({Elements::Lightning}, CastType::Area);
        const SpellBlueprint area5 = Spell({Elements::Lightning, Elements::Lightning, Elements::Lightning,
                                            Elements::Lightning, Elements::Lightning}, CastType::Area);
        CHECK(Near(area1.blastRadius, 2.4f) && Near(area1.damageByElement[4], 250.0f) && Near(area1.ttl, 1.0f));
        CHECK(Near(area5.blastRadius, 4.0f) && Near(area5.damageByElement[4], 250.0f * std::sqrt(5.0f)));
    });
    AddTest("MagickDisplayName covers every magick", [] {
        const int last = static_cast<int>(MagickType::Amalgameddon);
        for (int i = 0; i <= last; ++i) {
            const char* name = MagickDisplayName(static_cast<MagickType>(i));
            CHECK(name != nullptr && name[0] != '\0');
        }
        CHECK(std::string(MagickDisplayName(MagickType::Rain)) == "Rain");
        CHECK(std::string(MagickDisplayName(MagickType::Haste)) == "Haste");
        CHECK(std::string(MagickDisplayName(MagickType::Thunderbolt)) == "Thunderbolt");
        CHECK(std::string(MagickDisplayName(MagickType::MeteorShower)) == "Meteor Shower");
    });
    AddTest("Self Steam keeps Cold, removes Greased and applies Wet", [] {
        CasterState caster;
        caster.statuses = StatusEffects::Cold | StatusEffects::Greased;
        ApplyStatusReaction(caster, Elements::Steam, true);
        CHECK(HasStatus(caster.statuses, StatusEffects::Cold));
        CHECK(!HasStatus(caster.statuses, StatusEffects::Greased));
        CHECK(HasStatus(caster.statuses, StatusEffects::Wet) && Near(caster.dryTimer, 0.9f));
    });
    AddTest("Self Water removes Burning and Greased without applying Wet", [] {
        CasterState caster;
        caster.statuses = StatusEffects::Burning | StatusEffects::Greased;
        ApplyStatusReaction(caster, Elements::Water, true);
        CHECK(!HasStatus(caster.statuses, StatusEffects::Burning));
        CHECK(!HasStatus(caster.statuses, StatusEffects::Greased));
        CHECK(!HasStatus(caster.statuses, StatusEffects::Wet) && Near(caster.dryTimer, 0.9f));
    });
    AddTest("Self Cold removes Burning without applying Cold", [] {
        CasterState caster;
        caster.statuses = StatusEffects::Burning;
        ApplyStatusReaction(caster, Elements::Cold, true);
        CHECK(!HasStatus(caster.statuses, StatusEffects::Burning));
        CHECK(!HasStatus(caster.statuses, StatusEffects::Cold) && Near(caster.dryTimer, 0.9f));
    });
    AddTest("Self Steam with Burning dries without Wet", [] {
        CasterState caster;
        caster.statuses = StatusEffects::Burning;
        ApplyStatusReaction(caster, Elements::Steam, true);
        CHECK(!HasStatus(caster.statuses, StatusEffects::Burning));
        CHECK(!HasStatus(caster.statuses, StatusEffects::Wet) && Near(caster.dryTimer, 0.9f));
    });
    AddTest("Self Life removes Poisoned and Bleeding", [] {
        CasterState caster;
        caster.statuses = StatusEffects::Poisoned | StatusEffects::Bleeding;
        ApplyStatusReaction(caster, Elements::Life, true);
        CHECK(!HasStatus(caster.statuses, StatusEffects::Poisoned));
        CHECK(!HasStatus(caster.statuses, StatusEffects::Bleeding) && HasStatus(caster.statuses, StatusEffects::Healing));
    });
    AddTest("Wet doubles Lightning damage", [] {
        CHECK(Near(GetDamageMultiplierForStatus(StatusEffects::Wet, Elements::Lightning), 2.0f));
    });
    AddTest("Frozen triples Physical damage", [] {
        CHECK(Near(GetDamageMultiplierForStatus(StatusEffects::Frozen, Elements::Earth), 3.0f));
    });
    AddTest("Frozen triples Arcane damage", [] {
        CHECK(Near(GetDamageMultiplierForStatus(StatusEffects::Frozen, Elements::Arcane), 3.0f));
    });
    AddTest("Greased quadruples Burning", [] {
        CHECK(Near(GetDamageMultiplierForStatus(StatusEffects::Greased, StatusEffects::Burning), 4.0f));
    });

    AddTest("Grease magick Q-D-W", [] {
        CHECK(TryMatchMagick(Queue({Elements::Water, Elements::Earth, Elements::Life})) == MagickType::Grease);
    });
    AddTest("Rain magick Q-QF", [] {
        CHECK(TryMatchMagick(Queue({Elements::Water, Elements::Steam})) == MagickType::Rain);
    });
    AddTest("Thunderbolt magick QF-A-S-A", [] {
        const ElementQueue queue = Queue({Elements::Water, Elements::Fire, Elements::Lightning,
                                          Elements::Arcane, Elements::Lightning});
        CHECK(queue.Count() == 4 && queue.At(0) == Elements::Steam);
        CHECK(TryMatchMagick(queue) == MagickType::Thunderbolt);
    });
    AddTest("MeteorShower magick F-D-QF-D-F", [] {
        CHECK(TryMatchMagick(Queue({Elements::Fire, Elements::Earth, Elements::Steam, Elements::Earth, Elements::Fire})) == MagickType::MeteorShower);
    });
    AddTest("Amalgameddon requires DLC", [] {
        const ElementQueue queue = Queue({Elements::Arcane, Elements::Ice, Elements::Lightning, Elements::Fire});
        CHECK(!TryMatchMagick(queue, false));
        CHECK(TryMatchMagick(queue, true) == MagickType::Amalgameddon);
    });
    AddTest("magick element order matters", [] {
        CHECK(!TryMatchMagick(Queue({Elements::Life, Elements::Earth, Elements::Water})));
    });
    AddTest("EvaluateSpell returns a spell form, not a MagickType", [] {
        const SpellBlueprint spell = Spell({Elements::Water, Elements::Earth, Elements::Life});
        CHECK(spell.type != SpellType::Magick);
    });

    AddTest("element upgrade allocation spends one point and counts", [] {
        UpgradeProfile profile;
        CHECK(CanAllocateUpgrade(profile, UpgradeCategory::Element, 0, 1, 1));
        CHECK(ApplyUpgradeAllocation(profile, UpgradeCategory::Element, 0, 1, 1));
        CHECK(profile.elementRanks[0] == 1 && TotalSpentPoints(profile) == 1);
        CHECK(!CanAllocateUpgrade(profile, UpgradeCategory::Element, 0, 1, 0));
    });
    AddTest("element and form ranks enforce caps", [] {
        UpgradeProfile profile;
        profile.elementRanks[0] = kMaxElementRank;
        profile.formRanks[0] = kMaxFormRank;
        CHECK(!ApplyUpgradeAllocation(profile, UpgradeCategory::Element, 0, 1, 1));
        CHECK(!ApplyUpgradeAllocation(profile, UpgradeCategory::Form, 0, 1, 1));
        CHECK(!CanAllocateUpgrade(profile, UpgradeCategory::Element, kElementSkillCount, 99, 1));
    });
    AddTest("arcanum passive level gating and cap", [] {
        UpgradeProfile profile;
        CHECK(!CanAllocateUpgrade(profile, UpgradeCategory::Arcanum,
                                  static_cast<std::size_t>(ArcanumPassive::SwiftInvocation), 5, 1));
        CHECK(ApplyUpgradeAllocation(profile, UpgradeCategory::Arcanum,
                                    static_cast<std::size_t>(ArcanumPassive::SwiftInvocation), 6, 1));
        profile.passiveRanks[static_cast<std::size_t>(ArcanumPassive::SwiftInvocation)] = kMaxPassiveRank;
        CHECK(!CanAllocateUpgrade(profile, UpgradeCategory::Arcanum,
                                  static_cast<std::size_t>(ArcanumPassive::SwiftInvocation), 99, 1));
        CHECK(ArcanumRequiredLevel(ArcanumPassive::ArcaneChanneling) == 12);
    });
    AddTest("magick allocation level gates and unlocks once", [] {
        UpgradeProfile profile;
        const auto idx = static_cast<std::size_t>(MagickType::Teleport);
        CHECK(!CanAllocateUpgrade(profile, UpgradeCategory::Magick, idx, 17, 1));
        CHECK(ApplyUpgradeAllocation(profile, UpgradeCategory::Magick, idx, 18, 1));
        CHECK(IsMagickUnlocked(profile, MagickType::Teleport));
        CHECK(!CanAllocateUpgrade(profile, UpgradeCategory::Magick, idx, 99, 1));
    });
    AddTest("unimplemented magicks cannot be allocated", [] {
        UpgradeProfile profile;
        CHECK(!IsMagickImplemented(MagickType::Revive));
        CHECK(!CanAllocateUpgrade(profile, UpgradeCategory::Magick,
                                  static_cast<std::size_t>(MagickType::Revive), 99, 1));
        CHECK(IsMagickImplemented(MagickType::Vortex));
    });
    AddTest("magick tier levels match the grimoire", [] {
        CHECK(MagickRequiredLevel(MagickType::Haste) == 1);
        CHECK(MagickRequiredLevel(MagickType::Nullify) == 6);
        CHECK(MagickRequiredLevel(MagickType::Blizzard) == 12);
        CHECK(MagickRequiredLevel(MagickType::Teleport) == 18);
        CHECK(MagickRequiredLevel(MagickType::Thunderstorm) == 24);
        CHECK(MagickRequiredLevel(MagickType::MeteorShower) == 30);
    });
    AddTest("total spent counts ranks and unique unlock bits", [] {
        UpgradeProfile profile;
        profile.elementRanks[0] = 3;
        profile.formRanks[1] = 2;
        profile.passiveRanks[2] = 1;
        profile.unlockedMagicksMask = (std::uint64_t{1} << static_cast<unsigned>(MagickType::Rain)) |
                                      (std::uint64_t{1} << static_cast<unsigned>(MagickType::Haste));
        CHECK(TotalSpentPoints(profile) == 8);
    });
    AddTest("ASCII skill labels and recipe keys", [] {
        CHECK(std::string(ElementSkillName(ElementSkill::Fire)) == "Fire");
        CHECK(ElementSkillKey(ElementSkill::Arcane) == 'S');
        CHECK(std::string(FormSkillName(FormSkill::Weapon)) == "Weapon");
        CHECK(std::string(ArcanumPassiveName(ArcanumPassive::CatalystMastery)) == "Catalyst Mastery");
        CHECK(std::string(MagickRecipeKeys(MagickType::Teleport)) == "A-S-A");
        CHECK(std::string(MagickRecipeKeys(MagickType::Thunderbolt)) == "QF-A-S-A");
    });
    AddTest("Steam uses half Water and half Fire bonuses", [] {
        UpgradeProfile profile;
        profile.elementRanks[static_cast<std::size_t>(ElementSkill::Fire)] = 10;
        CHECK(Near(ElementDamageMultiplier(profile, Elements::Steam), 1.4f));
        profile.elementRanks[static_cast<std::size_t>(ElementSkill::Water)] = 10;
        CHECK(Near(ElementDamageMultiplier(profile, Elements::Steam), 1.8f));
    });
    AddTest("Ice uses half Water and half Cold bonuses", [] {
        UpgradeProfile profile;
        profile.elementRanks[static_cast<std::size_t>(ElementSkill::Cold)] = 10;
        CHECK(Near(ElementDamageMultiplier(profile, Elements::Ice), 1.4f));
        profile.elementRanks[static_cast<std::size_t>(ElementSkill::Water)] = 10;
        CHECK(Near(ElementDamageMultiplier(profile, Elements::Ice), 1.8f));
    });
    AddTest("soft skill bonuses diminish above rank ten", [] {
        CHECK(Near(SoftSkillBonus(5, 2, 0.08f), 1.56f));
        CHECK(Near(SoftSkillBonus(10, 3, 0.08f), 1.89f));
        CHECK(Near(SoftSkillBonus(2, -5, 0.08f), 1.16f));
    });
    AddTest("elemental soft skills include all and matching skills", [] {
        UpgradeProfile profile;
        GearCombatStats gear;
        gear.allSkills = 1;
        gear.fireSkills = 2;
        CHECK(Near(ElementDamageMultiplier(profile, Elements::Fire, gear), 1.24f));
    });
    AddTest("multi-element pierce counts distinct non-Shield elements", [] {
        UpgradeProfile profile;
        profile.passiveRanks[static_cast<std::size_t>(ArcanumPassive::ElementalConvergence)] = 5;
        CHECK(Near(MultiElementPiercePct(profile, Elements::Earth | Elements::Water | Elements::Fire), 20.0f));
        CHECK(Near(MultiElementPiercePct(profile, Elements::Fire | Elements::Fire | Elements::Shield), 0.0f));
        CHECK(Near(MultiElementPiercePct(profile, Elements::Steam | Elements::Fire), 10.0f));
    });
    AddTest("reaction mastery bonus multiplier", [] {
        UpgradeProfile profile;
        profile.passiveRanks[static_cast<std::size_t>(ArcanumPassive::CatalystMastery)] = 5;
        CHECK(Near(ReactionBonusMultiplier(profile), 1.30f));
    });
    AddTest("charge time scale uses projectile rank and FCR breakpoints", [] {
        UpgradeProfile profile;
        CHECK(Near(ChargeTimeScale(profile), 1.0f));
        GearCombatStats gear;
        gear.fcr = 105;
        CHECK(Near(ChargeTimeScale(profile, gear), 0.80f));
        profile.formRanks[static_cast<std::size_t>(FormSkill::Projectile)] = 10;
        CHECK(Near(ChargeTimeScale(profile), 0.70f));
        CHECK(Near(ChargeTimeScale(profile, gear), 0.56f));
        gear.fcr = 63;
        CHECK(Near(ChargeTimeScale(profile, gear), 0.588f));
    });
    AddTest("mana overcharge scales with mana and arcane channeling", [] {
        UpgradeProfile profile;
        GearCombatStats gear;
        for (int mana : {0, 100, 700, 1000, 4100}) {
            const float m = static_cast<float>(mana);
            const float base = 0.12f + 0.28f * (m / (m + 700.0f));
            profile.passiveRanks[static_cast<std::size_t>(ArcanumPassive::ArcaneChanneling)] = 0;
            gear.maxMana = mana;
            CHECK(Near(OverchargeBonus(profile, gear), base));
            CHECK(Near(ArcaneChannelingBonus(profile, gear), base));
            profile.passiveRanks[static_cast<std::size_t>(ArcanumPassive::ArcaneChanneling)] = 5;
            CHECK(Near(OverchargeBonus(profile, gear), base * 1.4f));
            CHECK(Near(ArcaneChannelingBonus(profile, gear), base * 1.4f));
        }
        profile.passiveRanks[static_cast<std::size_t>(ArcanumPassive::ArcaneChanneling)] = 10;
        gear.maxMana = 700;
        CHECK(Near(OverchargeBonus(profile, gear), 0.26f * 1.4f));
        gear.maxMana = -500;
        CHECK(Near(OverchargeBonus(profile, gear), 0.12f * 1.4f));
    });
    AddTest("overcharge mana cost scales with level, slots and efficiency", [] {
        UpgradeProfile profile;
        CHECK(Near(OverchargeManaCost(profile, 1, 3, ManaSpendKind::DirectCast), 7.5f));
        CHECK(Near(OverchargeManaCost(profile, 1, 3, ManaSpendKind::ChannelTick), 2.85f));
        CHECK(Near(OverchargeManaCost(profile, 1, 3, ManaSpendKind::SelfHeal), 6.6f));
        CHECK(Near(OverchargeManaCost(profile, 1, 3, ManaSpendKind::SelfShield), 7.0f));
        CHECK(Near(OverchargeManaCost(profile, 1, 3, ManaSpendKind::ShieldBoost), 2.5f));
        CHECK(Near(OverchargeManaCost(profile, 1, 3, ManaSpendKind::PersonalShieldTick), 2.5f));
        CHECK(Near(OverchargeManaCost(profile, 0, 0, ManaSpendKind::DirectCast), 4.5f));
        CHECK(Near(OverchargeManaCost(profile, 1, 10, ManaSpendKind::DirectCast), 10.5f));
        CHECK(Near(OverchargeManaCost(profile, 200, 1, ManaSpendKind::DirectCast), 4.5f * 3.94f));
        profile.passiveRanks[static_cast<std::size_t>(ArcanumPassive::ArcaneChanneling)] = 5;
        CHECK(Near(OverchargeManaCost(profile, 10, 3, ManaSpendKind::DirectCast), 7.5f * 1.27f * 0.7f));
        profile.passiveRanks[static_cast<std::size_t>(ArcanumPassive::ArcaneChanneling)] = 10;
        CHECK(Near(OverchargeManaCost(profile, 10, 3, ManaSpendKind::DirectCast), 7.5f * 1.27f * 0.7f));
    });
    AddTest("overcharge spend fraction clamps low mana and partial spends", [] {
        CHECK(Near(OverchargeSpendFraction(10.0f, 0.0f), 0.0f));
        CHECK(Near(OverchargeSpendFraction(10.0f, -5.0f), 0.0f));
        CHECK(Near(OverchargeSpendFraction(0.5f, 10.0f), 0.0f));
        CHECK(Near(OverchargeSpendFraction(2.0f, 10.0f), 0.0f));
        CHECK(Near(OverchargeSpendFraction(2.5f, 10.0f), 0.25f));
        CHECK(Near(OverchargeSpendFraction(4.0f, 10.0f), 0.4f));
        CHECK(Near(OverchargeSpendFraction(10.0f, 10.0f), 1.0f));
        CHECK(Near(OverchargeSpendFraction(99.0f, 10.0f), 1.0f));
    });
    AddTest("mana shield absorb and cost scale with arcane channeling", [] {
        UpgradeProfile profile;
        CHECK(Near(ManaShieldAbsorbRatio(profile), 0.20f));
        CHECK(Near(ManaShieldCostPerHp(profile), 1.0f));
        profile.passiveRanks[static_cast<std::size_t>(ArcanumPassive::ArcaneChanneling)] = 5;
        CHECK(Near(ManaShieldAbsorbRatio(profile), 0.50f));
        CHECK(Near(ManaShieldCostPerHp(profile), 0.70f));
        profile.passiveRanks[static_cast<std::size_t>(ArcanumPassive::ArcaneChanneling)] = 10;
        CHECK(Near(ManaShieldAbsorbRatio(profile), 0.50f));
        CHECK(Near(ManaShieldCostPerHp(profile), 0.70f));
    });
    AddTest("shield hp multiplier applies overcharge factor", [] {
        UpgradeProfile profile;
        GearCombatStats gear;
        gear.maxMana = 700;
        CHECK(Near(ShieldHpMultiplier(profile, gear, 1.0f), 1.26f));
        profile.elementRanks[static_cast<std::size_t>(ElementSkill::Shield)] = 10;
        CHECK(Near(ShieldHpMultiplier(profile), 1.8f));
        CHECK(Near(ShieldHpMultiplier(profile, gear, 0.0f), 1.8f));
        CHECK(Near(ShieldHpMultiplier(profile, gear, 0.5f), 1.8f * 1.13f));
        CHECK(Near(ShieldHpMultiplier(profile, gear, 1.0f), 1.8f * 1.26f));
        CHECK(Near(ShieldHpMultiplier(profile, gear, 2.0f), 1.8f * 1.26f));
        CHECK(Near(ShieldHpMultiplier(profile, gear, -1.0f), 1.8f));
    });
    AddTest("cast cooldown scale uses FCR breakpoints", [] {
        GearCombatStats gear;
        constexpr std::int32_t fcr[] = {-50, 0, 9, 10, 19, 20, 36, 37, 62, 63, 104, 105, 200};
        constexpr float expected[] = {1.00f, 1.00f, 1.00f, 0.95f, 0.95f, 0.90f, 0.90f,
                                      0.85f, 0.85f, 0.80f, 0.80f, 0.75f, 0.75f};
        for (std::size_t i = 0; i < sizeof(fcr) / sizeof(fcr[0]); ++i) {
            gear.fcr = fcr[i];
            CHECK(Near(CastCooldownScale(gear), expected[i]));
        }
    });
    AddTest("spell cast cooldown uses canonical Magicka 1 values and FCR", [] {
        GearCombatStats fast;
        fast.fcr = 105;
        CHECK(SpellCastCooldownMs(SpellType::Shield, CastType::Self) == 180u);
        CHECK(SpellCastCooldownMs(SpellType::Projectile, CastType::Weapon) == 600u);
        CHECK(SpellCastCooldownMs(SpellType::Lightning, CastType::Area) == 1250u);
        CHECK(SpellCastCooldownMs(SpellType::Projectile, CastType::Area) == 650u);
        CHECK(SpellCastCooldownMs(SpellType::Projectile, CastType::Force) == 330u);
        CHECK(SpellCastCooldownMs(SpellType::Push, CastType::Force) == 330u);
        CHECK(SpellCastCooldownMs(SpellType::Shield, CastType::Force) == 650u);
        CHECK(SpellCastCooldownMs(SpellType::Lightning, CastType::Force) == 1150u);
        CHECK(SpellCastCooldownMs(SpellType::Beam, CastType::Force) == 200u);
        CHECK(SpellCastCooldownMs(SpellType::Spray, CastType::Force) == 200u);
        CHECK(SpellCastCooldownMs(SpellType::Magick, CastType::Force) == 330u);
        CHECK(SpellCastCooldownMs(SpellType::Shield, CastType::Self, fast) == 135u);
        CHECK(SpellCastCooldownMs(SpellType::Beam, CastType::Force, fast) == 150u);
        CHECK(SpellCastCooldownMs(SpellType::Projectile, CastType::Force, fast) == 248u);
        CHECK(SpellCastCooldownMs(SpellType::Lightning, CastType::Area, fast) == 938u);
        CHECK(WeaponImbueCooldownMs() == 250u);
        CHECK(WeaponImbueCooldownMs(fast) == 188u);
        CHECK(ShieldBoostCooldownMs() == 250u);
    });
    AddTest("magick cast and individual cooldowns match Magicka 1", [] {
        GearCombatStats fast;
        fast.fcr = 105;
        CHECK(MagickCastCooldownMs(MagickType::Teleport) == 250u);
        CHECK(MagickCastCooldownMs(MagickType::Haste) == 550u);
        CHECK(MagickCastCooldownMs(MagickType::Fear) == 550u);
        CHECK(MagickCastCooldownMs(MagickType::Invisibility) == 550u);
        CHECK(MagickCastCooldownMs(MagickType::Nullify) == 550u);
        CHECK(MagickCastCooldownMs(MagickType::Revive) == 550u);
        CHECK(MagickCastCooldownMs(MagickType::Charm) == 550u);
        CHECK(MagickCastCooldownMs(MagickType::TimeWarp) == 550u);
        CHECK(MagickCastCooldownMs(MagickType::Thunderbolt) == 850u);
        CHECK(MagickCastCooldownMs(MagickType::Tornado) == 850u);
        CHECK(MagickCastCooldownMs(MagickType::Conflagration) == 850u);
        CHECK(MagickCastCooldownMs(MagickType::Grease) == 850u);
        CHECK(MagickCastCooldownMs(MagickType::Rain) == 1400u);
        CHECK(MagickCastCooldownMs(MagickType::Blizzard) == 1400u);
        CHECK(MagickCastCooldownMs(MagickType::MeteorShower) == 1400u);
        CHECK(MagickCastCooldownMs(MagickType::Thunderstorm) == 1400u);
        CHECK(MagickCastCooldownMs(MagickType::Vortex) == 1400u);
        CHECK(MagickCastCooldownMs(MagickType::Portal) == 1400u);
        CHECK(MagickCastCooldownMs(MagickType::Teleport, fast) == 188u);
        CHECK(MagickCastCooldownMs(MagickType::Haste, fast) == 413u);
        CHECK(MagickCastCooldownMs(MagickType::Thunderbolt, fast) == 638u);
        CHECK(MagickCastCooldownMs(MagickType::Rain, fast) == 1050u);

        CHECK(MagickIndividualCooldownMs(MagickType::Thunderbolt) == 1500u);
        CHECK(MagickIndividualCooldownMs(MagickType::Grease) == 2000u);
        CHECK(MagickIndividualCooldownMs(MagickType::Conflagration) == 3000u);
        CHECK(MagickIndividualCooldownMs(MagickType::Fear) == 3000u);
        CHECK(MagickIndividualCooldownMs(MagickType::Tornado) == 4000u);
        CHECK(MagickIndividualCooldownMs(MagickType::Rain) == 5000u);
        CHECK(MagickIndividualCooldownMs(MagickType::Blizzard) == 5000u);
        CHECK(MagickIndividualCooldownMs(MagickType::MeteorShower) == 5000u);
        CHECK(MagickIndividualCooldownMs(MagickType::Thunderstorm) == 5000u);
        CHECK(MagickIndividualCooldownMs(MagickType::Vortex) == 5000u);
        CHECK(MagickIndividualCooldownMs(MagickType::Teleport) == 0u);
        CHECK(MagickIndividualCooldownMs(MagickType::Haste) == 0u);
        CHECK(MagickIndividualCooldownMs(MagickType::Invisibility) == 0u);
        CHECK(MagickIndividualCooldownMs(MagickType::Nullify) == 0u);
        CHECK(MagickIndividualCooldownMs(MagickType::Charm) == 0u);
    });
    AddTest("magick power inherits element and Grimoire Savant", [] {
        UpgradeProfile profile;
        profile.elementRanks[static_cast<std::size_t>(ElementSkill::Lightning)] = 10;
        profile.passiveRanks[static_cast<std::size_t>(ArcanumPassive::GrimoireSavant)] = 5;
        CHECK(Near(MagickPowerMultiplier(profile, MagickType::Thunderbolt), 2.16f));
        CHECK(Near(MagickPowerMultiplier(profile, MagickType::Haste), 1.20f));
        CHECK(Near(MagickDurationMultiplier(profile), 1.20f));
    });
    AddTest("form damage includes Weapon skill and capped strength bonus", [] {
        UpgradeProfile profile;
        profile.formRanks[static_cast<std::size_t>(FormSkill::Weapon)] = 10;
        GearCombatStats gear;
        gear.strength = 200;
        CHECK(Near(FormDamageMultiplier(profile, SpellType::Beam, CastType::Weapon, gear), 1.8f * 1.25f));
    });
    AddTest("lightning element rank thresholds grant extra jumps", [] {
        UpgradeProfile profile;
        profile.elementRanks[static_cast<std::size_t>(ElementSkill::Lightning)] = 5;
        CHECK(LightningExtraJumps(profile) == 1);
        profile.elementRanks[static_cast<std::size_t>(ElementSkill::Lightning)] = 10;
        CHECK(LightningExtraJumps(profile) == 2);
    });
    AddTest("shield and passive utility multipliers", [] {
        UpgradeProfile profile;
        profile.elementRanks[static_cast<std::size_t>(ElementSkill::Shield)] = 10;
        profile.formRanks[static_cast<std::size_t>(FormSkill::Beam)] = 5;
        profile.passiveRanks[static_cast<std::size_t>(ArcanumPassive::SwiftInvocation)] = 5;
        profile.passiveRanks[static_cast<std::size_t>(ArcanumPassive::AegisReflex)] = 5;
        CHECK(Near(ShieldHpMultiplier(profile), 1.8f));
        CHECK(Near(ShieldBoostMultiplier(profile), 1.5f));
        CHECK(Near(WardDurationBonusSec(profile), 10.0f));
        CHECK(Near(BeamTurnSpeedMultiplier(profile), 1.2f));
        CHECK(Near(BeamDurationBonusSec(profile), 1.0f));
        CHECK(Near(QueueSpeedPenaltyPerSlotPct(profile), 7.0f));
        CHECK(Near(AegisOverkillMitigation(profile), 0.75f));
    });
    AddTest("compact upgrade JSON roundtrip", [] {
        UpgradeProfile profile;
        profile.elementRanks = {{1, 2, 3, 4, 5, 6, 7, 8}};
        profile.formRanks = {{8, 7, 6, 5, 4, 3}};
        profile.passiveRanks = {{5, 4, 3, 2, 1, 0}};
        profile.unlockedMagicksMask = (std::uint64_t{1} << static_cast<unsigned>(MagickType::Vortex)) |
                                      (std::uint64_t{1} << static_cast<unsigned>(MagickType::Haste));
        UpgradeProfile restored;
        CHECK(DeserializeUpgradeProfile(SerializeUpgradeProfile(profile), restored));
        CHECK(restored.elementRanks == profile.elementRanks);
        CHECK(restored.formRanks == profile.formRanks);
        CHECK(restored.passiveRanks == profile.passiveRanks);
        CHECK(restored.unlockedMagicksMask == profile.unlockedMagicksMask);
    });
    AddTest("upgrade JSON rejects malformed data without changing output", [] {
        UpgradeProfile profile;
        profile.elementRanks[0] = 3;
        const UpgradeProfile before = profile;
        CHECK(!DeserializeUpgradeProfile("{\"e\":[1]}", profile));
        CHECK(!DeserializeUpgradeProfile("not json", profile));
        CHECK(profile.elementRanks == before.elementRanks);
    });
    AddTest("upgrade JSON clamps ranks and masks unknown magicks", [] {
        const std::string json = "{\"e\":[99,0,0,0,0,0,0,0],\"f\":[99,0,0,0,0,0],"
                                 "\"p\":[99,0,0,0,0,0],\"m\":18446744073709551615}";
        UpgradeProfile profile;
        CHECK(DeserializeUpgradeProfile(json, profile));
        CHECK(profile.elementRanks[0] == kMaxElementRank);
        CHECK(profile.formRanks[0] == kMaxFormRank);
        CHECK(profile.passiveRanks[0] == kMaxPassiveRank);
        std::uint64_t implementedMask = 0;
        for (std::size_t i = 0; i < kMagickCount; ++i) {
            if (IsMagickImplemented(static_cast<MagickType>(i))) implementedMask |= std::uint64_t{1} << i;
        }
        CHECK(profile.unlockedMagicksMask == implementedMask);
    });
    AddTest("damageByElement sums to damage across forms", [] {
        const std::vector<std::pair<SpellBlueprint, SpellBlueprint>> cases{
            {Spell({Elements::Fire, Elements::Fire}), Spell({Elements::Fire, Elements::Fire})},
            {Spell({Elements::Ice, Elements::Ice}), Spell({Elements::Ice, Elements::Ice})},
            {Spell({Elements::Arcane, Elements::Arcane}), Spell({Elements::Arcane, Elements::Arcane})},
            {Spell({Elements::Lightning, Elements::Lightning}), Spell({Elements::Lightning})},
            {Spell({Elements::Shield}, CastType::Self), Spell({Elements::Shield, Elements::Fire}, CastType::Self)}
        };
        for (const auto& pair : cases) {
            for (const SpellBlueprint* spell : {&pair.first, &pair.second}) {
                float sum = 0.0f;
                for (const float component : spell->damageByElement) sum += component;
                CHECK(Near(sum, spell->damage));
            }
        }
    });
    AddTest("Burning target blocks Cold and Wet and sets dry timer", [] {
        CasterState caster;
        caster.statuses = StatusEffects::Burning;
        ApplyStatusReaction(caster, Elements::Cold, false);
        CHECK(!HasStatus(caster.statuses, StatusEffects::Burning));
        CHECK(!HasStatus(caster.statuses, StatusEffects::Cold));
        CHECK(Near(caster.dryTimer, 0.9f));
        CasterState wetCaster;
        wetCaster.statuses = StatusEffects::Burning;
        ApplyStatusReaction(wetCaster, Elements::Water, false);
        CHECK(!HasStatus(wetCaster.statuses, StatusEffects::Burning));
        CHECK(!HasStatus(wetCaster.statuses, StatusEffects::Wet));
        CHECK(Near(wetCaster.dryTimer, 0.9f));
    });
    AddTest("Poison mastery and Ice shard spread scale", [] {
        UpgradeProfile profile;
        GearCombatStats gear;
        gear.poisMasteryPct = 50;
        CHECK(Near(ElementDamageMultiplier(profile, Elements::Poison, gear), 1.5f));
        gear.dexterity = 100;
        CHECK(Near(IceShardSpreadScale(gear), 0.9f));
        gear.dexterity = 500;
        CHECK(Near(IceShardSpreadScale(gear), 0.75f));
    });
    AddTest("magick sequences for Haste and Thunderbolt", [] {
        const MagickSequence haste = GetMagickSequence(MagickType::Haste);
        CHECK(haste.length == 3);
        CHECK(haste.elements[0] == Elements::Lightning && haste.elements[1] == Elements::Arcane &&
              haste.elements[2] == Elements::Fire);
        const MagickSequence thunderbolt = GetMagickSequence(MagickType::Thunderbolt);
        CHECK(thunderbolt.length == 4);
        CHECK(thunderbolt.elements[0] == Elements::Steam && thunderbolt.elements[1] == Elements::Lightning &&
              thunderbolt.elements[2] == Elements::Arcane && thunderbolt.elements[3] == Elements::Lightning);
    });
    AddTest("tactics: EvaluateSteamSplit halves and clamps damage", [] {
        using namespace magicka::tactics;
        const SteamDamageSplit split = EvaluateSteamSplit(280.0f);
        CHECK(Near(split.fireDamage, 140.0f));
        CHECK(Near(split.magicDamage, 140.0f));
        const SteamDamageSplit clamped = EvaluateSteamSplit(-50.0f);
        CHECK(Near(clamped.fireDamage, 0.0f));
        CHECK(Near(clamped.magicDamage, 0.0f));
    });
    AddTest("tactics: EvaluateUndeadModifiers living vs undead tiers", [] {
        using namespace magicka::tactics;
        MonsterTacticsInfo living;
        const UndeadDamageResult livingRes = EvaluateUndeadModifiers(living, -50.0f, 100.0f);
        CHECK(Near(livingRes.healLivingAmount, 50.0f));
        CHECK(Near(livingRes.arcaneDamage, 100.0f));
        CHECK(Near(livingRes.undeadLifeDamage, 0.0f));
        CHECK(Near(livingRes.undeadArcaneHeal, 0.0f));

        MonsterTacticsInfo undead;
        undead.monFlags = kMonFlagUndead;
        const UndeadDamageResult undeadRes = EvaluateUndeadModifiers(undead, -100.0f, 100.0f);
        CHECK(Near(undeadRes.healLivingAmount, 0.0f));
        CHECK(Near(undeadRes.undeadLifeDamage, 115.0f));
        CHECK(Near(undeadRes.arcaneDamage, 35.0f));
        CHECK(Near(undeadRes.undeadArcaneHeal, 0.0f));

        MonsterTacticsInfo high;
        high.monFlags = kMonFlagUndead | kMonFlagHighUndead;
        const UndeadDamageResult highRes = EvaluateUndeadModifiers(high, -100.0f, 100.0f);
        CHECK(Near(highRes.undeadLifeDamage, 125.0f));
        CHECK(Near(highRes.arcaneDamage, 15.0f));
        CHECK(Near(highRes.undeadArcaneHeal, 25.0f));

        MonsterTacticsInfo eliteLow;
        eliteLow.monFlags = kMonFlagUndead;
        eliteLow.isChampion = true;
        const UndeadDamageResult eliteRes = EvaluateUndeadModifiers(eliteLow, -100.0f, 100.0f);
        CHECK(Near(eliteRes.undeadLifeDamage, 115.0f));
        CHECK(Near(eliteRes.arcaneDamage, 15.0f));
        CHECK(Near(eliteRes.undeadArcaneHeal, 25.0f));
    });
    AddTest("tactics: ComputeEliteInitialDefenses wards and shells", [] {
        using namespace magicka::tactics;
        MonsterTacticsInfo normal;
        EliteDefensePlan plan = ComputeEliteInitialDefenses(normal, 1000.0f);
        CHECK(plan.wardElements == Elements::None && plan.shieldType == ShieldSubtype::None);
        CHECK(Near(plan.shieldMaxHp, 0.0f));

        MonsterTacticsInfo minion;
        minion.isChampion = true;
        minion.isMinion = true;
        plan = ComputeEliteInitialDefenses(minion, 1000.0f);
        CHECK(plan.wardElements == Elements::None && plan.shieldType == ShieldSubtype::None);

        MonsterTacticsInfo fire;
        fire.isUnique = true;
        fire.enchants[0] = kEnchantFire;
        plan = ComputeEliteInitialDefenses(fire, 1000.0f);
        CHECK(plan.wardElements == Elements::Fire && plan.shieldType == ShieldSubtype::None);

        MonsterTacticsInfo cold;
        cold.isUnique = true;
        cold.enchants[0] = kEnchantCold;
        plan = ComputeEliteInitialDefenses(cold, 1000.0f);
        CHECK(plan.wardElements == Elements::Cold);

        MonsterTacticsInfo ltng;
        ltng.isUnique = true;
        ltng.enchants[0] = kEnchantLightning;
        plan = ComputeEliteInitialDefenses(ltng, 1000.0f);
        CHECK(plan.wardElements == Elements::Lightning);

        MonsterTacticsInfo magicRes;
        magicRes.isUnique = true;
        magicRes.enchants[0] = kEnchantMagicResistant;
        plan = ComputeEliteInitialDefenses(magicRes, 1000.0f);
        CHECK(plan.wardElements == Elements::Arcane);

        MonsterTacticsInfo ghostly;
        ghostly.isUnique = true;
        ghostly.enchants[0] = kEnchantGhostly;
        plan = ComputeEliteInitialDefenses(ghostly, 1000.0f);
        CHECK(plan.wardElements == Elements::Arcane);

        MonsterTacticsInfo stoneSkin;
        stoneSkin.isChampion = true;
        stoneSkin.enchants[0] = kEnchantStoneSkin;
        plan = ComputeEliteInitialDefenses(stoneSkin, 1000.0f);
        CHECK(plan.shieldType == ShieldSubtype::StoneArmor);
        CHECK(Near(plan.shieldMaxHp, 650.0f));

        MonsterTacticsInfo armoredChamp;
        armoredChamp.isChampion = true;
        armoredChamp.monFlags = kMonFlagArmoredType;
        plan = ComputeEliteInitialDefenses(armoredChamp, 1000.0f);
        CHECK(plan.shieldType == ShieldSubtype::StoneArmor);
        CHECK(Near(plan.shieldMaxHp, 400.0f));

        MonsterTacticsInfo possessedChamp;
        possessedChamp.isChampion = true;
        possessedChamp.enchants[0] = kEnchantPossessed;
        plan = ComputeEliteInitialDefenses(possessedChamp, 1000.0f);
        CHECK(plan.shieldType == ShieldSubtype::StoneArmor);
        CHECK(Near(plan.shieldMaxHp, 400.0f));

        MonsterTacticsInfo boss;
        boss.monFlags = kMonFlagBoss;
        plan = ComputeEliteInitialDefenses(boss, 1000.0f);
        CHECK(plan.shieldType == ShieldSubtype::StoneArmor);
        CHECK(Near(plan.shieldMaxHp, 350.0f));

        MonsterTacticsInfo plainUnique;
        plainUnique.isUnique = true;
        plan = ComputeEliteInitialDefenses(plainUnique, 1000.0f);
        CHECK(plan.shieldType == ShieldSubtype::PersonalShield);
        CHECK(Near(plan.shieldMaxHp, 350.0f));

        MonsterTacticsInfo armoredUnique;
        armoredUnique.isUnique = true;
        armoredUnique.monFlags = kMonFlagArmoredType;
        plan = ComputeEliteInitialDefenses(armoredUnique, 1000.0f);
        CHECK(plan.shieldType == ShieldSubtype::StoneArmor);
        CHECK(Near(plan.shieldMaxHp, 450.0f));

        MonsterTacticsInfo strongUnique;
        strongUnique.isUnique = true;
        strongUnique.enchants[0] = kEnchantExtraStrong;
        plan = ComputeEliteInitialDefenses(strongUnique, 1000.0f);
        CHECK(plan.shieldType == ShieldSubtype::StoneArmor);
        CHECK(Near(plan.shieldMaxHp, 450.0f));
    });
    AddTest("tactics: ApplyEnemyWardAndArmor wards and suppression", [] {
        using namespace magicka::tactics;
        EnemyDamagePacket dmg;
        dmg.fire = 100.0f;
        dmg.burn = 100.0f;
        dmg.cold = 100.0f;
        EnemyDefenseState def;
        def.wardElements = Elements::Fire;
        EnemyDefenseOutcome out = ApplyEnemyWardAndArmor(dmg, def);
        CHECK(Near(dmg.fire, 20.0f));
        CHECK(Near(dmg.burn, 20.0f));
        CHECK(Near(dmg.cold, 150.0f));
        CHECK(out.wardResisted && out.wardCountered);

        dmg = EnemyDamagePacket{};
        dmg.fire = 100.0f;
        dmg.cold = 100.0f;
        def = EnemyDefenseState{};
        def.wardElements = Elements::Fire | Elements::Cold;
        out = ApplyEnemyWardAndArmor(dmg, def);
        CHECK(Near(dmg.fire, 20.0f));
        CHECK(Near(dmg.cold, 20.0f));
        CHECK(!out.wardCountered);

        dmg = EnemyDamagePacket{};
        dmg.fire = 100.0f;
        dmg.cold = 100.0f;
        def = EnemyDefenseState{};
        def.wardElements = Elements::Fire;
        def.wardSuppressed = true;
        out = ApplyEnemyWardAndArmor(dmg, def);
        CHECK(Near(dmg.fire, 100.0f));
        CHECK(Near(dmg.cold, 100.0f));
        CHECK(!out.wardResisted);
    });
    AddTest("tactics: ApplyEnemyWardAndArmor StoneArmor and PersonalShield", [] {
        using namespace magicka::tactics;
        EnemyDamagePacket dmg;
        dmg.ltng = 100.0f;
        dmg.fire = 10.0f;
        dmg.mag = 10.0f;
        EnemyDefenseState def;
        def.shieldType = ShieldSubtype::StoneArmor;
        def.shieldHp = 1000.0f;
        def.shieldMaxHp = 1000.0f;
        EnemyDefenseOutcome out = ApplyEnemyWardAndArmor(dmg, def);
        CHECK(Near(dmg.ltng, 125.0f));
        CHECK(out.lightningBypassed);
        CHECK(out.armorAbsorbed);
        CHECK(Near(def.shieldHp, 1000.0f - 20.0f * 0.65f));

        dmg = EnemyDamagePacket{};
        dmg.fire = 10.0f;
        def = EnemyDefenseState{};
        def.shieldType = ShieldSubtype::StoneArmor;
        def.shieldHp = 100.0f;
        ApplyEnemyWardAndArmor(dmg, def);
        CHECK(Near(def.shieldHp, 93.5f));

        dmg = EnemyDamagePacket{};
        dmg.phys = 10.0f;
        def = EnemyDefenseState{};
        def.shieldType = ShieldSubtype::StoneArmor;
        def.shieldHp = 100.0f;
        ApplyEnemyWardAndArmor(dmg, def);
        CHECK(Near(def.shieldHp, 78.0f));

        dmg = EnemyDamagePacket{};
        dmg.phys = 10.0f;
        def = EnemyDefenseState{};
        def.shieldType = ShieldSubtype::StoneArmor;
        def.shieldHp = 100.0f;
        def.targetFrozen = true;
        ApplyEnemyWardAndArmor(dmg, def);
        CHECK(Near(def.shieldHp, 72.0f));

        dmg = EnemyDamagePacket{};
        dmg.phys = 10.0f;
        def = EnemyDefenseState{};
        def.shieldType = ShieldSubtype::StoneArmor;
        def.shieldHp = 5.0f;
        def.shieldMaxHp = 100.0f;
        out = ApplyEnemyWardAndArmor(dmg, def);
        CHECK(out.shieldBroken);
        CHECK(def.shieldType == ShieldSubtype::None);
        CHECK(Near(def.shieldHp, 0.0f));
        CHECK(Near(dmg.phys, 10.0f * (1.0f - 5.0f / 22.0f)));

        dmg = EnemyDamagePacket{};
        dmg.mag = 10.0f;
        def = EnemyDefenseState{};
        def.shieldType = ShieldSubtype::PersonalShield;
        def.shieldHp = 30.0f;
        def.shieldMaxHp = 30.0f;
        out = ApplyEnemyWardAndArmor(dmg, def);
        CHECK(out.armorAbsorbed && !out.shieldBroken);
        CHECK(Near(def.shieldHp, 15.0f));
        CHECK(Near(dmg.mag, 0.0f));

        dmg = EnemyDamagePacket{};
        dmg.mag = 10.0f;
        def = EnemyDefenseState{};
        def.shieldType = ShieldSubtype::PersonalShield;
        def.shieldHp = 10.0f;
        def.shieldMaxHp = 30.0f;
        out = ApplyEnemyWardAndArmor(dmg, def);
        CHECK(out.shieldBroken);
        CHECK(def.shieldType == ShieldSubtype::None);
        CHECK(Near(def.shieldHp, 0.0f));
        CHECK(Near(dmg.mag, 10.0f / 3.0f));
    });
    AddTest("tactics: DetermineIncomingPlayerStatus thresholds and wards", [] {
        using namespace magicka::tactics;
        IncomingPlayerHit hit;
        hit.fire = 500.0f;
        hit.cold = 500.0f;
        hit.pois = 500.0f;
        hit.fullyBlocked = true;
        CHECK(DetermineIncomingPlayerStatus(hit) == StatusEffects::None);

        hit = IncomingPlayerHit{};
        hit.playerMaxHp = 100.0f;
        hit.fire = 1.99f;
        hit.cold = 1.99f;
        hit.pois = 1.99f;
        CHECK(DetermineIncomingPlayerStatus(hit) == StatusEffects::None);

        hit = IncomingPlayerHit{};
        hit.playerMaxHp = 100.0f;
        hit.fire = 2.0f;
        hit.coldLen = 1;
        hit.poisLen = 1;
        CHECK(DetermineIncomingPlayerStatus(hit) ==
              (StatusEffects::Burning | StatusEffects::Cold | StatusEffects::Poisoned));

        hit.playerWardElements = Elements::Fire | Elements::Cold | Elements::Poison;
        CHECK(DetermineIncomingPlayerStatus(hit) == StatusEffects::None);

        hit = IncomingPlayerHit{};
        hit.attackerFlags = kMonFlagWaterDweller;
        hit.phys = 10.0f;
        CHECK(DetermineIncomingPlayerStatus(hit) == StatusEffects::Wet);
        hit.playerWardElements = Elements::Water;
        CHECK(DetermineIncomingPlayerStatus(hit) == StatusEffects::None);
    });
    AddTest("tactics: EvaluateMonsterRegenPerSec tiers", [] {
        using namespace magicka::tactics;
        MonsterTacticsInfo eliteBrute;
        eliteBrute.monFlags = kMonFlagRegenBrute;
        eliteBrute.isUnique = true;
        CHECK(Near(EvaluateMonsterRegenPerSec(eliteBrute, false, 1000.0f), 30.0f));
        CHECK(Near(EvaluateMonsterRegenPerSec(eliteBrute, true, 1000.0f), 0.0f));

        MonsterTacticsInfo elite;
        elite.isChampion = true;
        CHECK(Near(EvaluateMonsterRegenPerSec(elite, false, 1000.0f), 20.0f));

        MonsterTacticsInfo brute;
        brute.monFlags = kMonFlagRegenBrute;
        CHECK(Near(EvaluateMonsterRegenPerSec(brute, false, 1000.0f), 15.0f));

        MonsterTacticsInfo trash;
        CHECK(Near(EvaluateMonsterRegenPerSec(trash, false, 1000.0f), 0.0f));
    });

    AddTest("net: envelope rejects foreign or truncated packets", [] {
        net::PacketHeader hdr{};
        const std::uint8_t foreign[] = {0xAE, 0x05, 0x00, 'W', 'A', 'R', 'D', 'N'};
        CHECK(!net::parse_envelope(foreign, sizeof(foreign), net::kD2OpcodeS2C, hdr));
        const std::uint8_t truncated[] = {0x66, 0x10, 0x00, 'M', 'G', 'K', 1, 1};
        CHECK(!net::parse_envelope(truncated, sizeof(truncated), net::kD2OpcodeC2S, hdr));
        const std::uint8_t wrongOp[] = {0x66, 0x05, 0x00, 'M', 'G', 'K', 1, 1};
        CHECK(!net::parse_envelope(wrongOp, sizeof(wrongOp), net::kD2OpcodeS2C, hdr));
    });

    AddTest("net: C2S CastCommand + ClientInput + ProfileHello round-trip", [] {
        ElementQueue q;
        q.TryAddToQueue(Elements::Arcane);
        q.TryAddToQueue(Elements::Lightning);
        q.TryAddToQueue(Elements::Fire);
        CasterState cs{};
        shared::CastCommand cmd{};
        cmd.kind = shared::CommandKind::CastSpell;
        cmd.spell = EvaluateSpell(q, CastType::Force, cs, 0.75f);
        cmd.magick = MagickType::Thunderbolt;
        cmd.targetX = 5120;
        cmd.targetY = -4321;
        cmd.hasTarget = true;
        cmd.upgradeCategory = UpgradeCategory::Arcanum;
        cmd.upgradeIndex = 3;

        const net::Packet pkt = net::encode_c2s_cast_command(cmd);
        CHECK(pkt.size() <= net::kMaxPacketBytes);
        net::PacketHeader hdr{};
        CHECK(net::parse_envelope(pkt.data(), pkt.size(), net::kD2OpcodeC2S, hdr));
        CHECK(hdr.type == net::MsgType::C2S_CastCommand);
        shared::CastCommand out{};
        CHECK(net::decode_c2s_cast_command(hdr.body, hdr.bodyLen, out));
        CHECK(out.kind == cmd.kind);
        CHECK(out.hasTarget && out.targetX == 5120 && out.targetY == -4321);
        CHECK(out.magick == MagickType::Thunderbolt);
        CHECK(out.spell.type == cmd.spell.type);
        CHECK(out.spell.elements == cmd.spell.elements);
        CHECK(Near(out.spell.damageByElement[5], cmd.spell.damageByElement[5], 0.01f));

        shared::ClientInputSnapshot in{};
        in.liveTargetX = 4800;
        in.liveTargetY = 5200;
        in.hasLiveTarget = true;
        in.queueCount = 3;
        in.queueElements = Elements::Fire | Elements::Lightning;
        in.charging = true;
        in.chargeProgress = 0.5f;
        in.matchedMagick = MagickType::Haste;
        in.d2WeatherRaining = true;
        in.overchargeEnabled = true;
        const net::Packet inPkt = net::encode_c2s_client_input(in);
        CHECK(inPkt.size() <= 24u);
        CHECK(net::parse_envelope(inPkt.data(), inPkt.size(), net::kD2OpcodeC2S, hdr));
        shared::ClientInputSnapshot inOut{};
        CHECK(net::decode_c2s_client_input(hdr.body, hdr.bodyLen, inOut));
        CHECK(inOut.liveTargetX == 4800 && inOut.liveTargetY == 5200);
        CHECK(inOut.queueCount == 3 && inOut.overchargeEnabled && inOut.d2WeatherRaining);
        CHECK(inOut.matchedMagick == MagickType::Haste);

        UpgradeProfile prof{};
        prof.elementRanks[0] = 7;
        prof.formRanks[2] = 4;
        prof.passiveRanks[5] = 3;
        prof.unlockedMagicksMask = (1ull << static_cast<unsigned>(MagickType::Haste)) |
                                   (1ull << static_cast<unsigned>(MagickType::Teleport));
        const net::Packet hp = net::encode_c2s_profile_hello(prof);
        CHECK(net::parse_envelope(hp.data(), hp.size(), net::kD2OpcodeC2S, hdr));
        UpgradeProfile profOut{};
        CHECK(net::decode_c2s_profile_hello(hdr.body, hdr.bodyLen, profOut));
        CHECK(profOut.elementRanks[0] == 7 && profOut.formRanks[2] == 4);
        CHECK(profOut.passiveRanks[5] == 3);
        CHECK(profOut.unlockedMagicksMask == prof.unlockedMagicksMask);
    });

    AddTest("net: S2C HudState clock-skew normalization", [] {
        const std::uint32_t serverNow = 9000000u;
        const std::uint32_t clientNow = 123456u;
        shared::PlayerHudSnapshot hud{};
        hud.casterState.statuses = StatusEffects::Wet | StatusEffects::Burning;
        hud.casterState.burningMagnitude = 1.6f;
        hud.selfShieldType = ShieldSubtype::PersonalShield;
        hud.shieldHp = 320.5f;
        hud.shieldMaxHp = 500.0f;
        hud.wardElements = Elements::Fire | Elements::Cold;
        hud.wardTimerSec = 9.5f;
        hud.wardMaxTimerSec = 15.0f;
        hud.hasteActive = true;
        hud.hasteTimerSec = 6.25f;
        hud.overchargeEnabled = true;
        hud.overchargeActive = true;
        hud.overchargeBonusPct = 24.5f;
        hud.manaShieldAbsorbPct = 35.0f;
        hud.playerX = 5010;
        hud.playerY = 5020;
        hud.hasPlayerPos = true;
        hud.targetVelocityPercent = 140;
        hud.hasTargetVelocity = true;
        hud.zapFlashUntilMs = serverNow + 400u;
        hud.castCooldownStartMs = serverNow - 150u;
        hud.castCooldownUntilMs = serverNow + 350u;
        hud.magickCooldownUntilMs[static_cast<std::size_t>(MagickType::Rain)] =
            serverNow + 4200u;

        const net::Packet pkt = net::encode_s2c_hud_state(hud, serverNow);
        CHECK(pkt.size() <= net::kMaxPacketBytes);
        net::PacketHeader hdr{};
        CHECK(net::parse_envelope(pkt.data(), pkt.size(), net::kD2OpcodeS2C, hdr));
        shared::PlayerHudSnapshot out{};
        CHECK(net::decode_s2c_hud_state(hdr.body, hdr.bodyLen, clientNow, out));
        CHECK(out.casterState.statuses == (StatusEffects::Wet | StatusEffects::Burning));
        CHECK(Near(out.shieldHp, 320.5f, 0.5f));
        CHECK(out.zapFlashUntilMs == clientNow + 400u);
        CHECK(out.castCooldownStartMs == clientNow - 150u);
        CHECK(out.castCooldownUntilMs == clientNow + 350u);
        CHECK(out.magickCooldownUntilMs[static_cast<std::size_t>(MagickType::Rain)] ==
              clientNow + 4200u);
        CHECK(out.targetVelocityPercent == 140 && out.hasTargetVelocity);
    });

    AddTest("net: S2C future-delayed CastEffect & Arc clock skew", [] {
        const std::uint32_t serverNow = 5000000u;
        const std::uint32_t clientNow = 20000u;
        std::vector<shared::CastEffectVisual> fxs(2);
        fxs[0].kind = shared::CastEffectKind::MeteorFall;
        fxs[0].startX = 100; fxs[0].startY = 200;
        fxs[0].endX = 110; fxs[0].endY = 220;
        fxs[0].elements = Elements::Fire;
        fxs[0].scale = 1.5f;
        fxs[0].startTickMs = serverNow;
        fxs[0].expiresTickMs = serverNow + 420u;
        // Future-delayed impact burst (like Blizzard/Meteor).
        fxs[1].kind = shared::CastEffectKind::ImpactBurst;
        fxs[1].startX = 110; fxs[1].startY = 220;
        fxs[1].endX = 110; fxs[1].endY = 220;
        fxs[1].elements = Elements::Fire;
        fxs[1].scale = 3.0f;
        fxs[1].startTickMs = serverNow + 340u;
        fxs[1].expiresTickMs = serverNow + 890u;

        const auto pkts = net::encode_s2c_cast_effect_events(fxs, serverNow);
        CHECK(pkts.size() == 1u);
        CHECK(pkts[0].size() <= net::kMaxPacketBytes);
        net::PacketHeader hdr{};
        CHECK(net::parse_envelope(pkts[0].data(), pkts[0].size(), net::kD2OpcodeS2C, hdr));
        std::vector<shared::CastEffectVisual> out;
        CHECK(net::decode_s2c_cast_effect_events(hdr.body, hdr.bodyLen, clientNow, out));
        CHECK(out.size() == 2u);
        CHECK(out[0].startTickMs == clientNow && out[0].expiresTickMs == clientNow + 420u);
        CHECK(out[1].startTickMs == clientNow + 340u && out[1].expiresTickMs == clientNow + 890u);
    });

    AddTest("net: S2C multi-part WorldSnapshot & UnitStatuses reassembly", [] {
        const std::uint32_t serverNow = 100000u;
        const std::uint32_t clientNow = 5000u;
        std::vector<shared::WorldObjectVisual> objs(50);
        for (std::size_t i = 0; i < objs.size(); ++i) {
            objs[i].kind = shared::WorldObjectKind::StoneWall;
            objs[i].x = 4000 + static_cast<std::int32_t>(i);
            objs[i].y = 5000 - static_cast<std::int32_t>(i);
            objs[i].dirX = 100;
            objs[i].dirY = -50;
            objs[i].radius = 2.0f;
            objs[i].hpRatio = 0.8f;
            objs[i].elements = Elements::Earth | Elements::Arcane;
            objs[i].expiresTickMs = serverNow + 5000u;
        }
        const auto pkts = net::encode_s2c_world_snapshots(objs, serverNow, 7u);
        CHECK(pkts.size() == 3u);
        net::MultipartAssembler<shared::WorldObjectVisual> asmWorld;
        std::vector<shared::WorldObjectVisual> completed;
        // Deliver out of order: part 2, part 0, part 1.
        const std::size_t order[] = {2u, 0u, 1u};
        for (std::size_t step = 0; step < 3u; ++step) {
            const auto& p = pkts[order[step]];
            CHECK(p.size() <= net::kMaxPacketBytes);
            net::PacketHeader hdr{};
            CHECK(net::parse_envelope(p.data(), p.size(), net::kD2OpcodeS2C, hdr));
            net::MultipartChunkHeader ch{};
            std::vector<shared::WorldObjectVisual> part;
            CHECK(net::decode_s2c_world_snapshot_part(hdr.body, hdr.bodyLen, clientNow, ch, part));
            const bool done = asmWorld.push(ch, std::move(part), completed);
            CHECK(done == (step == 2u));
        }
        CHECK(completed.size() == 50u);
        CHECK(completed[0].x == 4000 && completed[49].x == 4049);

        // Remote player + monster UnitStatusVisual round-trip with tiny shield ratio > 0.
        std::vector<shared::UnitStatusVisual> units(2);
        units[0].unitId = 2u;
        units[0].unitType = 0u;
        units[0].hasteActive = true;
        units[0].shieldType = ShieldSubtype::IcedEarthArmor;
        units[0].shieldHpRatio = 0.02f; // must stay > 0 after 4-bit pack
        units[0].wardElements = Elements::Lightning;
        units[1].unitId = 999u;
        units[1].unitType = 1u;
        units[1].wardSuppressed = true;
        units[1].statuses = StatusEffects::Frozen;
        const auto upkts = net::encode_s2c_unit_statuses(units, serverNow, 3u);
        CHECK(upkts.size() == 1u);
        net::PacketHeader uhdr{};
        CHECK(net::parse_envelope(upkts[0].data(), upkts[0].size(), net::kD2OpcodeS2C, uhdr));
        net::MultipartChunkHeader uch{};
        std::vector<shared::UnitStatusVisual> upart;
        CHECK(net::decode_s2c_unit_statuses_part(uhdr.body, uhdr.bodyLen, clientNow, uch, upart));
        CHECK(upart.size() == 2u);
        CHECK(upart[0].unitType == 0u && upart[0].hasteActive);
        CHECK(upart[0].shieldType == ShieldSubtype::IcedEarthArmor && upart[0].shieldHpRatio > 0.0f);
        CHECK(upart[1].unitType == 1u && upart[1].wardSuppressed && upart[1].statuses == StatusEffects::Frozen);
    });

    AddTest("barrier_collision_sphere_is_8connected_leakproof", [] {
        shared::BarrierSpec sphere{};
        sphere.kind = shared::WorldObjectKind::ShieldSphere;
        sphere.actNo = 0u;
        sphere.x = 100;
        sphere.y = 100;
        sphere.radius = 5.5f;

        std::unordered_set<shared::BarrierTileKey, shared::BarrierTileKeyHash> tiles;
        shared::rasterize_barrier_tiles(sphere, tiles);
        CHECK(!tiles.empty());
        // Center (caster pos) must remain open.
        CHECK(tiles.find(shared::BarrierTileKey{0u, 100, 100}) == tiles.end());

        // 8-connected BFS (including diagonal moves) from inside the sphere must
        // NEVER escape past radius 8.
        std::unordered_set<shared::BarrierTileKey, shared::BarrierTileKeyHash> visited;
        std::queue<std::pair<int, int>> q;
        q.push({100, 100});
        visited.insert(shared::BarrierTileKey{0u, 100, 100});
        bool escaped = false;
        while (!q.empty()) {
            const auto [cx, cy] = q.front();
            q.pop();
            if (std::abs(cx - 100) > 8 || std::abs(cy - 100) > 8) {
                escaped = true;
                break;
            }
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (dx == 0 && dy == 0) continue;
                    const shared::BarrierTileKey nk{0u, cx + dx, cy + dy};
                    if (tiles.find(nk) != tiles.end()) continue;
                    if (visited.insert(nk).second) {
                        q.push({cx + dx, cy + dy});
                    }
                }
            }
        }
        CHECK(!escaped);
        CHECK(visited.size() > 50u); // ample interior walking room
    });

    AddTest("barrier_collision_disc_and_walls_geometry", [] {
        shared::BarrierSpec disc{};
        disc.kind = shared::WorldObjectKind::ShieldDisc;
        disc.actNo = 1u;
        disc.x = 200;
        disc.y = 200;
        disc.dirX = 100;
        disc.dirY = 0;
        disc.radius = 5.5f;
        std::unordered_set<shared::BarrierTileKey, shared::BarrierTileKeyHash> dtiles;
        shared::rasterize_barrier_tiles(disc, dtiles);
        CHECK(!dtiles.empty());
        // Front apex (206, 200) is stamped; back behind disc (195, 200) and
        // caster position (202, 200) are open.
        CHECK(dtiles.find(shared::BarrierTileKey{1u, 206, 200}) != dtiles.end());
        CHECK(dtiles.find(shared::BarrierTileKey{1u, 202, 200}) == dtiles.end());
        CHECK(dtiles.find(shared::BarrierTileKey{1u, 195, 200}) == dtiles.end());

        shared::BarrierSpec wall{};
        wall.kind = shared::WorldObjectKind::StoneWall;
        wall.actNo = 1u;
        wall.x = 300;
        wall.y = 300;
        std::unordered_set<shared::BarrierTileKey, shared::BarrierTileKeyHash> wtiles;
        shared::rasterize_barrier_tiles(wall, wtiles);
        CHECK(wtiles.size() == 9u);
        CHECK(wtiles.find(shared::BarrierTileKey{1u, 300, 300}) != wtiles.end());
        CHECK(wtiles.find(shared::BarrierTileKey{1u, 301, 301}) != wtiles.end());
        CHECK(wtiles.find(shared::BarrierTileKey{1u, 302, 300}) == wtiles.end());
    });

    AddTest("barrier_collision_tracker_preserves_map_bits_and_deferred_clear", [] {
        struct MockGrid {
            std::unordered_map<shared::BarrierTileKey, std::uint16_t,
                               shared::BarrierTileKeyHash>
                cells;
            bool loaded = true;

            bool is_loaded(std::uint8_t, std::int32_t, std::int32_t) const {
                return loaded;
            }
            std::uint16_t check_mask(std::uint8_t act, std::int32_t x,
                                     std::int32_t y, std::uint16_t mask) const {
                const auto it = cells.find(shared::BarrierTileKey{act, x, y});
                return it == cells.end() ? 0u : static_cast<std::uint16_t>(it->second & mask);
            }
            void set_mask(std::uint8_t act, std::int32_t x, std::int32_t y,
                          std::uint16_t mask) {
                cells[shared::BarrierTileKey{act, x, y}] |= mask;
            }
            void reset_mask(std::uint8_t act, std::int32_t x, std::int32_t y,
                            std::uint16_t mask) {
                cells[shared::BarrierTileKey{act, x, y}] &=
                    static_cast<std::uint16_t>(~mask);
            }
        };

        MockGrid grid;
        // Pre-existing map collision bits on two tiles of the 3x3 wall.
        const shared::BarrierTileKey mapWallTile{0u, 50, 50};
        const shared::BarrierTileKey partialWallTile{0u, 51, 50};
        const shared::BarrierTileKey openTile{0u, 49, 50};
        grid.cells[mapWallTile] = 0x000Du;     // already has 0x0009 + 0x0004
        grid.cells[partialWallTile] = 0x0001u; // already has 0x0001 only
        grid.cells[openTile] = 0x0000u;

        shared::BarrierSpec wall{};
        wall.kind = shared::WorldObjectKind::IceWall;
        wall.actNo = 0u;
        wall.x = 50;
        wall.y = 50;

        shared::BarrierCollisionTracker tracker;
        tracker.sync({wall}, grid);
        CHECK(tracker.stamped_count() == 9u);
        CHECK(tracker.is_barrier_tile(0u, 50, 50));
        CHECK(grid.cells[mapWallTile] == 0x000Du);
        CHECK(grid.cells[partialWallTile] == 0x0009u);
        CHECK(grid.cells[openTile] == 0x0009u);

        // Expire wall while room is unloaded -> moves to pendingClear.
        grid.loaded = false;
        tracker.sync({}, grid);
        CHECK(tracker.stamped_count() == 0u);
        CHECK(tracker.pending_clear_count() == 8u); // mapWallTile had added==0
        CHECK(grid.cells[openTile] == 0x0009u);

        // Revisit room -> deferred clear restores exact original map bits!
        grid.loaded = true;
        tracker.sync({}, grid);
        CHECK(tracker.pending_clear_count() == 0u);
        CHECK(grid.cells[mapWallTile] == 0x000Du);
        CHECK(grid.cells[partialWallTile] == 0x0001u);
        CHECK(grid.cells[openTile] == 0x0000u);
    });

    AddTest("Ignited GreasePuddle S2C round-trip and ground fire metrics", [] {
        CHECK(ground_fire_sprites::kTierCount == 3);
        CHECK(ground_fire_sprites::kTotalFrames == 111);
        CHECK(ground_fire_sprites::kLoopStart + ground_fire_sprites::kLoopCount <=
              ground_fire_sprites::kFramesPerTier);
        for (int t = 0; t < ground_fire_sprites::kTierCount; ++t) {
            const auto& m = ground_fire_sprites::kTiers[t];
            CHECK(m.frameCount == ground_fire_sprites::kFramesPerTier);
            CHECK(m.baseFrame == t * ground_fire_sprites::kFramesPerTier);
            CHECK(m.width > 0 && m.height > 0);
            CHECK(m.pivotX > 0 && m.pivotX < m.width);
            CHECK(m.pivotY > 0 && m.pivotY < m.height);
        }

        // 45.123 s elapsed exercises both 15-bit halves of (dirX, dirY).
        const std::uint32_t elapsedMs = 45123u;
        shared::WorldObjectVisual grease{};
        grease.kind = shared::WorldObjectKind::GreasePuddle;
        grease.x = 5120;
        grease.y = 4096;
        grease.dirX = static_cast<std::int32_t>(elapsedMs & 0x7FFFu);
        grease.dirY = static_cast<std::int32_t>((elapsedMs >> 15) & 0x7FFFu);
        grease.radius = 4.0f;
        grease.hpRatio = 1.0f;
        grease.elements = Elements::Water | Elements::Earth | Elements::Life |
                          Elements::Fire;
        grease.expiresTickMs = 100000u + 8000u;

        const auto pkts = net::encode_s2c_world_snapshots({grease}, 100000u, 7u);
        CHECK(pkts.size() == 1u);
        net::PacketHeader env{};
        CHECK(net::parse_envelope(pkts[0].data(), pkts[0].size(),
                                  net::kD2OpcodeS2C, env));
        net::MultipartChunkHeader hdr{};
        std::vector<shared::WorldObjectVisual> decoded;
        CHECK(net::decode_s2c_world_snapshot_part(env.body, env.bodyLen,
                                                  200000u, hdr, decoded));
        CHECK(decoded.size() == 1u);
        CHECK(decoded[0].kind == shared::WorldObjectKind::GreasePuddle);
        CHECK(HasElement(decoded[0].elements, Elements::Fire));
        const std::uint32_t roundTrippedElapsed =
            static_cast<std::uint32_t>(decoded[0].dirX) |
            (static_cast<std::uint32_t>(decoded[0].dirY) << 15);
        CHECK(roundTrippedElapsed == elapsedMs);
        CHECK(decoded[0].expiresTickMs == 208000u);

        shared::CastBridge bridge;
        bridge.set_world_objects(decoded, 200000u);
        std::uint32_t stamp = 0u;
        const auto snap = bridge.snapshot_world_objects(&stamp);
        CHECK(snap.size() == 1u);
        CHECK(stamp == 200000u);
        bridge.clear_world_objects();
        (void)bridge.snapshot_world_objects(&stamp);
        CHECK(stamp == 0u);
    });

    AddTest("Enemy Stone Bastion visual metrics and DC6 atlas", [] {
        CHECK(assets::kStateEnemyStoneArmor == 185);
        CHECK(enemy_stone_sprites::kTierCount == 4);
        CHECK(enemy_stone_sprites::kPieceCount == 6);
        CHECK(enemy_stone_sprites::kTotalFrames == 24);

        // Verify distinct monotonic sizing across S / M / L / XL archetypes.
        const auto fallen = assets::monster_visual_metrics(19u);   // fallen1
        const auto skel = assets::monster_visual_metrics(0u);      // skeleton1
        const auto brute = assets::monster_visual_metrics(28u);    // brute1
        const auto diablo = assets::monster_visual_metrics(243u);  // diablo
        CHECK(fallen.sizeTier == 0u);
        CHECK(skel.sizeTier == 1u);
        CHECK(brute.sizeTier == 2u);
        CHECK(diablo.sizeTier == 3u);
        CHECK(fallen.radiusX < skel.radiusX);
        CHECK(skel.radiusX < brute.radiusX);
        CHECK(brute.radiusX < diablo.radiusX);
        CHECK(fallen.headY < skel.headY);
        CHECK(skel.headY < brute.headY);
        CHECK(brute.headY < diablo.headY);
        const auto fallback = assets::monster_visual_metrics(99999u);
        CHECK(fallback.sizeTier == 1u && fallback.radiusX == 22u);

        // Verify all 24 packed DC6 piece metrics have valid frame/size/pivots.
        for (int t = 0; t < enemy_stone_sprites::kTierCount; ++t) {
            for (int p = 0; p < enemy_stone_sprites::kPieceCount; ++p) {
                const auto& m = enemy_stone_sprites::kPieces[t][p];
                CHECK(m.frame == t * enemy_stone_sprites::kPieceCount + p);
                CHECK(m.width > 8 && m.height > 8);
                CHECK(m.pivotX > 0 && m.pivotX < m.width);
                CHECK(m.pivotY > 0 && m.pivotY < m.height);
            }
            if (t > 0) {
                CHECK(enemy_stone_sprites::kPieces[t][enemy_stone_sprites::kPieceRimFull].width >
                      enemy_stone_sprites::kPieces[t - 1][enemy_stone_sprites::kPieceRimFull].width);
                CHECK(enemy_stone_sprites::kPieces[t][enemy_stone_sprites::kPiecePlateLeft].height >
                      enemy_stone_sprites::kPieces[t - 1][enemy_stone_sprites::kPiecePlateLeft].height);
            }
        }
    });

    AddTest("net: C2S CastCommand ignores forged client SpellBlueprint", [] {
        shared::CastCommand cmd{};
        cmd.kind = shared::CommandKind::CastSpell;
        cmd.queueSlots = {Elements::Shield, Elements::Fire};
        cmd.queueCount = 2;
        cmd.spell.castType = CastType::Force;
        cmd.spell.charge = 5.0f;
        cmd.spell.hitPoints = 999999.0f;
        cmd.spell.ttl = 9999.0f;
        cmd.spell.mineCount = 255;
        cmd.spell.hitsAllies = false;
        cmd.spell.damageByElement[3] = 1e6f;

        net::Packet pkt = net::encode_c2s_cast_command(cmd);
        net::PacketHeader hdr{};
        CHECK(net::parse_envelope(pkt.data(), pkt.size(), net::kD2OpcodeC2S, hdr));
        shared::CastCommand out{};
        CHECK(net::decode_c2s_cast_command(hdr.body, hdr.bodyLen, out));
        CHECK(out.spell.shieldSubtype == ShieldSubtype::Storm);
        CHECK(out.spell.hitsAllies == true);
        CHECK(Near(out.spell.hitPoints, 200.0f));
        CHECK(Near(out.spell.ttl, balance::StormLifetime));
        CHECK(Near(out.spell.charge, 1.0f));
        CHECK(Near(out.spell.damageByElement[3], 225.0f));

        const std::ptrdiff_t bodyOff = hdr.body - pkt.data();
        pkt[static_cast<std::size_t>(bodyOff) + 18u] = 6u;
        net::PacketHeader badHdr{};
        CHECK(net::parse_envelope(pkt.data(), pkt.size(), net::kD2OpcodeC2S, badHdr));
        shared::CastCommand bad{};
        CHECK(!net::decode_c2s_cast_command(badHdr.body, badHdr.bodyLen, bad));
    });

    AddTest("upgrades: deep JSON nesting and rank clamping", [] {
        std::string deep = "{\"e\":[0,0,0,0,0,0,0,0],\"f\":[0,0,0,0,0,0],"
                           "\"p\":[0,0,0,0,0,0],\"m\":0,\"x\":";
        deep.append(200u, '[');
        deep.append(200u, ']');
        deep += "}";
        UpgradeProfile parsed{};
        CHECK(!DeserializeUpgradeProfile(deep, parsed));

        UpgradeProfile extreme{};
        extreme.elementRanks.fill(255);
        extreme.formRanks.fill(255);
        extreme.passiveRanks.fill(255);
        extreme.unlockedMagicksMask = ~std::uint64_t{0};
        const std::uint64_t validMask =
            (std::uint64_t{1} << kMagickCount) - 1u;
        const std::string expected =
            "{\"e\":[10,10,10,10,10,10,10,10],\"f\":[10,10,10,10,10,10],"
            "\"p\":[5,5,5,5,5,5],\"m\":" + std::to_string(validMask) + "}";
        CHECK(SerializeUpgradeProfile(extreme) == expected);

        shared::UpgradeSnapshot snap{};
        snap.loaded = true;
        snap.profile = extreme;
        bool saveReq = false;
        net::Packet pkt = net::encode_s2c_upgrade_state(snap, false);
        net::PacketHeader hdr{};
        CHECK(net::parse_envelope(pkt.data(), pkt.size(), net::kD2OpcodeS2C, hdr));
        shared::UpgradeSnapshot out{};
        CHECK(net::decode_s2c_upgrade_state(hdr.body, hdr.bodyLen, out, saveReq));
        for (std::uint8_t r : out.profile.elementRanks) CHECK(r == kMaxElementRank);
        for (std::uint8_t r : out.profile.formRanks) CHECK(r == kMaxFormRank);
        for (std::uint8_t r : out.profile.passiveRanks) CHECK(r == kMaxPassiveRank);
        CHECK(out.profile.unlockedMagicksMask == validMask);
    });

    AddTest("net: sound bounds, huge float saturation, wrap-safe offsets, and multipart caps", [] {
        std::vector<shared::SoundEvent> sounds = {
            {0, true}, {-5, false}, {4951, true}, {32767, false}, {4944, true}};
        net::Packet spkt = net::encode_s2c_sounds(sounds);
        net::PacketHeader shdr{};
        CHECK(net::parse_envelope(spkt.data(), spkt.size(), net::kD2OpcodeS2C, shdr));
        std::vector<shared::SoundEvent> soundOut;
        CHECK(net::decode_s2c_sounds(shdr.body, shdr.bodyLen, soundOut));
        CHECK(soundOut.size() == 1u);
        CHECK(soundOut[0].soundId == 4944 && soundOut[0].attachToPlayer);

        shared::PlayerHudSnapshot hud{};
        hud.shieldHp = 1e12f;
        net::Packet hpkt = net::encode_s2c_hud_state(hud, 1000u);
        net::PacketHeader hhdr{};
        CHECK(net::parse_envelope(hpkt.data(), hpkt.size(), net::kD2OpcodeS2C, hhdr));
        shared::PlayerHudSnapshot hout{};
        CHECK(net::decode_s2c_hud_state(hhdr.body, hhdr.bodyLen, 1000u, hout));
        CHECK(hout.shieldHp > 600.0f);

        const std::uint32_t serverNow = 1000u;
        const std::uint32_t clientNow = 0x7FFFFFFEu;
        shared::LightningArcVisual arc{};
        arc.startTickMs = serverNow + 500u;
        arc.expiresTickMs = arc.startTickMs + 300u;
        const auto arcPkts = net::encode_s2c_arc_events({arc}, serverNow);
        CHECK(arcPkts.size() == 1u);
        net::PacketHeader ahdr{};
        CHECK(net::parse_envelope(arcPkts[0].data(), arcPkts[0].size(),
                                  net::kD2OpcodeS2C, ahdr));
        std::vector<shared::LightningArcVisual> arcOut;
        CHECK(net::decode_s2c_arc_events(ahdr.body, ahdr.bodyLen, clientNow, arcOut));
        CHECK(arcOut.size() == 1u);
        CHECK(arcOut[0].startTickMs == clientNow + 500u);
        CHECK(arcOut[0].expiresTickMs == clientNow + 800u);

        shared::CastEffectVisual fx{};
        fx.startTickMs = serverNow + 400u;
        fx.expiresTickMs = fx.startTickMs + 200u;
        const auto fxPkts = net::encode_s2c_cast_effect_events({fx}, serverNow);
        CHECK(fxPkts.size() == 1u);
        net::PacketHeader fhdr{};
        CHECK(net::parse_envelope(fxPkts[0].data(), fxPkts[0].size(),
                                  net::kD2OpcodeS2C, fhdr));
        std::vector<shared::CastEffectVisual> fxOut;
        CHECK(net::decode_s2c_cast_effect_events(fhdr.body, fhdr.bodyLen,
                                                 clientNow, fxOut));
        CHECK(fxOut.size() == 1u);
        CHECK(fxOut[0].startTickMs == clientNow + 400u);
        CHECK(fxOut[0].expiresTickMs == clientNow + 600u);

        shared::WorldObjectVisual obj{};
        const auto wpkts = net::encode_s2c_world_snapshots({obj}, serverNow, 1u);
        CHECK(wpkts.size() == 1u);
        net::PacketHeader whdr{};
        CHECK(net::parse_envelope(wpkts[0].data(), wpkts[0].size(),
                                  net::kD2OpcodeS2C, whdr));
        std::vector<std::uint8_t> wbody(whdr.body, whdr.body + whdr.bodyLen);
        net::MultipartChunkHeader wch{};
        std::vector<shared::WorldObjectVisual> wpart;
        wbody[2] = 9u;
        CHECK(!net::decode_s2c_world_snapshot_part(wbody.data(), wbody.size(),
                                                   clientNow, wch, wpart));
        wbody[2] = 1u;
        CHECK(net::decode_s2c_world_snapshot_part(wbody.data(), wbody.size(),
                                                  clientNow, wch, wpart));
        CHECK(!net::decode_s2c_world_snapshot_part(wbody.data(), wbody.size() - 5u,
                                                   clientNow, wch, wpart));

        shared::UnitStatusVisual unit{};
        const auto upkts = net::encode_s2c_unit_statuses({unit}, serverNow, 1u);
        CHECK(upkts.size() == 1u);
        net::PacketHeader uhdr{};
        CHECK(net::parse_envelope(upkts[0].data(), upkts[0].size(),
                                  net::kD2OpcodeS2C, uhdr));
        std::vector<std::uint8_t> ubody(uhdr.body, uhdr.body + uhdr.bodyLen);
        net::MultipartChunkHeader uch{};
        std::vector<shared::UnitStatusVisual> upart;
        ubody[2] = 9u;
        CHECK(!net::decode_s2c_unit_statuses_part(ubody.data(), ubody.size(),
                                                  clientNow, uch, upart));
        ubody[2] = 1u;
        CHECK(net::decode_s2c_unit_statuses_part(ubody.data(), ubody.size(),
                                                 clientNow, uch, upart));
        CHECK(!net::decode_s2c_unit_statuses_part(ubody.data(), ubody.size() - 5u,
                                                  clientNow, uch, upart));
    });

    AddTest("core: Storm/Barrier elemental damage and Self Beam/Lightning status multipliers", [] {
        CHECK(Spell({Elements::Shield, Elements::Fire}).damageByElement[3] > 0.0f);
        CHECK(Spell({Elements::Shield, Elements::Cold}).damageByElement[2] > 0.0f);
        CHECK(Spell({Elements::Shield, Elements::Steam}).damageByElement[9] > 0.0f);
        CHECK(Spell({Elements::Shield, Elements::Poison}).damageByElement[10] > 0.0f);

        const SpellBlueprint neutralBeam = Spell({Elements::Arcane}, CastType::Self);
        CasterState frozen{};
        frozen.statuses = StatusEffects::Frozen;
        const SpellBlueprint frozenBeam =
            Spell({Elements::Arcane}, CastType::Self, frozen);
        CHECK(Near(frozenBeam.damageByElement[5],
                   neutralBeam.damageByElement[5] * 3.0f));

        const SpellBlueprint neutralLightning =
            Spell({Elements::Lightning}, CastType::Self);
        CasterState wet{};
        wet.statuses = StatusEffects::Wet;
        const SpellBlueprint wetLightning =
            Spell({Elements::Lightning}, CastType::Self, wet);
        CHECK(Near(wetLightning.damageByElement[4],
                   neutralLightning.damageByElement[4] * 2.0f));
    });

    AddTest("bridge & barrier: StopChannel saturation + NaN/huge barrier radius", [] {
        shared::CastBridge bridge;
        shared::CastCommand cast{};
        cast.kind = shared::CommandKind::CastSpell;
        for (std::size_t i = 0; i < shared::CastBridge::kCommandCapacity; ++i) {
            CHECK(bridge.push_cast(cast));
        }
        CHECK(!bridge.push_cast(cast));
        shared::CastCommand stop{};
        stop.kind = shared::CommandKind::StopChannel;
        CHECK(bridge.push_cast(stop));
        std::size_t popped = 0;
        bool sawStop = false;
        shared::CastCommand out{};
        while (bridge.pop_cast(out)) {
            ++popped;
            if (out.kind == shared::CommandKind::StopChannel) sawStop = true;
        }
        CHECK(popped == shared::CastBridge::kCommandCapacity);
        CHECK(sawStop);
        CHECK(bridge.push_cast(stop));
        bridge.clear_commands();
        CHECK(!bridge.pop_cast(out));
        CHECK(!bridge.consume_stop_channel());

        shared::BarrierSpec nanSphere{};
        nanSphere.kind = shared::WorldObjectKind::ShieldSphere;
        nanSphere.actNo = 0u;
        nanSphere.x = 100;
        nanSphere.y = 100;
        nanSphere.radius = std::numeric_limits<float>::quiet_NaN();
        std::unordered_set<shared::BarrierTileKey, shared::BarrierTileKeyHash> nanTiles;
        shared::rasterize_barrier_tiles(nanSphere, nanTiles);
        CHECK(nanTiles.empty());

        shared::BarrierSpec hugeSphere = nanSphere;
        hugeSphere.radius = 1000.0f;
        std::unordered_set<shared::BarrierTileKey, shared::BarrierTileKeyHash> hugeTiles;
        shared::rasterize_barrier_tiles(hugeSphere, hugeTiles);
        CHECK(!hugeTiles.empty());
        for (const auto& tile : hugeTiles) {
            CHECK(std::abs(tile.x - 100) <= 32);
            CHECK(std::abs(tile.y - 100) <= 32);
        }
    });

    AddTest("net_protocol: PushArea and PushForce CastEffectVisual round-trip", [] {
        std::vector<shared::CastEffectVisual> in(2);
        in[0].kind = shared::CastEffectKind::PushArea;
        in[0].startX = 5100;
        in[0].startY = 4800;
        in[0].endX = 5100;
        in[0].endY = 4800;
        in[0].elements = Elements::None;
        in[0].scale = 7.5f;
        in[0].charge = 0.65f;
        in[0].stackCount = 1u;
        in[0].startTickMs = 10000u;
        in[0].expiresTickMs = 11080u;
        in[0].seed = 0x123456u;

        in[1].kind = shared::CastEffectKind::PushForce;
        in[1].startX = 5100;
        in[1].startY = 4800;
        in[1].endX = 5110;
        in[1].endY = 4805;
        in[1].elements = Elements::None;
        in[1].scale = 10.0f;
        in[1].charge = 0.25f;
        in[1].stackCount = 1u;
        in[1].startTickMs = 10000u;
        in[1].expiresTickMs = 10980u;
        in[1].seed = 0x654321u;

        const auto pkts = net::encode_s2c_cast_effect_events(in, 10000u);
        CHECK(pkts.size() == 1u);
        net::PacketHeader env{};
        CHECK(net::parse_envelope(pkts[0].data(), pkts[0].size(),
                                  net::kD2OpcodeS2C, env));
        CHECK(env.type == net::MsgType::S2C_CastEffectEvents);
        std::vector<shared::CastEffectVisual> out;
        CHECK(net::decode_s2c_cast_effect_events(env.body, env.bodyLen,
                                                 20000u, out));
        CHECK(out.size() == 2u);
        CHECK(out[0].kind == shared::CastEffectKind::PushArea);
        CHECK(out[0].startX == 5100 && out[0].startY == 4800);
        CHECK(std::abs(out[0].scale - 7.5f) < 0.02f);
        CHECK(std::abs(out[0].charge - 0.65f) < 0.01f);
        CHECK(out[0].expiresTickMs - out[0].startTickMs == 1080u);
        CHECK(out[1].kind == shared::CastEffectKind::PushForce);
        CHECK(out[1].endX == 5110 && out[1].endY == 4805);
        CHECK(std::abs(out[1].scale - 10.0f) < 0.02f);
        CHECK(out[1].expiresTickMs - out[1].startTickMs == 980u);
    });
}

} // namespace

int main() {
    RegisterTests();
    std::size_t failures = 0;
    for (const TestCase& test : tests) {
        try {
            test.run();
        } catch (const std::exception& error) {
            ++failures;
            std::cerr << "FAIL: " << test.name << ": " << error.what() << '\n';
        }
    }
    std::cout << tests.size() << " tests, " << failures << " failures\n";
    return failures == 0 ? 0 : 1;
}
