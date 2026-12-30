#ifndef MAGICKA_SHARED_BARRIER_COLLISION_HPP
#define MAGICKA_SHARED_BARRIER_COLLISION_HPP

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "shared/cast_bridge.hpp"

#ifdef _WIN32
#include <mutex>
#include <windows.h>
#include "d2/d2_113c.hpp"
#endif

namespace magicka::shared {

// Collision bits stamped into D2 Room1->Coll for active solid Magicka barriers
// (ShieldSphere, ShieldDisc, StoneWall, IceWall):
//   0x0001 = COLLIDE_BLOCK_PLAYER (blocks player & monster walking/pathing)
//   0x0008 = COLLIDE_BLOCK_LEAP   (blocks leap/charge & flying pathing)
// Intentionally omits 0x0002 (missile block, handled by Magicka shield HP
// raycast) and 0x0004 (LOS/light wall, so screens never go dark behind shields).
constexpr std::uint16_t kBarrierCollisionStampMask = 0x0009u;
constexpr float kBarrierShieldDiscHalfArc = 0.92f;

struct BarrierSpec {
    WorldObjectKind kind = WorldObjectKind::ShieldDisc;
    std::uint8_t actNo = 0u;
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t dirX = 0;
    std::int32_t dirY = 0;
    float radius = 0.0f;
};

struct BarrierTileKey {
    std::uint8_t actNo = 0u;
    std::int32_t x = 0;
    std::int32_t y = 0;

    bool operator==(const BarrierTileKey& rhs) const noexcept {
        return actNo == rhs.actNo && x == rhs.x && y == rhs.y;
    }
};

struct BarrierTileKeyHash {
    std::size_t operator()(const BarrierTileKey& k) const noexcept {
        std::uint64_t h = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(k.x)) << 32) ^
                          static_cast<std::uint64_t>(static_cast<std::uint32_t>(k.y));
        h ^= static_cast<std::uint64_t>(k.actNo) * 0x9E3779B97F4A7C15ULL;
        h ^= (h >> 30);
        h *= 0xBF58476D1CE4E5B9ULL;
        h ^= (h >> 27);
        h *= 0x94D049BB133111EBULL;
        h ^= (h >> 31);
        return static_cast<std::size_t>(h);
    }
};

inline bool is_solid_barrier_kind(WorldObjectKind kind) noexcept {
    return kind == WorldObjectKind::ShieldSphere ||
           kind == WorldObjectKind::ShieldDisc ||
           kind == WorldObjectKind::StoneWall ||
           kind == WorldObjectKind::IceWall;
}

inline void emit_4connected_step(std::uint8_t actNo, std::int32_t prevX,
                                 std::int32_t prevY, std::int32_t curX,
                                 std::int32_t curY, float cx, float cy,
                                 float radius,
                                 std::unordered_set<BarrierTileKey, BarrierTileKeyHash>& out) {
    out.insert(BarrierTileKey{actNo, curX, curY});
    const std::int32_t dx = curX - prevX;
    const std::int32_t dy = curY - prevY;
    if (dx == 0 || dy == 0) {
        return;
    }
    // Bridge diagonal step with the corner tile closer to the ideal circle
    // radius so units can never slip diagonally through a 1-tile corner.
    const float d1 = std::fabs(std::hypot(static_cast<float>(curX) - cx,
                                          static_cast<float>(prevY) - cy) -
                               radius);
    const float d2 = std::fabs(std::hypot(static_cast<float>(prevX) - cx,
                                          static_cast<float>(curY) - cy) -
                               radius);
    if (d1 <= d2) {
        out.insert(BarrierTileKey{actNo, curX, prevY});
    } else {
        out.insert(BarrierTileKey{actNo, prevX, curY});
    }
}

