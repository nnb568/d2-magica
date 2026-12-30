#include "shared/net_protocol.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace magicka {
namespace net {
namespace {

class Writer {
public:
    explicit Writer(std::uint8_t d2Opcode, MsgType type,
                    std::size_t reserveBytes = 64u) {
        buf_.reserve(reserveBytes);
        buf_.push_back(d2Opcode);
        buf_.push_back(0u); // payloadLen lo
        buf_.push_back(0u); // payloadLen hi
        buf_.push_back(kMagic0);
        buf_.push_back(kMagic1);
        buf_.push_back(kMagic2);
        buf_.push_back(kProtocolVersion);
        buf_.push_back(static_cast<std::uint8_t>(type));
    }

    void u8(std::uint8_t v) { buf_.push_back(v); }
    void i8(std::int8_t v) { buf_.push_back(static_cast<std::uint8_t>(v)); }

    void u16(std::uint16_t v) {
        buf_.push_back(static_cast<std::uint8_t>(v & 0xFFu));
        buf_.push_back(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
    }

    void i16(std::int16_t v) { u16(static_cast<std::uint16_t>(v)); }

    void u24(std::uint32_t v) {
        buf_.push_back(static_cast<std::uint8_t>(v & 0xFFu));
        buf_.push_back(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
        buf_.push_back(static_cast<std::uint8_t>((v >> 16u) & 0xFFu));
    }

    void u32(std::uint32_t v) {
        buf_.push_back(static_cast<std::uint8_t>(v & 0xFFu));
        buf_.push_back(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
        buf_.push_back(static_cast<std::uint8_t>((v >> 16u) & 0xFFu));
        buf_.push_back(static_cast<std::uint8_t>((v >> 24u) & 0xFFu));
    }

    void i32(std::int32_t v) { u32(static_cast<std::uint32_t>(v)); }

    void u64(std::uint64_t v) {
        u32(static_cast<std::uint32_t>(v & 0xFFFFFFFFu));
        u32(static_cast<std::uint32_t>((v >> 32u) & 0xFFFFFFFFu));
    }

    void f32(float v) {
        std::uint32_t bits = 0u;
        std::memcpy(&bits, &v, sizeof(bits));
        u32(bits);
    }

    Packet finish() {
        const std::size_t payloadLen = buf_.size() >= 3u ? buf_.size() - 3u : 0u;
        buf_[1] = static_cast<std::uint8_t>(payloadLen & 0xFFu);
        buf_[2] = static_cast<std::uint8_t>((payloadLen >> 8u) & 0xFFu);
        return std::move(buf_);
    }

private:
    Packet buf_;
};

class Reader {
public:
    Reader(const std::uint8_t* data, std::size_t len) noexcept
        : data_(data), len_(len) {}

    bool ok() const noexcept { return ok_; }
    std::size_t remaining() const noexcept {
        return pos_ <= len_ ? (len_ - pos_) : 0u;
    }

    std::uint8_t u8() noexcept {
        if (!need(1u)) return 0u;
        return data_[pos_++];
    }

    std::int8_t i8() noexcept { return static_cast<std::int8_t>(u8()); }

    std::uint16_t u16() noexcept {
        if (!need(2u)) return 0u;
        const std::uint16_t v =
            static_cast<std::uint16_t>(data_[pos_]) |
            static_cast<std::uint16_t>(static_cast<std::uint16_t>(data_[pos_ + 1u]) << 8u);
        pos_ += 2u;
        return v;
    }

    std::int16_t i16() noexcept { return static_cast<std::int16_t>(u16()); }

    std::uint32_t u24() noexcept {
        if (!need(3u)) return 0u;
        const std::uint32_t v =
            static_cast<std::uint32_t>(data_[pos_]) |
            (static_cast<std::uint32_t>(data_[pos_ + 1u]) << 8u) |
            (static_cast<std::uint32_t>(data_[pos_ + 2u]) << 16u);
        pos_ += 3u;
        return v;
    }

    std::uint32_t u32() noexcept {
        if (!need(4u)) return 0u;
        const std::uint32_t v =
            static_cast<std::uint32_t>(data_[pos_]) |
            (static_cast<std::uint32_t>(data_[pos_ + 1u]) << 8u) |
            (static_cast<std::uint32_t>(data_[pos_ + 2u]) << 16u) |
            (static_cast<std::uint32_t>(data_[pos_ + 3u]) << 24u);
        pos_ += 4u;
        return v;
    }

    std::int32_t i32() noexcept { return static_cast<std::int32_t>(u32()); }

    std::uint64_t u64() noexcept {
        const std::uint32_t lo = u32();
        const std::uint32_t hi = u32();
        return static_cast<std::uint64_t>(lo) |
               (static_cast<std::uint64_t>(hi) << 32u);
    }

    float f32() noexcept {
        const std::uint32_t bits = u32();
        float v = 0.0f;
        std::memcpy(&v, &bits, sizeof(v));
        return std::isfinite(v) ? v : 0.0f;
    }

private:
    bool need(std::size_t n) noexcept {
        if (!ok_ || pos_ + n > len_) {
            ok_ = false;
            return false;
        }
        return true;
    }

    const std::uint8_t* data_ = nullptr;
    std::size_t len_ = 0u;
    std::size_t pos_ = 0u;
    bool ok_ = true;
};

std::uint16_t remaining_ms(std::uint32_t untilMs, std::uint32_t nowMs) noexcept {
    if (untilMs == 0u) return 0u;
    const std::int32_t diff = static_cast<std::int32_t>(untilMs - nowMs);
    if (diff <= 0) return 0u;
    return static_cast<std::uint16_t>(std::min<std::int32_t>(diff, 60000));
}

std::uint16_t elapsed_ms(std::uint32_t startMs, std::uint32_t nowMs) noexcept {
    if (startMs == 0u) return 0u;
    const std::int32_t diff = static_cast<std::int32_t>(nowMs - startMs);
    if (diff <= 0) return 0u;
    return static_cast<std::uint16_t>(std::min<std::int32_t>(diff, 60000));
}

std::int16_t clamp_i16(std::int32_t v) noexcept {
    return static_cast<std::int16_t>(std::clamp<std::int32_t>(v, -32767, 32767));
}

std::uint16_t pack_u16_scaled(float v, float scale) noexcept {
    if (!std::isfinite(v) || v <= 0.0f) return 0u;
    const double scaled = std::clamp(
        static_cast<double>(v) * static_cast<double>(scale), 0.0, 65535.0);
    return static_cast<std::uint16_t>(std::lround(scaled));
}

std::uint8_t pack_u8_scaled(float v, float scale) noexcept {
    if (!std::isfinite(v) || v <= 0.0f) return 0u;
    const double scaled = std::clamp(
        static_cast<double>(v) * static_cast<double>(scale), 0.0, 255.0);
    return static_cast<std::uint8_t>(std::lround(scaled));
}

void write_profile(Writer& w, const UpgradeProfile& p) {
    for (std::uint8_t r : p.elementRanks) w.u8(r);
    for (std::uint8_t r : p.formRanks) w.u8(r);
    for (std::uint8_t r : p.passiveRanks) w.u8(r);
    w.u64(p.unlockedMagicksMask);
}

constexpr std::uint64_t kValidMagickMask =
    (std::uint64_t{1} << kMagickCount) - 1u;

bool read_profile(Reader& r, UpgradeProfile& p) {
    for (std::uint8_t& v : p.elementRanks) {
        v = std::min<std::uint8_t>(r.u8(), kMaxElementRank);
    }
    for (std::uint8_t& v : p.formRanks) {
        v = std::min<std::uint8_t>(r.u8(), kMaxFormRank);
    }
    for (std::uint8_t& v : p.passiveRanks) {
        v = std::min<std::uint8_t>(r.u8(), kMaxPassiveRank);
    }
    p.unlockedMagicksMask = r.u64() & kValidMagickMask;
    return r.ok();
}

bool command_carries_spell(shared::CommandKind kind) noexcept {
    return kind == shared::CommandKind::CastSpell ||
           kind == shared::CommandKind::StartChannel ||
           kind == shared::CommandKind::ImbueWeapon;
}

} // namespace

bool parse_envelope(const std::uint8_t* data, std::size_t len,
                    std::uint8_t expectedD2Opcode, PacketHeader& out) noexcept {
    out = PacketHeader{};
    if (data == nullptr || len < kEnvelopeHeaderSize) return false;
    if (data[0] != expectedD2Opcode) return false;

    const std::uint16_t d2PayloadLen =
        static_cast<std::uint16_t>(data[1]) |
        static_cast<std::uint16_t>(static_cast<std::uint16_t>(data[2]) << 8u);
    if (d2PayloadLen < (kEnvelopeHeaderSize - 3u) ||
        d2PayloadLen > kMaxPayloadBytes) {
        return false;
    }
    const std::size_t totalExpected = 3u + static_cast<std::size_t>(d2PayloadLen);
    if (len < totalExpected) return false;

    if (data[3] != kMagic0 || data[4] != kMagic1 || data[5] != kMagic2) {
        return false;
    }
    if (data[6] != kProtocolVersion) return false;

    out.d2Opcode = data[0];
    out.d2PayloadLen = d2PayloadLen;
    out.type = static_cast<MsgType>(data[7]);
    out.body = data + kEnvelopeHeaderSize;
    out.bodyLen = totalExpected - kEnvelopeHeaderSize;
    return true;
}

// --- C2S --------------------------------------------------------------------

Packet encode_c2s_cast_command(const shared::CastCommand& cmd) {
    const bool hasSpell = command_carries_spell(cmd.kind);
    Writer w(kD2OpcodeC2S, MsgType::C2S_CastCommand, hasSpell ? 48u : 24u);
    w.u8(static_cast<std::uint8_t>(cmd.kind));
    std::uint8_t flags = 0u;
    if (cmd.hasTarget) flags |= 1u << 0;
    if (cmd.magick.has_value()) flags |= 1u << 1;
    if (hasSpell) flags |= 1u << 2;
    w.u8(flags);
    w.u8(cmd.magick.has_value() ? static_cast<std::uint8_t>(*cmd.magick) : 0u);
    w.u8(static_cast<std::uint8_t>(cmd.upgradeCategory));
    w.u8(cmd.upgradeIndex);
    w.i32(cmd.targetX);
    w.i32(cmd.targetY);

    if (hasSpell) {
        const SpellBlueprint& s = cmd.spell;
        w.u8(static_cast<std::uint8_t>(s.castType));
        const float charge = std::isfinite(s.charge)
                                 ? std::clamp(s.charge, 0.0f, 1.0f)
                                 : 0.0f;
        w.f32(charge);

        std::array<Elements, 5> slots{};
        std::uint8_t slotCount = 0u;
        const std::uint8_t cmdCount = std::min<std::uint8_t>(cmd.queueCount, 5u);
        if (cmdCount > 0u) {
            for (std::uint8_t i = 0; i < cmdCount; ++i) {
                slots[slotCount++] = cmd.queueSlots[i];
            }
        } else {
            static constexpr std::array<Elements, 11> kCanonical{{
                Elements::Earth, Elements::Water, Elements::Cold,
                Elements::Fire, Elements::Lightning, Elements::Arcane,
                Elements::Life, Elements::Shield, Elements::Ice,
                Elements::Steam, Elements::Poison}};
            for (std::size_t i = 0;
                 i < kCanonical.size() && slotCount < 5u; ++i) {
                const unsigned remaining =
                    static_cast<unsigned>(5u - slotCount);
                const unsigned count =
                    std::min<unsigned>(s.elementCounts[i], remaining);
                for (unsigned k = 0; k < count; ++k) {
                    slots[slotCount++] = kCanonical[i];
                }
            }
        }
        w.u8(slotCount);
        for (std::uint8_t i = 0; i < slotCount; ++i) {
            w.u16(static_cast<std::uint16_t>(slots[i]));
        }
    }
    return w.finish();
}

bool decode_c2s_cast_command(const std::uint8_t* body, std::size_t len,
                             shared::CastCommand& out) {
    out = shared::CastCommand{};
    Reader r(body, len);
    const std::uint8_t kindRaw = r.u8();
    if (kindRaw > static_cast<std::uint8_t>(shared::CommandKind::RespecUpgrades)) {
        return false;
    }
    out.kind = static_cast<shared::CommandKind>(kindRaw);
    const std::uint8_t flags = r.u8();
    out.hasTarget = (flags & (1u << 0)) != 0u;
    const bool hasMagick = (flags & (1u << 1)) != 0u;
    const bool hasSpell = (flags & (1u << 2)) != 0u;
    const std::uint8_t magickRaw = r.u8();
    if (hasMagick) {
        if (magickRaw >= kMagickCount) return false;
        out.magick = static_cast<MagickType>(magickRaw);
    }
    const std::uint8_t catRaw = r.u8();
    if (catRaw > static_cast<std::uint8_t>(UpgradeCategory::Arcanum)) {
        return false;
    }
    out.upgradeCategory = static_cast<UpgradeCategory>(catRaw);
    out.upgradeIndex = r.u8();
    out.targetX = r.i32();
    out.targetY = r.i32();

    if (hasSpell) {
        const std::uint8_t castRaw = r.u8();
        if (castRaw > static_cast<std::uint8_t>(CastType::Weapon)) {
            return false;
        }
        const CastType castType = static_cast<CastType>(castRaw);
        const float charge = std::clamp(r.f32(), 0.0f, 1.0f);
        const std::uint8_t queueCount = r.u8();
        if (queueCount > 5u) return false;

        ElementQueue queue;
        for (std::uint8_t i = 0; i < queueCount; ++i) {
            const std::uint16_t raw = r.u16();
            if (!r.ok()) return false;
            const std::uint16_t bits = static_cast<std::uint16_t>(raw & 0x7FFu);
            if (bits == 0u || bits > 0x400u || (bits & (bits - 1u)) != 0u) {
                return false;
            }
            queue.TryAddToQueue(static_cast<Elements>(bits), nullptr);
        }
        if (!r.ok()) return false;
        out.queueSlots.fill(Elements::None);
        out.queueCount = 0u;
        for (std::size_t i = 0; i < queue.Count() && i < 5u; ++i) {
            out.queueSlots[out.queueCount++] = queue.At(i);
        }
        out.spell = EvaluateSpell(queue, castType, CasterState{}, charge);
    }
    return r.ok();
}

Packet encode_c2s_client_input(const shared::ClientInputSnapshot& input) {
    Writer w(kD2OpcodeC2S, MsgType::C2S_ClientInput, 24u);
    std::uint8_t flags = 0u;
    if (input.hasLiveTarget) flags |= 1u << 0;
    if (input.charging) flags |= 1u << 1;
    if (input.d2WeatherRaining) flags |= 1u << 2;
    if (input.overchargeEnabled) flags |= 1u << 3;
    if (input.matchedMagick.has_value()) flags |= 1u << 4;
    w.u8(flags);
    w.u8(input.queueCount);
    w.u8(input.matchedMagick.has_value()
             ? static_cast<std::uint8_t>(*input.matchedMagick)
             : 0u);
    w.u8(pack_u8_scaled(input.chargeProgress, 255.0f));
    w.u16(static_cast<std::uint16_t>(input.queueElements));
    w.i32(input.liveTargetX);
    w.i32(input.liveTargetY);
    return w.finish();
}

bool decode_c2s_client_input(const std::uint8_t* body, std::size_t len,
                             shared::ClientInputSnapshot& out) {
    out = shared::ClientInputSnapshot{};
    Reader r(body, len);
    const std::uint8_t flags = r.u8();
    out.hasLiveTarget = (flags & (1u << 0)) != 0u;
    out.charging = (flags & (1u << 1)) != 0u;
    out.d2WeatherRaining = (flags & (1u << 2)) != 0u;
    out.overchargeEnabled = (flags & (1u << 3)) != 0u;
    const bool hasMagick = (flags & (1u << 4)) != 0u;
    out.queueCount = std::min<std::uint8_t>(r.u8(), 5u);
    const std::uint8_t magickRaw = r.u8();
    if (hasMagick) {
        if (magickRaw >= kMagickCount) return false;
        out.matchedMagick = static_cast<MagickType>(magickRaw);
    }
    out.chargeProgress = static_cast<float>(r.u8()) / 255.0f;
    out.queueElements = static_cast<Elements>(r.u16() & 0x7FFu);
    out.liveTargetX = r.i32();
    out.liveTargetY = r.i32();
    return r.ok();
}

Packet encode_c2s_profile_hello(const UpgradeProfile& profile) {
    Writer w(kD2OpcodeC2S, MsgType::C2S_ProfileHello, 40u);
    write_profile(w, profile);
    return w.finish();
}

bool decode_c2s_profile_hello(const std::uint8_t* body, std::size_t len,
                              UpgradeProfile& out) {
    out = UpgradeProfile{};
    Reader r(body, len);
    return read_profile(r, out);
}

// --- S2C --------------------------------------------------------------------

Packet encode_s2c_hud_state(const shared::PlayerHudSnapshot& hud,
                            std::uint32_t serverNowMs) {
    Writer w(kD2OpcodeS2C, MsgType::S2C_HudState, 96u);
    std::uint16_t flags = 0u;
    if (hud.hasPlayerPos) flags |= 1u << 0;
    if (hud.hasTargetVelocity) flags |= 1u << 1;
    if (hud.hasteActive) flags |= 1u << 2;
    if (hud.aegisBuffActive) flags |= 1u << 3;
    if (hud.invisibilityActive) flags |= 1u << 4;
    if (hud.magickRainActive) flags |= 1u << 5;
    if (hud.naturalRainActive) flags |= 1u << 6;
    if (hud.weaponImbued) flags |= 1u << 7;
    if (hud.channelingActive) flags |= 1u << 8;
    if (hud.overchargeEnabled) flags |= 1u << 9;
    if (hud.overchargeActive) flags |= 1u << 10;

    w.u16(flags);
    w.u16(static_cast<std::uint16_t>(hud.casterState.statuses));
    w.u8(pack_u8_scaled(hud.casterState.frozenMagnitude, 50.0f));
    w.u8(pack_u8_scaled(hud.casterState.burningMagnitude, 50.0f));
    w.u8(static_cast<std::uint8_t>(hud.selfShieldType));
    w.u8(pack_u8_scaled(hud.manaShieldAbsorbPct, 1.0f));

    w.u16(pack_u16_scaled(hud.shieldHp, 4.0f));
    w.u16(pack_u16_scaled(hud.shieldMaxHp, 4.0f));
    w.u16(static_cast<std::uint16_t>(hud.wardElements));
    w.u16(pack_u16_scaled(hud.wardTimerSec, 100.0f));
    w.u16(pack_u16_scaled(hud.wardMaxTimerSec, 100.0f));
    w.u16(pack_u16_scaled(hud.hasteTimerSec, 100.0f));
    w.u16(pack_u16_scaled(hud.magickRainTimerSec, 100.0f));
    w.u16(static_cast<std::uint16_t>(hud.weaponElements));
    w.u16(static_cast<std::uint16_t>(hud.channelingElements));
    w.u16(static_cast<std::uint16_t>(hud.selfCastElements));
    w.u16(pack_u16_scaled(hud.overchargeBonusPct, 10.0f));
    w.i16(clamp_i16(hud.targetVelocityPercent));

    w.i32(hud.playerX);
    w.i32(hud.playerY);

    w.u16(remaining_ms(hud.zapFlashUntilMs, serverNowMs));
    w.u16(remaining_ms(hud.drySteamUntilMs, serverNowMs));
    w.u16(remaining_ms(hud.selfCastFlashUntilMs, serverNowMs));
    w.u16(remaining_ms(hud.overchargeFlashUntilMs, serverNowMs));

    const std::uint16_t cdRem = remaining_ms(hud.castCooldownUntilMs, serverNowMs);
    const std::uint16_t cdElap =
        cdRem > 0u ? elapsed_ms(hud.castCooldownStartMs, serverNowMs) : 0u;
    w.u16(cdElap);
    w.u16(cdRem);

    std::vector<std::pair<std::uint8_t, std::uint16_t>> activeCds;
    for (std::size_t i = 0; i < hud.magickCooldownUntilMs.size(); ++i) {
        const std::uint16_t rem =
            remaining_ms(hud.magickCooldownUntilMs[i], serverNowMs);
        if (rem > 0u) {
            activeCds.emplace_back(static_cast<std::uint8_t>(i), rem);
        }
    }
    w.u8(static_cast<std::uint8_t>(activeCds.size()));
    for (const auto& entry : activeCds) {
        w.u8(entry.first);
        w.u16(entry.second);
    }
    return w.finish();
}

bool decode_s2c_hud_state(const std::uint8_t* body, std::size_t len,
                          std::uint32_t clientNowMs,
                          shared::PlayerHudSnapshot& out) {
    out = shared::PlayerHudSnapshot{};
    Reader r(body, len);
    const std::uint16_t flags = r.u16();
    out.hasPlayerPos = (flags & (1u << 0)) != 0u;
    out.hasTargetVelocity = (flags & (1u << 1)) != 0u;
    out.hasteActive = (flags & (1u << 2)) != 0u;
    out.aegisBuffActive = (flags & (1u << 3)) != 0u;
    out.invisibilityActive = (flags & (1u << 4)) != 0u;
    out.magickRainActive = (flags & (1u << 5)) != 0u;
    out.naturalRainActive = (flags & (1u << 6)) != 0u;
    out.weaponImbued = (flags & (1u << 7)) != 0u;
    out.channelingActive = (flags & (1u << 8)) != 0u;
    out.overchargeEnabled = (flags & (1u << 9)) != 0u;
    out.overchargeActive = (flags & (1u << 10)) != 0u;

    out.casterState.statuses = static_cast<StatusEffects>(r.u16());
    out.casterState.frozenMagnitude = static_cast<float>(r.u8()) / 50.0f;
    out.casterState.burningMagnitude = static_cast<float>(r.u8()) / 50.0f;
    const std::uint8_t shieldRaw = r.u8();
    if (shieldRaw > static_cast<std::uint8_t>(ShieldSubtype::Storm)) {
        return false;
    }
    out.selfShieldType = static_cast<ShieldSubtype>(shieldRaw);
    out.manaShieldAbsorbPct = static_cast<float>(r.u8());

    out.shieldHp = static_cast<float>(r.u16()) / 4.0f;
    out.shieldMaxHp = static_cast<float>(r.u16()) / 4.0f;
    out.wardElements = static_cast<Elements>(r.u16() & 0x7FFu);
    out.wardTimerSec = static_cast<float>(r.u16()) / 100.0f;
    out.wardMaxTimerSec = static_cast<float>(r.u16()) / 100.0f;
    out.hasteTimerSec = static_cast<float>(r.u16()) / 100.0f;
    out.magickRainTimerSec = static_cast<float>(r.u16()) / 100.0f;
    out.weaponElements = static_cast<Elements>(r.u16() & 0x7FFu);
    out.channelingElements = static_cast<Elements>(r.u16() & 0x7FFu);
    out.selfCastElements = static_cast<Elements>(r.u16() & 0x7FFu);
    out.overchargeBonusPct = static_cast<float>(r.u16()) / 10.0f;
    out.targetVelocityPercent = r.i16();

    out.playerX = r.i32();
    out.playerY = r.i32();

    const std::uint16_t zapRem = r.u16();
    const std::uint16_t dryRem = r.u16();
    const std::uint16_t selfRem = r.u16();
    const std::uint16_t ocRem = r.u16();
    const std::uint16_t cdElap = r.u16();
    const std::uint16_t cdRem = r.u16();

    out.zapFlashUntilMs = zapRem > 0u ? (clientNowMs + zapRem) : 0u;
    out.drySteamUntilMs = dryRem > 0u ? (clientNowMs + dryRem) : 0u;
    out.selfCastFlashUntilMs = selfRem > 0u ? (clientNowMs + selfRem) : 0u;
    out.overchargeFlashUntilMs = ocRem > 0u ? (clientNowMs + ocRem) : 0u;
    if (cdRem > 0u) {
        out.castCooldownStartMs = clientNowMs - cdElap;
        out.castCooldownUntilMs = clientNowMs + cdRem;
    }

    const std::uint8_t cdCount = r.u8();
    if (cdCount > kMagickCount) return false;
    for (std::uint8_t i = 0; i < cdCount; ++i) {
        const std::uint8_t idx = r.u8();
        const std::uint16_t rem = r.u16();
        if (idx < out.magickCooldownUntilMs.size() && rem > 0u) {
            out.magickCooldownUntilMs[idx] = clientNowMs + rem;
        }
    }
    return r.ok();
}

Packet encode_s2c_upgrade_state(const shared::UpgradeSnapshot& snap,
                                bool requestLocalSave) {
    Writer w(kD2OpcodeS2C, MsgType::S2C_UpgradeState, 88u);
    std::uint8_t flags = 0u;
    if (snap.loaded) flags |= 1u << 0;
    if (requestLocalSave) flags |= 1u << 1;
    w.u8(flags);
    w.u8(snap.playerLevel);
    w.u16(static_cast<std::uint16_t>(std::min<std::uint32_t>(snap.unspentPoints, 65535u)));
    w.u16(pack_u16_scaled(snap.chargeTimeScale, 1000.0f));
    w.u16(pack_u16_scaled(snap.castCooldownScale, 1000.0f));
    w.u16(pack_u16_scaled(snap.overchargeBonusPct, 10.0f));
    write_profile(w, snap.profile);

    const GearCombatStats& g = snap.gear;
    w.i16(clamp_i16(g.allSkills));
    w.i16(clamp_i16(g.fireSkills));
    w.i16(clamp_i16(g.ltngSkills));
    w.i16(clamp_i16(g.coldSkills));
    w.i16(clamp_i16(g.fcr));
    w.i16(clamp_i16(g.maxMana));
    w.i16(clamp_i16(g.strength));
    w.i16(clamp_i16(g.dexterity));
    w.i16(clamp_i16(g.fireMasteryPct));
    w.i16(clamp_i16(g.ltngMasteryPct));
    w.i16(clamp_i16(g.coldMasteryPct));
    w.i16(clamp_i16(g.poisMasteryPct));
    w.i16(clamp_i16(g.firePiercePct));
    w.i16(clamp_i16(g.ltngPiercePct));
    w.i16(clamp_i16(g.coldPiercePct));
    w.i16(clamp_i16(g.poisPiercePct));
    return w.finish();
}

bool decode_s2c_upgrade_state(const std::uint8_t* body, std::size_t len,
                              shared::UpgradeSnapshot& out,
                              bool& outRequestLocalSave) {
    out = shared::UpgradeSnapshot{};
    outRequestLocalSave = false;
    Reader r(body, len);
    const std::uint8_t flags = r.u8();
    out.loaded = (flags & (1u << 0)) != 0u;
    outRequestLocalSave = (flags & (1u << 1)) != 0u;
    out.playerLevel = std::max<std::uint8_t>(1u, r.u8());
    out.unspentPoints = r.u16();
    out.chargeTimeScale = static_cast<float>(r.u16()) / 1000.0f;
    out.castCooldownScale = static_cast<float>(r.u16()) / 1000.0f;
    out.overchargeBonusPct = static_cast<float>(r.u16()) / 10.0f;
    if (!read_profile(r, out.profile)) return false;

    GearCombatStats& g = out.gear;
    g.allSkills = r.i16();
    g.fireSkills = r.i16();
    g.ltngSkills = r.i16();
    g.coldSkills = r.i16();
    g.fcr = r.i16();
    g.maxMana = r.i16();
    g.strength = r.i16();
    g.dexterity = r.i16();
    g.fireMasteryPct = r.i16();
    g.ltngMasteryPct = r.i16();
    g.coldMasteryPct = r.i16();
    g.poisMasteryPct = r.i16();
    g.firePiercePct = r.i16();
    g.ltngPiercePct = r.i16();
    g.coldPiercePct = r.i16();
    g.poisPiercePct = r.i16();
    return r.ok();
}

std::vector<Packet> encode_s2c_world_snapshots(
    const std::vector<shared::WorldObjectVisual>& objects,
    std::uint32_t serverNowMs, std::uint8_t seq) {
    constexpr std::size_t kPerPacket = 23u; // 23 * 19 + 4 = 441 <= 467
    std::vector<Packet> out;
    const std::size_t total =
        std::min<std::size_t>(objects.size(), shared::CastBridge::kWorldObjectCapacity);
    const std::uint8_t partCount = static_cast<std::uint8_t>(
        total == 0u ? 1u : ((total + kPerPacket - 1u) / kPerPacket));
    out.reserve(partCount);

    for (std::uint8_t p = 0; p < partCount; ++p) {
        const std::size_t begin = static_cast<std::size_t>(p) * kPerPacket;
        const std::size_t end = std::min<std::size_t>(begin + kPerPacket, total);
        Writer w(kD2OpcodeS2C, MsgType::S2C_WorldSnapshot,
                 16u + (end - begin) * 19u);
        w.u8(seq);
        w.u8(p);
        w.u8(partCount);
        w.u8(static_cast<std::uint8_t>(end - begin));
        for (std::size_t i = begin; i < end; ++i) {
            const auto& o = objects[i];
            w.u8(static_cast<std::uint8_t>(o.kind));
            w.i32(o.x);
            w.i32(o.y);
            w.i16(clamp_i16(o.dirX));
            w.i16(clamp_i16(o.dirY));
            w.u8(pack_u8_scaled(o.radius, 10.0f));
            w.u8(pack_u8_scaled(o.hpRatio, 255.0f));
            w.u16(static_cast<std::uint16_t>(o.elements));
            w.u16(remaining_ms(o.expiresTickMs, serverNowMs));
        }
        out.push_back(w.finish());
    }
    return out;
}

bool decode_s2c_world_snapshot_part(
    const std::uint8_t* body, std::size_t len, std::uint32_t clientNowMs,
    MultipartChunkHeader& outHdr,
    std::vector<shared::WorldObjectVisual>& outPart) {
    outHdr = MultipartChunkHeader{};
    outPart.clear();
    Reader r(body, len);
    outHdr.seq = r.u8();
    outHdr.partIdx = r.u8();
    outHdr.partCount = r.u8();
    const std::uint8_t count = r.u8();
    constexpr std::size_t kRecordSize = 19u;
    if (!r.ok() || outHdr.partCount == 0u || outHdr.partCount > 8u ||
        outHdr.partIdx >= outHdr.partCount ||
        static_cast<std::size_t>(count) * kRecordSize > r.remaining()) {
        return false;
    }
    outPart.reserve(count);
    for (std::uint8_t i = 0; i < count; ++i) {
        const std::uint8_t kindRaw = r.u8();
        if (kindRaw > static_cast<std::uint8_t>(shared::WorldObjectKind::PushWave)) {
            return false;
        }
        shared::WorldObjectVisual o{};
        o.kind = static_cast<shared::WorldObjectKind>(kindRaw);
        o.x = r.i32();
        o.y = r.i32();
        o.dirX = r.i16();
        o.dirY = r.i16();
        o.radius = static_cast<float>(r.u8()) / 10.0f;
        o.hpRatio = static_cast<float>(r.u8()) / 255.0f;
        o.elements = static_cast<Elements>(r.u16() & 0x7FFu);
        const std::uint16_t rem = r.u16();
        o.expiresTickMs = clientNowMs + rem;
        if (!r.ok()) return false;
        outPart.push_back(o);
    }
    return r.ok();
}

Packet encode_s2c_beams_snapshot(
    const std::vector<shared::ActiveBeamVisual>& beams,
    std::uint32_t serverNowMs) {
    const std::size_t count =
        std::min<std::size_t>(beams.size(), 15u); // 15 * 29 + 1 = 436 <= 467
    Writer w(kD2OpcodeS2C, MsgType::S2C_BeamsSnapshot, 12u + count * 29u);
    w.u8(static_cast<std::uint8_t>(count));
    for (std::size_t i = 0; i < count; ++i) {
        const auto& b = beams[i];
        w.i32(b.startX);
        w.i32(b.startY);
        w.i32(b.endX);
        w.i32(b.endY);
        w.u16(static_cast<std::uint16_t>(b.elements));
        w.u24(b.colorRgb & 0xFFFFFFu);
        w.u8(b.beamType);
        const std::uint8_t widthClamped = std::min<std::uint8_t>(b.width, 127u);
        w.u8(static_cast<std::uint8_t>((b.hasImpact ? 0x80u : 0x00u) | widthClamped));
        w.u16(remaining_ms(b.expiresTickMs, serverNowMs));
        auto nib = [](std::uint8_t v) -> std::uint8_t {
            return static_cast<std::uint8_t>(v & 0x0Fu);
        };
        w.u8(static_cast<std::uint8_t>(nib(b.totalStacks) | (nib(b.lightningStacks) << 4u)));
        w.u8(static_cast<std::uint8_t>(nib(b.fireStacks) | (nib(b.coldStacks) << 4u)));
        w.u8(static_cast<std::uint8_t>(nib(b.waterStacks) | (nib(b.steamStacks) << 4u)));
        w.u8(nib(b.poisonStacks));
    }
    return w.finish();
}

bool decode_s2c_beams_snapshot(const std::uint8_t* body, std::size_t len,
                               std::uint32_t clientNowMs,
                               std::vector<shared::ActiveBeamVisual>& out) {
    out.clear();
    Reader r(body, len);
    const std::uint8_t count = r.u8();
    if (!r.ok() || count > shared::CastBridge::kBeamCapacity) return false;
    out.reserve(count);
    for (std::uint8_t i = 0; i < count; ++i) {
        shared::ActiveBeamVisual b{};
        b.startX = r.i32();
        b.startY = r.i32();
        b.endX = r.i32();
        b.endY = r.i32();
        b.elements = static_cast<Elements>(r.u16() & 0x7FFu);
        b.colorRgb = r.u24();
        b.beamType = r.u8();
        const std::uint8_t fw = r.u8();
        b.hasImpact = (fw & 0x80u) != 0u;
        b.width = fw & 0x7Fu;
        const std::uint16_t rem = r.u16();
        b.expiresTickMs = clientNowMs + rem;
        const std::uint8_t s0 = r.u8();
        const std::uint8_t s1 = r.u8();
        const std::uint8_t s2 = r.u8();
        const std::uint8_t s3 = r.u8();
        b.totalStacks = s0 & 0x0Fu;
        b.lightningStacks = (s0 >> 4u) & 0x0Fu;
        b.fireStacks = s1 & 0x0Fu;
        b.coldStacks = (s1 >> 4u) & 0x0Fu;
        b.waterStacks = s2 & 0x0Fu;
        b.steamStacks = (s2 >> 4u) & 0x0Fu;
        b.poisonStacks = s3 & 0x0Fu;
        if (!r.ok()) return false;
        out.push_back(b);
    }
    return r.ok();
}

std::vector<Packet> encode_s2c_arc_events(
    const std::vector<shared::LightningArcVisual>& arcs,
    std::uint32_t serverNowMs) {
    constexpr std::size_t kPerPacket = 15u; // 15 * 30 + 1 = 451 <= 467
    std::vector<Packet> out;
    if (arcs.empty()) return out;
    for (std::size_t begin = 0; begin < arcs.size(); begin += kPerPacket) {
        const std::size_t end = std::min<std::size_t>(begin + kPerPacket, arcs.size());
        Writer w(kD2OpcodeS2C, MsgType::S2C_ArcEvents, 12u + (end - begin) * 30u);
        w.u8(static_cast<std::uint8_t>(end - begin));
        for (std::size_t i = begin; i < end; ++i) {
            const auto& a = arcs[i];
            const std::uint32_t startMs =
                a.startTickMs != 0u ? a.startTickMs : serverNowMs;
            const std::int32_t startOff =
                static_cast<std::int32_t>(startMs - serverNowMs);
            const std::int32_t dur =
                static_cast<std::int32_t>(a.expiresTickMs - startMs);
            w.i32(a.startX);
            w.i32(a.startY);
            w.i32(a.endX);
            w.i32(a.endY);
            w.u32(a.seed);
            w.u24(a.colorRgb & 0xFFFFFFu);
            w.i16(static_cast<std::int16_t>(
                std::clamp<std::int32_t>(startOff, -30000, 30000)));
            w.u16(static_cast<std::uint16_t>(
                std::clamp<std::int32_t>(dur, 0, 60000)));
            w.u16(static_cast<std::uint16_t>(a.elements));
            const std::uint8_t packed = static_cast<std::uint8_t>(
                (static_cast<std::uint8_t>(a.kind) & 0x03u) |
                ((a.flags & 0x07u) << 2u) |
                ((std::min<std::uint8_t>(a.stackCount, 7u) & 0x07u) << 5u));
            w.u8(packed);
        }
        out.push_back(w.finish());
    }
    return out;
}

bool decode_s2c_arc_events(const std::uint8_t* body, std::size_t len,
                           std::uint32_t clientNowMs,
                           std::vector<shared::LightningArcVisual>& out) {
    out.clear();
    Reader r(body, len);
    const std::uint8_t count = r.u8();
    if (!r.ok() || count > 32u) return false;
    out.reserve(count);
    for (std::uint8_t i = 0; i < count; ++i) {
        shared::LightningArcVisual a{};
        a.startX = r.i32();
        a.startY = r.i32();
        a.endX = r.i32();
        a.endY = r.i32();
        a.seed = r.u32();
        a.colorRgb = r.u24();
        const std::int16_t startOff = r.i16();
        const std::uint16_t dur = r.u16();
        a.startTickMs = clientNowMs +
            static_cast<std::uint32_t>(static_cast<std::int32_t>(startOff));
        a.expiresTickMs = a.startTickMs + dur;
        a.elements = static_cast<Elements>(r.u16() & 0x7FFu);
        const std::uint8_t packed = r.u8();
        a.kind = static_cast<shared::LightningArcKind>(packed & 0x03u);
        a.flags = (packed >> 2u) & 0x07u;
        a.stackCount = std::max<std::uint8_t>(1u, (packed >> 5u) & 0x07u);
        if (!r.ok()) return false;
        out.push_back(a);
    }
    return r.ok();
}

std::vector<Packet> encode_s2c_cast_effect_events(
    const std::vector<shared::CastEffectVisual>& effects,
    std::uint32_t serverNowMs) {
    constexpr std::size_t kPerPacket = 15u; // 15 * 30 + 1 = 451 <= 467
    std::vector<Packet> out;
    if (effects.empty()) return out;
    for (std::size_t begin = 0; begin < effects.size(); begin += kPerPacket) {
        const std::size_t end =
            std::min<std::size_t>(begin + kPerPacket, effects.size());
        Writer w(kD2OpcodeS2C, MsgType::S2C_CastEffectEvents,
                 12u + (end - begin) * 30u);
        w.u8(static_cast<std::uint8_t>(end - begin));
        for (std::size_t i = begin; i < end; ++i) {
            const auto& e = effects[i];
            const std::int32_t startOff =
                static_cast<std::int32_t>(e.startTickMs - serverNowMs);
            const std::int32_t dur =
                static_cast<std::int32_t>(e.expiresTickMs - e.startTickMs);
            w.u8(static_cast<std::uint8_t>(e.kind));
            w.i32(e.startX);
            w.i32(e.startY);
            w.i32(e.endX);
            w.i32(e.endY);
            w.u16(static_cast<std::uint16_t>(e.elements));
            w.u16(pack_u16_scaled(e.scale, 100.0f));
            w.u8(pack_u8_scaled(e.charge, 255.0f));
            w.u8(e.stackCount);
            w.i16(static_cast<std::int16_t>(
                std::clamp<std::int32_t>(startOff, -30000, 30000)));
            w.u16(static_cast<std::uint16_t>(
                std::clamp<std::int32_t>(dur, 0, 60000)));
            w.u24(e.seed & 0xFFFFFFu);
        }
        out.push_back(w.finish());
    }
    return out;
}

bool decode_s2c_cast_effect_events(
    const std::uint8_t* body, std::size_t len, std::uint32_t clientNowMs,
    std::vector<shared::CastEffectVisual>& out) {
    out.clear();
    Reader r(body, len);
    const std::uint8_t count = r.u8();
    if (!r.ok() || count > 32u) return false;
    out.reserve(count);
    for (std::uint8_t i = 0; i < count; ++i) {
        const std::uint8_t kindRaw = r.u8();
        if (kindRaw > static_cast<std::uint8_t>(shared::CastEffectKind::WeaponWave)) {
            return false;
        }
        shared::CastEffectVisual e{};
        e.kind = static_cast<shared::CastEffectKind>(kindRaw);
        e.startX = r.i32();
        e.startY = r.i32();
        e.endX = r.i32();
        e.endY = r.i32();
        e.elements = static_cast<Elements>(r.u16() & 0x7FFu);
        e.scale = static_cast<float>(r.u16()) / 100.0f;
        e.charge = static_cast<float>(r.u8()) / 255.0f;
        e.stackCount = r.u8();
        const std::int16_t startOff = r.i16();
        const std::uint16_t dur = r.u16();
        e.startTickMs = clientNowMs +
            static_cast<std::uint32_t>(static_cast<std::int32_t>(startOff));
        e.expiresTickMs = e.startTickMs + dur;
        e.seed = r.u24();
        if (!r.ok()) return false;
        out.push_back(e);
    }
    return r.ok();
}

std::vector<Packet> encode_s2c_unit_statuses(
    const std::vector<shared::UnitStatusVisual>& statuses,
    std::uint32_t serverNowMs, std::uint8_t seq) {
    constexpr std::size_t kPerPacket = 21u; // 21 * 21 + 4 = 445 <= 467
    std::vector<Packet> out;
    const std::size_t total = std::min<std::size_t>(
        statuses.size(), shared::CastBridge::kUnitStatusCapacity);
    const std::uint8_t partCount = static_cast<std::uint8_t>(
        total == 0u ? 1u : ((total + kPerPacket - 1u) / kPerPacket));
    out.reserve(partCount);

    for (std::uint8_t p = 0; p < partCount; ++p) {
        const std::size_t begin = static_cast<std::size_t>(p) * kPerPacket;
        const std::size_t end = std::min<std::size_t>(begin + kPerPacket, total);
        Writer w(kD2OpcodeS2C, MsgType::S2C_UnitStatuses,
                 16u + (end - begin) * 21u);
        w.u8(seq);
        w.u8(p);
        w.u8(partCount);
        w.u8(static_cast<std::uint8_t>(end - begin));
        for (std::size_t i = begin; i < end; ++i) {
            const auto& u = statuses[i];
            w.u32(u.unitId);
            w.i32(u.x);
            w.i32(u.y);
            std::uint8_t uflags = static_cast<std::uint8_t>(u.unitType & 0x07u);
            if (u.wardSuppressed) uflags |= 1u << 3;
            if (u.hasteActive) uflags |= 1u << 4;
            w.u8(uflags);
            w.u16(static_cast<std::uint16_t>(u.statuses));
            w.u16(remaining_ms(u.drySteamUntilMs, serverNowMs));
            w.u8(pack_u8_scaled(u.burningMagnitude, 50.0f));
            w.u16(static_cast<std::uint16_t>(u.wardElements));
            const std::uint8_t shType =
                static_cast<std::uint8_t>(static_cast<std::uint8_t>(u.shieldType) & 0x0Fu);
            const std::uint8_t shHp =
                std::isfinite(u.shieldHpRatio) && u.shieldHpRatio > 0.0f
                    ? static_cast<std::uint8_t>(std::lround(std::clamp(
                          static_cast<double>(u.shieldHpRatio) * 15.0, 1.0,
                          15.0)))
                    : 0u;
            w.u8(static_cast<std::uint8_t>(shType | (shHp << 4u)));
        }
        out.push_back(w.finish());
    }
    return out;
}

bool decode_s2c_unit_statuses_part(
    const std::uint8_t* body, std::size_t len, std::uint32_t clientNowMs,
    MultipartChunkHeader& outHdr,
    std::vector<shared::UnitStatusVisual>& outPart) {
    outHdr = MultipartChunkHeader{};
    outPart.clear();
    Reader r(body, len);
    outHdr.seq = r.u8();
    outHdr.partIdx = r.u8();
    outHdr.partCount = r.u8();
    const std::uint8_t count = r.u8();
    constexpr std::size_t kRecordSize = 21u;
    if (!r.ok() || outHdr.partCount == 0u || outHdr.partCount > 8u ||
        outHdr.partIdx >= outHdr.partCount ||
        static_cast<std::size_t>(count) * kRecordSize > r.remaining()) {
        return false;
    }
    outPart.reserve(count);
    for (std::uint8_t i = 0; i < count; ++i) {
        shared::UnitStatusVisual u{};
        u.unitId = r.u32();
        u.x = r.i32();
        u.y = r.i32();
        const std::uint8_t uflags = r.u8();
        u.unitType = uflags & 0x07u;
        u.wardSuppressed = (uflags & (1u << 3)) != 0u;
        u.hasteActive = (uflags & (1u << 4)) != 0u;
        u.statuses = static_cast<StatusEffects>(r.u16());
        const std::uint16_t dryRem = r.u16();
        u.drySteamUntilMs = dryRem > 0u ? (clientNowMs + dryRem) : 0u;
        u.burningMagnitude = static_cast<float>(r.u8()) / 50.0f;
        u.wardElements = static_cast<Elements>(r.u16() & 0x7FFu);
        const std::uint8_t shPacked = r.u8();
        const std::uint8_t shRaw = shPacked & 0x0Fu;
        if (shRaw > static_cast<std::uint8_t>(ShieldSubtype::Storm)) {
            return false;
        }
        u.shieldType = static_cast<ShieldSubtype>(shRaw);
        u.shieldHpRatio = static_cast<float>((shPacked >> 4u) & 0x0Fu) / 15.0f;
        if (!r.ok()) return false;
        outPart.push_back(u);
    }
    return r.ok();
}

Packet encode_s2c_sounds(const std::vector<shared::SoundEvent>& sounds) {
    const std::size_t count = std::min<std::size_t>(sounds.size(), 32u);
    Writer w(kD2OpcodeS2C, MsgType::S2C_Sounds, 12u + count * 3u);
    w.u8(static_cast<std::uint8_t>(count));
    for (std::size_t i = 0; i < count; ++i) {
        w.i16(clamp_i16(sounds[i].soundId));
        w.u8(sounds[i].attachToPlayer ? 1u : 0u);
    }
    return w.finish();
}

bool decode_s2c_sounds(const std::uint8_t* body, std::size_t len,
                       std::vector<shared::SoundEvent>& out) {
    out.clear();
    Reader r(body, len);
    const std::uint8_t count = r.u8();
    if (!r.ok() || count > 32u) return false;
    out.reserve(count);
    for (std::uint8_t i = 0; i < count; ++i) {
        shared::SoundEvent ev{};
        ev.soundId = r.i16();
        ev.attachToPlayer = r.u8() != 0u;
        if (!r.ok()) return false;
        if (ev.soundId <= 0 || ev.soundId > 4950) continue;
        out.push_back(ev);
    }
    return r.ok();
}

} // namespace net
} // namespace magicka
