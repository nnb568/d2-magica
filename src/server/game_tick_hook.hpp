#pragma once

#include <cstdint>
#include <vector>

#include "shared/cast_bridge.hpp"

namespace magicka::server {

struct ServerClientInfo {
    void* pClient = nullptr;
    std::uint32_t clientId = 0;
    void* pPlayer = nullptr;
    std::uint32_t unitId = 0;
    std::uint8_t actNo = 0;
};

struct ServerTickContext {
    void* pGame = nullptr;
    std::vector<ServerClientInfo> clients;
    std::uint32_t gameFrame = 0;
    std::uint32_t tickMs = 0;
};

struct ServerSpellCallbacks {
    void (*on_tick)(const ServerTickContext&) = nullptr;
    void (*on_reset)() = nullptr;
};

void register_spell_callbacks(const ServerSpellCallbacks& callbacks);
void install_game_tick_hook();
void uninstall_game_tick_hook(bool process_terminating = false);
void notify_client_exit_game();

} // namespace magicka::server