// Rasterizes a single solid barrier into 4-connected D2 subtile coordinates.
inline void rasterize_barrier_tiles(
    const BarrierSpec& spec,
    std::unordered_set<BarrierTileKey, BarrierTileKeyHash>& out) {
    if (!is_solid_barrier_kind(spec.kind)) {
        return;
    }

    if (spec.kind == WorldObjectKind::StoneWall ||
        spec.kind == WorldObjectKind::IceWall) {
        for (std::int32_t dy = -1; dy <= 1; ++dy) {
            for (std::int32_t dx = -1; dx <= 1; ++dx) {
                out.insert(BarrierTileKey{spec.actNo, spec.x + dx, spec.y + dy});
            }
        }
        return;
    }

    float r = spec.radius;
    if (!std::isfinite(r) || r <= 0.5f) {
        return;
    }
    r = std::min(r, 32.0f);
    const float cx = static_cast<float>(spec.x);
    const float cy = static_cast<float>(spec.y);

    if (spec.kind == WorldObjectKind::ShieldDisc) {
        const float discAngle =
            (spec.dirX == 0 && spec.dirY == 0)
                ? 0.0f
                : std::atan2(static_cast<float>(spec.dirY),
                             static_cast<float>(spec.dirX));
        const float startA = discAngle - kBarrierShieldDiscHalfArc;
        const float span = 2.0f * kBarrierShieldDiscHalfArc;
        int steps = std::max(
            24, static_cast<int>(std::ceil(span * r * 5.0f)));
        if ((steps & 1) != 0) {
            ++steps; // symmetric midpoint hits exact disc apex
        }
        std::int32_t prevX = 0;
        std::int32_t prevY = 0;
        for (int i = 0; i <= steps; ++i) {
            const float a =
                startA + span * (static_cast<float>(i) / static_cast<float>(steps));
            const std::int32_t tx =
                static_cast<std::int32_t>(std::lround(cx + std::cos(a) * r));
            const std::int32_t ty =
                static_cast<std::int32_t>(std::lround(cy + std::sin(a) * r));
            if (i == 0) {
                out.insert(BarrierTileKey{spec.actNo, tx, ty});
            } else {
                emit_4connected_step(spec.actNo, prevX, prevY, tx, ty, cx, cy,
                                     r, out);
            }
            prevX = tx;
            prevY = ty;
        }
        return;
    }

    if (spec.kind == WorldObjectKind::ShieldSphere) {
        constexpr float kTwoPi = 6.28318530717958647692f;
        const int steps = std::max(
            48, static_cast<int>(std::ceil(kTwoPi * r * 5.0f)));
        std::int32_t firstX = 0;
        std::int32_t firstY = 0;
        std::int32_t prevX = 0;
        std::int32_t prevY = 0;
        for (int i = 0; i <= steps; ++i) {
            const float a =
                kTwoPi * (static_cast<float>(i) / static_cast<float>(steps));
            const std::int32_t tx =
                static_cast<std::int32_t>(std::lround(cx + std::cos(a) * r));
            const std::int32_t ty =
                static_cast<std::int32_t>(std::lround(cy + std::sin(a) * r));
            if (i == 0) {
                firstX = tx;
                firstY = ty;
                out.insert(BarrierTileKey{spec.actNo, tx, ty});
            } else {
                emit_4connected_step(spec.actNo, prevX, prevY, tx, ty, cx, cy,
                                     r, out);
            }
            prevX = tx;
            prevY = ty;
        }
        emit_4connected_step(spec.actNo, prevX, prevY, firstX, firstY, cx, cy,
                             r, out);
    }
}

// Tracks exact added collision bits per tile so pre-existing map walls are
// never cleared and unloaded rooms are cleaned up safely when revisited.
class BarrierCollisionTracker {
public:
    static constexpr std::size_t kMaxPendingClear = 2048u;

    template <typename GridOps>
    void sync(const std::vector<BarrierSpec>& barriers, GridOps&& ops) {
        if (barriers.empty() && stamped_.empty() && pendingClear_.empty()) {
            return;
        }

        std::unordered_set<BarrierTileKey, BarrierTileKeyHash> desired;
        desired.reserve(barriers.size() * 64u);
        for (const BarrierSpec& spec : barriers) {
            rasterize_barrier_tiles(spec, desired);
        }

        // 1. Remove tiles no longer covered by any active barrier.
        for (auto it = stamped_.begin(); it != stamped_.end();) {
            if (desired.find(it->first) != desired.end()) {
                ++it;
                continue;
            }
            const BarrierTileKey key = it->first;
            const std::uint16_t added = it->second;
            it = stamped_.erase(it);
            if (added == 0u) {
                continue;
            }
            if (ops.is_loaded(key.actNo, key.x, key.y)) {
                ops.reset_mask(key.actNo, key.x, key.y, added);
            } else if (pendingClear_.size() < kMaxPendingClear) {
                pendingClear_[key] |= added;
            }
        }

        // 2. Drain deferred clears (or reclaim if a new barrier covers them).
        for (auto it = pendingClear_.begin(); it != pendingClear_.end();) {
            const BarrierTileKey key = it->first;
            const std::uint16_t added = it->second;
            if (desired.find(key) != desired.end()) {
                // Tile is still stamped from earlier; reclaim ownership.
                stamped_[key] = added;
                it = pendingClear_.erase(it);
                continue;
            }
            if (ops.is_loaded(key.actNo, key.x, key.y)) {
                ops.reset_mask(key.actNo, key.x, key.y, added);
                it = pendingClear_.erase(it);
                continue;
            }
            ++it;
        }

        // 3. Stamp newly desired tiles that are in loaded rooms.
        for (const BarrierTileKey& key : desired) {
            if (stamped_.find(key) != stamped_.end()) {
                continue;
            }
            if (!ops.is_loaded(key.actNo, key.x, key.y)) {
                continue;
            }
            const std::uint16_t existing = ops.check_mask(
                key.actNo, key.x, key.y, kBarrierCollisionStampMask);
            const std::uint16_t toAdd = static_cast<std::uint16_t>(
                kBarrierCollisionStampMask & ~existing);
            if (toAdd != 0u) {
                ops.set_mask(key.actNo, key.x, key.y, toAdd);
            }
            stamped_.emplace(key, toAdd);
        }
    }

