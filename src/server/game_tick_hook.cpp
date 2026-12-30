#include "server/game_tick_hook.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>

#include "d2/d2_113c.hpp"
#include "d2/patcher.hpp"
#include "server/d2_server_api.hpp"
#include "server/upgrade_store.hpp"
#include "shared/net_transport.hpp"

namespace magicka::server {
namespace {

constexpr DWORD kPollIntervalMs = 100;
constexpr std::size_t kClientWalkLimit = 16;
constexpr std::size_t kHookSize = 5;
constexpr std::size_t kTrampolineSize = kHookSize + 5;

constexpr std::uintptr_t kGameClientList = 0x88;
constexpr std::uintptr_t kGameFrame = 0xA8;
constexpr std::uintptr_t kClientId = 0x00;
constexpr std::uintptr_t kClientState = 0x04;
constexpr std::uintptr_t kClientUnitId = 0x170;
constexpr std::uintptr_t kClientPlayer = 0x174;
constexpr std::uintptr_t kClientFlags = 0x3D4;
constexpr std::uintptr_t kClientNext = 0x4A8;
constexpr std::uintptr_t kUnitType = 0x00;
constexpr std::uintptr_t kUnitId = 0x0C;
constexpr std::uint32_t kClientInGame = 4;
constexpr std::uint32_t kUnitPlayer = 0;

constexpr std::uint8_t kSaveGamePrologue[kHookSize] = {
    0x51, 0x8B, 0x44, 0x24, 0x08};

std::mutex g_callbacks_mutex;
ServerSpellCallbacks g_callbacks{};

std::mutex g_state_mutex;
void* g_last_game_ptr = nullptr;

std::mutex g_hook_mutex;
std::unique_ptr<d2::patcher::MemoryPatcher> g_patcher;
std::atomic<std::uintptr_t> g_save_trampoline{0};
std::atomic<std::uintptr_t> g_orig_update_clients{0};
std::atomic<std::uintptr_t> g_hooked_base{0};
std::atomic<bool> g_installed{false};
std::atomic<bool> g_enabled{false};
std::atomic<bool> g_stop{false};
HANDLE g_poll_thread = nullptr;

void invoke_reset_callback() noexcept {
    ServerSpellCallbacks callbacks;
    {
        std::lock_guard<std::mutex> lock(g_callbacks_mutex);
        callbacks = g_callbacks;
    }
    if (callbacks.on_reset != nullptr) {
        try {
            callbacks.on_reset();
        } catch (...) {
        }
    }
}

void reset_server_state(void* next_game) noexcept {
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        g_last_game_ptr = next_game;
    }
    magicka::net::server_clear_all_inboxes();
    invoke_reset_callback();
}

bool fits_rel32(std::uintptr_t from, std::uintptr_t to) noexcept {
#if UINTPTR_MAX == 0xFFFFFFFFu
    (void)from;
    (void)to;
    return true;
#else
    const auto delta = static_cast<std::int64_t>(to) -
                       static_cast<std::int64_t>(from) - 5;
    return delta >= -2147483648LL && delta <= 2147483647LL;
#endif
}

void store_rel32(std::uint8_t* out, std::uintptr_t from,
                 std::uintptr_t to) noexcept {
    const auto delta = static_cast<std::int32_t>(
        static_cast<std::int64_t>(to) - static_cast<std::int64_t>(from) - 5);
    std::memcpy(out, &delta, sizeof(delta));
}

void* build_trampoline(std::uintptr_t target) noexcept {
    auto* code = static_cast<std::uint8_t*>(::VirtualAlloc(
        nullptr, kTrampolineSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (code == nullptr) {
        return nullptr;
    }

    std::memcpy(code, reinterpret_cast<const void*>(target), kHookSize);
    const std::uintptr_t jump_at = reinterpret_cast<std::uintptr_t>(code) + kHookSize;
    const std::uintptr_t resume = target + kHookSize;
    if (!fits_rel32(jump_at, resume)) {
        ::VirtualFree(code, 0, MEM_RELEASE);
        return nullptr;
    }
    code[kHookSize] = 0xE9;
    store_rel32(code + kHookSize + 1, jump_at, resume);
    DWORD old_protect = 0;
    if (!::VirtualProtect(code, kTrampolineSize, PAGE_EXECUTE_READ,
                          &old_protect)) {
        ::VirtualFree(code, 0, MEM_RELEASE);
        return nullptr;
    }
    ::FlushInstructionCache(::GetCurrentProcess(), code, kTrampolineSize);
    return code;
}

extern "C" void __cdecl magicka_server_tick_dispatch(void* pGame);

extern "C" __attribute__((naked)) void magicka_server_tick_stub() {
    __asm__ __volatile__(
        "push ebx\n\t"
        "push esi\n\t"
        "push edi\n\t"
        "push DWORD PTR [esp+0x10]\n\t"
        "call _magicka_server_tick_dispatch\n\t"
        "add esp, 4\n\t"
        "pop edi\n\t"
        "pop esi\n\t"
        "pop ebx\n\t"
        "ret 4\n\t");
}

extern "C" __attribute__((naked)) void* __cdecl magicka_call_get_server_unit(
    void*, std::uint32_t, std::uintptr_t) {
    __asm__ __volatile__(
        "push ebx\n\t"
        "push esi\n\t"
        "push edi\n\t"
        "mov ecx, DWORD PTR [esp+0x10]\n\t"
        "xor eax, eax\n\t"
        "mov edx, DWORD PTR [esp+0x14]\n\t"
        "call DWORD PTR [esp+0x18]\n\t"
        "pop edi\n\t"
        "pop esi\n\t"
        "pop ebx\n\t"
        "ret\n\t");
}

extern "C" void __stdcall hook_save_game(void* pGame) {
    try {
        if (g_enabled.load(std::memory_order_acquire)) {
            upgrades::save_now();
        }
    } catch (...) {
    }
    const std::uintptr_t trampoline =
        g_save_trampoline.load(std::memory_order_acquire);
    if (trampoline != 0) {
        try {
            d2::patcher::call_stdcall<void>(trampoline, pGame);
        } catch (...) {
        }
    }
}

void* read_pointer(void* base, std::uintptr_t offset) noexcept {
    return *reinterpret_cast<void**>(static_cast<std::uint8_t*>(base) + offset);
}

std::uint32_t read_u32(void* base, std::uintptr_t offset) noexcept {
    return *reinterpret_cast<std::uint32_t*>(static_cast<std::uint8_t*>(base) + offset);
}

void resolve_server_clients(void* pGame, std::uintptr_t d2game_base,
                            std::vector<ServerClientInfo>& out) noexcept {
    out.clear();
    if (d2game_base == 0) {
        return;
    }
    void* client = read_pointer(pGame, kGameClientList);
    for (std::size_t i = 0; client != nullptr && i < kClientWalkLimit; ++i) {
        if (read_u32(client, kClientState) == kClientInGame) {
            void* player = read_pointer(client, kClientPlayer);
            void* resolved = nullptr;
            if (player != nullptr) {
                if ((read_u32(client, kClientFlags) & 1u) != 0) {
                    if (read_u32(player, kUnitType) == kUnitPlayer) {
                        resolved = player;
                    }
                } else {
                    const std::uintptr_t get_server_unit =
                        d2game_base + d2::v113c::d2game::GetServerUnit;
                    void* validated = magicka_call_get_server_unit(
                        pGame, read_u32(client, kClientUnitId),
                        get_server_unit);
                    if (validated != nullptr &&
                        read_u32(validated, kUnitType) == kUnitPlayer) {
                        resolved = validated;
                    }
                }
            }
            if (resolved != nullptr) {
                const std::uint32_t unitId = read_u32(resolved, kUnitId);
                bool duplicate = false;
                for (const auto& existing : out) {
                    if (existing.unitId == unitId) {
                        duplicate = true;
                        break;
                    }
                }
                if (!duplicate && unitId != 0u) {
                    ServerClientInfo info{};
                    info.pClient = client;
                    info.clientId = read_u32(client, kClientId);
                    info.pPlayer = resolved;
                    info.unitId = unitId;
                    info.actNo = d2api::get_unit_act(resolved);
                    out.push_back(info);
                }
            }
        }
        client = read_pointer(client, kClientNext);
    }
}

void __cdecl magicka_server_tick_dispatch(void* pGame) {
    const std::uintptr_t original =
        g_orig_update_clients.load(std::memory_order_acquire);
    if (original != 0) {
        d2::patcher::call_stdcall<void>(original, pGame);
    }

    if (!g_enabled.load(std::memory_order_acquire)) {
        return;
    }
    const std::uintptr_t base = g_hooked_base.load(std::memory_order_acquire);
    if (base == 0) {
        return;
    }

    try {
        magicka::net::ensure_server_net_hook_installed();

        const bool client_exit = magicka::shared::cast_bridge().consume_client_exit();
        bool reset = client_exit;
        {
            std::lock_guard<std::mutex> lock(g_state_mutex);
            if (g_last_game_ptr != pGame) {
                reset = true;
            }
            if (reset) {
                g_last_game_ptr = pGame;
            }
        }
        if (reset) {
            magicka::net::server_clear_all_inboxes();
            invoke_reset_callback();
        }
        if (pGame == nullptr) {
            return;
        }

        ServerTickContext context;
        context.pGame = pGame;
        resolve_server_clients(pGame, base, context.clients);
        if (context.clients.empty()) {
            return;
        }
        context.gameFrame = read_u32(pGame, kGameFrame);
        context.tickMs = ::GetTickCount();

        ServerSpellCallbacks callbacks;
        {
            std::lock_guard<std::mutex> lock(g_callbacks_mutex);
            callbacks = g_callbacks;
        }

        if (callbacks.on_tick != nullptr) {
            callbacks.on_tick(context);
        }
    } catch (...) {
    }
}

bool tick_hook_intact(std::uintptr_t base) noexcept {
    const std::uintptr_t tick_call =
        base + d2::v113c::d2game::GameUpdateTickCall;
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(tick_call);
    if (bytes[0] != 0xE8) {
        return false;
    }
    std::int32_t displacement = 0;
    std::memcpy(&displacement, bytes + 1, sizeof(displacement));
    const std::uintptr_t target = static_cast<std::uintptr_t>(
        static_cast<std::intptr_t>(tick_call + kHookSize) + displacement);
    return target ==
           reinterpret_cast<std::uintptr_t>(&magicka_server_tick_stub);
}

bool install_for_base(std::uintptr_t base) {
    if (base == 0 || g_installed.load(std::memory_order_acquire)) {
        return g_installed.load(std::memory_order_acquire);
    }

    const std::uintptr_t tick_call =
        base + d2::v113c::d2game::GameUpdateTickCall;
    const auto* tick_bytes = reinterpret_cast<const std::uint8_t*>(tick_call);
    if (tick_bytes[0] != 0xE8) {
        return false;
    }
    std::int32_t displacement = 0;
    std::memcpy(&displacement, tick_bytes + 1, sizeof(displacement));
    const std::uintptr_t original = static_cast<std::uintptr_t>(
        static_cast<std::intptr_t>(tick_call + kHookSize) + displacement);
    if (original != base + d2::v113c::d2game::GameUpdateClients) {
        return false;
    }

    const std::uintptr_t save_game = base + d2::v113c::d2game::SaveGame;
    if (std::memcmp(reinterpret_cast<const void*>(save_game),
                    kSaveGamePrologue, kHookSize) != 0) {
        return false;
    }
    void* trampoline = build_trampoline(save_game);
    if (trampoline == nullptr) {
        return false;
    }

    g_save_trampoline.store(reinterpret_cast<std::uintptr_t>(trampoline),
                             std::memory_order_release);
    g_orig_update_clients.store(original, std::memory_order_release);
    g_hooked_base.store(base, std::memory_order_release);

    auto patcher = std::make_unique<d2::patcher::MemoryPatcher>();
    if (!patcher->write_call(
            tick_call,
            reinterpret_cast<std::uintptr_t>(&magicka_server_tick_stub))) {
        g_save_trampoline.store(0, std::memory_order_release);
        g_orig_update_clients.store(0, std::memory_order_release);
        g_hooked_base.store(0, std::memory_order_release);
        ::VirtualFree(trampoline, 0, MEM_RELEASE);
        return false;
    }
    if (!patcher->write_jmp(
            save_game,
            reinterpret_cast<std::uintptr_t>(&hook_save_game))) {
        (void)patcher->restore_all();
        g_save_trampoline.store(0, std::memory_order_release);
        g_orig_update_clients.store(0, std::memory_order_release);
        g_hooked_base.store(0, std::memory_order_release);
        ::VirtualFree(trampoline, 0, MEM_RELEASE);
        return false;
    }

    g_patcher = std::move(patcher);
    g_installed.store(true, std::memory_order_release);
    g_enabled.store(true, std::memory_order_release);
    return true;
}

void abandon_unloaded_base() noexcept {
    // The module has already gone away; invoking MemoryPatcher's destructor
    // would write to the stale address. Retain its records and trampoline for
    // any thread that was already executing a hook.
    g_enabled.store(false, std::memory_order_release);
    (void)g_patcher.release();
    g_save_trampoline.store(0, std::memory_order_release);
    g_orig_update_clients.store(0, std::memory_order_release);
    g_hooked_base.store(0, std::memory_order_release);
    g_installed.store(false, std::memory_order_release);
    reset_server_state(nullptr);
}

DWORD WINAPI poll_thread(LPVOID) {
    while (!g_stop.load(std::memory_order_acquire)) {
        if (g_hook_mutex.try_lock()) {
            HMODULE mod = nullptr;
            const bool present =
                ::GetModuleHandleExA(0, "D2Game.dll", &mod) != 0 &&
                mod != nullptr;
            const std::uintptr_t base =
                present ? reinterpret_cast<std::uintptr_t>(mod) : 0;
            const std::uintptr_t hooked =
                g_hooked_base.load(std::memory_order_acquire);
            if (hooked != 0 &&
                (hooked != base || !tick_hook_intact(hooked))) {
                abandon_unloaded_base();
            }
            if (base != 0 && !g_installed.load(std::memory_order_acquire)) {
                (void)install_for_base(base);
            }
            if (present) {
                ::FreeLibrary(mod);
            }
            g_hook_mutex.unlock();
        }
        ::Sleep(kPollIntervalMs);
    }
    return 0;
}

} // namespace

void register_spell_callbacks(const ServerSpellCallbacks& callbacks) {
    std::lock_guard<std::mutex> lock(g_callbacks_mutex);
    g_callbacks = callbacks;
}

void install_game_tick_hook() {
    if (g_poll_thread != nullptr) {
        return;
    }

    g_stop.store(false, std::memory_order_release);
    if (g_hook_mutex.try_lock()) {
        HMODULE mod = nullptr;
        if (::GetModuleHandleExA(0, "D2Game.dll", &mod) != 0 &&
            mod != nullptr) {
            (void)install_for_base(reinterpret_cast<std::uintptr_t>(mod));
            ::FreeLibrary(mod);
        }
        g_hook_mutex.unlock();
    }

    g_poll_thread = ::CreateThread(nullptr, 0, &poll_thread, nullptr, 0, nullptr);
}

void uninstall_game_tick_hook(bool process_terminating) {
    g_enabled.store(false, std::memory_order_release);
    g_stop.store(true, std::memory_order_release);
    if (process_terminating) {
        return;
    }

    HANDLE thread = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_hook_mutex);
        thread = g_poll_thread;
        g_poll_thread = nullptr;
    }
    if (thread != nullptr) {
        ::WaitForSingleObject(thread, 2000);
        ::CloseHandle(thread);
    }

    std::lock_guard<std::mutex> lock(g_hook_mutex);
    HMODULE mod = nullptr;
    const bool module_present =
        ::GetModuleHandleExA(0, "D2Game.dll", &mod) != 0 && mod != nullptr;
    const std::uintptr_t base =
        module_present ? reinterpret_cast<std::uintptr_t>(mod) : 0;
    const std::uintptr_t hooked = g_hooked_base.load(std::memory_order_acquire);
    const bool same_module =
        module_present && hooked != 0 && hooked == base;
    if (g_patcher != nullptr) {
        if (same_module) {
            (void)g_patcher->restore_all();
        } else {
            g_patcher->abandon();
        }
        g_patcher.reset();
    }
    if (module_present) {
        ::FreeLibrary(mod);
    }
    if (!same_module) {
        g_save_trampoline.store(0, std::memory_order_release);
        g_orig_update_clients.store(0, std::memory_order_release);
    }
    g_hooked_base.store(0, std::memory_order_release);
    g_installed.store(false, std::memory_order_release);
    reset_server_state(nullptr);
}

void notify_client_exit_game() {
    magicka::shared::cast_bridge().signal_client_exit();
}

} // namespace magicka::server
