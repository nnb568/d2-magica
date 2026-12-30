#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace d2::patcher {

// Tracks every byte range written to the game process so the original code can
// be put back, in reverse order, when the mod is unloaded.
class MemoryPatcher {
public:
    struct PatchRecord {
        std::uintptr_t address;
        std::vector<std::uint8_t> original_bytes;
    };

    MemoryPatcher() = default;
    ~MemoryPatcher();

    MemoryPatcher(const MemoryPatcher&) = delete;
    MemoryPatcher& operator=(const MemoryPatcher&) = delete;
    MemoryPatcher(MemoryPatcher&&) = delete;
    MemoryPatcher& operator=(MemoryPatcher&&) = delete;

    // Replaces `len` bytes at `addr` with `data`, remembering the previous
    // contents so restore_all() can revert the change.
    bool write_bytes(std::uintptr_t addr, const std::uint8_t* data, std::size_t len);

    // Writes a 5-byte relative JMP (0xE9) followed by `nop_pad` NOPs.
    bool write_jmp(std::uintptr_t src, std::uintptr_t dst, std::size_t nop_pad = 0);

    // Writes a 5-byte relative CALL (0xE8) followed by `nop_pad` NOPs.
    bool write_call(std::uintptr_t src, std::uintptr_t dst, std::size_t nop_pad = 0);

    // Restores every recorded patch in LIFO order and clears the record list.
    // Returns true only if all restores succeeded.
    bool restore_all();

    // Drops all recorded patches without touching target memory. Use when the
    // patched module has already been unloaded.
    void abandon() noexcept;

    std::size_t patch_count() const noexcept;

private:
    std::vector<PatchRecord> records_;
};

// --- Calling convention helpers (MinGW i686, -masm=intel) -------------------

template <typename Ret, typename... Args>
inline Ret call_stdcall(std::uintptr_t addr, Args... args) {
    using Fn = Ret(__attribute__((stdcall)) *)(Args...);
    return reinterpret_cast<Fn>(addr)(args...);
}

template <typename Ret, typename... Args>
inline Ret call_fastcall(std::uintptr_t addr, Args... args) {
    using Fn = Ret(__attribute__((fastcall)) *)(Args...);
    return reinterpret_cast<Fn>(addr)(args...);
}

// Diablo II 1.13c has several "usercall" routines that take arguments in
// specific registers rather than on the stack. Callers must save/restore the
// callee-saved registers themselves.

inline std::uint32_t call_usercall_eax(std::uintptr_t addr, std::uint32_t eax_arg) {
    std::uint32_t result;
    __asm__ __volatile__("call %[fn]"
                         : "=a"(result)
                         : "0"(eax_arg), [fn] "r"(addr)
                         : "ecx", "edx", "memory", "cc");
    return result;
}

inline std::uint32_t call_usercall_eax_ecx(std::uintptr_t addr,
                                           std::uint32_t eax_arg,
                                           std::uint32_t ecx_arg) {
    std::uint32_t result;
    __asm__ __volatile__("call %[fn]"
                         : "=a"(result), "+c"(ecx_arg)
                         : "0"(eax_arg), [fn] "r"(addr)
                         : "edx", "memory", "cc");
    return result;
}

inline std::uint32_t call_usercall_esi(std::uintptr_t addr, std::uint32_t esi_arg) {
    std::uint32_t result;
    __asm__ __volatile__("call %[fn]"
                         : "=a"(result), "+S"(esi_arg)
                         : [fn] "r"(addr)
                         : "ecx", "edx", "memory", "cc");
    return result;
}

} // namespace d2::patcher
