#include "shared/net_transport.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <unordered_map>

namespace magicka {
namespace net {
namespace {

constexpr std::uint32_t kSidecarSchemaVersion = 1u;
constexpr DWORD kPollIntervalMs = 100u;
constexpr std::size_t kMaxInboxCommands = 32u;

using ServerC2SHandlerFn = DWORD(__fastcall*)(void* pGame, void* pPlayer,
                                              const std::uint8_t* pPacket,
                                              std::uint32_t nLen);
using ClientS2CHandlerFn = void(__fastcall*)(const std::uint8_t* pPacket);
using D2NetClientSendFn = BOOL(__stdcall*)(std::uint32_t nLen,
                                           std::uint32_t arg1,
                                           const std::uint8_t* pPacket);
using D2NetServerSendFn = BOOL(__stdcall*)(std::uint32_t flags,
                                           std::uint32_t clientId,
                                           const std::uint8_t* pPacket,
                                           std::uint32_t nLen);

void log_line(const char* msg) {
    OutputDebugStringA("[magicka] net_transport: ");
    OutputDebugStringA(msg);
    OutputDebugStringA("\n");
}

bool patch_u32(std::uintptr_t addr, std::uint32_t value) noexcept {
    DWORD oldProtect = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(addr), sizeof(value),
                        PAGE_EXECUTE_READWRITE, &oldProtect)) {
        return false;
    }
    std::memcpy(reinterpret_cast<void*>(addr), &value, sizeof(value));
    DWORD ignored = 0;
    VirtualProtect(reinterpret_cast<void*>(addr), sizeof(value), oldProtect,
                   &ignored);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(addr),
                          sizeof(value));
    return true;
}

std::uint32_t read_u32_raw(std::uintptr_t addr) noexcept {
    std::uint32_t value = 0;
    std::memcpy(&value, reinterpret_cast<const void*>(addr), sizeof(value));
    return value;
}

// --- Local client sidecar (.magicka.json) persistence -----------------------

bool is_allowed_name_char(unsigned char c) noexcept {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '_' || c == '-';
}

bool is_reserved_device_name(const std::string& name) noexcept {
    std::string upper;
    upper.reserve(name.size());
    for (unsigned char c : name) {
        upper.push_back(static_cast<char>(
            (c >= 'a' && c <= 'z')
                ? static_cast<char>(c - 'a' + 'A')
                : static_cast<char>(c)));
    }
    if (upper == "CON" || upper == "PRN" || upper == "AUX" || upper == "NUL") {
        return true;
    }
    if (upper.size() == 4) {
        const bool comOrLpt =
            upper.compare(0, 3, "COM") == 0 || upper.compare(0, 3, "LPT") == 0;
        if (comOrLpt && upper[3] >= '1' && upper[3] <= '9') return true;
    }
    return false;
}

std::string read_player_name(void* player) {
    if (player == nullptr) return {};
    const auto* bytes = static_cast<const std::uint8_t*>(player);
    void* playerData = nullptr;
    std::memcpy(&playerData, bytes + 0x14, sizeof(playerData));
    if (playerData == nullptr) return {};

    const auto* name = static_cast<const unsigned char*>(playerData);
    std::string result;
    result.reserve(15);
    for (std::size_t i = 0; i < 15 && name[i] != 0; ++i) {
        if (is_allowed_name_char(name[i])) {
            result.push_back(static_cast<char>(name[i]));
        }
    }
    return result;
}

std::string sanitize_name(const std::string& name) {
    std::string safe;
    safe.reserve(name.size());
    for (unsigned char c : name) {
        if (is_allowed_name_char(c)) safe.push_back(static_cast<char>(c));
    }
    if (safe.empty()) return std::string("char");
    if (is_reserved_device_name(safe)) return "_" + safe;
    return safe;
}

