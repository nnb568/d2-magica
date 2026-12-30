#pragma once

#ifndef MAGICKA_SHARED_NET_PROTOCOL_HPP
#define MAGICKA_SHARED_NET_PROTOCOL_HPP

#include <cstddef>
#include <cstdint>
#include <vector>

#include "shared/cast_bridge.hpp"

namespace magicka {
namespace net {

constexpr std::uint8_t kD2OpcodeC2S = 0x66u;
constexpr std::uint8_t kD2OpcodeS2C = 0xAEu;

constexpr std::uint8_t kMagic0 = 'M';
constexpr std::uint8_t kMagic1 = 'G';
constexpr std::uint8_t kMagic2 = 'K';
constexpr std::uint8_t kProtocolVersion = 1u;

// D2Net #10006/#10033 accept up to 0x1FD (509) bytes after the 3-byte header
// (512 bytes total). Keep a conservative cap so Fog compression always stays
// well below D2Net's 0x204 buffer ceiling.
constexpr std::size_t kEnvelopeHeaderSize = 8u; // [op, lenLo, lenHi, M, G, K, ver, msgType]
constexpr std::size_t kMaxPayloadBytes = 472u;  // payload after 3-byte D2 header
constexpr std::size_t kMaxPacketBytes = 3u + kMaxPayloadBytes;

enum class MsgType : std::uint8_t {
    Invalid = 0,
    // Client -> Server (0x66)
    C2S_CastCommand = 0x01,
    C2S_ClientInput = 0x02,
    C2S_ProfileHello = 0x03,
    // Server -> Client (0xAE)
    S2C_HudState = 0x81,
    S2C_UpgradeState = 0x82,
    S2C_WorldSnapshot = 0x83,
    S2C_BeamsSnapshot = 0x84,
    S2C_ArcEvents = 0x85,
    S2C_CastEffectEvents = 0x86,
    S2C_UnitStatuses = 0x87,
    S2C_Sounds = 0x88
};

using Packet = std::vector<std::uint8_t>;

struct PacketHeader {
    std::uint8_t d2Opcode = 0;
    std::uint16_t d2PayloadLen = 0;
    MsgType type = MsgType::Invalid;
    const std::uint8_t* body = nullptr;
    std::size_t bodyLen = 0;
};

// Validates a raw D2 packet buffer (including D2 opcode + 2-byte length +
// 'MGK' magic + version + MsgType). Returns false for foreign/malformed packets.
bool parse_envelope(const std::uint8_t* data, std::size_t len,
                    std::uint8_t expectedD2Opcode, PacketHeader& out) noexcept;

// --- C2S Encoders / Decoders ------------------------------------------------

Packet encode_c2s_cast_command(const shared::CastCommand& cmd);
bool decode_c2s_cast_command(const std::uint8_t* body, std::size_t len,
                             shared::CastCommand& out);

Packet encode_c2s_client_input(const shared::ClientInputSnapshot& input);
bool decode_c2s_client_input(const std::uint8_t* body, std::size_t len,
                             shared::ClientInputSnapshot& out);

Packet encode_c2s_profile_hello(const UpgradeProfile& profile);
bool decode_c2s_profile_hello(const std::uint8_t* body, std::size_t len,
                              UpgradeProfile& out);

// --- S2C Encoders / Decoders ------------------------------------------------

Packet encode_s2c_hud_state(const shared::PlayerHudSnapshot& hud,
                            std::uint32_t serverNowMs);
bool decode_s2c_hud_state(const std::uint8_t* body, std::size_t len,
                          std::uint32_t clientNowMs,
                          shared::PlayerHudSnapshot& out);

Packet encode_s2c_upgrade_state(const shared::UpgradeSnapshot& snap,
                                bool requestLocalSave);
bool decode_s2c_upgrade_state(const std::uint8_t* body, std::size_t len,
                              shared::UpgradeSnapshot& out,
                              bool& outRequestLocalSave);

struct MultipartChunkHeader {
    std::uint8_t seq = 0;
    std::uint8_t partIdx = 0;
    std::uint8_t partCount = 1;
};

std::vector<Packet> encode_s2c_world_snapshots(
    const std::vector<shared::WorldObjectVisual>& objects,
    std::uint32_t serverNowMs, std::uint8_t seq);
bool decode_s2c_world_snapshot_part(
    const std::uint8_t* body, std::size_t len, std::uint32_t clientNowMs,
    MultipartChunkHeader& outHdr,
    std::vector<shared::WorldObjectVisual>& outPart);

Packet encode_s2c_beams_snapshot(
    const std::vector<shared::ActiveBeamVisual>& beams,
    std::uint32_t serverNowMs);
bool decode_s2c_beams_snapshot(const std::uint8_t* body, std::size_t len,
                               std::uint32_t clientNowMs,
                               std::vector<shared::ActiveBeamVisual>& out);

std::vector<Packet> encode_s2c_arc_events(
    const std::vector<shared::LightningArcVisual>& arcs,
    std::uint32_t serverNowMs);
bool decode_s2c_arc_events(const std::uint8_t* body, std::size_t len,
                           std::uint32_t clientNowMs,
                           std::vector<shared::LightningArcVisual>& out);

std::vector<Packet> encode_s2c_cast_effect_events(
    const std::vector<shared::CastEffectVisual>& effects,
    std::uint32_t serverNowMs);
bool decode_s2c_cast_effect_events(
    const std::uint8_t* body, std::size_t len, std::uint32_t clientNowMs,
    std::vector<shared::CastEffectVisual>& out);

std::vector<Packet> encode_s2c_unit_statuses(
    const std::vector<shared::UnitStatusVisual>& statuses,
    std::uint32_t serverNowMs, std::uint8_t seq);
bool decode_s2c_unit_statuses_part(
    const std::uint8_t* body, std::size_t len, std::uint32_t clientNowMs,
    MultipartChunkHeader& outHdr,
    std::vector<shared::UnitStatusVisual>& outPart);

Packet encode_s2c_sounds(const std::vector<shared::SoundEvent>& sounds);
bool decode_s2c_sounds(const std::uint8_t* body, std::size_t len,
                       std::vector<shared::SoundEvent>& out);

// Reassembles ordered or unordered multi-part snapshot packets sharing `seq`.
template <typename T>
class MultipartAssembler {
public:
    static constexpr std::size_t kMaxParts = 8u;

