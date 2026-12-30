#include "d2/patcher.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstring>
#include <mutex>
#include <utility>

namespace d2::patcher {
namespace {

std::mutex g_records_mutex;

constexpr std::uint8_t kNop = 0x90;

std::int32_t relative_offset(std::uintptr_t src, std::uintptr_t dst) noexcept {
    // Relative displacements are measured from the end of the 5-byte
    // instruction (opcode + rel32).
    const auto delta = static_cast<std::int64_t>(dst) - static_cast<std::int64_t>(src) - 5;
    return static_cast<std::int32_t>(delta);
}

void append_rel32(std::vector<std::uint8_t>& out, std::int32_t value) {
    const auto bits = static_cast<std::uint32_t>(value);
    out.push_back(static_cast<std::uint8_t>(bits & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((bits >> 8) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((bits >> 16) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((bits >> 24) & 0xFFu));
}

// Builds the opcode + rel32 + NOP padding sequence shared by JMP and CALL.
std::vector<std::uint8_t> make_branch(std::uint8_t opcode, std::uintptr_t src,
                                      std::uintptr_t dst, std::size_t nop_pad) {
    std::vector<std::uint8_t> code;
    code.reserve(5 + nop_pad);
    code.push_back(opcode);
    append_rel32(code, relative_offset(src, dst));
    code.insert(code.end(), nop_pad, kNop);
    return code;
}

bool protect(std::uintptr_t addr, std::size_t len, DWORD new_prot, DWORD& old_prot) noexcept {
    return ::VirtualProtect(reinterpret_cast<void*>(addr), len, new_prot, &old_prot) != FALSE;
}

void flush_code(std::uintptr_t addr, std::size_t len) noexcept {
    ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<const void*>(addr), len);
}

} // namespace

MemoryPatcher::~MemoryPatcher() { restore_all(); }

bool MemoryPatcher::write_bytes(std::uintptr_t addr, const std::uint8_t* data, std::size_t len) {
    if (addr == 0 || data == nullptr || len == 0) {
        return false;
    }

    std::lock_guard<std::mutex> lock(g_records_mutex);
    DWORD old_prot = 0;
    if (!protect(addr, len, PAGE_EXECUTE_READWRITE, old_prot)) {
        return false;
    }

    // Record the original bytes before overwriting anything.
    PatchRecord record;
    record.address = addr;
    record.original_bytes.resize(len);
    std::memcpy(record.original_bytes.data(), reinterpret_cast<const void*>(addr), len);
    records_.push_back(std::move(record));

    std::memcpy(reinterpret_cast<void*>(addr), data, len);
    flush_code(addr, len);

    DWORD ignored = 0;
    protect(addr, len, old_prot, ignored);
    return true;
}

bool MemoryPatcher::write_jmp(std::uintptr_t src, std::uintptr_t dst, std::size_t nop_pad) {
    if (src == 0 || dst == 0) {
        return false;
    }
    const auto code = make_branch(0xE9, src, dst, nop_pad);
    return write_bytes(src, code.data(), code.size());
}

bool MemoryPatcher::write_call(std::uintptr_t src, std::uintptr_t dst, std::size_t nop_pad) {
    if (src == 0 || dst == 0) {
        return false;
    }
    const auto code = make_branch(0xE8, src, dst, nop_pad);
    return write_bytes(src, code.data(), code.size());
}

bool MemoryPatcher::restore_all() {
    std::lock_guard<std::mutex> lock(g_records_mutex);
    bool ok = true;
    while (!records_.empty()) {
        PatchRecord& record = records_.back();
        const std::size_t len = record.original_bytes.size();

        DWORD old_prot = 0;
        if (protect(record.address, len, PAGE_EXECUTE_READWRITE, old_prot)) {
            std::memcpy(reinterpret_cast<void*>(record.address), record.original_bytes.data(), len);
            flush_code(record.address, len);

            DWORD ignored = 0;
            protect(record.address, len, old_prot, ignored);
        } else {
            ok = false;
        }
        records_.pop_back();
    }
    return ok;
}

std::size_t MemoryPatcher::patch_count() const noexcept {
    std::lock_guard<std::mutex> lock(g_records_mutex);
    return records_.size();
}

} // namespace d2::patcher
