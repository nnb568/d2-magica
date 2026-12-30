#include "server/damage_hook.hpp"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>

#include "d2/d2_113c.hpp"
#include "d2/patcher.hpp"
#include "server/spell_world.hpp"

// Defined below; declared here so the install path can reference them.
extern "C" {
extern void* g_magicka_damage_trampoline;
void __cdecl magicka_damage_hook_dispatch(void* pGame, void* pAttacker,
                                           void* pDefender, bool bApplyResists,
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
std::atomic<bool> g_installed{false};
std::atomic<std::uintptr_t> g_installed_base{0};
std::atomic<int> g_active_calls{0};
HANDLE g_poll_thread = nullptr;
std::uintptr_t g_target = 0;

bool try_install_locked();

// Increments while the hook dispatch is running so the trampoline is never
// freed underneath an in-flight call.
struct ActiveCallGuard {
    ActiveCallGuard() { g_active_calls.fetch_add(1, std::memory_order_acq_rel); }
    ~ActiveCallGuard() { g_active_calls.fetch_sub(1, std::memory_order_acq_rel); }
    ActiveCallGuard(const ActiveCallGuard&) = delete;
    ActiveCallGuard& operator=(const ActiveCallGuard&) = delete;
};

bool write_protected_bytes(std::uintptr_t addr, const std::uint8_t* data,
                           std::size_t len) {
    DWORD old_protect = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(addr), len,
                        PAGE_EXECUTE_READWRITE, &old_protect)) {
        return false;
    }
    std::memcpy(reinterpret_cast<void*>(addr), data, len);
    DWORD ignored = 0;
    VirtualProtect(reinterpret_cast<void*>(addr), len, old_protect, &ignored);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(addr), len);
    return true;
}

void log_line(const char* message) {
    OutputDebugStringA("[magicka] damage_hook: ");
    OutputDebugStringA(message);
    OutputDebugStringA("\n");
}

void free_trampoline_safely() {
    if (g_magicka_damage_trampoline == nullptr) {
        return;
    }
    for (int attempt = 0; attempt < 100; ++attempt) {
        if (g_active_calls.load(std::memory_order_acquire) == 0) {
            break;
        }
        Sleep(1);
    }
    if (g_active_calls.load(std::memory_order_acquire) != 0) {
        log_line("hook still in flight; leaking trampoline instead of freeing");
        return;
    }
    VirtualFree(g_magicka_damage_trampoline, 0, MEM_RELEASE);
    g_magicka_damage_trampoline = nullptr;
}

