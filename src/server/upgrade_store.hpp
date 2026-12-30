#pragma once

#include "core/upgrades.hpp"
#include "shared/cast_bridge.hpp"

#include <cstdint>

namespace magicka::server::upgrades {

// Applies a client's locally loaded .magicka.json profile (sanitized against
// max ranks, level requirements, and maximum earnable skill points).
void apply_client_hello(std::uint32_t playerId, void* player,
                        const UpgradeProfile& clientProfile,
                        std::uint32_t gameFrame);

void ensure_loaded_and_sync(std::uint32_t playerId, void* player,
                            std::uint32_t gameFrame);
bool try_allocate(std::uint32_t playerId, void* player, UpgradeCategory cat,
                  std::uint8_t index);
bool try_respec(std::uint32_t playerId, void* player);

// Returns true if the player's UpgradeSnapshot changed since the last send
// (or when `force` is true), filling `out` and `outRequestLocalSave`.
bool pop_snapshot_if_dirty(std::uint32_t playerId,
                           shared::UpgradeSnapshot& out,
                           bool& outRequestLocalSave, bool force = false);

void remove_player(std::uint32_t playerId);
void save_now();
void on_reset();

// Thread-safe snapshots (by value, safe across concurrent damage/tick calls).
UpgradeProfile profile_for(std::uint32_t playerId) noexcept;
GearCombatStats gear_for(std::uint32_t playerId) noexcept;

} // namespace magicka::server::upgrades
