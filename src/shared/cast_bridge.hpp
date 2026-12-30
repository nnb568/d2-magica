#pragma once

#ifndef MAGICKA_SHARED_CAST_BRIDGE_HPP
#define MAGICKA_SHARED_CAST_BRIDGE_HPP

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <vector>

#include "core/magicka_core.hpp"
#include "core/upgrades.hpp"

namespace magicka {
namespace shared {

// Kinds of client -> server actions. CastSpell is the default and matches the
// historical CastCommand layout, everything else is a self-cast / utility
// request that still travels through the same queue.
enum class CommandKind : std::uint8_t {
    CastSpell,
    SelfElectrocute,
    SelfIgnite,
    StartChannel,
    StopChannel,
    BoostShield,
    ImbueWeapon,
    UnleashWeapon,
    AllocateUpgrade,
    RespecUpgrades
};

// Client -> server cast request. Never carries a client-side UnitAny*: only
// resolved world coordinates plus the evaluated spell data.
struct CastCommand {
    SpellBlueprint spell{};
    std::optional<MagickType> magick{};
    std::int32_t targetX = 0;
    std::int32_t targetY = 0;
    bool hasTarget = false;
    CommandKind kind = CommandKind::CastSpell;
    UpgradeCategory upgradeCategory = UpgradeCategory::Element;
    std::uint8_t upgradeIndex = 0;
    std::array<Elements, 5> queueSlots{};
    std::uint8_t queueCount = 0;
};

struct UpgradeSnapshot {
    UpgradeProfile profile{};
    GearCombatStats gear{};
    std::uint8_t playerLevel = 1;
    std::uint32_t unspentPoints = 0;
    float chargeTimeScale = 1.0f;
    float castCooldownScale = 1.0f;
    float overchargeBonusPct = 0.0f;
    bool loaded = false;
};

// Snapshot of a beam currently being drawn by the server, mirrored to the
// client for rendering.
struct ActiveBeamVisual {
    std::int32_t startX = 0;
    std::int32_t startY = 0;
    std::int32_t endX = 0;
    std::int32_t endY = 0;
    Elements elements = Elements::None;
    std::uint32_t colorRgb = 0;
    std::uint8_t beamType = 0;
    std::uint32_t expiresTickMs = 0;
    bool hasImpact = false;
    std::uint8_t width = 5;
    std::uint8_t totalStacks = 1;
    std::uint8_t lightningStacks = 0;
    std::uint8_t fireStacks = 0;
    std::uint8_t coldStacks = 0;
    std::uint8_t waterStacks = 0;
    std::uint8_t steamStacks = 0;
    std::uint8_t poisonStacks = 0;
};

enum class LightningArcKind : std::uint8_t {
    Bolt,
    SkyBolt,
    ChainJump,
    MicroArc
};

constexpr std::uint8_t kArcFlagSourceGlow = 1u << 0;
constexpr std::uint8_t kArcFlagTargetHit = 1u << 1;
constexpr std::uint8_t kArcFlagCasterOrigin = 1u << 2;

// Short-lived lightning arc, server -> client, purely cosmetic.
struct LightningArcVisual {
    std::int32_t startX = 0;
    std::int32_t startY = 0;
    std::int32_t endX = 0;
    std::int32_t endY = 0;
    std::uint32_t seed = 0;
    std::uint32_t colorRgb = 0;
    std::uint32_t expiresTickMs = 0;
    std::uint32_t startTickMs = 0;
    Elements elements = Elements::Lightning;
    LightningArcKind kind = LightningArcKind::Bolt;
    std::uint8_t flags = 0;
    std::uint8_t stackCount = 1;
};

// Persistent world objects spawned by spells (shields, mines, storms, ...).
enum class WorldObjectKind : std::uint8_t {
    ShieldDisc,
    ShieldSphere,
    Mine,
    StoneWall,
    IceWall,
    FireStorm,
    ColdStorm,
    LightningStorm,
    SteamStorm,
    WaterStorm,
    GreasePuddle,
    Vortex,
    PushWave
};

struct WorldObjectVisual {
    WorldObjectKind kind = WorldObjectKind::ShieldDisc;
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t dirX = 0;
    std::int32_t dirY = 0;
    float radius = 2.0f;
    float hpRatio = 1.0f;
    Elements elements = Elements::None;
    std::uint32_t expiresTickMs = 0;
};

// Authentic Magicka cast-effect VFX, server -> client, purely cosmetic.
enum class CastEffectKind : std::uint8_t {
    SprayPuff,
    EarthBoulder,
    MagmaBoulder,
    IceBoulder,
    IceShard,
    ElementBolt,
    AreaNova,
    ImpactBurst,
    FirePillar,
    MeteorFall,
    BlizzardShard,
    TornadoFunnel,
    TeleportFlash,
    LightningImpact,
    WeaponWave,
    PushArea,
    PushForce
};

struct CastEffectVisual {
    CastEffectKind kind = CastEffectKind::ImpactBurst;
    std::int32_t startX = 0;
    std::int32_t startY = 0;
    std::int32_t endX = 0;
    std::int32_t endY = 0;
    Elements elements = Elements::None;
    float scale = 1.0f;
    float charge = 0.0f;
    std::uint8_t stackCount = 1u;
    std::uint32_t startTickMs = 0;
    std::uint32_t expiresTickMs = 0;
    std::uint32_t seed = 0;
};

// One-shot sound request, server -> client.
struct SoundEvent {
    std::int32_t soundId = 0;
    bool attachToPlayer = true;
};

// Server -> client status mirror for non-local units (enemies/allies/remote players).
struct UnitStatusVisual {
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::uint32_t unitId = 0;
    std::uint8_t unitType = 1u; // 0 = remote player, 1 = monster/NPC
    StatusEffects statuses = StatusEffects::None;
    std::uint32_t drySteamUntilMs = 0;
    float burningMagnitude = 0.0f;
    Elements wardElements = Elements::None;
    bool wardSuppressed = false;
    bool hasteActive = false;
    ShieldSubtype shieldType = ShieldSubtype::None;
    float shieldHpRatio = 0.0f;
};

// Server -> client player status mirror used by the HUD.
struct PlayerHudSnapshot {
    CasterState casterState{};
    ShieldSubtype selfShieldType = ShieldSubtype::None;
    float shieldHp = 0.0f;
    float shieldMaxHp = 0.0f;
    Elements wardElements = Elements::None;
    bool hasteActive = false;
    float hasteTimerSec = 0.0f;
    bool aegisBuffActive = false;
    float wardTimerSec = 0.0f;
    float wardMaxTimerSec = 0.0f;
    bool invisibilityActive = false;
    bool magickRainActive = false;
    float magickRainTimerSec = 0.0f;
    bool naturalRainActive = false;
    bool weaponImbued = false;
    Elements weaponElements = Elements::None;
    bool channelingActive = false;
    Elements channelingElements = Elements::None;
    std::uint32_t zapFlashUntilMs = 0;
    std::uint32_t drySteamUntilMs = 0;
    std::uint32_t selfCastFlashUntilMs = 0;
    Elements selfCastElements = Elements::None;
    std::int32_t playerX = 0;
    std::int32_t playerY = 0;
    bool hasPlayerPos = false;
    std::int32_t targetVelocityPercent = 0;
    bool hasTargetVelocity = false;
    bool overchargeEnabled = false;
    bool overchargeActive = false;
    float overchargeBonusPct = 0.0f;
    std::uint32_t overchargeFlashUntilMs = 0;
    float manaShieldAbsorbPct = 0.0f;
    std::uint32_t castCooldownStartMs = 0;
    std::uint32_t castCooldownUntilMs = 0;
    std::array<std::uint32_t, kMagickCount> magickCooldownUntilMs{};
};

// Client -> server input mirror (live aim, charge state, ambient weather).
struct ClientInputSnapshot {
    std::int32_t liveTargetX = 0;
    std::int32_t liveTargetY = 0;
    bool hasLiveTarget = false;
    std::uint8_t queueCount = 0;
    Elements queueElements = Elements::None;
    bool charging = false;
    float chargeProgress = 0.0f;
    std::optional<MagickType> matchedMagick{};
    bool d2WeatherRaining = false;
    std::uint32_t wetLightningRejectMs = 0;
    bool overchargeEnabled = false;
};

// Thread-safe bidirectional bridge. Each data set owns its own mutex so the
// HUD hook, the input hook and the renderer never clobber each other.
class CastBridge {
public:
    static constexpr std::size_t kCommandCapacity = 32;
    static constexpr std::size_t kBeamCapacity = 16;
    static constexpr std::size_t kArcCapacity = 128;
    static constexpr std::size_t kWorldObjectCapacity = 64;
    static constexpr std::size_t kCastEffectCapacity = 256;
    static constexpr std::size_t kSoundCapacity = 32;
    static constexpr std::size_t kUnitStatusCapacity = 64;