    bool is_barrier_tile(std::uint8_t actNo, std::int32_t x,
                         std::int32_t y) const noexcept {
        return stamped_.find(BarrierTileKey{actNo, x, y}) != stamped_.end();
    }

    std::size_t stamped_count() const noexcept { return stamped_.size(); }
    std::size_t pending_clear_count() const noexcept { return pendingClear_.size(); }

    void clear_tracking_only() noexcept {
        stamped_.clear();
        pendingClear_.clear();
    }

    void clear_act_tracking_only(std::uint8_t actNo) noexcept {
        for (auto it = stamped_.begin(); it != stamped_.end();) {
            if (it->first.actNo == actNo) {
                it = stamped_.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = pendingClear_.begin(); it != pendingClear_.end();) {
            if (it->first.actNo == actNo) {
                it = pendingClear_.erase(it);
            } else {
                ++it;
            }
        }
    }

private:
    std::unordered_map<BarrierTileKey, std::uint16_t, BarrierTileKeyHash> stamped_;
    std::unordered_map<BarrierTileKey, std::uint16_t, BarrierTileKeyHash> pendingClear_;
};

#ifdef _WIN32

// Direct D2 1.13c Room1->Coll adapter using verified D2Common ordinals
// (#10468 SetCollisionMask, #10482 CheckCollisionMask, #10870 ResetCollisionMask)
// and verified Room1 bounds (+0x00/+0x20/+0x24/+0x4C/+0x50/+0x54/+0x58).
struct D2RoomCollisionOps {
    struct ActHintRoom {
        std::uint8_t actNo = 0u;
        void* pRoom = nullptr;
    };

    using SetMaskFn = void(__stdcall*)(void*, std::int32_t, std::int32_t,
                                       std::uint32_t);
    using CheckMaskFn = std::uint32_t(__stdcall*)(void*, std::int32_t,
                                                  std::int32_t, std::uint32_t);
    using ResetMaskFn = void(__stdcall*)(void*, std::int32_t, std::int32_t,
                                         std::uint32_t);

    std::vector<ActHintRoom> hintRooms;

    static std::mutex& grid_mutex() noexcept {
        static std::mutex m;
        return m;
    }

    // Caller must hold grid_mutex().
    static bool resolve_fns_locked(SetMaskFn& outSet, CheckMaskFn& outCheck,
                                   ResetMaskFn& outReset) noexcept {
        static HMODULE s_mod = nullptr;
        static SetMaskFn s_set = nullptr;
        static CheckMaskFn s_check = nullptr;
        static ResetMaskFn s_reset = nullptr;
        HMODULE cur = ::GetModuleHandleA("D2Common.dll");
        if (cur == nullptr) {
            return false;
        }
        if (cur != s_mod) {
            SetMaskFn set = reinterpret_cast<SetMaskFn>(reinterpret_cast<void*>(
                ::GetProcAddress(
                    cur, MAKEINTRESOURCEA(d2::v113c::d2common::SetCollisionMask))));
            CheckMaskFn check = reinterpret_cast<CheckMaskFn>(reinterpret_cast<void*>(
                ::GetProcAddress(
                    cur, MAKEINTRESOURCEA(d2::v113c::d2common::CheckCollisionMask))));
            ResetMaskFn reset = reinterpret_cast<ResetMaskFn>(reinterpret_cast<void*>(
                ::GetProcAddress(
                    cur, MAKEINTRESOURCEA(d2::v113c::d2common::ResetCollisionMask))));
            if (set == nullptr || check == nullptr || reset == nullptr) {
                return false;
            }
            s_set = set;
            s_check = check;
            s_reset = reset;
            s_mod = cur;
        }
        outSet = s_set;
        outCheck = s_check;
        outReset = s_reset;
        return s_set != nullptr && s_check != nullptr && s_reset != nullptr;
    }

