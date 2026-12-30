#include "server/damage_hook.hpp"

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
#include <mutex>
#include <vector>

#include "d2/d2_113c.hpp"
#include "d2/patcher.hpp"
#include "server/spell_world.hpp"

// Defined below; declared here so the install path can reference them.
extern "C" {
extern void* g_magicka_damage_trampoline;
void __cdecl magicka_damage_hook_dispatch(void* pGame, void* pAttacker,
                                           void* pDefender,
                                           std::uint32_t bApplyResists,
                                           D2DamageStrc* pDamage);
__attribute__((naked)) void magicka_damage_hook_naked();
}

// ---------------------------------------------------------------------------
// Verified Diablo II 1.13c entry point.
//
// SunitDmgApplyDamage (D2Game + 0xDE0C0) prologue:
//   51           push ecx
//   53           push ebx
//   8B 5C 24 0C  mov ebx, [esp+0xC]
//
// ABI at entry:
//   eax        = pDefender
//   [esp+0x04] = pGame
//   [esp+0x08] = pAttacker
//   [esp+0x0C] = bUnk
//   [esp+0x10] = pDamage
// ---------------------------------------------------------------------------
namespace {

constexpr std::size_t kPrologueLen = 6;

constexpr std::uint8_t kApplyDamagePrologue[kPrologueLen] = {
    0x51, 0x53, 0x8B, 0x5C, 0x24, 0x0C};

constexpr std::size_t kTrampolineSize = 64;

std::mutex g_hook_mutex;
std::atomic<bool> g_stop{false};
std::atomic<bool> g_enabled{false};
std::atomic<bool> g_installed{false};
std::atomic<std::uintptr_t> g_installed_base{0};
std::atomic<std::uintptr_t> g_target{0};
HANDLE g_poll_thread = nullptr;
d2::patcher::MemoryPatcher* g_damage_patcher = nullptr;
// Trampolines are never freed: D2Game.dll may still be executing one.
std::vector<void*> g_retired_trampolines;

bool try_install_locked();

void log_line(const char* message) {
    OutputDebugStringA("[magicka] damage_hook: ");
    OutputDebugStringA(message);
    OutputDebugStringA("\n");
}

// Acquires a reference to D2Game.dll so it cannot be unloaded while the caller
// inspects or patches it. Caller must FreeLibrary(module).
HMODULE acquire_d2game_module(std::uintptr_t& base) {
    HMODULE module = nullptr;
    base = 0;
    if (!::GetModuleHandleExA(0, "D2Game.dll", &module) || module == nullptr) {
        return nullptr;
    }
    base = reinterpret_cast<std::uintptr_t>(module);
    return module;
}

// Tries to reserve `size` writable bytes within a +-2GB window of `near_addr`
// so the E9 rel32 jump back to the original code stays in range. Falls back to
// a plain VirtualAlloc if no near block can be found.
void* alloc_trampoline(std::uintptr_t near_addr, std::size_t size) {
    constexpr std::uintptr_t kStep = 0x10000;
    constexpr std::uintptr_t kReach = 0x70000000;

    auto try_at = [size](std::uintptr_t addr) -> void* {
        return VirtualAlloc(reinterpret_cast<void*>(addr), size,
                            MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    };

    if (void* p = try_at(near_addr & ~(kStep - 1))) {
        return p;
    }

    for (std::uintptr_t delta = kStep; delta < kReach; delta += kStep) {
        if (near_addr >= delta) {
            if (void* p = try_at((near_addr - delta) & ~(kStep - 1))) {
                return p;
            }
        }
        const std::uintptr_t above = near_addr + delta;
        if (above > near_addr) {
            if (void* p = try_at(above & ~(kStep - 1))) {
                return p;
            }
        }
    }

    return VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE,
                        PAGE_READWRITE);
}

// Copies the stolen prologue into a writable block, appends an E9 back to
// target + kPrologueLen, then makes the page executable.
void* build_trampoline(std::uintptr_t target) {
    void* mem = alloc_trampoline(target, kTrampolineSize);
    if (!mem) {
        log_line("trampoline allocation failed");
        return nullptr;
    }

    auto* code = static_cast<std::uint8_t*>(mem);
    std::memcpy(code, kApplyDamagePrologue, kPrologueLen);

    std::uint8_t* jmp = code + kPrologueLen;
    const std::uintptr_t back = target + kPrologueLen;
    const std::uintptr_t next = reinterpret_cast<std::uintptr_t>(jmp) + 5;
    const std::int64_t rel = static_cast<std::int64_t>(back) -
                             static_cast<std::int64_t>(next);
    if (rel < INT32_MIN || rel > INT32_MAX) {
        log_line("trampoline is out of rel32 range");
        VirtualFree(mem, 0, MEM_RELEASE);
        return nullptr;
    }

    const std::int32_t rel32 = static_cast<std::int32_t>(rel);
    jmp[0] = 0xE9;
    std::memcpy(jmp + 1, &rel32, sizeof(rel32));

    DWORD old_protect = 0;
    if (!VirtualProtect(mem, kTrampolineSize, PAGE_EXECUTE_READ,
                        &old_protect)) {
        log_line("trampoline VirtualProtect failed");
        VirtualFree(mem, 0, MEM_RELEASE);
        return nullptr;
    }
    FlushInstructionCache(GetCurrentProcess(), mem, kTrampolineSize);
    return mem;
}

bool try_install_locked() {
    if (g_stop.load(std::memory_order_acquire)) {
        return false;
    }
    std::uintptr_t base = 0;
    HMODULE module = acquire_d2game_module(base);
    if (module == nullptr) {
        return false; // D2Game not loaded yet; keep polling.
    }

    const std::uintptr_t target =
        d2::v113c::rva(base, d2::v113c::d2game::SunitDmgApplyDamage);
    if (!target) {
        log_line("could not resolve SunitDmgApplyDamage");
        g_stop.store(true, std::memory_order_release);
        ::FreeLibrary(module);
        return false;
    }

    if (g_installed.load(std::memory_order_acquire)) {
        const bool same_base =
            g_installed_base.load(std::memory_order_acquire) == base;
        const bool still_patched =
            same_base &&
            *reinterpret_cast<const volatile std::uint8_t*>(target) == 0xE9;
        if (still_patched) {
            ::FreeLibrary(module);
            return true;
        }
        // D2Game.dll was unloaded or reloaded at the same base. Abandon the
        // stale records instead of writing the old prologue over new code.
        g_enabled.store(false, std::memory_order_release);
        if (g_damage_patcher != nullptr) {
            g_damage_patcher->abandon();
            delete g_damage_patcher;
            g_damage_patcher = nullptr;
        }
        g_installed.store(false, std::memory_order_release);
        g_installed_base.store(0, std::memory_order_release);
        g_target.store(0, std::memory_order_release);
    }

    if (std::memcmp(reinterpret_cast<const void*>(target),
                    kApplyDamagePrologue, kPrologueLen) != 0) {
        log_line("SunitDmgApplyDamage prologue mismatch; aborting");
        g_stop.store(true, std::memory_order_release);
        ::FreeLibrary(module);
        return false;
    }

    void* trampoline = build_trampoline(target);
    if (!trampoline) {
        g_stop.store(true, std::memory_order_release);
        ::FreeLibrary(module);
        return false;
    }

    const std::uintptr_t hook =
        reinterpret_cast<std::uintptr_t>(&magicka_damage_hook_naked);
    const std::int64_t rel = static_cast<std::int64_t>(hook) -
                             static_cast<std::int64_t>(target + 5);
    if (rel < INT32_MIN || rel > INT32_MAX) {
        log_line("hook target out of rel32 range");
        ::VirtualFree(trampoline, 0, MEM_RELEASE);
        g_stop.store(true, std::memory_order_release);
        ::FreeLibrary(module);
        return false;
    }

    auto* patcher = new d2::patcher::MemoryPatcher();
    g_enabled.store(false, std::memory_order_release);
    void* previous_trampoline = g_magicka_damage_trampoline;
    g_magicka_damage_trampoline = trampoline;

    if (!patcher->write_jmp(target, hook, kPrologueLen - 5)) {
        log_line("failed to patch SunitDmgApplyDamage");
        (void)patcher->restore_all();
        delete patcher;
        g_magicka_damage_trampoline = previous_trampoline;
        ::VirtualFree(trampoline, 0, MEM_RELEASE);
        g_stop.store(true, std::memory_order_release);
        ::FreeLibrary(module);
        return false;
    }

    if (previous_trampoline != nullptr) {
        g_retired_trampolines.push_back(previous_trampoline);
    }
    g_damage_patcher = patcher;
    g_target.store(target, std::memory_order_release);
    g_installed_base.store(base, std::memory_order_release);
    g_installed.store(true, std::memory_order_release);
    g_enabled.store(true, std::memory_order_release);
    ::FreeLibrary(module);
    return true;
}

bool try_install() {
    std::lock_guard<std::mutex> lock(g_hook_mutex);
    return try_install_locked();
}

DWORD WINAPI poll_thread_proc(LPVOID) {
    while (!g_stop.load(std::memory_order_acquire)) {
        if (try_install()) {
            return 0;
        }
        if (g_stop.load(std::memory_order_acquire)) {
            return 0;
        }
        Sleep(100);
    }
    return 0;
}

} // namespace

