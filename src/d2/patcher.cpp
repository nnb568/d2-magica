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

// Immortal, function-local mutex so destructors running at process teardown
// (across translation units) never lock an already-destroyed static mutex.
std::mutex& records_mutex() noexcept {
    static auto* m = new std::mutex();
    return *m;
}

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

// Restores page protection on scope exit so exceptions can never leave code
// pages permanently writable.
struct PageProtGuard {
    std::uintptr_t addr;
    std::size_t len;
    DWORD old_prot;

    ~PageProtGuard() noexcept {
        DWORD ignored = 0;
        protect(addr, len, old_prot, ignored);
    }
};

// Writes `len` bytes, atomically merging into the containing aligned 8-byte
// block when it fits within a single page. Falls back to memcpy otherwise.
void write_local_bytes(std::uintptr_t addr, const std::uint8_t* data,
                       std::size_t len) noexcept {
    const std::uintptr_t page_off = addr & static_cast<std::uintptr_t>(0xFFF);
    const std::uintptr_t base = addr & ~static_cast<std::uintptr_t>(7);
    const std::size_t off = static_cast<std::size_t>(addr - base);
    if (len <= 8 && page_off + len <= 0x1000u && off + len <= 8u) {
        auto* slot = reinterpret_cast<volatile LONG64*>(base);
        LONG64 seen = ::InterlockedCompareExchange64(slot, 0, 0);
        for (;;) {
            std::uint64_t merged = static_cast<std::uint64_t>(seen);
            std::memcpy(reinterpret_cast<std::uint8_t*>(&merged) + off, data, len);
            const LONG64 desired = static_cast<LONG64>(merged);
            const LONG64 prev = ::InterlockedCompareExchange64(slot, desired, seen);
            if (prev == seen) {
                return;
            }
            seen = prev;
        }
    }
    std::memcpy(reinterpret_cast<void*>(addr), data, len);
}

} // namespace

MemoryPatcher::~MemoryPatcher() { restore_all(); }

bool MemoryPatcher::write_bytes(std::uintptr_t addr, const std::uint8_t* data, std::size_t len) {
    if (addr == 0 || data == nullptr || len == 0) {
        return false;
    }

    std::lock_guard<std::mutex> lock(records_mutex());

    // Allocate bookkeeping before changing page protection so failures in
    // allocation cannot leave code pages writable.
    records_.reserve(records_.size() + 1);
    PatchRecord record;
    record.address = addr;
    record.original_bytes.resize(len);

    DWORD old_prot = 0;
    if (!protect(addr, len, PAGE_EXECUTE_READWRITE, old_prot)) {
        return false;
    }
    PageProtGuard guard{addr, len, old_prot};

    // Record the original bytes before overwriting anything.
    std::memcpy(record.original_bytes.data(), reinterpret_cast<const void*>(addr), len);
    records_.push_back(std::move(record));

    write_local_bytes(addr, data, len);
    flush_code(addr, len);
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
    std::lock_guard<std::mutex> lock(records_mutex());
    bool ok = true;
    while (!records_.empty()) {
        PatchRecord& record = records_.back();
        const std::size_t len = record.original_bytes.size();

        DWORD old_prot = 0;
        if (protect(record.address, len, PAGE_EXECUTE_READWRITE, old_prot)) {
            PageProtGuard guard{record.address, len, old_prot};
            write_local_bytes(record.address, record.original_bytes.data(), len);
            flush_code(record.address, len);
        } else {
            ok = false;
        }
        records_.pop_back();
    }
    return ok;
}

void MemoryPatcher::abandon() noexcept {
    std::lock_guard<std::mutex> lock(records_mutex());
    records_.clear();
}

std::size_t MemoryPatcher::patch_count() const noexcept {
    std::lock_guard<std::mutex> lock(records_mutex());
    return records_.size();
}

} // namespace d2::patcher