    static bool single_room_contains(void* pRoom, std::int32_t x,
                                     std::int32_t y) noexcept {
        if (pRoom == nullptr) return false;
        const auto* base = static_cast<const std::uint8_t*>(pRoom);
        void* pColl = nullptr;
        std::int32_t xStart = 0;
        std::int32_t yStart = 0;
        std::int32_t xSize = 0;
        std::int32_t ySize = 0;
        std::memcpy(&pColl, base + 0x20, sizeof(pColl));
        if (pColl == nullptr) return false;
        void* pMapStart = nullptr;
        std::memcpy(&pMapStart, static_cast<const std::uint8_t*>(pColl) + 0x20,
                    sizeof(pMapStart));
        if (pMapStart == nullptr) return false;
        std::memcpy(&xStart, base + 0x4C, sizeof(xStart));
        std::memcpy(&yStart, base + 0x50, sizeof(yStart));
        std::memcpy(&xSize, base + 0x54, sizeof(xSize));
        std::memcpy(&ySize, base + 0x58, sizeof(ySize));
        return x >= xStart && x < xStart + xSize && y >= yStart &&
               y < yStart + ySize;
    }

    static void* find_covering_hint_room(const std::vector<ActHintRoom>& hints,
                                         std::uint8_t actNo, std::int32_t x,
                                         std::int32_t y) noexcept {
        for (const ActHintRoom& h : hints) {
            if (h.actNo != actNo || h.pRoom == nullptr) continue;
            if (single_room_contains(h.pRoom, x, y)) {
                return h.pRoom;
            }
            const auto* base = static_cast<const std::uint8_t*>(h.pRoom);
            void** nearArr = nullptr;
            std::uint32_t nearCount = 0u;
            std::memcpy(&nearArr, base + 0x00, sizeof(nearArr));
            std::memcpy(&nearCount, base + 0x24, sizeof(nearCount));
            if (nearArr == nullptr) continue;
            const std::uint32_t limit = std::min<std::uint32_t>(nearCount, 64u);
            for (std::uint32_t i = 0u; i < limit; ++i) {
                if (single_room_contains(nearArr[i], x, y)) {
                    return nearArr[i];
                }
            }
        }
        return nullptr;
    }

    bool is_loaded(std::uint8_t actNo, std::int32_t x,
                   std::int32_t y) const noexcept {
        return find_covering_hint_room(hintRooms, actNo, x, y) != nullptr;
    }

    std::uint16_t check_mask(std::uint8_t actNo, std::int32_t x,
                             std::int32_t y,
                             std::uint16_t mask) const noexcept {
        SetMaskFn setFn = nullptr;
        CheckMaskFn checkFn = nullptr;
        ResetMaskFn resetFn = nullptr;
        void* room = find_covering_hint_room(hintRooms, actNo, x, y);
        if (room == nullptr) return 0u;
        std::lock_guard<std::mutex> lock(grid_mutex());
        if (!resolve_fns_locked(setFn, checkFn, resetFn)) return 0u;
        return static_cast<std::uint16_t>(checkFn(room, x, y, mask) & 0xFFFFu);
    }

    void set_mask(std::uint8_t actNo, std::int32_t x, std::int32_t y,
                  std::uint16_t mask) const noexcept {
        SetMaskFn setFn = nullptr;
        CheckMaskFn checkFn = nullptr;
        ResetMaskFn resetFn = nullptr;
        void* room = find_covering_hint_room(hintRooms, actNo, x, y);
        if (room == nullptr) return;
        std::lock_guard<std::mutex> lock(grid_mutex());
        if (!resolve_fns_locked(setFn, checkFn, resetFn)) return;
        setFn(room, x, y, mask);
    }

    void reset_mask(std::uint8_t actNo, std::int32_t x, std::int32_t y,
                    std::uint16_t mask) const noexcept {
        SetMaskFn setFn = nullptr;
        CheckMaskFn checkFn = nullptr;
        ResetMaskFn resetFn = nullptr;
        void* room = find_covering_hint_room(hintRooms, actNo, x, y);
        if (room == nullptr) return;
        std::lock_guard<std::mutex> lock(grid_mutex());
        if (!resolve_fns_locked(setFn, checkFn, resetFn)) return;
        resetFn(room, x, y, mask);
    }

    static bool is_tile_open(void* pRoom, std::int32_t x, std::int32_t y,
                             std::uint16_t mask = kBarrierCollisionStampMask) noexcept {
        if (pRoom == nullptr) return false;
        std::vector<ActHintRoom> single{ActHintRoom{0u, pRoom}};
        void* covering = find_covering_hint_room(single, 0u, x, y);
        if (covering == nullptr) return false;
        SetMaskFn setFn = nullptr;
        CheckMaskFn checkFn = nullptr;
        ResetMaskFn resetFn = nullptr;
        std::lock_guard<std::mutex> lock(grid_mutex());
        if (!resolve_fns_locked(setFn, checkFn, resetFn)) return false;
        return (checkFn(covering, x, y, mask) & mask) == 0u;
    }
};

#endif // _WIN32

} // namespace magicka::shared

#endif // MAGICKA_SHARED_BARRIER_COLLISION_HPP