    void reset() {
        hasSeq_ = false;
        seq_ = 0;
        partCount_ = 0;
        receivedMask_ = 0;
        for (auto& part : parts_) part.clear();
    }

    // Returns true and fills `completed` when all parts of `hdr.seq` arrive.
    bool push(const MultipartChunkHeader& hdr, std::vector<T>&& part,
              std::vector<T>& completed) {
        if (hdr.partCount == 0u || hdr.partCount > kMaxParts ||
            hdr.partIdx >= hdr.partCount) {
            return false;
        }
        if (hdr.partCount == 1u) {
            reset();
            completed = std::move(part);
            return true;
        }
        if (!hasSeq_ || seq_ != hdr.seq || partCount_ != hdr.partCount) {
            reset();
            hasSeq_ = true;
            seq_ = hdr.seq;
            partCount_ = hdr.partCount;
        }
        parts_[hdr.partIdx] = std::move(part);
        receivedMask_ |= static_cast<std::uint8_t>(1u << hdr.partIdx);
        const std::uint8_t fullMask =
            static_cast<std::uint8_t>((1u << partCount_) - 1u);
        if (receivedMask_ != fullMask) {
            return false;
        }
        completed.clear();
        for (std::uint8_t i = 0; i < partCount_; ++i) {
            completed.insert(completed.end(), parts_[i].begin(), parts_[i].end());
        }
        reset();
        return true;
    }

private:
    bool hasSeq_ = false;
    std::uint8_t seq_ = 0;
    std::uint8_t partCount_ = 0;
    std::uint8_t receivedMask_ = 0;
    std::vector<T> parts_[kMaxParts];
};

} // namespace net
} // namespace magicka

#endif // MAGICKA_SHARED_NET_PROTOCOL_HPP
