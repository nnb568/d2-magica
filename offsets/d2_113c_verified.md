# Verified Diablo II: LoD 1.13c Offsets and Ordinals

All addresses and ordinals have been verified against the actual `game/*.dll` binaries using `i686-w64-mingw32-objdump` (PE export tables and disassembly of prologues/patch points).

## 1.13c Binary ImageBase Values (`game/*.dll`)

| DLL | ImageBase | Ordinal Base |
| --- | --- | --- |
| `D2Client.dll` | `0x6FAB0000` | `10001` |
| `D2Game.dll` | `0x6FC20000` | `10000` |
| `D2Common.dll` | `0x6FD50000` | `10000` |
| `D2gfx.dll` | `0x6FA80000` | `10000` |
| `D2Win.dll` | `0x6F8E0000` | `10000` |
| `D2CMP.dll` | `0x6FE10000` | `10000` |
| `D2Net.dll` | `0x00C00000` (reloc.) | `10000` |

---

## Symbol Summary Table

### Step 3B — Input, Window, UI State, Cursor Coordinates

| Symbol Name | DLL | RVA / Ordinal | Calling Convention & Signature | Source | Verification Status |
| --- | --- | --- | --- | --- | --- |
| `D2GFX_GetHwnd` | `D2gfx.dll` | `#10048` (RVA `0x7FB0`) | `HWND __stdcall (void)` | `offsets/D2Ptrs.h:349` | **OK**: `mov eax, ds:0x6fa91264; ret` |
| `D2CLIENT_GetPlayerUnit` | `D2Client.dll` | `0xA4D60` | `UnitAny* __stdcall (void)` | `offsets/D2Ptrs.h:107`, `lootfilter_D2Ptrs.h:124` | **OK**: `mov eax, ds:0x6fbcbbfc; ret` |
| `D2CLIENT_ptClientChar` | `D2Client.dll` | `0x11BBFC` (VAR) | `UnitAny**` (global pointer) | `PlugY/Commons/D2Funcs.h:606` | **OK**: read directly inside `GetPlayerUnit` (`0x6fbcbbfc`) |
| `D2CLIENT_GetUiVar_I` (`GetUIState`) | `D2Client.dll` | `0xBE400` | **custom regcall** (`eax = DWORD dwVarNo`), `DWORD (void)`; requires an asm stub or direct read of `UIVar_Game[dwVarNo]` | `offsets/D2Ptrs.h:101,458` | **OK**: `cmp eax, 0x26; jb 0x6fb6e424` (reads `ds:[eax*4 + 0x6fbaad80]`) |
| `D2CLIENT_UIVar_Game` | `D2Client.dll` | `0xFAD80` (VAR) | `BOOL[0x26]` — UI state array (`0x05` = `UI_CHAT` / chat input) | `lootfilter_D2Ptrs.h:88` | **OK**: address `0x6fbaad80` confirmed in body of `GetUiVar_I` (`0x6fb6e424`) |
| `D2CLIENT_MouseX` | `D2Client.dll` | `0x11B828` (VAR) | `DWORD*` (cursor screen X) | `offsets/D2Ptrs.h:124`, `PlugY/D2Funcs.h:605` | **OK** (`.data`/`.bss` variable, matches BH and PlugY) |
| `D2CLIENT_MouseY` | `D2Client.dll` | `0x11B824` (VAR) | `DWORD*` (cursor screen Y) | `offsets/D2Ptrs.h:125`, `PlugY/D2Funcs.h:604` | **OK** (`.data`/`.bss` variable, matches BH and PlugY) |
| `D2CLIENT_GetMouseXOffset` | `D2Client.dll` | `0x3F6C0` | `int __fastcall (void)` (or `int __stdcall (void)` — no arguments) | `offsets/D2Ptrs.h:86` | **OK**: `mov eax, ds:0x6fbc9960; sub eax, ds:0x6fbcc418; ret` |
| `D2CLIENT_GetMouseYOffset` | `D2Client.dll` | `0x3F6D0` | `int __fastcall (void)` (no arguments) | `offsets/D2Ptrs.h:87` | **OK**: `mov eax, ds:0x6fbc995c; ret` |
| `D2CLIENT_MouseOffsetX` / `Y` | `D2Client.dll` | `0x119960` / `0x11995C` (VAR) | `int*` (camera offset) | `offsets/D2Ptrs.h:127-128` | **OK**: read in `GetMouseXOffset`/`GetMouseYOffset` (`0x6fbc9960`/`0x6fbc995c`) |
| `D2COMMON_AbsScreenToMap` | `D2Common.dll` | `#10474` (RVA `0x4D8E0`) | `void __stdcall (long* pX, long* pY)` | `offsets/D2Ptrs.h:298` | **OK**: `mov edx, [esp+0x4]; mov ecx, [edx]; push esi` |
| `D2COMMON_MapToAbsScreen` | `D2Common.dll` | `#11087` (RVA `0x4DB70`) | `void __stdcall (long* pX, long* pY)` | `offsets/D2Ptrs.h:299` | **OK**: `mov edx, [esp+0x4]; mov eax, [edx]; push esi` |

---

### Step 3C — HUD, Interface Rendering, and `.dc6`