// ---------------------------------------------------------------------------
// Hook plumbing. The Extern "C" symbols are referenced from raw i386 asm, where
// MinGW prepends a leading underscore to the C symbol name.
// ---------------------------------------------------------------------------

extern "C" {
void* g_magicka_damage_trampoline = nullptr;
}

extern "C" void __cdecl magicka_damage_hook_dispatch(void* pGame,
                                                     void* pAttacker,
                                                     void* pDefender,
                                                     std::uint32_t bApplyResists,
                                                     D2DamageStrc* pDamage) {
    if (!g_enabled.load(std::memory_order_acquire)) {
        return;
    }
    try {
        magicka::server::world::filter_incoming_damage(
            pGame, pAttacker, pDefender, pDamage, bApplyResists != 0u);
    } catch (...) {
        log_line("damage dispatch threw; damage left unmodified");
    }
}

extern "C" __attribute__((naked)) void magicka_damage_hook_naked() {
    // Entry stack (relative to esp after pushfd/pushad): +0x24 ret, +0x28 pGame,
    // +0x2C pAttacker, +0x30 bApplyResists, +0x34 pDamage. eax holds pDefender.
    // Args are pushed right-to-left: pDamage, bApplyResists, pDefender,
    // pAttacker, pGame.
    __asm__ __volatile__(
        "pushfd\n\t"
        "pushad\n\t"
        "push DWORD PTR [esp + 0x34]\n\t" // pDamage
        "push DWORD PTR [esp + 0x34]\n\t" // bApplyResists (was +0x30, +4 for push)
        "push eax\n\t"                    // pDefender
        "push DWORD PTR [esp + 0x38]\n\t" // pAttacker (was +0x2C, +12 for pushes)
        "push DWORD PTR [esp + 0x38]\n\t" // pGame (was +0x28, +16 for pushes)
        "call _magicka_damage_hook_dispatch\n\t"
        "add esp, 20\n\t"
        "popad\n\t"
        "popfd\n\t"
        "jmp DWORD PTR [_g_magicka_damage_trampoline]\n\t"
    );
}

