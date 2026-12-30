#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "d2/d2_113c.hpp"
#include "server/upgrade_store.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>

namespace magicka::server::upgrades {
namespace {

constexpr std::uint32_t kStatStrength = 0;
constexpr std::uint32_t kStatDexterity = 2;
constexpr std::uint32_t kStatNewSkills = 5;
constexpr std::uint32_t kStatMaxMana = 9;
constexpr std::uint32_t kStatLevel = 12;
constexpr std::uint32_t kStatFcr = 105;
constexpr std::uint32_t kStatElementSkill = 126;
constexpr std::uint32_t kStatAllSkills = 127;

using GetUnitStatFn = std::int32_t(__stdcall*)(void*, std::uint32_t, std::uint32_t);
using AddUnitStatFn = void(__stdcall*)(void*, std::uint32_t, std::int32_t,
                                       std::uint32_t);

struct StatFunctions {
    GetUnitStatFn get = nullptr;
    AddUnitStatFn add = nullptr;

    StatFunctions() noexcept {
        const auto modules = d2::v113c::resolve_modules();
        get = reinterpret_cast<GetUnitStatFn>(d2::v113c::ordinal(
            modules.d2common, d2::v113c::d2common::GetUnitStat));
        add = reinterpret_cast<AddUnitStatFn>(d2::v113c::ordinal(
            modules.d2common, d2::v113c::d2common::AddUnitStat));
    }
};

struct PlayerStoreState {
    UpgradeProfile profile{};
    GearCombatStats gear{};
    std::string charName;
    std::uint8_t playerLevel = 1;
    std::uint32_t unspentPoints = 0;
    std::uint32_t lastRefreshFrame = 0;
    bool initialized = false;
    bool loaded = false;
    bool hasRefreshFrame = false;
    bool netDirty = false;
    bool pendingClientSave = false;
};

std::unordered_map<std::uint32_t, PlayerStoreState>& store_map() noexcept {
    static std::unordered_map<std::uint32_t, PlayerStoreState> map;
    return map;
}

std::mutex& state_mutex() noexcept {
    static std::mutex value;
    return value;
}

const StatFunctions& stat_functions() noexcept {
    static const StatFunctions functions;
    return functions;
}

std::int32_t read_stat(void* player, std::uint32_t stat,
                       std::uint32_t layer = 0) noexcept {
    const auto get = stat_functions().get;
    return player != nullptr && get != nullptr ? get(player, stat, layer) : 0;
}

bool is_allowed_name_char(unsigned char c) noexcept {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '_' || c == '-';
}

std::string player_name(void* player) {
    if (player == nullptr) return "char";
    auto* bytes = static_cast<std::uint8_t*>(player);
    void* playerData = *reinterpret_cast<void**>(bytes + 0x14);
    if (playerData == nullptr) return "char";

    const auto* name = static_cast<const unsigned char*>(playerData);
    std::string result;
    result.reserve(15);
    for (std::size_t i = 0; i < 15 && name[i] != 0; ++i) {
        if (is_allowed_name_char(name[i])) {
            result.push_back(static_cast<char>(name[i]));
        }
    }
    return result.empty() ? "char" : result;
}

// Clamps a client-supplied profile against rank limits, level requirements,
// and maximum earnable skill points so corrupted/tampered packets stay safe.
UpgradeProfile sanitize_client_profile(const UpgradeProfile& raw,
                                       std::uint8_t playerLevel,
                                       std::uint32_t unspentPoints) {
    UpgradeProfile clean{};
    for (std::size_t i = 0; i < clean.elementRanks.size(); ++i) {
        clean.elementRanks[i] = std::min(raw.elementRanks[i], kMaxElementRank);
    }
    for (std::size_t i = 0; i < clean.formRanks.size(); ++i) {
        clean.formRanks[i] = std::min(raw.formRanks[i], kMaxFormRank);
    }
    for (std::size_t i = 0; i < clean.passiveRanks.size(); ++i) {
        const auto passive = static_cast<ArcanumPassive>(i);
        if (playerLevel >= ArcanumRequiredLevel(passive)) {
            clean.passiveRanks[i] = std::min(raw.passiveRanks[i], kMaxPassiveRank);
        }
    }
    std::uint64_t mask = 0;
    for (std::size_t i = 0; i < kMagickCount; ++i) {
        const std::uint64_t bit = 1ull << i;
        if ((raw.unlockedMagicksMask & bit) == 0u) continue;
        const auto magick = static_cast<MagickType>(i);
        if (IsMagickImplemented(magick) &&
            playerLevel >= MagickRequiredLevel(magick)) {
            mask |= bit;
        }
    }
    clean.unlockedMagicksMask = mask;

    const std::uint32_t maxEarned =
        static_cast<std::uint32_t>(std::max<std::uint8_t>(1, playerLevel) - 1u) +
        12u;
    const std::uint32_t spendCap =
        maxEarned - std::min(maxEarned, unspentPoints);
    if (TotalSpentPoints(clean) > spendCap) {
        // Trim excess points deterministically if level/points mismatch.
        std::uint32_t excess = TotalSpentPoints(clean) - spendCap;
        for (std::size_t i = clean.passiveRanks.size(); i > 0 && excess > 0; --i) {
            const std::uint32_t cut =
                std::min<std::uint32_t>(clean.passiveRanks[i - 1], excess);
            clean.passiveRanks[i - 1] =
                static_cast<std::uint8_t>(clean.passiveRanks[i - 1] - cut);
            excess -= cut;
        }
        for (std::size_t i = clean.formRanks.size(); i > 0 && excess > 0; --i) {
            const std::uint32_t cut =
                std::min<std::uint32_t>(clean.formRanks[i - 1], excess);
            clean.formRanks[i - 1] =
                static_cast<std::uint8_t>(clean.formRanks[i - 1] - cut);
            excess -= cut;
        }
        for (std::size_t i = clean.elementRanks.size(); i > 0 && excess > 0; --i) {
            const std::uint32_t cut =
                std::min<std::uint32_t>(clean.elementRanks[i - 1], excess);
            clean.elementRanks[i - 1] =
                static_cast<std::uint8_t>(clean.elementRanks[i - 1] - cut);
            excess -= cut;
        }
        for (std::size_t i = kMagickCount; i > 0 && excess > 0; --i) {
            const std::uint64_t bit = 1ull << (i - 1);
            if ((clean.unlockedMagicksMask & bit) != 0u) {
                clean.unlockedMagicksMask &= ~bit;
                --excess;
            }
        }
    }
    return clean;
}

bool gear_equals(const GearCombatStats& a, const GearCombatStats& b) noexcept {
    return std::memcmp(&a, &b, sizeof(GearCombatStats)) == 0;
}

shared::UpgradeSnapshot build_snapshot(const PlayerStoreState& current) {
    shared::UpgradeSnapshot snapshot{};
    snapshot.profile = current.profile;
    snapshot.gear = current.gear;
    snapshot.playerLevel = current.playerLevel;
    snapshot.unspentPoints = current.unspentPoints;
    snapshot.chargeTimeScale = ChargeTimeScale(current.profile, current.gear);
    snapshot.castCooldownScale = CastCooldownScale(current.gear);
    snapshot.overchargeBonusPct =
        OverchargeBonus(current.profile, current.gear) * 100.0f;
    snapshot.loaded = current.loaded;
    return snapshot;
}

void refresh_stats(void* player, std::uint32_t gameFrame,
                   PlayerStoreState& current) {
    const auto level = read_stat(player, kStatLevel);
    const std::uint8_t newLevel = static_cast<std::uint8_t>(
        std::max<std::int32_t>(1, std::min<std::int32_t>(255, level)));
    const std::uint32_t newUnspent = static_cast<std::uint32_t>(
        std::max<std::int32_t>(0, read_stat(player, kStatNewSkills)));

    GearCombatStats gear{};
    gear.strength = read_stat(player, kStatStrength);
    gear.dexterity = read_stat(player, kStatDexterity);
    gear.maxMana = read_stat(player, kStatMaxMana) >> 8;
    gear.fcr = read_stat(player, kStatFcr);
    gear.fireSkills = read_stat(player, kStatElementSkill, 1);
    gear.ltngSkills = read_stat(player, kStatElementSkill, 2);
    gear.coldSkills = read_stat(player, kStatElementSkill, 4);
    gear.allSkills = read_stat(player, kStatAllSkills);
    gear.fireMasteryPct = read_stat(player, 329);
    gear.ltngMasteryPct = read_stat(player, 330);
    gear.coldMasteryPct = read_stat(player, 331);
    gear.poisMasteryPct = read_stat(player, 332);
    gear.firePiercePct = read_stat(player, 333);
    gear.ltngPiercePct = read_stat(player, 334);
    gear.coldPiercePct = read_stat(player, 335);
    gear.poisPiercePct = read_stat(player, 336);

    if (newLevel != current.playerLevel || newUnspent != current.unspentPoints ||
        !gear_equals(gear, current.gear) || !current.hasRefreshFrame) {
        current.netDirty = true;
    }

    current.playerLevel = newLevel;
    current.unspentPoints = newUnspent;
    current.gear = gear;
    current.lastRefreshFrame = gameFrame;
    current.hasRefreshFrame = true;
}

void ensure_loaded_locked(std::uint32_t playerId, void* player,
                          std::uint32_t gameFrame) {
    if (player == nullptr || playerId == 0u) return;
    auto& current = store_map()[playerId];
    const std::string name = player_name(player);
    if (!current.initialized || name != current.charName) {
        current = PlayerStoreState{};
        current.initialized = true;
        current.charName = name;
        refresh_stats(player, gameFrame, current);
        // Wait for C2S_ProfileHello from the owning client before setting
        // loaded=true so a joining remote client never receives an empty or
        // host-disk profile before its own .magicka.json arrives.
        current.netDirty = false;
        return;
    }
    if (!current.hasRefreshFrame ||
        static_cast<std::uint32_t>(gameFrame - current.lastRefreshFrame) >= 5u) {
        refresh_stats(player, gameFrame, current);
        if (!current.loaded) {
            current.netDirty = false;
        }
    }
}

} // namespace

void apply_client_hello(std::uint32_t playerId, void* player,
                        const UpgradeProfile& clientProfile,
                        std::uint32_t gameFrame) {
    if (player == nullptr || playerId == 0u) return;
    std::lock_guard<std::mutex> lock(state_mutex());
    auto& current = store_map()[playerId];
    if (current.loaded) return;
    const std::string name = player_name(player);
    if (!current.initialized || name != current.charName) {
        current = PlayerStoreState{};
        current.initialized = true;
        current.charName = name;
    }
    refresh_stats(player, gameFrame, current);
    current.profile = sanitize_client_profile(clientProfile, current.playerLevel,
                                              current.unspentPoints);
    current.loaded = true;
    current.netDirty = true;
}

void ensure_loaded_and_sync(std::uint32_t playerId, void* player,
                            std::uint32_t gameFrame) {
    std::lock_guard<std::mutex> lock(state_mutex());
    ensure_loaded_locked(playerId, player, gameFrame);
}

bool try_allocate(std::uint32_t playerId, void* player, UpgradeCategory cat,
                  std::uint8_t index) {
    if (player == nullptr || playerId == 0u) return false;
    std::lock_guard<std::mutex> lock(state_mutex());
    auto& current = store_map()[playerId];
    ensure_loaded_locked(playerId, player, current.lastRefreshFrame);
    if (!current.loaded) return false;
    refresh_stats(player, current.lastRefreshFrame, current);
    if (stat_functions().add == nullptr) return false;

    UpgradeProfile updated = current.profile;
    if (!ApplyUpgradeAllocation(updated, cat, index, current.playerLevel,
                                current.unspentPoints)) {
        return false;
    }
    const std::uint32_t maxEarned =
        static_cast<std::uint32_t>(
            std::max<std::uint8_t>(1, current.playerLevel) - 1u) +
        12u;
    if (TotalSpentPoints(updated) > maxEarned) {
        return false;
    }
    stat_functions().add(player, kStatNewSkills, -1, 0);
    current.profile = updated;
    --current.unspentPoints;
    current.netDirty = true;
    current.pendingClientSave = true;
    return true;
}

bool try_respec(std::uint32_t playerId, void* player) {
    if (player == nullptr || playerId == 0u) return false;
    std::lock_guard<std::mutex> lock(state_mutex());
    auto& current = store_map()[playerId];
    ensure_loaded_locked(playerId, player, current.lastRefreshFrame);
    if (!current.loaded) return false;
    refresh_stats(player, current.lastRefreshFrame, current);

    const std::uint32_t spent = TotalSpentPoints(current.profile);
    const std::uint32_t maximumEarned =
        static_cast<std::uint32_t>(current.playerLevel - 1) + 12u;
    const std::uint32_t refundCapacity =
        current.unspentPoints < maximumEarned
            ? maximumEarned - current.unspentPoints
            : 0;
    const std::uint32_t refund = std::min(spent, refundCapacity);
    if (refund != 0 && stat_functions().add == nullptr) return false;

    current.profile = UpgradeProfile{};
    if (refund != 0) {
        stat_functions().add(player, kStatNewSkills,
                             static_cast<std::int32_t>(refund), 0);
    }
    current.unspentPoints += refund;
    current.netDirty = true;
    current.pendingClientSave = true;
    return true;
}

bool pop_snapshot_if_dirty(std::uint32_t playerId,
                           shared::UpgradeSnapshot& out,
                           bool& outRequestLocalSave, bool force) {
    std::lock_guard<std::mutex> lock(state_mutex());
    auto it = store_map().find(playerId);
    if (it == store_map().end() || !it->second.loaded) return false;
    if (!force && !it->second.netDirty) return false;
    out = build_snapshot(it->second);
    outRequestLocalSave = it->second.pendingClientSave;
    it->second.netDirty = false;
    it->second.pendingClientSave = false;
    return true;
}

void remove_player(std::uint32_t playerId) {
    std::lock_guard<std::mutex> lock(state_mutex());
    store_map().erase(playerId);
}

void save_now() {
    // Each client (SP, Host, and Remote Joiners) persists its own
    // save/<CharName>.magicka.json locally in net_transport upon receiving
    // S2C_UpgradeState(requestLocalSave=true) and on ExitGame, preventing the
    // host from overwriting local saves with a same-named remote character.
}

void on_reset() {
    std::lock_guard<std::mutex> lock(state_mutex());
    store_map().clear();
}

UpgradeProfile profile_for(std::uint32_t playerId) noexcept {
    std::lock_guard<std::mutex> lock(state_mutex());
    const auto it = store_map().find(playerId);
    return it != store_map().end() ? it->second.profile : UpgradeProfile{};
}

GearCombatStats gear_for(std::uint32_t playerId) noexcept {
    std::lock_guard<std::mutex> lock(state_mutex());
    const auto it = store_map().find(playerId);
    return it != store_map().end() ? it->second.gear : GearCombatStats{};
}

} // namespace magicka::server::upgrades