| Symbol Name | DLL | RVA / Ordinal | Calling Convention & Signature | Source | Verification Status |
| --- | --- | --- | --- | --- | --- |
| `D2CLIENT_DrawGameUI` | `D2Client.dll` | `0x285C0` | `void __stdcall (void)` (bottom HUD panel rendering) | `lootfilter_D2Ptrs.h:110` | **OK**: `sub esp, 0x48; push esi; push edi` |
| `D2CLIENT_D2PrintInterface` | `D2Client.dll` | `0xC39E0` | `DWORD __stdcall (void)` (main in-game UI/interface rendering) | `PlugY/Commons/D2Funcs.h:334` | **OK**: `push ecx; mov eax, ds:0x6fbaadc8; push ebx` |
| `D2CLIENT_DrawSkillTreeCall` | `D2Client.dll` | `0xC3B3B` (target `0x78F20`) | Inside `D2PrintInterface` after `cmp ebx, UIVar_Game[0x04]`: `E8 E0 53 FB FF` (`call 0x6FB28F20`), `void __stdcall (void)` (`ret`) | Disassembly of `game/D2Client.dll` (`0x6FB73B33..0x6FB73B40`) | **OK**: clean 5-byte CALL for skill tree rendering |
| `D2CLIENT_SetUiVar` | `D2Client.dll` | `0xC2790` | `DWORD __fastcall (DWORD dwVarNo, DWORD howSet, DWORD bUnk)` (`ret 4`; `howSet`: `0`=open, `1`=close, `2`=toggle) | Disassembly of `game/D2Client.dll` (`0x6FB72790`, called at `0x6FB6E388`) | **OK**: `push ecx; push ebx; mov ebx, ecx; cmp ebx, 0x26` |
| `D2CLIENT_PanelOffsetX` / `Y` | `D2Client.dll` | `0x11B9A0` / `0x11B9A4` (VAR) | `int32_t*` (panel offsets for 800×600 vs 640×480; read at `0x6FB27A53`/`0x6FB27A5A`) | Disassembly of `game/D2Client.dll` (`0x6FB27A50`) | **OK**: `panel_left = ScreenX - OffsetX - 320`, `panel_bottom = ScreenY + OffsetY - 48` |
| `D2CLIENT_LoadUiImage_I` (`D2LoadImage`) | `D2Client.dll` | `0x2B420` | **custom regcall**: `eax = const char* filename`, `[esp+4] = DWORD filetype` (typically `0`), returns `CellFile*` | `offsets/D2Ptrs.h:236`, `PlugY/D2Funcs.h:312`, `PlugY/D2functions.cpp:477` | **OK**: `lea edx, [esp-0x104]; sub esp, 0x108; sub edx, eax` |
| `D2CMP_InitCellFile` | `D2CMP.dll` | `#10006` (RVA `0x11AC0`) | `void __stdcall (void* cellfile, CellFile** outptr, char* srcfile, DWORD lineno, DWORD filever, char* filename)` | `offsets/D2Ptrs.h:381` | **OK**: `push esi; mov esi, [esp+0x8]; test esi, esi` |
| `D2CMP_DeleteCellFile` (`D2CMP10014`) | `D2CMP.dll` | `#10065` (RVA `0x11520`) | `DWORD __stdcall (CellFile* cellfile)` (**NOT `#10106`!**) | `PlugY/Commons/D2Funcs.h:557`, `PlugY/D2functions.cpp:485` | **OK**: `push esi; mov esi, [esp+0x8]; ... cmp dword ptr [esi], 0x6; ... ret 0x4` |
| `D2GFX_DrawCellContext` (`D2PrintImage` / `DrawAutomapCell2`) | `D2gfx.dll` | `#10041` (RVA `0xB080`) | `void __stdcall (CellContext* context, DWORD xpos, DWORD ypos, DWORD bright2, DWORD bright, BYTE* coltab)` | `offsets/D2Ptrs.h:345`, `PlugY/Commons/D2Funcs.h:529` | **OK**: `mov eax, [esp+0x18]; mov ecx, [esp+0x14]; ... ret 0x18` |
| `D2GFX_DrawAutomapCell` | `D2gfx.dll` | `#10079` (RVA `0xAFF0`) | `void __stdcall (CellContext* context, DWORD xpos, DWORD ypos, RECT* cliprect, DWORD bright)` | `offsets/D2Ptrs.h:111` | **OK** (export `#10079` -> RVA `0x0000AFF0`) |
| `D2GFX_DrawRectangle` (`D2FillArea`) | `D2gfx.dll` | `#10014` (RVA `0xBA30`) | `void __stdcall (int X1, int Y1, int X2, int Y2, DWORD dwColor, DWORD dwTrans)` | `offsets/D2Ptrs.h:344`, `PlugY/D2Funcs.h:528` | **OK** (export `#10014` -> RVA `0x0000BA30`) |
| `D2GFX_DrawLine` | `D2gfx.dll` | `#10010` (RVA `0xB9C0`) | `void __stdcall (int X1, int Y1, int X2, int Y2, DWORD dwColor, DWORD dwUnk)` | `offsets/D2Ptrs.h:343` | **OK**: `call [eax+0xc0]; ret 0x18` (export `#10010` -> RVA `0xB9C0`) |
| `D2GFX_GetScreenSize` (`D2GetResolution`) | `D2gfx.dll` | `#10031` (RVA `0xB320`) | `DWORD __stdcall (void)` (`0` = 640x480, `2` = 800x600) | `offsets/D2Ptrs.h:347`, `PlugY/D2Funcs.h:524` | **OK**: `mov eax, ds:0x6fa91260; ret` |
| `D2CLIENT_ScreenSizeX` / `Y` | `D2Client.dll` | `0xDBC48` / `0xDBC4C` (VAR) | `DWORD*` (screen width/height in pixels) | `offsets/D2Ptrs.h:118-119`, `PlugY/D2Funcs.h:594-595` | **OK** (matches BH, lootfilter, and PlugY) |
| `D2CLIENT_RainParticlePool` | `D2Client.dll` | `0x11BF60` (VAR) | `void*` ("Environment Splashes", active particle count at offset `+0x114`) | Disassembly of `game/D2Client.dll` | **OK** |
| `D2CLIENT_EnvParticlePool` | `D2Client.dll` | `0x11BF68` (VAR) | `void*` ("Environment Particles" — falling rain/snow, active particle count at `+0x114`) | Disassembly of `game/D2Client.dll` | **OK** |
| `D2CLIENT_IsSnowing` | `D2Client.dll` | `0x11BF78` (VAR) | `uint32_t*` (1 during Act 5 snow, 0 during rain) | Disassembly of `game/D2Client.dll` | **OK** |
| `D2WIN_DrawText` | `D2Win.dll` | `#10150` (RVA `0x12FA0`) | `void __fastcall (const wchar_t* wStr, int xPos, int yPos, DWORD dwColor, DWORD dwUnk)` | `offsets/D2Ptrs.h:418`, `PlugY/D2Funcs.h:544` | **OK**: `push ebx; mov ebx, [esp+0x10]; push esi` |
| `D2WIN_SetTextSize` | `D2Win.dll` | `#10184` (RVA `0x12FE0`) | `DWORD __fastcall (DWORD dwSize)` | `offsets/D2Ptrs.h:421`, `PlugY/D2Funcs.h:546` | **OK**: `sub esp, 0x5c; push ebx; push ebp` |

