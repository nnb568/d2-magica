#pragma once

#ifndef MAGICKA_SHARED_NET_TRANSPORT_HPP
#define MAGICKA_SHARED_NET_TRANSPORT_HPP

#include <cstddef>
#include <cstdint>
#include <vector>

#include "d2/d2_113c.hpp"
#include "shared/cast_bridge.hpp"
#include "shared/net_protocol.hpp"

namespace magicka {
namespace net {

struct ServerPlayerInbox {
    std::vector<shared::CastCommand> commands;
    bool stopChannel = false;
    bool hasInput = false;
    shared::ClientInputSnapshot input{};
    bool hasProfileHello = false;
    UpgradeProfile helloProfile{};
};

void install_net_transport();
void uninstall_net_transport(bool process_terminating = false);

// Ensures hooks are installed if D2Client/D2Game loaded after DLL attach.
void ensure_client_net_hook_installed();
void ensure_server_net_hook_installed();

// --- Client side (called on D2Client main thread) ---------------------------

// Flushes outgoing CastCommands, throttled ClientInput, and ProfileHello over
// D2Net #10024 (opcode 0x66). Call from draw_game_ui_hook while in-game.
void client_on_frame(const d2::v113c::Modules& modules, void* localPlayer,
                     std::uint32_t nowMs);

// Flushes any pending local profile save and resets client network state.
void client_on_exit_game();

// --- Server side (called on D2Game tick thread) -----------------------------

// Sends a framed S2C packet (opcode 0xAE) to a specific D2 client id via
// D2Net #10002. Works identically in Single Player and TCP/IP Multiplayer.
bool server_send_packet(std::uint32_t clientId, const Packet& packet);

// Drains all queued C2S messages received for `playerUnitId` in `pGame`.
// Returns false if no new packets arrived for this player since last drain.
bool server_drain_player_inbox(void* pGame, std::uint32_t playerUnitId,
                               ServerPlayerInbox& out);

// Clears server-side inbox entries (on game reset or player disconnect).
void server_clear_all_inboxes();
void server_remove_player_inbox(std::uint32_t playerUnitId);

} // namespace net
} // namespace magicka

#endif // MAGICKA_SHARED_NET_TRANSPORT_HPP