    // Fixed-size ring buffer; returns false when the buffer is full.
    bool push_cast(const CastCommand& command) {
        std::lock_guard<std::mutex> lock(command_mutex_);
        if (command_count_ >= kCommandCapacity) {
            if (command.kind == CommandKind::StopChannel) {
                std::size_t victim = command_count_;
                for (std::size_t i = 0; i < command_count_; ++i) {
                    const std::size_t idx = (command_head_ + i) % kCommandCapacity;
                    if (commands_[idx].kind != CommandKind::StopChannel) {
                        victim = i;
                        break;
                    }
                }
                if (victim < command_count_) {
                    for (std::size_t i = victim; i + 1 < command_count_; ++i) {
                        commands_[(command_head_ + i) % kCommandCapacity] =
                            commands_[(command_head_ + i + 1) % kCommandCapacity];
                    }
                    commands_[(command_head_ + command_count_ - 1) %
                              kCommandCapacity] = command;
                    return true;
                }
            }
            return false;
        }
        commands_[(command_head_ + command_count_) % kCommandCapacity] = command;
        ++command_count_;
        if (command.kind == CommandKind::StartChannel) {
            stop_channel_flag_.store(false, std::memory_order_release);
        }
        return true;
    }

    bool pop_cast(CastCommand& out) {
        std::lock_guard<std::mutex> lock(command_mutex_);
        if (command_count_ == 0) {
            if (stop_channel_flag_.exchange(false, std::memory_order_acq_rel)) {
                out = CastCommand{};
                out.kind = CommandKind::StopChannel;
                return true;
            }
            return false;
        }
        out = commands_[command_head_];
        command_head_ = (command_head_ + 1) % kCommandCapacity;
        --command_count_;
        return true;
    }