> [!WARNING]
> **Critical correction for `D2CMP_DeleteCellFile`:**
> `offsets/D2Ptrs.h:382` lists ordinal `-10106`, which in 1.13c points to a `ret 0xC` function (3 arguments — stale 1.12 ordinal). The correct ordinal for 1.13c is **`#10065`** (verified: `ret 0x4`, checks `CellFile->dwVersion == 6`, used by PlugY `D2FreeImage_111`).

#### Exact `CellContext` Layout for 1.13c

Confirmed simultaneously in `offsets/D2Structs.h:83-87` and `PlugY/PlugY/D2functions.cpp:1229-1230` (`shifting.ptFrame = 0x00`, `shifting.ptImage = 0x34` for `V113c`):

```cpp
struct CellContext {
    DWORD nCellNo;        // 0x00 (frame index / ptFrame)
    DWORD _1[12];         // 0x04..0x33 (zero with memset(..., 0, sizeof(CellContext)))
    CellFile* pCellFile;  // 0x34 (pointer to loaded CellFile / ptImage)
    DWORD _2[4];          // 0x38..0x47 (total 0x48 bytes, matching DrawGameUI: rep stosd 0x12)
};
```

---

### Step 3D — Server (`D2Game.dll`) and Stats/Coordinates (`D2Common.dll`)

