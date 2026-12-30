#include <windows.h>

#include <atomic>
#include <cstdio>
#include <string>

#include "client/hud_hook.hpp"
#include "client/input_hook.hpp"
#include "d2/d2_113c.hpp"
#include "server/damage_hook.hpp"
#include "server/game_tick_hook.hpp"
#include "server/spell_executor.hpp"
#include "shared/net_transport.hpp"

namespace {

std::atomic<bool> g_hooks_installed{false};

// magicka_mod.log lives next to the host process executable.
std::string log_path() {
    char exe_path[MAX_PATH] = {};
    const DWORD len = ::GetModuleFileNameA(nullptr, exe_path, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        return "magicka_mod.log";
    }

    std::string path(exe_path, len);
    const std::size_t slash = path.find_last_of("\\/");
    if (slash == std::string::npos) {
        return "magicka_mod.log";
    }

    path.resize(slash + 1);
    path += "magicka_mod.log";
    return path;
}

void write_startup_log() {
    const std::string path = log_path();
    std::FILE* log = std::fopen(path.c_str(), "w");
    if (log == nullptr) {
        return;
    }

    const d2::v113c::Modules modules = d2::v113c::resolve_modules();

    std::fprintf(log, "MagickaMod: DLL_PROCESS_ATTACH\n");
    std::fprintf(log, "D2Client.dll base: 0x%08X\n", static_cast<unsigned int>(modules.d2client));
    std::fprintf(log, "D2Game.dll base:   0x%08X\n", static_cast<unsigned int>(modules.d2game));
    std::fprintf(log, "D2Common.dll base: 0x%08X\n", static_cast<unsigned int>(modules.d2common));
    std::fprintf(log, "D2Gfx.dll base:    0x%08X\n", static_cast<unsigned int>(modules.d2gfx));
    std::fprintf(log, "D2Win.dll base:    0x%08X\n", static_cast<unsigned int>(modules.d2win));
    std::fprintf(log, "D2Cmp.dll base:    0x%08X\n", static_cast<unsigned int>(modules.d2cmp));

    std::fflush(log);
    std::fclose(log);
}

void install_all_hooks_once() {
    if (g_hooks_installed.exchange(true, std::memory_order_acq_rel)) {
        return;
    }
    write_startup_log();
    magicka::net::install_net_transport();
    magicka::client::install_input_hook();
    magicka::client::install_hud_hook();
    magicka::server::register_spell_executor();
    magicka::server::install_damage_hook();
    magicka::server::install_game_tick_hook();
}

void uninstall_all_hooks_once(bool process_terminating) {
    if (!g_hooks_installed.exchange(false, std::memory_order_acq_rel)) {
        return;
    }
    magicka::server::uninstall_game_tick_hook(process_terminating);
    magicka::server::uninstall_damage_hook(process_terminating);
    magicka::client::uninstall_hud_hook(process_terminating);
    magicka::client::uninstall_input_hook(process_terminating);
    magicka::net::uninstall_net_transport(process_terminating);
}

// Deferred bootstrap when loaded without PlugY: executes after DllMain
// releases the OS loader lock so file I/O, mutexes, and hook setup stay safe.
DWORD WINAPI standalone_bootstrap_thread(LPVOID) {
    install_all_hooks_once();
    return 0;
}

} // namespace

// PlugY invokes _Init@0 after all PlugY patches (including WorldEvent at
// D2Game+0x4A791) and library reprotection finish, and _Release@0 on exit.
extern "C" __declspec(dllexport) void __stdcall _Init() {
    install_all_hooks_once();
}

extern "C" __declspec(dllexport) void __stdcall _Release() {
    uninstall_all_hooks_once(false);
}

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpReserved) {
    switch (fdwReason) {
    case DLL_PROCESS_ATTACH:
        (void)lpReserved;
        ::DisableThreadLibraryCalls(hinstDLL);
        if (::GetModuleHandleA("PlugY.dll") == nullptr) {
            HANDLE bootstrap = ::CreateThread(
                nullptr, 0, &standalone_bootstrap_thread, nullptr, 0, nullptr);
            if (bootstrap != nullptr) {
                ::CloseHandle(bootstrap);
            }
        }
        break;
    case DLL_PROCESS_DETACH:
        // On process termination (lpReserved != nullptr), other threads may
        // have been forcibly killed while holding locks and D2 DLLs may
        // already be torn down: only flip atomic stop/disable flags.
        uninstall_all_hooks_once(lpReserved != nullptr);
        break;
    default:
        break;
    }
    return TRUE;
}