// Tries to reserve `size` executable bytes within a +-2GB window of `near_addr`
// so the E9 rel32 jump back to the original code stays in range. Falls back to
// a plain VirtualAlloc if no near block can be found.
void* alloc_trampoline(std::uintptr_t near_addr, std::size_t size) {
    constexpr std::uintptr_t kStep = 0x10000;
    constexpr std::uintptr_t kReach = 0x70000000;

    auto try_at = [size](std::uintptr_t addr) -> void* {
        return VirtualAlloc(reinterpret_cast<void*>(addr), size,
                            MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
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
                        PAGE_EXECUTE_READWRITE);
}

// Copies the stolen prologue into a RWX block and appends an E9 back to
// target + kPrologueLen. On success g_magicka_damage_trampoline is set.
bool build_trampoline(std::uintptr_t target) {
    void* mem = alloc_trampoline(target, kTrampolineSize);
    if (!mem) {
        log_line("trampoline allocation failed");
        return false;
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
        return false;
    }

    const std::int32_t rel32 = static_cast<std::int32_t>(rel);
    jmp[0] = 0xE9;
    std::memcpy(jmp + 1, &rel32, sizeof(rel32));

    FlushInstructionCache(GetCurrentProcess(), mem, kTrampolineSize);
    g_magicka_damage_trampoline = mem;
    return true;
}

bool try_install_locked() {
    if (g_stop.load(std::memory_order_acquire)) {
        return false;
    }
    const std::uintptr_t base =
        reinterpret_cast<std::uintptr_t>(GetModuleHandleA("D2Game.dll"));
    if (!base) {
        return false; // D2Game not loaded yet; keep polling.
    }
    if (g_installed.load(std::memory_order_acquire) &&
        g_installed_base.load(std::memory_order_acquire) == base) {
        return true;
    }
    if (g_installed.load(std::memory_order_acquire)) {
        // D2Game.dll reloaded at a new base; previous patch died with old DLL.
        free_trampoline_safely();
        g_installed.store(false, std::memory_order_release);
        g_installed_base.store(0, std::memory_order_release);
    }

    const std::uintptr_t target =
        d2::v113c::rva(base, d2::v113c::d2game::SunitDmgApplyDamage);
    if (!target) {
        log_line("could not resolve SunitDmgApplyDamage");
        g_stop.store(true, std::memory_order_release);
        return false;
    }

    if (std::memcmp(reinterpret_cast<const void*>(target),
                    kApplyDamagePrologue, kPrologueLen) != 0) {
        log_line("SunitDmgApplyDamage prologue mismatch; aborting");
        g_stop.store(true, std::memory_order_release);
        return false;
    }

    if (!build_trampoline(target)) {
        g_stop.store(true, std::memory_order_release);
        return false;
    }

    const std::uintptr_t hook =
        reinterpret_cast<std::uintptr_t>(&magicka_damage_hook_naked);
    const std::int64_t rel = static_cast<std::int64_t>(hook) -
                             static_cast<std::int64_t>(target + 5);
    if (rel < INT32_MIN || rel > INT32_MAX) {
        log_line("hook target out of rel32 range");
        free_trampoline_safely();
        g_stop.store(true, std::memory_order_release);
        return false;
    }
    std::uint8_t jmp_patch[kPrologueLen] = {0xE9, 0, 0, 0, 0, 0x90};
    const std::int32_t rel32 = static_cast<std::int32_t>(rel);
    std::memcpy(jmp_patch + 1, &rel32, sizeof(rel32));
    if (!write_protected_bytes(target, jmp_patch, kPrologueLen)) {
        log_line("failed to patch SunitDmgApplyDamage");
        free_trampoline_safely();
        g_stop.store(true, std::memory_order_release);
        return false;
    }

    g_target = target;
    g_installed_base.store(base, std::memory_order_release);
    g_installed.store(true, std::memory_order_release);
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
                                                     bool bApplyResists,
                                                     D2DamageStrc* pDamage) {
    ActiveCallGuard guard;
    try {
        magicka::server::world::filter_incoming_damage(
            pGame, pAttacker, pDefender, pDamage, bApplyResists);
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
    const std::uintptr_t base =
        reinterpret_cast<std::uintptr_t>(GetModuleHandleA("D2Game.dll"));
    if (base == 0 ||
        (g_installed.load(std::memory_order_acquire) &&
         g_installed_base.load(std::memory_order_acquire) == base)) {
        return;
    }
    (void)try_install();
}

void uninstall_damage_hook() {
    g_stop.store(true, std::memory_order_release);

    std::lock_guard<std::mutex> lock(g_hook_mutex);
    if (g_poll_thread) {
        // Wait briefly for the loader poll thread to notice g_stop before the
        // handle is closed; try_install_locked() also refuses to patch once
        // g_stop is set, so the thread cannot re-install after we restore.
        WaitForSingleObject(g_poll_thread, 500);
        CloseHandle(g_poll_thread);
        g_poll_thread = nullptr;
    }

    if (g_installed.load(std::memory_order_acquire)) {
        const std::uintptr_t current_base =
            reinterpret_cast<std::uintptr_t>(GetModuleHandleA("D2Game.dll"));
        if (current_base != 0 &&
            current_base == g_installed_base.load(std::memory_order_acquire) &&
            g_target != 0) {
            write_protected_bytes(g_target, kApplyDamagePrologue, kPrologueLen);
        }
        g_installed.store(false, std::memory_order_release);
        g_installed_base.store(0, std::memory_order_release);
    }

    free_trampoline_safely();
    g_target = 0;
}

} // namespace magicka::server