| Symbol Name | DLL | RVA / Ordinal | Calling Convention & Signature | Source | Verification Status |
| --- | --- | --- | --- | --- | --- |
| `Skills SrvDoFunc` table | `D2Game.dll` | `0x1074A8` (DATA) | `SrvDoFunc_t[]` (`BOOL __fastcall (D2GameStrc* pGame, UnitAny* pUnit, int nSkillId, int nSkillLevel)`) | `D2Game.dll` `.data` | **OK**: `[0]=0`, `[1]=0x6FCC2C40`, `[7]=0x6FC6CB00`, `[8]=0x6FC6D420` |
| `Skills SrvStFunc` table | `D2Game.dll` | `0x107338` (DATA) | `SrvStFunc_t[]` | `D2Game.dll` `.data` | **OK**: `[0]=0`, `[1]=0x6FCC1630`, `[2]=0x6FCC0E80` |
| Server tick (`WorldEventTickHook`, ping `0x6D`) | `D2Game.dll` | `0x4A780` (patch point `0x4A790`) | Inside `0x4A780` at `0x4A790`: `call 0x6FC4AAE0` (`D2GetGameByClientID(DWORD clientID)` -> `Game* __stdcall`) | `PlugY/PlugY/WorldEvent.cpp:294` | **OK**: only fires on client ping (`~5-10s`), conflicts with PlugY `Install_WorldEvent` |
| Server 25 Hz tick (`GAME_UpdateGameTickCall`) | `D2Game.dll` | `0x2E0DB` (target `0x2D9B0` `GAME_UpdateClients`) | Inside `GAME_UpdateGame` (`0x2E0DA`): `push esi; call 0x6FC4D9B0` (`void __stdcall (D2GameStrc* pGame)`, `ret 0x4`) | Disassembly of `game/D2Game.dll` (`0x6FC4E0DB` -> `0x6FC4D9B0`) | **OK**: executes every server frame (25 Hz / 40 ms) with captured `pGame`, not patched by PlugY |
| `D2GAME_GetGameByClientID` | `D2Game.dll` | `0x2AAE0` | `Game* __stdcall (DWORD clientID)` | `PlugY/Commons/D2Funcs.h:380` | **OK**: `mov eax, ds:0x6fd31c24; test eax, eax` |
| `D2GAME_SaveGame` | `D2Game.dll` | `0x2C830` | `void __stdcall (Game* ptGame)` (called on save/exit) | `PlugY/Commons/D2Funcs.h:414` | **OK**: `push ecx; mov eax, [esp+0x8]; push edi` |
| `D2CLIENT_ExitGame` | `D2Client.dll` | `0x42850` | `void __fastcall (void)` (client game exit; in SP matches game end) | `offsets/D2Ptrs.h:99` | **OK**: `mov dword ptr ds:0x6fba8c9c, 0x0; mov dword ptr ds:0x6fbcc404, 0x1` |
| `D2GAME_DestroyGame` / `LeaveGame` (server) | `D2Game.dll` | — | — | Not found in references | **NOT_FOUND** (see note below) |
| `MISSILES_CreateMissileFromParams` | `D2Game.dll` | `0x6F930` | `UnitAny* __fastcall (D2GameStrc* pGame, D2MissileStrc* pParams)` | Found via `SrvDoFunc[8]` (`0x4D420` -> `call 0x6FC8F930`) | **OK**: `sub esp, 0x28; push ebp; mov ebp, edx; mov [esp+0x20], ecx` |
| `SUNITDMG_AllocCombat` (`FillDamageValues`) | `D2Game.dll` | `0xDD450` | `void __stdcall (D2GameStrc* pGame, UnitAny* pAttacker, UnitAny* pDefender, D2DamageStrc* pDamage, DWORD nFlags, DWORD nSrcDam)` | Found via `SrvDoFunc[1]` (`0xA2C40` -> `call 0x6FCFD450`) | **OK**: `sub esp, 0x8; push ebx; mov ebx, [esp+0x14]; ... ret 0x18` (populates weapon/stat damage and masteries in `D2DamageStrc`) |
| `SUNITDMG_ExecuteEvents` (`AllocCombatQueue`) | `D2Game.dll` | `0xDDDE0` | **custom regcall**: `eax = pAttacker`, `edi = pDamage`, `cl = nSrcDam`, stack: `(pGame, pDefender)`, `ret 0x8` | Found via `SrvDoFunc[1]` (`0xA2C40` -> `call 0x6FCFDDE0`) | **OK**: `push ebx; mov ebx, eax; ... call 0x6fcfc0b0; ... call 0x6fcfab90; ret 0x8` (computes resists, sets `WILLDIE`, pushes `D2CombatStrc` onto `pAttacker->pCombat`) |
| `SUNITDMG_ApplyDamage` (`ExecuteEvents` direct) | `D2Game.dll` | `0xDE0C0` | **custom regcall**: `eax = UnitAny* pDefender`, stack: `(D2GameStrc* pGame, UnitAny* pAttacker, int bApplyResists, D2DamageStrc* pDamage)`, `ret 0x10` | Found in `D2Game.dll` (`0x6FCFE0C0`, called from `0x6FC630AD` and `0x6FCFEDF8`) | **OK**: checks hostility (`0x6FD00A60`) bypassed when `dwHitFlags & 0x1000` (FriendlyFire), invokes `0x6FCFC0B0` if `bApplyResists!=0`, subtracts `dwTotalDamage` from `STAT_HITPOINTS`, applies `dwColdLen`/`dwFrzLen`, sets `WILLDIE` |
| `SUNITDMG_ExecuteHitReactions` (post-damage) | `D2Game.dll` | `0xDCF20` | **custom regcall**: `eax = UnitAny* pDefender`, stack: `(D2GameStrc* pGame, UnitAny* pAttacker, D2DamageStrc* pDamage)`, `ret 0xC` | Found in `D2Game.dll` (`0x6FCFCF20`, called from `0x6FC630BD` right after `0x6FCFE0C0`) | **OK**: applies death/loot/XP on `dwResultFlags & 0x2` or hit-recovery, without melee range checks |
| `SUNITDMG_ExecuteMissileDamage` | `D2Game.dll` | `0xDED30` | `void __stdcall (D2GameStrc* pGame, UnitAny* pAttacker, UnitAny* pDefender)` | Found via `SrvDoFunc[1]` (`0xA2C40` -> `call 0x6FCFED30`) | **OK**: `sub esp, 0x70; push ebp; ... ret 0xC` (dequeues `D2CombatStrc`, checks melee range via `D2Common #11138`, overwrites `dwHitFlags=0x20`, calls `0x6FCFE0C0`) |
| `SUNIT_GetServerUnit` | `D2Game.dll` | `0xE03A0` | **custom regcall**: `UnitAny* (ecx = D2GameStrc* pGame, eax = int nUnitType, edx = DWORD dwUnitId)` | Found in `D2GAME_SaveGame` (`0x6FC4C88B -> call 0x6FD003A0`) | **OK**: validates `pGame != 0`, walks `pGame->pUnitList[type][dwUnitId & 0x7F]` via `UnitAny+0xE4` (`pListNext`), matching `[unit+0x0C] == dwUnitId` |
| `SKILLS_SrvDo27_Teleport` | `D2Game.dll` | `0x43450` | `BOOL __fastcall (D2GameStrc* pGame, UnitAny* pUnit, int nSkillId, int nSkillLevel)` | `Skills.txt` (`Id=54`, `srvdofunc=27`) -> `D2Game+0x1074A8[27]` (`0x6FC63450`) | **OK**: checks level teleport flag and calls `SUNIT_Teleport` (`0x6FD019C0`) |
| `SUNIT_Teleport` | `D2Game.dll` | `0xE19C0` | **custom regcall**: `BOOL (ecx = int nTargetX, eax = int nTargetY, edx = Room1* pDestRoom /*0=auto*/, stack: D2GameStrc* pGame, UnitAny* pUnit, BOOL bSkipWalkCheck /*0*/, BOOL bAltFlag /*0*/)`, `ret 0x10` | Found from `SKILLS_SrvDo27_Teleport` (`0x6FC634C1 -> call 0x6FD019C0`) | **OK**: validates target point, updates path/room, sends client sync packet, and teleports pets/mercenaries |
| `D2COMMON_GetAdjacentRoomsListFromRoom` | `D2Common.dll` | `#10383` (RVA `0x3BA20`) | `void __stdcall (Room1* pRoom, Room1*** pppRoomsNear, int* pnRoomsNear)` | Found from `D2Game` room loop (`0x6FC7A373 -> IAT 0x6FD1837C -> D2Common #10383`) | **OK**: reads `pRoom+0x00` (`pRoomsNear`) and `pRoom+0x24` (`dwRoomsNear`), `ret 0xC` |
| `D2COMMON_GetUnitStat` | `D2Common.dll` | `#10973` (RVA `0x38B70`) | `int __stdcall (UnitAny* pUnit, DWORD dwStat, DWORD dwLayer)` | `offsets/D2Ptrs.h:273`, `PlugY/D2Funcs.h:201` | **OK**: `mov eax, [esp+0x4]; test eax, eax` |
| `D2COMMON_GetUnitBaseStat` | `D2Common.dll` | `#10587` (RVA `0x38C20`) | `int __stdcall (UnitAny* pUnit, DWORD dwStat, DWORD dwLayer)` | `PlugY/Commons/D2Funcs.h:203` | **OK**: `mov edx, [esp+0x4]; test edx, edx` |
| `D2COMMON_AddUnitStat` | `D2Common.dll` | `#10551` (RVA `0x3A710`) | `void __stdcall (UnitAny* pUnit, DWORD dwStat, int nAmount, DWORD dwLayer)` | `PlugY/Commons/D2Funcs.h:200` | **OK**: `mov eax, [esp+0xc]; test eax, eax; ... ret 0x10` |
| `D2COMMON_SetUnitStat` | `D2Common.dll` | `#10887` (RVA `0x3A740`) | `void __stdcall (UnitAny* pUnit, DWORD dwStat, int nValue, DWORD dwLayer)` | Found in `D2Common.dll` next to `#10551` | **OK**: `mov eax, [esp+0xc]; push ebx; ... ret 0x10` |
| `D2COMMON_GetUnitState` | `D2Common.dll` | `#10494` (RVA `0x33CD0`) | `int __stdcall (UnitAny* pUnit, DWORD dwStateNo)` | `offsets/D2Ptrs.h:274` | **OK**: `mov eax, [esp+0x4]; test eax, eax` |
| `D2COMMON_GetRoomFromUnit` | `D2Common.dll` | `#10331` (RVA `0x2FE10`) | `Room1* __stdcall (UnitAny* pUnit)` | `offsets/D2Ptrs.h:277`, `PlugY/D2Funcs.h:175` | **OK**: `mov eax, [esp+0x4]; test eax, eax` |
| `D2COMMON_GetPosition` | `D2Common.dll` | `#10141` (RVA `0x30050`) | `void __stdcall (UnitAny* pUnit, POINT* pPos)` | `PlugY/Commons/D2Funcs.h:173` | **OK**: `push esi; mov esi, [esp+0x8]; test esi, esi` |
| `D2CLIENT_GetUnitX` / `GetUnitY` | `D2Client.dll` | `0x1630` / `0x1660` | `int __fastcall (UnitAny* pUnit)` | `offsets/D2Ptrs.h:68-69` | **OK**: `mov eax, [ecx]; cmp eax, 0x2` |
| `D2CLIENT_FindClientSideUnit` | `D2Client.dll` | `0xA5B20` | `UnitAny* __fastcall (DWORD dwUnitId, DWORD dwUnitType)` | Disassembly of `game/D2Client.dll` (`0x6FB55B20`, table `0x6FBA9400`) | **OK**: `mov eax, ecx; and eax, 0x7f; shl edx, 7; add eax, edx; ... ret` (client lookup for remote players `type=0`) |
| `D2COMMON_GetLevelIdFromRoom` | `D2Common.dll` | `#10826` (RVA `0x22680`) | `DWORD __stdcall (Room1* pRoom)` | Disassembly of `game/D2Common.dll` (export `#10826`) | **OK**: returns `dwLevelNo` (`Room1 -> Room2 -> Level -> dwLevelNo`) for Act and town detection (`1/40/75/103/109`) |
| `D2COMMON_CheckUnitLineCollision` | `D2Common.dll` | `#10686` (RVA `0x315E0`) | `BOOL __stdcall (UnitAny* pUnit, int nX, int nY, DWORD nMask)` | Disassembly of `SKILLS_SrvDo27_Teleport` (`0x6FC634A0`) and `game/D2Common.dll` (`0x6FD815E0`) | **OK**: tests line from unit's current position to `(nX, nY)` against mask (`0x0009` = walls/walk block excluding `0x0400` player self-collision) |
| `D2COMMON_SetCollisionMask` | `D2Common.dll` | `#10468` (RVA `0x4C990`) | `void __stdcall (Room1* pRoom, int nX, int nY, DWORD wMask)` | Disassembly of `game/D2Common.dll` (`0x6FD9C990` → `0x6FD51330`) | **OK**: locates room for `(nX, nY)` via `pRoom`/`pRoomsNear` (`+0x4C..+0x58`), executes `CollMap->pMapStart[idx] \|= (WORD)wMask`, safe no-op on `NULL` |
| `D2COMMON_CheckCollisionMask` | `D2Common.dll` | `#10482` (RVA `0x4C9D0`) | `DWORD __stdcall (Room1* pRoom, int nX, int nY, DWORD wMask)` | Disassembly of `game/D2Common.dll` (`0x6FD9C9D0` → `0x6FD51330`) | **OK**: returns `CollMap->pMapStart[idx] & wMask` (or `0x27` if room is not loaded) |
| `D2COMMON_ResetCollisionMask` | `D2Common.dll` | `#10870` (RVA `0x4C940`) | `void __stdcall (Room1* pRoom, int nX, int nY, DWORD wMask)` | Disassembly of `game/D2Common.dll` (`0x6FD9C940` → `0x6FD51330`) | **OK**: executes `CollMap->pMapStart[idx] &= ~(WORD)wMask`, safe no-op on `NULL` |
| `D2CLIENT_S2C[0x15]` (`ReassignPlayer`) | `D2Client.dll` | Table `0xDDE60 + 0x15*0x0C` (`0x6FB5F640`, size `0x0B`) | `11` B: `[0x15, unitType, unitId(u32), wX(u16), wY(u16), bBool(u8)]` | Disassembly of `D2Game` (`0x6FCABF80`) and `D2Client` (`0x6FB5F640 -> 0x6FB57E20`) | **OK**: with `bBool=0`, clears the client walk queue (`0x6FBCC2F8`/`0x6FBCC2F4`) and snaps the unit to `(wX, wY)` without a teleport flash |

