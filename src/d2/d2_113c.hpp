#pragma once

#ifndef D2_V113C_HPP
#define D2_V113C_HPP

#include <windows.h>
#include <cstddef>
#include <cstdint>

namespace d2 {
namespace v113c {

struct Modules {
    uintptr_t d2client = 0;
    uintptr_t d2game = 0;
    uintptr_t d2common = 0;
    uintptr_t d2gfx = 0;
    uintptr_t d2win = 0;
    uintptr_t d2cmp = 0;
    uintptr_t d2net = 0;
};

inline Modules resolve_modules() {
    Modules mods;
    mods.d2client = reinterpret_cast<uintptr_t>(GetModuleHandleA("D2Client.dll"));
    mods.d2game = reinterpret_cast<uintptr_t>(GetModuleHandleA("D2Game.dll"));
    mods.d2common = reinterpret_cast<uintptr_t>(GetModuleHandleA("D2Common.dll"));
    mods.d2gfx = reinterpret_cast<uintptr_t>(GetModuleHandleA("D2Gfx.dll"));
    mods.d2win = reinterpret_cast<uintptr_t>(GetModuleHandleA("D2Win.dll"));
    mods.d2cmp = reinterpret_cast<uintptr_t>(GetModuleHandleA("D2Cmp.dll"));
    mods.d2net = reinterpret_cast<uintptr_t>(GetModuleHandleA("D2Net.dll"));
    return mods;
}

inline uintptr_t rva(uintptr_t base, uintptr_t offset) {
    return base ? base + offset : 0;
}

inline uintptr_t ordinal(uintptr_t base, uint16_t ord) {
    return base
        ? reinterpret_cast<uintptr_t>(GetProcAddress(
              reinterpret_cast<HMODULE>(base), MAKEINTRESOURCEA(ord)))
        : 0;
}

// CellContext (DrawAutomapCell / D2GFX_DrawCellContext) layout for 1.13c.
struct CellContext {
    std::uint32_t nCellNo;   // +0x00 (frame index)
    std::uint32_t _1[12];    // +0x04..0x33
    void* pCellFile;         // +0x34 (loaded CellFile*, ptImage)
    std::uint32_t _2[4];     // +0x38..0x47
};

static_assert(sizeof(CellContext) == 0x48, "CellContext must be 0x48 bytes in 1.13c");
static_assert(offsetof(CellContext, nCellNo) == 0x00, "CellContext::nCellNo offset");
static_assert(offsetof(CellContext, pCellFile) == 0x34, "CellContext::pCellFile offset");

namespace d2client {
constexpr uintptr_t GetUnitX = 0x1630;
constexpr uintptr_t GetUnitY = 0x1660;
constexpr uintptr_t PrintGameString = 0x7D850;
constexpr uintptr_t GetPlayerUnit = 0xA4D60;
constexpr uintptr_t FindClientSideUnit = 0xA5B20;
constexpr uintptr_t S2C0xAEOriginal = 0xAD630;
constexpr uintptr_t S2CPacketTable = 0xDDE60;
constexpr uintptr_t S2C0xAESlot = 0xDE688;
constexpr uintptr_t GetUiVar_I = 0xBE400;
constexpr uintptr_t ScreenSizeX = 0xDBC48;
constexpr uintptr_t ScreenSizeY = 0xDBC4C;
constexpr uintptr_t GetMouseXOffset = 0x3F6C0;
constexpr uintptr_t GetMouseYOffset = 0x3F6D0;
constexpr uintptr_t MouseX = 0x11B828;
constexpr uintptr_t MouseY = 0x11B824;
constexpr uintptr_t PlayerUnit = 0x11BBFC;
constexpr uintptr_t GameInfo = 0x11B980;
constexpr uintptr_t DrawGameUI = 0x285C0;
constexpr uintptr_t DrawSkillTree = 0x78F20;
constexpr uintptr_t SetUiVar = 0xC2790;
constexpr uintptr_t D2PrintInterface = 0xC39E0;
constexpr uintptr_t DrawSkillTreeCall = 0xC3B3B;
constexpr uintptr_t LoadUiImage_I = 0x2B420;
constexpr uintptr_t ExitGame = 0x42850;
constexpr uintptr_t PlaySound_I = 0x88A70;
constexpr uintptr_t PanelOffsetX = 0x11B9A0;
constexpr uintptr_t PanelOffsetY = 0x11B9A4;
constexpr uintptr_t RainParticlePool = 0x11BF60;
constexpr uintptr_t EnvParticlePool = 0x11BF68;
constexpr uintptr_t IsSnowing = 0x11BF78;
constexpr uintptr_t UIVar_Game = 0xFAD80;
constexpr uint32_t UIVarCount = 0x26;
constexpr uint32_t UIVarSkillTree = 0x04;
} // namespace d2client

namespace d2game {
constexpr uintptr_t Rand = 0x1160;
constexpr uintptr_t GetGameByClientID = 0x2AAE0;
constexpr uintptr_t SaveGame = 0x2C830;
constexpr uintptr_t GameUpdateClients = 0x2D9B0;
constexpr uintptr_t GameUpdateTickCall = 0x2E0DB;
constexpr uintptr_t SkillsSrvDo27Teleport = 0x43450;
constexpr uintptr_t WorldEventTickCall = 0x4A790;
constexpr uintptr_t CreateMissileFromParams = 0x6F930;
constexpr uintptr_t SunitDmgExecuteHitReactions = 0xDCF20;
constexpr uintptr_t SunitDmgAllocCombat = 0xDD450;
constexpr uintptr_t SunitDmgExecuteEvents = 0xDDDE0;
constexpr uintptr_t SunitDmgApplyDamage = 0xDE0C0;
constexpr uintptr_t SunitDmgExecuteMissileDamage = 0xDED30;
constexpr uintptr_t GetServerUnit = 0xE03A0;
constexpr uintptr_t Teleport = 0xE19C0;
constexpr uintptr_t C2S0x66Original = 0xCB190;
constexpr uintptr_t C2SPacketTable = 0xFA078;
constexpr uintptr_t C2S0x66Slot = 0xFA3A8;
} // namespace d2game

namespace d2common {
constexpr uintptr_t InitLevel = 0x2E360;
constexpr uintptr_t sgptDataTable = 0x99E1C;
constexpr uint16_t GetPosition = 10141;
constexpr uint16_t GetSkillLevel = 10306;
constexpr uint16_t GetRoomFromUnit = 10331;
constexpr uint16_t GetAdjacentRoomsListFromRoom = 10383;
constexpr uint16_t SetCollisionMask = 10468;
constexpr uint16_t AbsScreenToMap = 10474;
constexpr uint16_t CheckCollisionMask = 10482;
constexpr uint16_t GetUnitState = 10494;
constexpr uint16_t AddUnitStat = 10551;
constexpr uint16_t GetUnitClientX = 10651;
constexpr uint16_t CheckUnitLineCollision = 10686;
constexpr uint16_t UpdateAnimRateAndVelocity = 10819;
constexpr uint16_t GetLevelIdFromRoom = 10826;
constexpr uint16_t ResetCollisionMask = 10870;
constexpr uint16_t SetUnitStat = 10887;
constexpr uint16_t ToggleState = 10945;
constexpr uint16_t GetUnitStat = 10973;
constexpr uint16_t ToggleGfxState = 11039;
constexpr uint16_t MapToAbsScreen = 11087;
constexpr uint16_t GetUnitClientY = 11142;
} // namespace d2common

namespace d2gfx {
constexpr uint16_t DrawLine = 10010;
constexpr uint16_t DrawRectangle = 10014;
constexpr uint16_t GetScreenSize = 10031;
constexpr uint16_t GetHwnd = 10048;
constexpr uint16_t DrawCellContext = 10041;
} // namespace d2gfx

namespace d2win {
constexpr uintptr_t DrawSprites = 0x18750;
constexpr uint16_t DrawText = 10150;
constexpr uint16_t GetTextSize = 10177;
constexpr uint16_t SetTextSize = 10184;
} // namespace d2win

namespace d2cmp {
constexpr uint16_t InitCellFile = 10006;
constexpr uint16_t DeleteCellFile = 10065;
} // namespace d2cmp

namespace d2net {
constexpr uint16_t ServerSendPacket = 10002;
constexpr uint16_t ClientSendPacket = 10024;
} // namespace d2net

} // namespace v113c
} // namespace d2

#endif // D2_V113C_HPP