    bool consume_stop_channel() {
        return stop_channel_flag_.exchange(false, std::memory_order_acq_rel);
    }

    void clear_commands() {
        std::lock_guard<std::mutex> lock(command_mutex_);
        command_head_ = 0;
        command_count_ = 0;
        stop_channel_flag_.store(false, std::memory_order_release);
    }

    // Replaces the active beam set, keeping the newest kBeamCapacity entries.
    void set_active_beams(const std::vector<ActiveBeamVisual>& beams) {
        std::lock_guard<std::mutex> lock(beam_mutex_);
        const std::size_t start =
            beams.size() > kBeamCapacity ? beams.size() - kBeamCapacity : 0;
        beams_.assign(beams.begin() + static_cast<std::ptrdiff_t>(start),
                      beams.end());
    }

    std::vector<ActiveBeamVisual> snapshot_active_beams() const {
        std::lock_guard<std::mutex> lock(beam_mutex_);
        return beams_;
    }

    void clear_beams() {
        std::lock_guard<std::mutex> lock(beam_mutex_);
        beams_.clear();
    }

    void set_hud_snapshot(const PlayerHudSnapshot& snapshot) {
        std::lock_guard<std::mutex> lock(hud_mutex_);
        hud_snapshot_ = snapshot;
    }

    PlayerHudSnapshot snapshot_hud() const {
        std::lock_guard<std::mutex> lock(hud_mutex_);
        return hud_snapshot_;
    }

    void set_client_input(const ClientInputSnapshot& snapshot) {
        std::lock_guard<std::mutex> lock(client_input_mutex_);
        const bool raining = client_input_.d2WeatherRaining;
        client_input_ = snapshot;
        client_input_.d2WeatherRaining = raining;
    }

    ClientInputSnapshot snapshot_client_input() const {
        std::lock_guard<std::mutex> lock(client_input_mutex_);
        return client_input_;
    }

    // Weather flag lives inside the client input snapshot but is written by a
    // different hook, so it gets a field-level update under the same mutex.
    void set_d2_weather_raining(bool raining) {
        std::lock_guard<std::mutex> lock(client_input_mutex_);
        client_input_.d2WeatherRaining = raining;
    }

    void set_lightning_arcs(const std::vector<LightningArcVisual>& arcs) {
        std::lock_guard<std::mutex> lock(arc_mutex_);
        const std::size_t start =
            arcs.size() > kArcCapacity ? arcs.size() - kArcCapacity : 0;
        arcs_.assign(arcs.begin() + static_cast<std::ptrdiff_t>(start),
                     arcs.end());
    }

    void append_lightning_arcs(const std::vector<LightningArcVisual>& arcs) {
        if (arcs.empty()) return;
        std::lock_guard<std::mutex> lock(arc_mutex_);
        arcs_.insert(arcs_.end(), arcs.begin(), arcs.end());
        if (arcs_.size() > kArcCapacity) {
            arcs_.erase(arcs_.begin(),
                        arcs_.begin() + static_cast<std::ptrdiff_t>(
                                            arcs_.size() - kArcCapacity));
        }
    }