---

### Multiplayer and Network Transport (`D2Net.dll`, C2S `0x66`, S2C `0xAE`)

All addresses were verified by disassembling `game/D2Net.dll`, `game/D2Game.dll`, and `game/D2Client.dll` (no conflicts with PlugY 14.03 — PlugY patches `D2Game+0xCC983` and `D2Client+0xAE896`).

| Symbol Name | DLL | RVA / Ordinal | Calling Convention & Signature | Source | Verification Status |
| --- | --- | --- | --- | --- | --- |
| `D2NET_ServerSendPacket` | `D2Net.dll` | `#10002` | `BOOL __stdcall (DWORD flags, DWORD clientId, const BYTE* pPacket, DWORD nLen)` | Disassembly of `game/D2Net.dll` (`#10002`) | **OK**: unified S2C send path for SP (`loopback`) and TCP/IP (`Fog` compression + Winsock) |
| `D2NET_ClientSendPacket` | `D2Net.dll` | `#10024` | `BOOL __stdcall (DWORD nLen, DWORD arg1 /*1*/, const BYTE* pPacket)` | Disassembly of `game/D2Net.dll` (`#10024`) | **OK**: unified C2S send path for SP and TCP/IP |
| `D2NET_GetClientPacketSize` (C2S `0x66`) | `D2Net.dll` | `#10006` | Internal C2S length parser | Disassembly of `game/D2Net.dll` (`#10006`) | **OK**: for `0x66` (`WardenResponse`), natively parses `3 + *(uint16_t*)(pkt+1)` (payload `<= 0x1FD = 509` B) |
| `D2NET_GetServerPacketSize` (S2C `0xAE`) | `D2Net.dll` | `#10033` | Internal S2C length parser | Disassembly of `game/D2Net.dll` (`#10033`) | **OK**: for `0xAE` (`WardenRequest`), natively parses `3 + *(uint16_t*)(pkt+1)` (payload `<= 0x1FD = 509` B) |
| `D2GAME_C2SPacketTable` / `C2S[0x66]` | `D2Game.dll` | Table `0xFA078`, slot `0xFA3A8` (orig. `0xCB190`) | `DWORD __fastcall (D2GameStrc* pGame, UnitAny* pPlayer, const BYTE* pPacket, DWORD nLen)` (slot stride `0x08` B) | Disassembly of `game/D2Game.dll` (`0x6FD1A3A8 -> 0x6FCEB190`) | **OK**: original is `xor eax, eax; ret 8`; dispatcher index `0` bypasses player-death check |
| `D2CLIENT_S2CPacketTable` / `S2C[0xAE]` | `D2Client.dll` | Table `0xDDE60`, slot `0xDE688` (orig. `0xAD630`) | `void __fastcall (const BYTE* pPacket)` (entry stride `0x0C` B: `size=-1`, `fn`, `fnPre=0`) | Disassembly of `game/D2Client.dll` (`0x6FB5CF37 -> 0x6FB5CFAA`, slot `0x6FB8E688`) | **OK**: `0xAE - 0xD = 0xA1 > 0x89` dispatches directly via `call [eax*4 + ...]` (`fn(ecx=pPacket)`); foreign packets delegate to original `0xAD630` |