bool save_directory(std::string& directory) {
    char executable[MAX_PATH]{};
    const DWORD length = GetModuleFileNameA(nullptr, executable, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return false;

    std::string exePath(executable, length);
    const std::size_t sep = exePath.find_last_of("\\/");
    if (sep == std::string::npos) return false;
    directory.assign(exePath, 0, sep);
    directory += "\\save";

    if (!CreateDirectoryA(directory.c_str(), nullptr)) {
        if (GetLastError() != ERROR_ALREADY_EXISTS) return false;
        const DWORD attrs = GetFileAttributesA(directory.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES ||
            (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            return false;
        }
    }
    return true;
}

bool sidecar_path(const std::string& name, std::string& path) {
    std::string dir;
    if (!save_directory(dir)) return false;
    path = dir + "\\" + sanitize_name(name) + ".magicka.json";
    return true;
}

bool load_local_profile(const std::string& name, UpgradeProfile& profile) {
    std::string path;
    if (!sidecar_path(name, path)) return false;
    std::ifstream input(path.c_str(), std::ios::binary);
    if (!input) return true; // Fresh character
    input.seekg(0, std::ios::end);
    const std::streamoff fileSize = input.tellg();
    if (fileSize < 0 || fileSize > 16384) return false;
    input.seekg(0, std::ios::beg);
    std::string text((std::istreambuf_iterator<char>(input)),
                     std::istreambuf_iterator<char>());
    while (!text.empty() &&
           (text.back() == ' ' || text.back() == '\t' || text.back() == '\r' ||
            text.back() == '\n')) {
        text.pop_back();
    }
    if (text.empty()) return true;

    UpgradeProfile loaded{};
    const std::string prefix =
        "{\"version\":" + std::to_string(kSidecarSchemaVersion) +
        ",\"profile\":";
    if (text.compare(0, prefix.size(), prefix) == 0 &&
        text.size() > prefix.size() && text.back() == '}') {
        const std::string inner =
            text.substr(prefix.size(), text.size() - prefix.size() - 1);
        if (DeserializeUpgradeProfile(inner, loaded)) {
            profile = loaded;
            return true;
        }
    } else if (DeserializeUpgradeProfile(text, loaded)) {
        profile = loaded;
        return true;
    }
    return false;
}

std::mutex g_save_io_mutex;

bool write_local_profile(const std::string& name,
                         const UpgradeProfile& profile) {
    if (name.empty()) return false;
    std::string path;
    if (!sidecar_path(name, path)) return false;
    std::lock_guard<std::mutex> saveLock(g_save_io_mutex);
    static std::atomic<std::uint64_t> atomicSeq{0};
    const std::uint64_t seq = atomicSeq.fetch_add(1, std::memory_order_relaxed);
    const std::string tmp =
        path + "." + std::to_string(static_cast<unsigned long>(GetCurrentProcessId())) +
        "." + std::to_string(seq) + ".tmp";
    if (tmp.size() >= MAX_PATH) return false;
    {
        std::ofstream out(tmp.c_str(),
                          std::ios::binary | std::ios::out | std::ios::trunc);
        if (!out) return false;
        const std::string text =
            "{\"version\":" + std::to_string(kSidecarSchemaVersion) +
            ",\"profile\":" + SerializeUpgradeProfile(profile) + "}";
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.flush();
        if (!out) {
            out.close();
            DeleteFileA(tmp.c_str());
            return false;
        }
    }
    if (!MoveFileExA(tmp.c_str(), path.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileA(tmp.c_str());
        return false;
    }
    return true;
}

// --- Server inbox state -----------------------------------------------------

std::mutex g_inbox_mutex;
void* g_inbox_game = nullptr;
std::unordered_map<std::uint32_t, ServerPlayerInbox> g_server_inboxes;

// --- Client transport state -------------------------------------------------

struct ClientNetState {
    std::uint32_t unitId = 0;
    std::string charName;
    UpgradeProfile localProfile{};
    bool preserveFile = false;
    bool helloSent = false;
    bool profileAcked = false;
    bool profileDirty = false;
    std::uint64_t profileGen = 0;
    std::uint32_t pendingUpgradeRequests = 0;
    std::uint32_t lastHelloMs = 0;

    bool hasSentInput = false;
    shared::ClientInputSnapshot lastSentInput{};
    std::uint32_t lastInputSentMs = 0;

    MultipartAssembler<shared::WorldObjectVisual> worldAssembler;
    MultipartAssembler<shared::UnitStatusVisual> statusAssembler;
};

std::mutex g_client_mutex;
ClientNetState g_client;

// --- Hook installation state ------------------------------------------------

std::mutex g_hook_mutex;
std::atomic<bool> g_stop{false};
HANDLE g_poll_thread = nullptr;

std::atomic<std::uintptr_t> g_server_hooked_base{0};
std::atomic<std::uintptr_t> g_server_orig_fn{0};

std::atomic<std::uintptr_t> g_client_hooked_base{0};
std::atomic<std::uintptr_t> g_client_orig_fn{0};

std::atomic<std::uint32_t> g_server_active_calls{0};
std::atomic<std::uint32_t> g_client_active_calls{0};

struct ActiveCallGuard {
    explicit ActiveCallGuard(std::atomic<std::uint32_t>& counter) noexcept
        : counter_(counter) {
        counter_.fetch_add(1, std::memory_order_acq_rel);
    }
    ~ActiveCallGuard() noexcept {
        counter_.fetch_sub(1, std::memory_order_acq_rel);
    }
    ActiveCallGuard(const ActiveCallGuard&) = delete;
    ActiveCallGuard& operator=(const ActiveCallGuard&) = delete;

private:
    std::atomic<std::uint32_t>& counter_;
};

UpgradeProfile clamp_upgrade_profile(const UpgradeProfile& raw,
                                     std::uint8_t playerLevel) {
    UpgradeProfile clean{};
    for (std::size_t i = 0; i < clean.elementRanks.size(); ++i) {
        clean.elementRanks[i] = std::min(raw.elementRanks[i], kMaxElementRank);
    }
    for (std::size_t i = 0; i < clean.formRanks.size(); ++i) {
        clean.formRanks[i] = std::min(raw.formRanks[i], kMaxFormRank);
    }
    for (std::size_t i = 0; i < clean.passiveRanks.size(); ++i) {
        const auto passive = static_cast<ArcanumPassive>(i);
        if (playerLevel >= ArcanumRequiredLevel(passive)) {
            clean.passiveRanks[i] = std::min(raw.passiveRanks[i], kMaxPassiveRank);
        }
    }
    std::uint64_t mask = 0;
    for (std::size_t i = 0; i < kMagickCount; ++i) {
        const std::uint64_t bit = 1ull << i;
        if ((raw.unlockedMagicksMask & bit) == 0u) continue;
        const auto magick = static_cast<MagickType>(i);
        if (IsMagickImplemented(magick) &&
            playerLevel >= MagickRequiredLevel(magick)) {
            mask |= bit;
        }
    }
    clean.unlockedMagicksMask = mask;
    return clean;
}

// --- D2Net send wrappers ----------------------------------------------------

D2NetClientSendFn resolve_client_send_fn() noexcept {
    const std::uintptr_t d2net =
        reinterpret_cast<std::uintptr_t>(GetModuleHandleA("D2Net.dll"));
    if (d2net == 0) return nullptr;
    return reinterpret_cast<D2NetClientSendFn>(
        d2::v113c::ordinal(d2net, d2::v113c::d2net::ClientSendPacket));
}

D2NetServerSendFn resolve_server_send_fn() noexcept {
    const std::uintptr_t d2net =
        reinterpret_cast<std::uintptr_t>(GetModuleHandleA("D2Net.dll"));
    if (d2net == 0) return nullptr;
    return reinterpret_cast<D2NetServerSendFn>(
        d2::v113c::ordinal(d2net, d2::v113c::d2net::ServerSendPacket));
}

bool send_c2s_packet(const Packet& packet) noexcept {
    if (packet.empty() || packet.size() > kMaxPacketBytes) return false;
    const D2NetClientSendFn fn = resolve_client_send_fn();
    if (fn == nullptr) return false;
    return fn(static_cast<std::uint32_t>(packet.size()), 1u, packet.data()) != 0;
}

// --- Server C2S[0x66] hook --------------------------------------------------

DWORD __fastcall server_c2s_0x66_hook(void* pGame, void* pPlayer,
                                      const std::uint8_t* pPacket,
                                      std::uint32_t nLen) {
    ActiveCallGuard activeGuard(g_server_active_calls);
    PacketHeader hdr{};
    if (!parse_envelope(pPacket, nLen, kD2OpcodeC2S, hdr)) {
        const std::uintptr_t orig =
            g_server_orig_fn.load(std::memory_order_acquire);
        if (orig != 0) {
            return reinterpret_cast<ServerC2SHandlerFn>(orig)(
                pGame, pPlayer, pPacket, nLen);
        }
        return 0;
    }

    if (pGame == nullptr || pPlayer == nullptr) {
        return 0;
    }
    const auto* unitBytes = static_cast<const std::uint8_t*>(pPlayer);
    std::uint32_t unitType = 0;
    std::uint32_t unitId = 0;
    std::memcpy(&unitType, unitBytes + 0x00, sizeof(unitType));
    std::memcpy(&unitId, unitBytes + 0x0C, sizeof(unitId));
    if (unitType != 0u || unitId == 0u) {
        return 0;
    }

    try {
        switch (hdr.type) {
            case MsgType::C2S_CastCommand: {
                shared::CastCommand cmd{};
                if (!decode_c2s_cast_command(hdr.body, hdr.bodyLen, cmd)) {
                    return 0;
                }
                std::lock_guard<std::mutex> lock(g_inbox_mutex);
                if (g_inbox_game != pGame) {
                    g_server_inboxes.clear();
                    g_inbox_game = pGame;
                }
                ServerPlayerInbox& box = g_server_inboxes[unitId];
                if (cmd.kind == shared::CommandKind::StopChannel) {
                    box.stopChannel = true;
                }
                if (box.commands.size() < kMaxInboxCommands) {
                    box.commands.push_back(cmd);
                }
                break;
            }
            case MsgType::C2S_ClientInput: {
                shared::ClientInputSnapshot input{};
                if (!decode_c2s_client_input(hdr.body, hdr.bodyLen, input)) {
                    return 0;
                }
                std::lock_guard<std::mutex> lock(g_inbox_mutex);
                if (g_inbox_game != pGame) {
                    g_server_inboxes.clear();
                    g_inbox_game = pGame;
                }
                ServerPlayerInbox& box = g_server_inboxes[unitId];
                box.input = input;
                box.hasInput = true;
                break;
            }
            case MsgType::C2S_ProfileHello: {
                UpgradeProfile profile{};
                if (!decode_c2s_profile_hello(hdr.body, hdr.bodyLen, profile)) {
                    return 0;
                }
                std::lock_guard<std::mutex> lock(g_inbox_mutex);
                if (g_inbox_game != pGame) {
                    g_server_inboxes.clear();
                    g_inbox_game = pGame;
                }
                ServerPlayerInbox& box = g_server_inboxes[unitId];
                box.helloProfile = profile;
                box.hasProfileHello = true;
                break;
            }
            default:
                break;
        }
    } catch (...) {
    }
    return 0;
}

// --- Client S2C[0xAE] hook --------------------------------------------------

void __fastcall client_s2c_0xae_hook(const std::uint8_t* pPacket) {
    ActiveCallGuard activeGuard(g_client_active_calls);
    if (pPacket == nullptr) return;

    const std::uint16_t d2Len =
        static_cast<std::uint16_t>(pPacket[1]) |
        static_cast<std::uint16_t>(static_cast<std::uint16_t>(pPacket[2]) << 8u);
    const std::size_t totalLen = 3u + static_cast<std::size_t>(d2Len);

    PacketHeader hdr{};
    if (!parse_envelope(pPacket, totalLen, kD2OpcodeS2C, hdr)) {
        const std::uintptr_t orig =
            g_client_orig_fn.load(std::memory_order_acquire);
        if (orig != 0) {
            reinterpret_cast<ClientS2CHandlerFn>(orig)(pPacket);
        }
        return;
    }

    const std::uint32_t clientNowMs = static_cast<std::uint32_t>(GetTickCount());
    auto& bridge = shared::cast_bridge();

    try {
        switch (hdr.type) {
            case MsgType::S2C_HudState: {
                shared::PlayerHudSnapshot hud{};
                if (decode_s2c_hud_state(hdr.body, hdr.bodyLen, clientNowMs,
                                         hud)) {
                    bridge.set_hud_snapshot(hud);
                }
                break;
            }
            case MsgType::S2C_UpgradeState: {
                shared::UpgradeSnapshot snap{};
                bool requestSave = false;
                if (decode_s2c_upgrade_state(hdr.body, hdr.bodyLen, snap,
                                             requestSave)) {
                    snap.profile =
                        clamp_upgrade_profile(snap.profile, snap.playerLevel);
                    std::string saveName;
                    UpgradeProfile saveProfile{};
                    std::uint64_t savedGen = 0;
                    bool doWrite = false;
                    {
                        std::lock_guard<std::mutex> lock(g_client_mutex);
                        if (snap.loaded && g_client.helloSent) {
                            g_client.profileAcked = true;
                            g_client.localProfile = snap.profile;
                            if (requestSave &&
                                g_client.pendingUpgradeRequests > 0u) {
                                --g_client.pendingUpgradeRequests;
                                g_client.profileDirty = true;
                                ++g_client.profileGen;
                                savedGen = g_client.profileGen;
                                if (!g_client.preserveFile &&
                                    !g_client.charName.empty()) {
                                    saveName = g_client.charName;
                                    saveProfile = snap.profile;
                                    doWrite = true;
                                }
                            }
                        }
                    }
                    bridge.set_upgrade_snapshot(snap);
                    if (doWrite && write_local_profile(saveName, saveProfile)) {
                        std::lock_guard<std::mutex> lock(g_client_mutex);
                        if (g_client.profileGen == savedGen &&
                            g_client.charName == saveName) {
                            g_client.profileDirty = false;
                        }
                    }
                }
                break;
            }
            case MsgType::S2C_WorldSnapshot: {
                MultipartChunkHeader chunk{};
                std::vector<shared::WorldObjectVisual> part;
                if (decode_s2c_world_snapshot_part(hdr.body, hdr.bodyLen,
                                                   clientNowMs, chunk, part)) {
                    std::vector<shared::WorldObjectVisual> full;
                    bool complete = false;
                    {
                        std::lock_guard<std::mutex> lock(g_client_mutex);
                        complete = g_client.worldAssembler.push(
                            chunk, std::move(part), full);
                    }
                    if (complete) {
                        bridge.set_world_objects(full, clientNowMs);
                    }
                }
                break;
            }
            case MsgType::S2C_BeamsSnapshot: {
                std::vector<shared::ActiveBeamVisual> beams;
                if (decode_s2c_beams_snapshot(hdr.body, hdr.bodyLen,
                                              clientNowMs, beams)) {
                    bridge.set_active_beams(beams);
                }
                break;
            }
            case MsgType::S2C_ArcEvents: {
                std::vector<shared::LightningArcVisual> arcs;
                if (decode_s2c_arc_events(hdr.body, hdr.bodyLen, clientNowMs,
                                          arcs)) {
                    bridge.append_lightning_arcs(arcs);
                }
                break;
            }
            case MsgType::S2C_CastEffectEvents: {
                std::vector<shared::CastEffectVisual> effects;
                if (decode_s2c_cast_effect_events(hdr.body, hdr.bodyLen,
                                                  clientNowMs, effects)) {
                    bridge.append_cast_effects(effects);
                }
                break;
            }
            case MsgType::S2C_UnitStatuses: {
                MultipartChunkHeader chunk{};
                std::vector<shared::UnitStatusVisual> part;
                if (decode_s2c_unit_statuses_part(hdr.body, hdr.bodyLen,
                                                  clientNowMs, chunk, part)) {
                    std::vector<shared::UnitStatusVisual> full;
                    bool complete = false;
                    {
                        std::lock_guard<std::mutex> lock(g_client_mutex);
                        complete = g_client.statusAssembler.push(
                            chunk, std::move(part), full);
                    }
                    if (complete) {
                        bridge.set_unit_statuses(full);
                    }
                }
                break;
            }
            case MsgType::S2C_Sounds: {
                std::vector<shared::SoundEvent> sounds;
                if (decode_s2c_sounds(hdr.body, hdr.bodyLen, sounds)) {
                    for (const auto& ev : sounds) {
                        bridge.push_sound(ev);
                    }
                }
                break;
            }
            default:
                break;
        }
    } catch (...) {
    }
}

// --- Hook install/uninstall helpers -----------------------------------------

bool install_server_hook_locked() {
    const std::uintptr_t base =
        reinterpret_cast<std::uintptr_t>(GetModuleHandleA("D2Game.dll"));
    const std::uintptr_t hooked =
        g_server_hooked_base.load(std::memory_order_acquire);
    if (hooked != 0 && hooked != base) {
        g_server_hooked_base.store(0, std::memory_order_release);
        g_server_orig_fn.store(0, std::memory_order_release);
    }
    if (base == 0) return false;
    if (g_server_hooked_base.load(std::memory_order_acquire) == base) {
        return true;
    }

    const std::uintptr_t slot = base + d2::v113c::d2game::C2S0x66Slot;
    const std::uintptr_t expected = base + d2::v113c::d2game::C2S0x66Original;
    const std::uint32_t current = read_u32_raw(slot);
    if (current != static_cast<std::uint32_t>(expected)) {
        log_line("D2Game C2S[0x66] slot mismatch; skipping server net hook");
        return false;
    }

    g_server_orig_fn.store(expected, std::memory_order_release);
    const auto hookAddr = static_cast<std::uint32_t>(
        reinterpret_cast<std::uintptr_t>(&server_c2s_0x66_hook));
    if (!patch_u32(slot, hookAddr)) {
        g_server_orig_fn.store(0, std::memory_order_release);
        return false;
    }
    g_server_hooked_base.store(base, std::memory_order_release);
    log_line("installed D2Game C2S[0x66] hook");
    return true;
}

bool install_client_hook_locked() {
    const std::uintptr_t base =
        reinterpret_cast<std::uintptr_t>(GetModuleHandleA("D2Client.dll"));
    const std::uintptr_t hooked =
        g_client_hooked_base.load(std::memory_order_acquire);
    if (hooked != 0 && hooked != base) {
        g_client_hooked_base.store(0, std::memory_order_release);
        g_client_orig_fn.store(0, std::memory_order_release);
    }
    if (base == 0) return false;
    if (g_client_hooked_base.load(std::memory_order_acquire) == base) {
        return true;
    }

    const std::uintptr_t slot = base + d2::v113c::d2client::S2C0xAESlot;
    const std::uintptr_t expected = base + d2::v113c::d2client::S2C0xAEOriginal;
    const std::uint32_t current = read_u32_raw(slot);
    if (current != static_cast<std::uint32_t>(expected)) {
        log_line("D2Client S2C[0xAE] slot mismatch; skipping client net hook");
        return false;
    }

    g_client_orig_fn.store(expected, std::memory_order_release);
    const auto hookAddr = static_cast<std::uint32_t>(
        reinterpret_cast<std::uintptr_t>(&client_s2c_0xae_hook));
    if (!patch_u32(slot, hookAddr)) {
        g_client_orig_fn.store(0, std::memory_order_release);
        return false;
    }
    g_client_hooked_base.store(base, std::memory_order_release);
    log_line("installed D2Client S2C[0xAE] hook");
    return true;
}

DWORD WINAPI poll_thread_proc(LPVOID) {
    while (!g_stop.load(std::memory_order_acquire)) {
        if (g_hook_mutex.try_lock()) {
            (void)install_client_hook_locked();
            (void)install_server_hook_locked();
            g_hook_mutex.unlock();
        }
        Sleep(kPollIntervalMs);
    }
    return 0;
}

bool input_discrete_changed(const shared::ClientInputSnapshot& a,
                            const shared::ClientInputSnapshot& b) noexcept {
    return a.queueCount != b.queueCount || a.queueElements != b.queueElements ||
           a.charging != b.charging ||
           a.d2WeatherRaining != b.d2WeatherRaining ||
           a.overchargeEnabled != b.overchargeEnabled ||
           a.matchedMagick != b.matchedMagick ||
           a.hasLiveTarget != b.hasLiveTarget;
}

} // namespace

void install_net_transport() {
    if (g_poll_thread != nullptr) return;
    g_stop.store(false, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(g_hook_mutex);
        (void)install_client_hook_locked();
        (void)install_server_hook_locked();
    }
    g_poll_thread = CreateThread(nullptr, 0, &poll_thread_proc, nullptr, 0, nullptr);
}

void uninstall_net_transport(bool process_terminating) {
    g_stop.store(true, std::memory_order_release);
    if (process_terminating) return;

    HANDLE thread = g_poll_thread;
    g_poll_thread = nullptr;
    if (thread != nullptr) {
        WaitForSingleObject(thread, 2000);
        CloseHandle(thread);
    }

    {
        std::lock_guard<std::mutex> lock(g_hook_mutex);
        const std::uintptr_t gbase =
            reinterpret_cast<std::uintptr_t>(GetModuleHandleA("D2Game.dll"));
        const std::uintptr_t ghooked =
            g_server_hooked_base.load(std::memory_order_acquire);
        const std::uintptr_t gorig =
            g_server_orig_fn.load(std::memory_order_acquire);
        if (ghooked != 0 && ghooked == gbase && gorig != 0) {
            patch_u32(gbase + d2::v113c::d2game::C2S0x66Slot,
                      static_cast<std::uint32_t>(gorig));
        }
        g_server_hooked_base.store(0, std::memory_order_release);
        g_server_orig_fn.store(0, std::memory_order_release);

        const std::uintptr_t cbase =
            reinterpret_cast<std::uintptr_t>(GetModuleHandleA("D2Client.dll"));
        const std::uintptr_t chooked =
            g_client_hooked_base.load(std::memory_order_acquire);
        const std::uintptr_t corig =
            g_client_orig_fn.load(std::memory_order_acquire);
        if (chooked != 0 && chooked == cbase && corig != 0) {
            patch_u32(cbase + d2::v113c::d2client::S2C0xAESlot,
                      static_cast<std::uint32_t>(corig));
        }
        g_client_hooked_base.store(0, std::memory_order_release);
        g_client_orig_fn.store(0, std::memory_order_release);
    }

    for (int i = 0; i < 200; ++i) {
        if (g_server_active_calls.load(std::memory_order_acquire) == 0u &&
            g_client_active_calls.load(std::memory_order_acquire) == 0u) {
            break;
        }
        Sleep(1);
    }

    server_clear_all_inboxes();
}

void ensure_client_net_hook_installed() {
    if (g_stop.load(std::memory_order_acquire)) return;
    const std::uintptr_t base =
        reinterpret_cast<std::uintptr_t>(GetModuleHandleA("D2Client.dll"));
    if (base == 0 ||
        g_client_hooked_base.load(std::memory_order_acquire) == base) {
        return;
    }
    std::lock_guard<std::mutex> lock(g_hook_mutex);
    (void)install_client_hook_locked();
}

void ensure_server_net_hook_installed() {
    if (g_stop.load(std::memory_order_acquire)) return;
    const std::uintptr_t base =
        reinterpret_cast<std::uintptr_t>(GetModuleHandleA("D2Game.dll"));
    if (base == 0 ||
        g_server_hooked_base.load(std::memory_order_acquire) == base) {
        return;
    }
    std::lock_guard<std::mutex> lock(g_hook_mutex);
    (void)install_server_hook_locked();
}

void client_on_frame(const d2::v113c::Modules& modules, void* localPlayer,
                     std::uint32_t nowMs) {
    (void)modules;
    if (localPlayer == nullptr) return;
    ensure_client_net_hook_installed();

    std::uint32_t unitId = 0;
    std::memcpy(&unitId, static_cast<const std::uint8_t*>(localPlayer) + 0x0C,
                sizeof(unitId));
    const std::string charName = read_player_name(localPlayer);

    Packet helloPkt;
    {
        std::lock_guard<std::mutex> lock(g_client_mutex);
        if (unitId != g_client.unitId || charName != g_client.charName) {
            g_client = ClientNetState{};
            g_client.unitId = unitId;
            g_client.charName = charName;
            if (!charName.empty() &&
                !load_local_profile(charName, g_client.localProfile)) {
                g_client.localProfile = UpgradeProfile{};
                g_client.preserveFile = true;
            }
            g_client.helloSent = false;
            g_client.lastHelloMs = 0u;
        }
        if (!g_client.profileAcked &&
            (!g_client.helloSent ||
             static_cast<std::uint32_t>(nowMs - g_client.lastHelloMs) >= 500u)) {
            helloPkt = encode_c2s_profile_hello(g_client.localProfile);
            g_client.helloSent = true;
            g_client.lastHelloMs = nowMs;
        }
    }
    if (!helloPkt.empty()) {
        (void)send_c2s_packet(helloPkt);
    }

    auto& bridge = shared::cast_bridge();

    // Flush client input BEFORE cast commands so server sees fresh overcharge/
    // aim/weather flags on the exact same tick as the command.
    const shared::ClientInputSnapshot input = bridge.snapshot_client_input();
    const shared::PlayerHudSnapshot hud = bridge.snapshot_hud();
    bool shouldSendInput = false;
    {
        std::lock_guard<std::mutex> lock(g_client_mutex);
        const std::uint32_t elapsed = nowMs - g_client.lastInputSentMs;
        if (!g_client.hasSentInput ||
            input_discrete_changed(g_client.lastSentInput, input)) {
            shouldSendInput = true;
        } else if ((input.charging || hud.channelingActive) && elapsed >= 40u) {
            const int dx = std::abs(input.liveTargetX - g_client.lastSentInput.liveTargetX);
            const int dy = std::abs(input.liveTargetY - g_client.lastSentInput.liveTargetY);
            const float dc = std::fabs(input.chargeProgress - g_client.lastSentInput.chargeProgress);
            if (dx + dy >= 1 || dc >= 0.04f) {
                shouldSendInput = true;
            }
        } else if (elapsed >= 1500u) {
            shouldSendInput = true;
        }
        if (shouldSendInput) {
            g_client.lastSentInput = input;
            g_client.hasSentInput = true;
            g_client.lastInputSentMs = nowMs;
        }
    }
    if (shouldSendInput) {
        (void)send_c2s_packet(encode_c2s_client_input(input));
    }

    // Drain outgoing cast commands (up to 16 per frame).
    shared::CastCommand cmd{};
    for (int i = 0; i < 16 && bridge.pop_cast(cmd); ++i) {
        const bool isUpgradeMutation =
            cmd.kind == shared::CommandKind::AllocateUpgrade ||
            cmd.kind == shared::CommandKind::RespecUpgrades;
        if (isUpgradeMutation) {
            std::lock_guard<std::mutex> lock(g_client_mutex);
            ++g_client.pendingUpgradeRequests;
        }
        if (!send_c2s_packet(encode_c2s_cast_command(cmd)) && isUpgradeMutation) {
            std::lock_guard<std::mutex> lock(g_client_mutex);
            if (g_client.pendingUpgradeRequests > 0u) {
                --g_client.pendingUpgradeRequests;
            }
        }
    }
}

void client_on_exit_game() {
    std::string saveName;
    UpgradeProfile saveProfile{};
    bool doWrite = false;
    {
        std::lock_guard<std::mutex> lock(g_client_mutex);
        if (g_client.profileDirty && !g_client.preserveFile &&
            !g_client.charName.empty()) {
            saveName = g_client.charName;
            saveProfile = g_client.localProfile;
            doWrite = true;
        }
        g_client = ClientNetState{};
    }
    if (doWrite) {
        (void)write_local_profile(saveName, saveProfile);
    }
    shared::cast_bridge().clear_all();
}

bool server_send_packet(std::uint32_t clientId, const Packet& packet) {
    if (packet.empty() || packet.size() > kMaxPacketBytes) return false;
    const D2NetServerSendFn fn = resolve_server_send_fn();
    if (fn == nullptr) return false;
    return fn(0u, clientId, packet.data(),
              static_cast<std::uint32_t>(packet.size())) != 0;
}

bool server_drain_player_inbox(void* pGame, std::uint32_t playerUnitId,
                               ServerPlayerInbox& out) {
    out = ServerPlayerInbox{};
    std::lock_guard<std::mutex> lock(g_inbox_mutex);
    if (pGame != g_inbox_game) return false;
    auto it = g_server_inboxes.find(playerUnitId);
    if (it == g_server_inboxes.end()) return false;

    out.commands.swap(it->second.commands);
    out.stopChannel = it->second.stopChannel;
    it->second.stopChannel = false;
    out.hasInput = it->second.hasInput;
    if (out.hasInput) {
        out.input = it->second.input;
        it->second.hasInput = false;
    }
    out.hasProfileHello = it->second.hasProfileHello;
    if (out.hasProfileHello) {
        out.helloProfile = it->second.helloProfile;
        it->second.hasProfileHello = false;
    }
    return !out.commands.empty() || out.stopChannel || out.hasInput ||
           out.hasProfileHello;
}

void server_clear_all_inboxes() {
    std::lock_guard<std::mutex> lock(g_inbox_mutex);
    g_server_inboxes.clear();
    g_inbox_game = nullptr;
}

void server_remove_player_inbox(std::uint32_t playerUnitId) {
    std::lock_guard<std::mutex> lock(g_inbox_mutex);
    g_server_inboxes.erase(playerUnitId);
}

} // namespace net
} // namespace magicka