    std::vector<LightningArcVisual> snapshot_lightning_arcs() const {
        std::lock_guard<std::mutex> lock(arc_mutex_);
        return arcs_;
    }

    void clear_lightning_arcs() {
        std::lock_guard<std::mutex> lock(arc_mutex_);
        arcs_.clear();
    }

    void set_world_objects(const std::vector<WorldObjectVisual>& objects,
                           std::uint32_t stampMs = 0) {
        std::lock_guard<std::mutex> lock(world_object_mutex_);
        const std::size_t start = objects.size() > kWorldObjectCapacity
                                      ? objects.size() - kWorldObjectCapacity
                                      : 0;
        world_objects_.assign(
            objects.begin() + static_cast<std::ptrdiff_t>(start),
            objects.end());
        world_objects_stamp_ms_ = stampMs;
    }

    std::vector<WorldObjectVisual> snapshot_world_objects(
        std::uint32_t* outStampMs = nullptr) const {
        std::lock_guard<std::mutex> lock(world_object_mutex_);
        if (outStampMs != nullptr) {
            *outStampMs = world_objects_stamp_ms_;
        }
        return world_objects_;
    }

    void clear_world_objects() {
        std::lock_guard<std::mutex> lock(world_object_mutex_);
        world_objects_.clear();
        world_objects_stamp_ms_ = 0;
    }

    // Transient cast-effect VFX, keeping the newest kCastEffectCapacity entries.
    void set_cast_effects(const std::vector<CastEffectVisual>& effects) {
        std::lock_guard<std::mutex> lock(cast_effects_mutex_);
        const std::size_t start = effects.size() > kCastEffectCapacity
                                      ? effects.size() - kCastEffectCapacity
                                      : 0;
        cast_effects_.assign(
            effects.begin() + static_cast<std::ptrdiff_t>(start),
            effects.end());
    }

    void append_cast_effects(const std::vector<CastEffectVisual>& effects) {
        if (effects.empty()) return;
        std::lock_guard<std::mutex> lock(cast_effects_mutex_);
        cast_effects_.insert(cast_effects_.end(), effects.begin(),
                             effects.end());
        if (cast_effects_.size() > kCastEffectCapacity) {
            cast_effects_.erase(
                cast_effects_.begin(),
                cast_effects_.begin() + static_cast<std::ptrdiff_t>(
                                            cast_effects_.size() -
                                            kCastEffectCapacity));
        }
    }

    // Prunes client-side transient VFX (arcs, cast effects, beams) whose
    // local client clock has passed expiresTickMs.
    void prune_expired_vfx(std::uint32_t nowMs) {
        {
            std::lock_guard<std::mutex> lock(arc_mutex_);
            std::size_t write = 0;
            for (std::size_t i = 0; i < arcs_.size(); ++i) {
                if (static_cast<std::int32_t>(nowMs - arcs_[i].expiresTickMs) <
                    0) {
                    if (write != i) arcs_[write] = arcs_[i];
                    ++write;
                }
            }
            arcs_.resize(write);
        }
        {
            std::lock_guard<std::mutex> lock(cast_effects_mutex_);
            std::size_t write = 0;
            for (std::size_t i = 0; i < cast_effects_.size(); ++i) {
                if (static_cast<std::int32_t>(
                        nowMs - cast_effects_[i].expiresTickMs) < 0) {
                    if (write != i) cast_effects_[write] = cast_effects_[i];
                    ++write;
                }
            }
            cast_effects_.resize(write);
        }
        {
            std::lock_guard<std::mutex> lock(beam_mutex_);
            std::size_t write = 0;
            for (std::size_t i = 0; i < beams_.size(); ++i) {
                if (static_cast<std::int32_t>(nowMs - beams_[i].expiresTickMs) <
                    0) {
                    if (write != i) beams_[write] = beams_[i];
                    ++write;
                }
            }
            beams_.resize(write);
        }
    }

    std::vector<CastEffectVisual> snapshot_cast_effects() const {
        std::lock_guard<std::mutex> lock(cast_effects_mutex_);
        return cast_effects_;
    }

    void clear_cast_effects() {
        std::lock_guard<std::mutex> lock(cast_effects_mutex_);
        cast_effects_.clear();
    }

    // Fixed-size ring buffer; returns false when the buffer is full.
    bool push_sound(const SoundEvent& sound) {
        std::lock_guard<std::mutex> lock(sound_mutex_);
        if (sound_count_ >= kSoundCapacity) {
            return false;
        }
        sounds_[(sound_head_ + sound_count_) % kSoundCapacity] = sound;
        ++sound_count_;
        return true;
    }