---

## Notes on Discovered Server Structures and `NOT_FOUND`

1. **`D2MissileStrc` (0x5C bytes = 23 `DWORD`s), confirmed fields from `SrvDoFunc[8]` (`0x6FC6D5D0`–`0x6FC6D650`) and `MISSILES_CreateMissileFromParams` (`0x6FC8F930`):**
   - `+0x00`: `DWORD dwFlags` (e.g. `0x820` for a basic missile)
   - `+0x04`: `UnitAny* pOwner`
   - `+0x08`: `UnitAny* pOrigin`
   - `+0x10`: `int nMissile` (index into `Missiles.txt`)
   - `+0x1C`: `int nTargetX`
   - `+0x20`: `int nTargetY`
   - `+0x2C`: `int nSkill` (index into `Skills.txt`)
   - `+0x30`: `int nSkillLevel`

2. **How to locate `D2GAME_DestroyGame` / `LeaveGame` (if a pure server-side cleanup hook is ever needed instead of `D2CLIENT_ExitGame` / `D2GAME_SaveGame`):**
   - Find calls in `game/D2Game.dll` to imported `D2Common.#10868` (`UnloadAct`) — the function freeing game acts (`GAME_FreeGame`) sits directly inside the `D2GameStrc` destruction path (also called near `D2GAME_SaveGame` `0x6FC4C830`, or via `D2Game.dll` export ordinals in RVA range `0x297C0–0x2E460`).
   - As a working approach for single-player (PlugY), `D2CLIENT_ExitGame` (`D2Client + 0x42850`) and `D2GAME_SaveGame` (`D2Game + 0x2C830`) are already verified, and status tables can also be reset whenever the `D2GameStrc*` pointer changes in server tick `0x4A790`.