namespace magicka::server {

void install_damage_hook() {
    std::lock_guard<std::mutex> lock(g_hook_mutex);
    if (g_installed.load(std::memory_order_acquire)) {
        return;
    }

    g_stop.store(false, std::memory_order_release);

    if (try_install_locked()) {
        return;
    }
    if (g_stop.load(std::memory_order_acquire)) {
        return; // Verification/allocation failure; do not keep polling.
    }
    if (g_poll_thread) {
        return; // Already polling.
    }

    g_poll_thread = CreateThread(nullptr, 0, &poll_thread_proc, nullptr, 0,
                                 nullptr);
    if (!g_poll_thread) {
        log_line("failed to start D2Game loader poll thread");
    }
}

void ensure_damage_hook_installed() {
    std::uintptr_t base = 0;
    HMODULE module = acquire_d2game_module(base);
    if (module == nullptr) {
        return;
    }
    bool needs_install = true;
    if (g_installed.load(std::memory_order_acquire) &&
        g_installed_base.load(std::memory_order_acquire) == base) {
        const std::uintptr_t target = g_target.load(std::memory_order_acquire);
        if (target != 0 &&
            *reinterpret_cast<const volatile std::uint8_t*>(target) == 0xE9) {
            needs_install = false;
        }
    }
    ::FreeLibrary(module);
    if (!needs_install) {
        return;
    }
    (void)try_install();
}

void uninstall_damage_hook(bool process_terminating) {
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
        WaitForSingleObject(thread, 500);
        CloseHandle(thread);
    }

    std::lock_guard<std::mutex> lock(g_hook_mutex);
    if (g_damage_patcher != nullptr) {
        std::uintptr_t current_base = 0;
        HMODULE module = acquire_d2game_module(current_base);
        if (module != nullptr &&
            current_base == g_installed_base.load(std::memory_order_acquire)) {
            (void)g_damage_patcher->restore_all();
        } else {
            g_damage_patcher->abandon();
        }
        if (module != nullptr) {
            ::FreeLibrary(module);
        }
        delete g_damage_patcher;
        g_damage_patcher = nullptr;
    }
    g_installed.store(false, std::memory_order_release);
    g_installed_base.store(0, std::memory_order_release);
    g_target.store(0, std::memory_order_release);
    // Keep g_magicka_damage_trampoline mapped and non-null: D2Game.dll may
    // still be executing it.
}

} // namespace magicka::server