    bool pop_sound(SoundEvent& out) {
        std::lock_guard<std::mutex> lock(sound_mutex_);
        if (sound_count_ == 0) {
            return false;
        }
        out = sounds_[sound_head_];
        sound_head_ = (sound_head_ + 1) % kSoundCapacity;
        --sound_count_;
        return true;
    }

    void clear_sounds() {
        std::lock_guard<std::mutex> lock(sound_mutex_);
        sound_head_ = 0;
        sound_count_ = 0;
    }

    void set_unit_statuses(const std::vector<UnitStatusVisual>& statuses) {
        std::lock_guard<std::mutex> lock(unit_statuses_mutex_);
        const std::size_t start = statuses.size() > kUnitStatusCapacity
                                      ? statuses.size() - kUnitStatusCapacity
                                      : 0;
        unit_statuses_.assign(
            statuses.begin() + static_cast<std::ptrdiff_t>(start),
            statuses.end());
    }

    std::vector<UnitStatusVisual> snapshot_unit_statuses() const {
        std::lock_guard<std::mutex> lock(unit_statuses_mutex_);
        return unit_statuses_;
    }

    void clear_unit_statuses() {
        std::lock_guard<std::mutex> lock(unit_statuses_mutex_);
        unit_statuses_.clear();
    }

    void set_upgrade_snapshot(const UpgradeSnapshot& snapshot) {
        std::lock_guard<std::mutex> lock(upgrade_mutex_);
        upgrade_snapshot_ = snapshot;
    }

    UpgradeSnapshot snapshot_upgrades() const {
        std::lock_guard<std::mutex> lock(upgrade_mutex_);
        return upgrade_snapshot_;
    }

    void clear_all() {
        std::scoped_lock lock(
            command_mutex_, beam_mutex_, arc_mutex_, world_object_mutex_,
            cast_effects_mutex_, sound_mutex_, unit_statuses_mutex_, hud_mutex_,
            client_input_mutex_, upgrade_mutex_);
        command_head_ = 0;
        command_count_ = 0;
        beams_.clear();
        arcs_.clear();
        world_objects_.clear();
        world_objects_stamp_ms_ = 0;
        cast_effects_.clear();
        sound_head_ = 0;
        sound_count_ = 0;
        unit_statuses_.clear();
        hud_snapshot_ = PlayerHudSnapshot{};
        client_input_ = ClientInputSnapshot{};
        upgrade_snapshot_ = UpgradeSnapshot{};
        client_exit_flag_.store(false, std::memory_order_release);
        stop_channel_flag_.store(false, std::memory_order_release);
    }

    void signal_client_exit() {
        client_exit_flag_.store(true, std::memory_order_release);
    }

    bool consume_client_exit() {
        return client_exit_flag_.exchange(false, std::memory_order_acq_rel);
    }

private:
    mutable std::mutex command_mutex_;
    std::array<CastCommand, kCommandCapacity> commands_{};
    std::size_t command_head_ = 0;
    std::size_t command_count_ = 0;

    mutable std::mutex beam_mutex_;
    std::vector<ActiveBeamVisual> beams_;

    mutable std::mutex hud_mutex_;
    PlayerHudSnapshot hud_snapshot_{};

    mutable std::mutex client_input_mutex_;
    ClientInputSnapshot client_input_{};

    mutable std::mutex upgrade_mutex_;
    UpgradeSnapshot upgrade_snapshot_{};

    mutable std::mutex arc_mutex_;
    std::vector<LightningArcVisual> arcs_;

    mutable std::mutex world_object_mutex_;
    std::vector<WorldObjectVisual> world_objects_;
    std::uint32_t world_objects_stamp_ms_ = 0;

    mutable std::mutex cast_effects_mutex_;
    std::vector<CastEffectVisual> cast_effects_;

    mutable std::mutex sound_mutex_;
    std::array<SoundEvent, kSoundCapacity> sounds_{};
    std::size_t sound_head_ = 0;
    std::size_t sound_count_ = 0;

    mutable std::mutex unit_statuses_mutex_;
    std::vector<UnitStatusVisual> unit_statuses_;

    std::atomic<bool> client_exit_flag_{false};
    std::atomic<bool> stop_channel_flag_{false};
};

inline CastBridge& cast_bridge() {
    static CastBridge bridge;
    return bridge;
}

} // namespace shared
} // namespace magicka

#endif // MAGICKA_SHARED_CAST_BRIDGE_HPP