3. **Obtaining the SERVER-SIDE player `UnitAny*` from `D2GameStrc*` (verified against `D2GAME_SaveGame` `0x6FC4C830`, `D2BroadcastFunction` `0x6FC49820`, and `0x6FC6A780`):**
   - `D2GameStrc`:
     - `+0x88`: `D2ClientStrc* pClientList` (`mov edi, [eax+0x88]` at `0x6FC4C836`, `0x6FC6A79F`, `0x6FC49858`)
     - `+0xA8`: `DWORD dwGameFrame` (current 25 Hz server frame, verified at `0x6FCFE31F` and `0x6FD01B69`)
   - `D2ClientStrc` (`NetClient`):
     - `+0x00`: `DWORD dwClientId` (`cmp [eax], edi` at `0x6FC6A7B0`)
     - `+0x04`: `DWORD dwClientState` (`4` = active in-game client, `cmp [esi+0x4], 0x4` at `0x6FC49862`)
     - `+0x16C`: `DWORD dwUnitType` (`0` = `UNIT_PLAYER`, read at `0x6FC4C87F`)
     - `+0x170`: `DWORD dwUnitId` (read at `0x6FC4C879`)
     - `+0x174`: `UnitAny* pPlayer` (read at `0x6FC4C863`, `0x6FC4C86B`)
     - `+0x1A8`: `D2GameStrc* pGame` (read at `0x6FC4C885`)
     - `+0x3D4`: `DWORD dwFlags` (bit `0x01`: if set, use `[pClient+0x174]` directly; otherwise validate via `SUNIT_GetServerUnit(pGame, dwUnitType, dwUnitId)`, see `0x6FC4C850..0x6FC4C89A`)
     - `+0x4A8`: `D2ClientStrc* pNext` (read at `0x6FC4C857`, `0x6FC6A7B4`, `0x6FC4986E`)
   - **NEVER** pass the client-side `D2CLIENT_GetPlayerUnit` (`D2Client + 0xA4D60`) into `D2Game.dll` functions.

4. **Exact `D2DamageStrc` layout for 1.13c (`sizeof == 0x70` = 112 bytes = 28 `DWORD`s, verified via `SrvDoFunc[1]` `0x6FCC2D2B`, `SUNITDMG_AllocCombat` `0x6FCFD450`, `SUNITDMG_ExecuteEvents` `0x6FCFDDE0`, `SUNITDMG_ApplyDamage` `0x6FCFE0C0`):**
   - `+0x00`: `DWORD dwHitFlags` (`0x01`=skip phys, `0x02`=skip FillDamage, `0x20`=active/spell, `0x1000`=FriendlyFire bypass hostility check at `0x6FCFE0E2`)
   - `+0x04`: `DWORD dwResultFlags` (low `WORD`: `0x0001`=`SUCCESSFULHIT`, `0x0002`=`WILLDIE`, `0x2000`=`CRITICALSTRIKE`, `0x4000`=skip hit event)
   - `+0x08`: `int32_t dwPhysDamage` (8.8 fixed-point: `hp << 8`)
   - `+0x0C`: `int32_t dwEnDmgPct`
   - `+0x10`: `int32_t dwFireDamage` (8.8)
   - `+0x14`: `int32_t dwBurnDamage` (8.8)
   - `+0x18`: `int32_t dwBurnLen` (frames)
   - `+0x1C`: `int32_t dwLtngDamage` (8.8)
   - `+0x20`: `int32_t dwMagDamage` (8.8 — **before `dwColdDamage`!**)
   - `+0x24`: `int32_t dwColdDamage` (8.8)
   - `+0x28`: `int32_t dwPoisDamage` (8.8)
   - `+0x2C`: `int32_t dwPoisLen` (frames)
   - `+0x30`: `int32_t dwColdLen` (frames, `0x6FCFE28C`)
   - `+0x34`: `int32_t dwFrzLen` (frames — `Frozen` duration, `0x6FCFE297`)
   - `+0x38`: `int32_t dwLifeLeech`
   - `+0x3C`: `int32_t dwManaLeech`
   - `+0x40`: `int32_t dwStamLeech`
   - `+0x44`: `int32_t dwStunLen`
   - `+0x48`: `int32_t dwAbsLife`
   - `+0x4C`: `int32_t dwTotalDamage` (8.8, calculated by `0x6FCFC0B0` and subtracted from `STAT_HITPOINTS` at `0x6FCFE242`)
   - `+0x60`: `DWORD dwHitClass`
   - `+0x64`: `BYTE bHitClassActiveSet`
   - `+0x65`: `BYTE eConvType`
   - `+0x68`: `int32_t dwConvPct`

5. **Exact `Room1` and `UnitAny` offsets for 2D raycast and AoE target iteration (verified via `D2Common #10383` `0x6FD8BA20`, `D2Game` `0x6FC7A373..0x6FC7A40A`, `SUNIT_GetServerUnit` `0x6FD003F6`, `0x6FCFFA90`):**
   - `Room1`:
     - `+0x00`: `Room1** pRoomsNear`
     - `+0x24`: `DWORD dwRoomsNear`
     - `+0x74`: `UnitAny* pUnitFirst`
   - `UnitAny`:
     - `+0x00`: `DWORD dwType` (`0`=Player, `1`=Monster, `2`=Object, `3`=Missile, `4`=Item, `5`=Tile)
     - `+0x04`: `DWORD dwTxtFileNo` (`hcIdx` index into `MonStats.txt`, verified in `D2Common #10255` `0x6FD6A622..0x6FD6A643`)
     - `+0x0C`: `DWORD dwUnitId`
     - `+0x10`: `DWORD dwMode` (`0`=death, `0x0C`=monster dead, `0x11`=player dead)
     - `+0x14`: `MonsterData* pMonsterData` (for `dwType == 1`, verified in `D2Game` `0x6FC3F78A..0x6FC3F834` and `0x6FC43082..0x6FC430AF`):
       - `+0x16`: `BYTE fFlags` (`0x02`=SuperUnique, `0x04`=Champion, `0x08`=Unique/Boss, `0x10`=Minion; `+0x26`=`WORD wUniqueNo`)
       - `+0x1C`: `BYTE anEnchants[9]` (0-terminated array of up to 9 IDs from `MonUMod.txt`)
     - `+0xC4`: `DWORD dwFlags` (`0x10000` / `[+0xC6] & 1` = dead/untargetable)
     - `+0xE4`: `UnitAny* pListNext` (hash table chain `pGame->pUnitList`, verified at `0x6FD003FB` — **WARNING:** in `offsets/D2Structs.h`, `+0xE4` is mislabeled `pRoomNext`!)
     - `+0xE8`: `UnitAny* pRoomNext` (unit chain inside `Room1`, verified at `0x6FC7A3F1`!)

6. **Verified IDs from `assets_d2/data/global/excel/` (`Missiles.txt`, `ItemStatCost.txt`, `Skills.txt`):**
   - `Missiles.txt`: `firebolt=58`, `icebolt=59`, `infernoflame1=60`, `fireball=62`, `firewall=69`, `nova=90`, `chainlightning=93`, `glacialspike=96`, `lightningbolt=98`, `frostnova=119`, `blizzard1=159`, `bonewallmaker=207`, `moltenboulder=452`, `arcticblast1=459`.
   - `ItemStatCost.txt`: `hitpoints=6` (`valshift=8`), `maxhp=7` (`valshift=8`), `velocitypercent=67`, `item_fastermovevelocity=96`, `item_fastercastrate=105`.
   - `Skills.txt`: `Fire Bolt=36`, `Charged Bolt=38`, `Ice Bolt=39`, `Inferno=41`, `Frost Nova=44`, `Fire Ball=47`, `Nova=48`, `Lightning=49`, `Chain Lightning=53`, `Teleport=54` (`srvdofunc=27` -> `D2Game + 0x43450` -> `SUNIT_Teleport` `D2Game + 0xE19C0`), `Glacial Spike=55`, `Bone Wall=78`, `Molten Boulder=229`, `Arctic Blast=230`.
