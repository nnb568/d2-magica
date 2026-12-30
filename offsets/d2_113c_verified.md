# Верифицированные оффсеты и ординалы Diablo II: LoD 1.13c

Все адреса и ординалы проверены по реальным бинарникам `game/*.dll` через `i686-w64-mingw32-objdump` (PE-таблицы экспорта и дизассемблирование прологов/точек патча).

## ImageBase бинарников 1.13c (`game/*.dll`)

| DLL | ImageBase | Ordinal Base |
| --- | --- | --- |
| `D2Client.dll` | `0x6FAB0000` | `10001` |
| `D2Game.dll` | `0x6FC20000` | `10000` |
| `D2Common.dll` | `0x6FD50000` | `10000` |
| `D2gfx.dll` | `0x6FA80000` | `10000` |
| `D2Win.dll` | `0x6F8E0000` | `10000` |
| `D2CMP.dll` | `0x6FE10000` | `10000` |
| `D2Net.dll` | `0x00C00000` (релоц.) | `10000` |

---

## Сводная таблица символов

### Шаг 3Б — Ввод, окно, UI-состояние, координаты курсора

| Имя символа | DLL | RVA / Ординал | Calling Convention & Сигнатура | Источник | Статус верификации |
| --- | --- | --- | --- | --- | --- |
| `D2GFX_GetHwnd` | `D2gfx.dll` | `#10048` (RVA `0x7FB0`) | `HWND __stdcall (void)` | `offsets/D2Ptrs.h:349` | **OK**: `mov eax, ds:0x6fa91264; ret` |
| `D2CLIENT_GetPlayerUnit` | `D2Client.dll` | `0xA4D60` | `UnitAny* __stdcall (void)` | `offsets/D2Ptrs.h:107`, `lootfilter_D2Ptrs.h:124` | **OK**: `mov eax, ds:0x6fbcbbfc; ret` |
| `D2CLIENT_ptClientChar` | `D2Client.dll` | `0x11BBFC` (VAR) | `UnitAny**` (глобальный указатель) | `PlugY/Commons/D2Funcs.h:606` | **OK**: читается напрямую из `GetPlayerUnit` (`0x6fbcbbfc`) |
| `D2CLIENT_GetUiVar_I` (`GetUIState`) | `D2Client.dll` | `0xBE400` | **custom regcall** (`eax = DWORD dwVarNo`), `DWORD (void)`; нужен asm-stub или прямое чтение `UIVar_Game[dwVarNo]` | `offsets/D2Ptrs.h:101,458` | **OK**: `cmp eax, 0x26; jb 0x6fb6e424` (читает `ds:[eax*4 + 0x6fbaad80]`) |
| `D2CLIENT_UIVar_Game` | `D2Client.dll` | `0xFAD80` (VAR) | `BOOL[0x26]` — массив состояний UI (`0x05` = `UI_CHAT` / ввод чата) | `lootfilter_D2Ptrs.h:88` | **OK**: адрес `0x6fbaad80` подтверждён телом `GetUiVar_I` (`0x6fb6e424`) |
| `D2CLIENT_MouseX` | `D2Client.dll` | `0x11B828` (VAR) | `DWORD*` (экранный X курсора) | `offsets/D2Ptrs.h:124`, `PlugY/D2Funcs.h:605` | **OK** (переменная `.data`/`.bss`, совпадает в BH и PlugY) |
| `D2CLIENT_MouseY` | `D2Client.dll` | `0x11B824` (VAR) | `DWORD*` (экранный Y курсора) | `offsets/D2Ptrs.h:125`, `PlugY/D2Funcs.h:604` | **OK** (переменная `.data`/`.bss`, совпадает в BH и PlugY) |
| `D2CLIENT_GetMouseXOffset` | `D2Client.dll` | `0x3F6C0` | `int __fastcall (void)` (или `int __stdcall (void)` — без аргументов) | `offsets/D2Ptrs.h:86` | **OK**: `mov eax, ds:0x6fbc9960; sub eax, ds:0x6fbcc418; ret` |
| `D2CLIENT_GetMouseYOffset` | `D2Client.dll` | `0x3F6D0` | `int __fastcall (void)` (без аргументов) | `offsets/D2Ptrs.h:87` | **OK**: `mov eax, ds:0x6fbc995c; ret` |
| `D2CLIENT_MouseOffsetX` / `Y` | `D2Client.dll` | `0x119960` / `0x11995C` (VAR) | `int*` (смещение камеры) | `offsets/D2Ptrs.h:127-128` | **OK**: читаются в `GetMouseXOffset`/`GetMouseYOffset` (`0x6fbc9960`/`0x6fbc995c`) |
| `D2COMMON_AbsScreenToMap` | `D2Common.dll` | `#10474` (RVA `0x4D8E0`) | `void __stdcall (long* pX, long* pY)` | `offsets/D2Ptrs.h:298` | **OK**: `mov edx, [esp+0x4]; mov ecx, [edx]; push esi` |
| `D2COMMON_MapToAbsScreen` | `D2Common.dll` | `#11087` (RVA `0x4DB70`) | `void __stdcall (long* pX, long* pY)` | `offsets/D2Ptrs.h:299` | **OK**: `mov edx, [esp+0x4]; mov eax, [edx]; push esi` |

---

### Шаг 3В — HUD, отрисовка интерфейса и `.dc6`

| Имя символа | DLL | RVA / Ординал | Calling Convention & Сигнатура | Источник | Статус верификации |
| --- | --- | --- | --- | --- | --- |
| `D2CLIENT_DrawGameUI` | `D2Client.dll` | `0x285C0` | `void __stdcall (void)` (отрисовка нижней HUD-панели) | `lootfilter_D2Ptrs.h:110` | **OK**: `sub esp, 0x48; push esi; push edi` |
| `D2CLIENT_D2PrintInterface` | `D2Client.dll` | `0xC39E0` | `DWORD __stdcall (void)` (главная отрисовка всего игрового UI/интерфейса) | `PlugY/Commons/D2Funcs.h:334` | **OK**: `push ecx; mov eax, ds:0x6fbaadc8; push ebx` |
| `D2CLIENT_DrawSkillTreeCall` | `D2Client.dll` | `0xC3B3B` (цель `0x78F20`) | Внутри `D2PrintInterface` после `cmp ebx, UIVar_Game[0x04]`: `E8 E0 53 FB FF` (`call 0x6FB28F20`), `void __stdcall (void)` (`ret`) | Дизассемблирование `game/D2Client.dll` (`0x6FB73B33..0x6FB73B40`) | **OK**: чистый 5-байтовый CALL рендера дерева навыков |
| `D2CLIENT_SetUiVar` | `D2Client.dll` | `0xC2790` | `DWORD __fastcall (DWORD dwVarNo, DWORD howSet, DWORD bUnk)` (`ret 4`; `howSet`: `0`=open, `1`=close, `2`=toggle) | Дизассемблирование `game/D2Client.dll` (`0x6FB72790`, вызывается в `0x6FB6E388`) | **OK**: `push ecx; push ebx; mov ebx, ecx; cmp ebx, 0x26` |
| `D2CLIENT_PanelOffsetX` / `Y` | `D2Client.dll` | `0x11B9A0` / `0x11B9A4` (VAR) | `int32_t*` (смещение панелей при 800×600 vs 640×480; читаются в `0x6FB27A53`/`0x6FB27A5A`) | Дизассемблирование `game/D2Client.dll` (`0x6FB27A50`) | **OK**: `panel_left = ScreenX - OffsetX - 320`, `panel_bottom = ScreenY + OffsetY - 48` |
| `D2CLIENT_LoadUiImage_I` (`D2LoadImage`) | `D2Client.dll` | `0x2B420` | **custom regcall**: `eax = const char* filename`, `[esp+4] = DWORD filetype` (обычно `0`), возвращает `CellFile*` | `offsets/D2Ptrs.h:236`, `PlugY/D2Funcs.h:312`, `PlugY/D2functions.cpp:477` | **OK**: `lea edx, [esp-0x104]; sub esp, 0x108; sub edx, eax` |
| `D2CMP_InitCellFile` | `D2CMP.dll` | `#10006` (RVA `0x11AC0`) | `void __stdcall (void* cellfile, CellFile** outptr, char* srcfile, DWORD lineno, DWORD filever, char* filename)` | `offsets/D2Ptrs.h:381` | **OK**: `push esi; mov esi, [esp+0x8]; test esi, esi` |
| `D2CMP_DeleteCellFile` (`D2CMP10014`) | `D2CMP.dll` | `#10065` (RVA `0x11520`) | `DWORD __stdcall (CellFile* cellfile)` (**НЕ `#10106`!**) | `PlugY/Commons/D2Funcs.h:557`, `PlugY/D2functions.cpp:485` | **OK**: `push esi; mov esi, [esp+0x8]; ... cmp dword ptr [esi], 0x6; ... ret 0x4` |
| `D2GFX_DrawCellContext` (`D2PrintImage` / `DrawAutomapCell2`) | `D2gfx.dll` | `#10041` (RVA `0xB080`) | `void __stdcall (CellContext* context, DWORD xpos, DWORD ypos, DWORD bright2, DWORD bright, BYTE* coltab)` | `offsets/D2Ptrs.h:345`, `PlugY/Commons/D2Funcs.h:529` | **OK**: `mov eax, [esp+0x18]; mov ecx, [esp+0x14]; ... ret 0x18` |
| `D2GFX_DrawAutomapCell` | `D2gfx.dll` | `#10079` (RVA `0xAFF0`) | `void __stdcall (CellContext* context, DWORD xpos, DWORD ypos, RECT* cliprect, DWORD bright)` | `offsets/D2Ptrs.h:111` | **OK** (экспорт `#10079` -> RVA `0x0000AFF0`) |
| `D2GFX_DrawRectangle` (`D2FillArea`) | `D2gfx.dll` | `#10014` (RVA `0xBA30`) | `void __stdcall (int X1, int Y1, int X2, int Y2, DWORD dwColor, DWORD dwTrans)` | `offsets/D2Ptrs.h:344`, `PlugY/D2Funcs.h:528` | **OK** (экспорт `#10014` -> RVA `0x0000BA30`) |
| `D2GFX_DrawLine` | `D2gfx.dll` | `#10010` (RVA `0xB9C0`) | `void __stdcall (int X1, int Y1, int X2, int Y2, DWORD dwColor, DWORD dwUnk)` | `offsets/D2Ptrs.h:343` | **OK**: `call [eax+0xc0]; ret 0x18` (экспорт `#10010` -> RVA `0xB9C0`) |
| `D2GFX_GetScreenSize` (`D2GetResolution`) | `D2gfx.dll` | `#10031` (RVA `0xB320`) | `DWORD __stdcall (void)` (`0` = 640x480, `2` = 800x600) | `offsets/D2Ptrs.h:347`, `PlugY/D2Funcs.h:524` | **OK**: `mov eax, ds:0x6fa91260; ret` |
| `D2CLIENT_ScreenSizeX` / `Y` | `D2Client.dll` | `0xDBC48` / `0xDBC4C` (VAR) | `DWORD*` (ширина/высота экрана в пикселях) | `offsets/D2Ptrs.h:118-119`, `PlugY/D2Funcs.h:594-595` | **OK** (совпадает в BH, lootfilter и PlugY) |
| `D2CLIENT_RainParticlePool` | `D2Client.dll` | `0x11BF60` (VAR) | `void*` ("Environment Splashes", число активных частиц по смещению `+0x114`) | Дизассемблирование `game/D2Client.dll` | **OK** |
| `D2CLIENT_EnvParticlePool` | `D2Client.dll` | `0x11BF68` (VAR) | `void*` ("Environment Particles" — падающий дождь/снег, число активных частиц по `+0x114`) | Дизассемблирование `game/D2Client.dll` | **OK** |
| `D2CLIENT_IsSnowing` | `D2Client.dll` | `0x11BF78` (VAR) | `uint32_t*` (1 при снеге Акта 5, 0 при дожде) | Дизассемблирование `game/D2Client.dll` | **OK** |
| `D2WIN_DrawText` | `D2Win.dll` | `#10150` (RVA `0x12FA0`) | `void __fastcall (const wchar_t* wStr, int xPos, int yPos, DWORD dwColor, DWORD dwUnk)` | `offsets/D2Ptrs.h:418`, `PlugY/D2Funcs.h:544` | **OK**: `push ebx; mov ebx, [esp+0x10]; push esi` |
| `D2WIN_SetTextSize` | `D2Win.dll` | `#10184` (RVA `0x12FE0`) | `DWORD __fastcall (DWORD dwSize)` | `offsets/D2Ptrs.h:421`, `PlugY/D2Funcs.h:546` | **OK**: `sub esp, 0x5c; push ebx; push ebp` |

> [!WARNING]
> **Критическая поправка по `D2CMP_DeleteCellFile`:**
> В `offsets/D2Ptrs.h:382` указан ординал `-10106`, который в 1.13c указывает на функцию с `ret 0xC` (3 аргумента — устаревший ординал от 1.12). Правильный ординал для 1.13c — **`#10065`** (проверено: `ret 0x4`, проверяет `CellFile->dwVersion == 6`, используется в PlugY `D2FreeImage_111`).

#### Точная раскладка `CellContext` под 1.13c

Подтверждено одновременно в `offsets/D2Structs.h:83-87` и `PlugY/PlugY/D2functions.cpp:1229-1230` (`shifting.ptFrame = 0x00`, `shifting.ptImage = 0x34` для `V113c`):

```cpp
struct CellContext {
    DWORD nCellNo;        // 0x00 (номер кадра / ptFrame)
    DWORD _1[12];         // 0x04..0x33 (обнулять memset(..., 0, sizeof(CellContext)))
    CellFile* pCellFile;  // 0x34 (указатель на загруженный CellFile / ptImage)
    DWORD _2[4];          // 0x38..0x47 (итого 0x48 байт, как в DrawGameUI: rep stosd 0x12)
};
```

---

### Шаг 3Г — Сервер (`D2Game.dll`) и статы/координаты (`D2Common.dll`)

| Имя символа | DLL | RVA / Ординал | Calling Convention & Сигнатура | Источник | Статус верификации |
| --- | --- | --- | --- | --- | --- |
| `Skills SrvDoFunc` table | `D2Game.dll` | `0x1074A8` (DATA) | `SrvDoFunc_t[]` (`BOOL __fastcall (D2GameStrc* pGame, UnitAny* pUnit, int nSkillId, int nSkillLevel)`) | `D2Game.dll` `.data` | **OK**: `[0]=0`, `[1]=0x6FCC2C40`, `[7]=0x6FC6CB00`, `[8]=0x6FC6D420` |
| `Skills SrvStFunc` table | `D2Game.dll` | `0x107338` (DATA) | `SrvStFunc_t[]` | `D2Game.dll` `.data` | **OK**: `[0]=0`, `[1]=0x6FCC1630`, `[2]=0x6FCC0E80` |
| Серверный тик (`WorldEventTickHook`, ping `0x6D`) | `D2Game.dll` | `0x4A780` (патч-пойнт `0x4A790`) | Внутри `0x4A780` на `0x4A790`: `call 0x6FC4AAE0` (`D2GetGameByClientID(DWORD clientID)` -> `Game* __stdcall`) | `PlugY/PlugY/WorldEvent.cpp:294` | **OK**: вызывается только на клиентском ping (`~5-10с`), конфликтует с PlugY `Install_WorldEvent` |
| Серверный 25 Гц тик (`GAME_UpdateGameTickCall`) | `D2Game.dll` | `0x2E0DB` (цель `0x2D9B0` `GAME_UpdateClients`) | Внутри `GAME_UpdateGame` (`0x2E0DA`): `push esi; call 0x6FC4D9B0` (`void __stdcall (D2GameStrc* pGame)`, `ret 0x4`) | Дизассемблирование `game/D2Game.dll` (`0x6FC4E0DB` -> `0x6FC4D9B0`) | **OK**: выполняется каждый серверный кадр (25 Гц / 40 мс) с захваченным `pGame`, не патчится PlugY |
| `D2GAME_GetGameByClientID` | `D2Game.dll` | `0x2AAE0` | `Game* __stdcall (DWORD clientID)` | `PlugY/Commons/D2Funcs.h:380` | **OK**: `mov eax, ds:0x6fd31c24; test eax, eax` |
| `D2GAME_SaveGame` | `D2Game.dll` | `0x2C830` | `void __stdcall (Game* ptGame)` (вызывается при сохранении/выходе) | `PlugY/Commons/D2Funcs.h:414` | **OK**: `push ecx; mov eax, [esp+0x8]; push edi` |
| `D2CLIENT_ExitGame` | `D2Client.dll` | `0x42850` | `void __fastcall (void)` (клиентский выход из игры; для SP совпадает с завершением игры) | `offsets/D2Ptrs.h:99` | **OK**: `mov dword ptr ds:0x6fba8c9c, 0x0; mov dword ptr ds:0x6fbcc404, 0x1` |
| `D2GAME_DestroyGame` / `LeaveGame` (сервер) | `D2Game.dll` | — | — | Не найдено в референсах | **NOT_FOUND** (см. примечание ниже) |
| `MISSILES_CreateMissileFromParams` | `D2Game.dll` | `0x6F930` | `UnitAny* __fastcall (D2GameStrc* pGame, D2MissileStrc* pParams)` | Найдено через `SrvDoFunc[8]` (`0x4D420` -> `call 0x6FC8F930`) | **OK**: `sub esp, 0x28; push ebp; mov ebp, edx; mov [esp+0x20], ecx` |
| `SUNITDMG_AllocCombat` (`FillDamageValues`) | `D2Game.dll` | `0xDD450` | `void __stdcall (D2GameStrc* pGame, UnitAny* pAttacker, UnitAny* pDefender, D2DamageStrc* pDamage, DWORD nFlags, DWORD nSrcDam)` | Найдено через `SrvDoFunc[1]` (`0xA2C40` -> `call 0x6FCFD450`) | **OK**: `sub esp, 0x8; push ebx; mov ebx, [esp+0x14]; ... ret 0x18` (заполняет оружейный/статовый урон и мастери в `D2DamageStrc`) |
| `SUNITDMG_ExecuteEvents` (`AllocCombatQueue`) | `D2Game.dll` | `0xDDDE0` | **custom regcall**: `eax = pAttacker`, `edi = pDamage`, `cl = nSrcDam`, stack: `(pGame, pDefender)`, `ret 0x8` | Найдено через `SrvDoFunc[1]` (`0xA2C40` -> `call 0x6FCFDDE0`) | **OK**: `push ebx; mov ebx, eax; ... call 0x6fcfc0b0; ... call 0x6fcfab90; ret 0x8` (считает резисты, ставит `WILLDIE`, кладёт `D2CombatStrc` в `pAttacker->pCombat`) |
| `SUNITDMG_ApplyDamage` (`ExecuteEvents` direct) | `D2Game.dll` | `0xDE0C0` | **custom regcall**: `eax = UnitAny* pDefender`, stack: `(D2GameStrc* pGame, UnitAny* pAttacker, int bApplyResists, D2DamageStrc* pDamage)`, `ret 0x10` | Найдено в `D2Game.dll` (`0x6FCFE0C0`, вызывается из `0x6FC630AD` и `0x6FCFEDF8`) | **OK**: проверяет враждебность (`0x6FD00A60`) с обходом при `dwHitFlags & 0x1000` (FriendlyFire), при `bApplyResists!=0` вызывает `0x6FCFC0B0`, вычитает `dwTotalDamage` из `STAT_HITPOINTS`, применяет `dwColdLen`/`dwFrzLen`, ставит `WILLDIE` |
| `SUNITDMG_ExecuteHitReactions` (post-damage) | `D2Game.dll` | `0xDCF20` | **custom regcall**: `eax = UnitAny* pDefender`, stack: `(D2GameStrc* pGame, UnitAny* pAttacker, D2DamageStrc* pDamage)`, `ret 0xC` | Найдено в `D2Game.dll` (`0x6FCFCF20`, вызывается из `0x6FC630BD` сразу после `0x6FCFE0C0`) | **OK**: применяет смерть/дроп/XP при `dwResultFlags & 0x2` или hit-recovery, без проверки мили-дистанции |
| `SUNITDMG_ExecuteMissileDamage` | `D2Game.dll` | `0xDED30` | `void __stdcall (D2GameStrc* pGame, UnitAny* pAttacker, UnitAny* pDefender)` | Найдено через `SrvDoFunc[1]` (`0xA2C40` -> `call 0x6FCFED30`) | **OK**: `sub esp, 0x70; push ebp; ... ret 0xC` (вычитывает `D2CombatStrc`, проверяет мили-дистанцию через `D2Common #11138`, перезаписывает `dwHitFlags=0x20`, вызывает `0x6FCFE0C0`) |
| `SUNIT_GetServerUnit` | `D2Game.dll` | `0xE03A0` | **custom regcall**: `UnitAny* (ecx = D2GameStrc* pGame, eax = int nUnitType, edx = DWORD dwUnitId)` | Найдено в `D2GAME_SaveGame` (`0x6FC4C88B -> call 0x6FD003A0`) | **OK**: проверяет `pGame != 0`, ищет в `pGame->pUnitList[type][dwUnitId & 0x7F]` по цепочке `UnitAny+0xE4` (`pListNext`), сравнивая `[unit+0x0C] == dwUnitId` |
| `SKILLS_SrvDo27_Teleport` | `D2Game.dll` | `0x43450` | `BOOL __fastcall (D2GameStrc* pGame, UnitAny* pUnit, int nSkillId, int nSkillLevel)` | `Skills.txt` (`Id=54`, `srvdofunc=27`) -> `D2Game+0x1074A8[27]` (`0x6FC63450`) | **OK**: проверяет флаг телепорта уровня и вызывает `SUNIT_Teleport` (`0x6FD019C0`) |
| `SUNIT_Teleport` | `D2Game.dll` | `0xE19C0` | **custom regcall**: `BOOL (ecx = int nTargetX, eax = int nTargetY, edx = Room1* pDestRoom /*0=auto*/, stack: D2GameStrc* pGame, UnitAny* pUnit, BOOL bSkipWalkCheck /*0*/, BOOL bAltFlag /*0*/)`, `ret 0x10` | Найдено из `SKILLS_SrvDo27_Teleport` (`0x6FC634C1 -> call 0x6FD019C0`) | **OK**: валидирует точку, обновляет путь/комнату, отправляет пакет синхронизации клиенту и телепортирует питомцев/наёмников |
| `D2COMMON_GetAdjacentRoomsListFromRoom` | `D2Common.dll` | `#10383` (RVA `0x3BA20`) | `void __stdcall (Room1* pRoom, Room1*** pppRoomsNear, int* pnRoomsNear)` | Найдено из цикла комнат `D2Game` (`0x6FC7A373 -> IAT 0x6FD1837C -> D2Common #10383`) | **OK**: читает `pRoom+0x00` (`pRoomsNear`) и `pRoom+0x24` (`dwRoomsNear`), `ret 0xC` |
| `D2COMMON_GetUnitStat` | `D2Common.dll` | `#10973` (RVA `0x38B70`) | `int __stdcall (UnitAny* pUnit, DWORD dwStat, DWORD dwLayer)` | `offsets/D2Ptrs.h:273`, `PlugY/D2Funcs.h:201` | **OK**: `mov eax, [esp+0x4]; test eax, eax` |
| `D2COMMON_GetUnitBaseStat` | `D2Common.dll` | `#10587` (RVA `0x38C20`) | `int __stdcall (UnitAny* pUnit, DWORD dwStat, DWORD dwLayer)` | `PlugY/Commons/D2Funcs.h:203` | **OK**: `mov edx, [esp+0x4]; test edx, edx` |
| `D2COMMON_AddUnitStat` | `D2Common.dll` | `#10551` (RVA `0x3A710`) | `void __stdcall (UnitAny* pUnit, DWORD dwStat, int nAmount, DWORD dwLayer)` | `PlugY/Commons/D2Funcs.h:200` | **OK**: `mov eax, [esp+0xc]; test eax, eax; ... ret 0x10` |
| `D2COMMON_SetUnitStat` | `D2Common.dll` | `#10887` (RVA `0x3A740`) | `void __stdcall (UnitAny* pUnit, DWORD dwStat, int nValue, DWORD dwLayer)` | Найдено в `D2Common.dll` рядом с `#10551` | **OK**: `mov eax, [esp+0xc]; push ebx; ... ret 0x10` |
| `D2COMMON_GetUnitState` | `D2Common.dll` | `#10494` (RVA `0x33CD0`) | `int __stdcall (UnitAny* pUnit, DWORD dwStateNo)` | `offsets/D2Ptrs.h:274` | **OK**: `mov eax, [esp+0x4]; test eax, eax` |
| `D2COMMON_GetRoomFromUnit` | `D2Common.dll` | `#10331` (RVA `0x2FE10`) | `Room1* __stdcall (UnitAny* pUnit)` | `offsets/D2Ptrs.h:277`, `PlugY/D2Funcs.h:175` | **OK**: `mov eax, [esp+0x4]; test eax, eax` |
| `D2COMMON_GetPosition` | `D2Common.dll` | `#10141` (RVA `0x30050`) | `void __stdcall (UnitAny* pUnit, POINT* pPos)` | `PlugY/Commons/D2Funcs.h:173` | **OK**: `push esi; mov esi, [esp+0x8]; test esi, esi` |
| `D2CLIENT_GetUnitX` / `GetUnitY` | `D2Client.dll` | `0x1630` / `0x1660` | `int __fastcall (UnitAny* pUnit)` | `offsets/D2Ptrs.h:68-69` | **OK**: `mov eax, [ecx]; cmp eax, 0x2` |
| `D2CLIENT_FindClientSideUnit` | `D2Client.dll` | `0xA5B20` | `UnitAny* __fastcall (DWORD dwUnitId, DWORD dwUnitType)` | Дизассемблирование `game/D2Client.dll` (`0x6FB55B20`, табл. `0x6FBA9400`) | **OK**: `mov eax, ecx; and eax, 0x7f; shl edx, 7; add eax, edx; ... ret` (клиентский поиск удалённых игроков `type=0`) |
| `D2COMMON_GetLevelIdFromRoom` | `D2Common.dll` | `#10826` (RVA `0x22680`) | `DWORD __stdcall (Room1* pRoom)` | Дизассемблирование `game/D2Common.dll` (экспорт `#10826`) | **OK**: возвращает `dwLevelNo` (`Room1 -> Room2 -> Level -> dwLevelNo`) для определения Акта и городов (`1/40/75/103/109`) |
| `D2COMMON_CheckUnitLineCollision` | `D2Common.dll` | `#10686` (RVA `0x315E0`) | `BOOL __stdcall (UnitAny* pUnit, int nX, int nY, DWORD nMask)` | Дизассемблирование `SKILLS_SrvDo27_Teleport` (`0x6FC634A0`) и `game/D2Common.dll` (`0x6FD815E0`) | **OK**: проверяет линию от текущей позиции юнита до `(nX, nY)` по маске (`0x0009` = стены/блок ходьбы без `0x0400` самоколлизии игрока) |
| `D2COMMON_SetCollisionMask` | `D2Common.dll` | `#10468` (RVA `0x4C990`) | `void __stdcall (Room1* pRoom, int nX, int nY, DWORD wMask)` | Дизассемблирование `game/D2Common.dll` (`0x6FD9C990` → `0x6FD51330`) | **OK**: находит комнату `(nX, nY)` по `pRoom`/`pRoomsNear` (`+0x4C..+0x58`), делает `CollMap->pMapStart[idx] \|= (WORD)wMask`, безопасный no-op при `NULL` |
| `D2COMMON_CheckCollisionMask` | `D2Common.dll` | `#10482` (RVA `0x4C9D0`) | `DWORD __stdcall (Room1* pRoom, int nX, int nY, DWORD wMask)` | Дизассемблирование `game/D2Common.dll` (`0x6FD9C9D0` → `0x6FD51330`) | **OK**: возвращает `CollMap->pMapStart[idx] & wMask` (или `0x27`, если комната не загружена) |
| `D2COMMON_ResetCollisionMask` | `D2Common.dll` | `#10870` (RVA `0x4C940`) | `void __stdcall (Room1* pRoom, int nX, int nY, DWORD wMask)` | Дизассемблирование `game/D2Common.dll` (`0x6FD9C940` → `0x6FD51330`) | **OK**: делает `CollMap->pMapStart[idx] &= ~(WORD)wMask`, безопасный no-op при `NULL` |
| `D2CLIENT_S2C[0x15]` (`ReassignPlayer`) | `D2Client.dll` | Табл. `0xDDE60 + 0x15*0x0C` (`0x6FB5F640`, размер `0x0B`) | `11` Б: `[0x15, unitType, unitId(u32), wX(u16), wY(u16), bBool(u8)]` | Дизассемблирование `D2Game` (`0x6FCABF80`) и `D2Client` (`0x6FB5F640 -> 0x6FB57E20`) | **OK**: при `bBool=0` сбрасывает клиентскую очередь ходьбы (`0x6FBCC2F8`/`0x6FBCC2F4`) и мгновенно ставит юнит на `(wX, wY)` без вспышки телепорта |

---

### Мультиплеер и сетевой транспорт (`D2Net.dll`, C2S `0x66`, S2C `0xAE`)

Все адреса проверены дизассемблированием `game/D2Net.dll`, `game/D2Game.dll` и `game/D2Client.dll` (конфликтов с PlugY 14.03 нет — PlugY патчит `D2Game+0xCC983` и `D2Client+0xAE896`).

| Имя символа | DLL | RVA / Ординал | Calling Convention & Сигнатура | Источник | Статус верификации |
| --- | --- | --- | --- | --- | --- |
| `D2NET_ServerSendPacket` | `D2Net.dll` | `#10002` | `BOOL __stdcall (DWORD flags, DWORD clientId, const BYTE* pPacket, DWORD nLen)` | Дизассемблирование `game/D2Net.dll` (`#10002`) | **OK**: единый путь отправки S2C для SP (`loopback`) и TCP/IP (`Fog` сжатие + Winsock) |
| `D2NET_ClientSendPacket` | `D2Net.dll` | `#10024` | `BOOL __stdcall (DWORD nLen, DWORD arg1 /*1*/, const BYTE* pPacket)` | Дизассемблирование `game/D2Net.dll` (`#10024`) | **OK**: единый путь отправки C2S для SP и TCP/IP |
| `D2NET_GetClientPacketSize` (C2S `0x66`) | `D2Net.dll` | `#10006` | Внутренний парсер длины C2S | Дизассемблирование `game/D2Net.dll` (`#10006`) | **OK**: для `0x66` (`WardenResponse`) нативно парсит `3 + *(uint16_t*)(pkt+1)` (payload `<= 0x1FD = 509` Б) |
| `D2NET_GetServerPacketSize` (S2C `0xAE`) | `D2Net.dll` | `#10033` | Внутренний парсер длины S2C | Дизассемблирование `game/D2Net.dll` (`#10033`) | **OK**: для `0xAE` (`WardenRequest`) нативно парсит `3 + *(uint16_t*)(pkt+1)` (payload `<= 0x1FD = 509` Б) |
| `D2GAME_C2SPacketTable` / `C2S[0x66]` | `D2Game.dll` | Табл. `0xFA078`, слот `0xFA3A8` (ориг. `0xCB190`) | `DWORD __fastcall (D2GameStrc* pGame, UnitAny* pPlayer, const BYTE* pPacket, DWORD nLen)` (шаг слота `0x08` Б) | Дизассемблирование `game/D2Game.dll` (`0x6FD1A3A8 -> 0x6FCEB190`) | **OK**: оригинал `xor eax, eax; ret 8`; индекс диспетчера `0` пропускает проверку смерти игрока |
| `D2CLIENT_S2CPacketTable` / `S2C[0xAE]` | `D2Client.dll` | Табл. `0xDDE60`, слот `0xDE688` (ориг. `0xAD630`) | `void __fastcall (const BYTE* pPacket)` (шаг записи `0x0C` Б: `size=-1`, `fn`, `fnPre=0`) | Дизассемблирование `game/D2Client.dll` (`0x6FB5CF37 -> 0x6FB5CFAA`, слот `0x6FB8E688`) | **OK**: `0xAE - 0xD = 0xA1 > 0x89` уходит напрямую в `call [eax*4 + ...]` (`fn(ecx=pPacket)`), чужие пакеты делегируются оригиналу `0xAD630` |

---

## Примечания по найденным серверным структурам и `NOT_FOUND`

1. **`D2MissileStrc` (0x5C байт = 23 `DWORD`), подтверждённые поля из `SrvDoFunc[8]` (`0x6FC6D5D0`–`0x6FC6D650`) и `MISSILES_CreateMissileFromParams` (`0x6FC8F930`):**
   - `+0x00`: `DWORD dwFlags` (например `0x820` для базового снаряда)
   - `+0x04`: `UnitAny* pOwner`
   - `+0x08`: `UnitAny* pOrigin`
   - `+0x10`: `int nMissile` (индекс из `Missiles.txt`)
   - `+0x1C`: `int nTargetX`
   - `+0x20`: `int nTargetY`
   - `+0x2C`: `int nSkill` (индекс из `Skills.txt`)
   - `+0x30`: `int nSkillLevel`

2. **Как найти `D2GAME_DestroyGame` / `LeaveGame` (если понадобится чисто серверный хук очистки вместо `D2CLIENT_ExitGame` / `D2GAME_SaveGame`):**
   - Найти в `game/D2Game.dll` вызовы импортируемой `D2Common.#10868` (`UnloadAct`) — функция, освобождающая акты игры (`GAME_FreeGame`), находится непосредственно в ветке уничтожения `D2GameStrc` (также вызывается рядом с `D2GAME_SaveGame` `0x6FC4C830` или через экспортные ординалы `D2Game.dll` в диапазоне RVA `0x297C0–0x2E460`).
   - В качестве быстрого рабочего варианта для single-player (PlugY) уже верифицированы `D2CLIENT_ExitGame` (`D2Client + 0x42850`) и `D2GAME_SaveGame` (`D2Game + 0x2C830`), а также можно очищать таблицу статусов при смене указателя `D2GameStrc*` в серверном тике `0x4A790`.

3. **Получение СЕРВЕРНОГО `UnitAny*` игрока из `D2GameStrc*` (проверено по `D2GAME_SaveGame` `0x6FC4C830`, `D2BroadcastFunction` `0x6FC49820` и `0x6FC6A780`):**
   - `D2GameStrc`:
     - `+0x88`: `D2ClientStrc* pClientList` (`mov edi, [eax+0x88]` в `0x6FC4C836`, `0x6FC6A79F`, `0x6FC49858`)
     - `+0xA8`: `DWORD dwGameFrame` (текущий серверный кадр 25 Гц, проверено в `0x6FCFE31F` и `0x6FD01B69`)
   - `D2ClientStrc` (`NetClient`):
     - `+0x00`: `DWORD dwClientId` (`cmp [eax], edi` в `0x6FC6A7B0`)
     - `+0x04`: `DWORD dwClientState` (`4` = активный клиент в игре, `cmp [esi+0x4], 0x4` в `0x6FC49862`)
     - `+0x16C`: `DWORD dwUnitType` (`0` = `UNIT_PLAYER`, читается в `0x6FC4C87F`)
     - `+0x170`: `DWORD dwUnitId` (читается в `0x6FC4C879`)
     - `+0x174`: `UnitAny* pPlayer` (читается в `0x6FC4C863`, `0x6FC4C86B`)
     - `+0x1A8`: `D2GameStrc* pGame` (читается в `0x6FC4C885`)
     - `+0x3D4`: `DWORD dwFlags` (бит `0x01`: если установлен — брать `[pClient+0x174]` напрямую, иначе валидировать через `SUNIT_GetServerUnit(pGame, dwUnitType, dwUnitId)`, см. `0x6FC4C850..0x6FC4C89A`)
     - `+0x4A8`: `D2ClientStrc* pNext` (читается в `0x6FC4C857`, `0x6FC6A7B4`, `0x6FC4986E`)
   - **НИКОГДА** не передавать клиентский `D2CLIENT_GetPlayerUnit` (`D2Client + 0xA4D60`) в функции `D2Game.dll`.

4. **Точная раскладка `D2DamageStrc` под 1.13c (`sizeof == 0x70` = 112 байт = 28 `DWORD`, проверено по `SrvDoFunc[1]` `0x6FCC2D2B`, `SUNITDMG_AllocCombat` `0x6FCFD450`, `SUNITDMG_ExecuteEvents` `0x6FCFDDE0`, `SUNITDMG_ApplyDamage` `0x6FCFE0C0`):**
   - `+0x00`: `DWORD dwHitFlags` (`0x01`=skip phys, `0x02`=skip FillDamage, `0x20`=active/spell, `0x1000`=FriendlyFire bypass hostility check в `0x6FCFE0E2`)
   - `+0x04`: `DWORD dwResultFlags` (младшее слово `WORD`: `0x0001`=`SUCCESSFULHIT`, `0x0002`=`WILLDIE`, `0x2000`=`CRITICALSTRIKE`, `0x4000`=skip hit event)
   - `+0x08`: `int32_t dwPhysDamage` (fixed-point 8.8: `hp << 8`)
   - `+0x0C`: `int32_t dwEnDmgPct`
   - `+0x10`: `int32_t dwFireDamage` (8.8)
   - `+0x14`: `int32_t dwBurnDamage` (8.8)
   - `+0x18`: `int32_t dwBurnLen` (кадры)
   - `+0x1C`: `int32_t dwLtngDamage` (8.8)
   - `+0x20`: `int32_t dwMagDamage` (8.8 — **перед `dwColdDamage`!**)
   - `+0x24`: `int32_t dwColdDamage` (8.8)
   - `+0x28`: `int32_t dwPoisDamage` (8.8)
   - `+0x2C`: `int32_t dwPoisLen` (кадры)
   - `+0x30`: `int32_t dwColdLen` (кадры, `0x6FCFE28C`)
   - `+0x34`: `int32_t dwFrzLen` (кадры — заморозка `Frozen`, `0x6FCFE297`)
   - `+0x38`: `int32_t dwLifeLeech`
   - `+0x3C`: `int32_t dwManaLeech`
   - `+0x40`: `int32_t dwStamLeech`
   - `+0x44`: `int32_t dwStunLen`
   - `+0x48`: `int32_t dwAbsLife`
   - `+0x4C`: `int32_t dwTotalDamage` (8.8, вычисляется `0x6FCFC0B0` и вычитается из `STAT_HITPOINTS` в `0x6FCFE242`)
   - `+0x60`: `DWORD dwHitClass`
   - `+0x64`: `BYTE bHitClassActiveSet`
   - `+0x65`: `BYTE eConvType`
   - `+0x68`: `int32_t dwConvPct`

5. **Точные смещения `Room1` и `UnitAny` для обхода целей в 2D-рейкасте и AoE (проверено по `D2Common #10383` `0x6FD8BA20`, `D2Game` `0x6FC7A373..0x6FC7A40A`, `SUNIT_GetServerUnit` `0x6FD003F6`, `0x6FCFFA90`):**
   - `Room1`:
     - `+0x00`: `Room1** pRoomsNear`
     - `+0x24`: `DWORD dwRoomsNear`
     - `+0x74`: `UnitAny* pUnitFirst`
   - `UnitAny`:
     - `+0x00`: `DWORD dwType` (`0`=Player, `1`=Monster, `2`=Object, `3`=Missile, `4`=Item, `5`=Tile)
     - `+0x04`: `DWORD dwTxtFileNo` (индекс `hcIdx` в `MonStats.txt`, проверено в `D2Common #10255` `0x6FD6A622..0x6FD6A643`)
     - `+0x0C`: `DWORD dwUnitId`
     - `+0x10`: `DWORD dwMode` (`0`=death, `0x0C`=monster dead, `0x11`=player dead)
     - `+0x14`: `MonsterData* pMonsterData` (для `dwType == 1`, проверено в `D2Game` `0x6FC3F78A..0x6FC3F834` и `0x6FC43082..0x6FC430AF`):
       - `+0x16`: `BYTE fFlags` (`0x02`=SuperUnique, `0x04`=Champion, `0x08`=Unique/Boss, `0x10`=Minion; `+0x26`=`WORD wUniqueNo`)
       - `+0x1C`: `BYTE anEnchants[9]` (0-терминированный массив до 9 ID из `MonUMod.txt`)
     - `+0xC4`: `DWORD dwFlags` (`0x10000` / `[+0xC6] & 1` = dead/untargetable)
     - `+0xE4`: `UnitAny* pListNext` (цепочка хеш-таблицы `pGame->pUnitList`, проверено в `0x6FD003FB` — **ВНИМАНИЕ:** в `offsets/D2Structs.h` `+0xE4` ошибочно назван `pRoomNext`!)
     - `+0xE8`: `UnitAny* pRoomNext` (цепочка юнитов внутри `Room1`, проверено в `0x6FC7A3F1`!)

6. **Верифицированные ID из `assets_d2/data/global/excel/` (`Missiles.txt`, `ItemStatCost.txt`, `Skills.txt`):**
   - `Missiles.txt`: `firebolt=58`, `icebolt=59`, `infernoflame1=60`, `fireball=62`, `firewall=69`, `nova=90`, `chainlightning=93`, `glacialspike=96`, `lightningbolt=98`, `frostnova=119`, `blizzard1=159`, `bonewallmaker=207`, `moltenboulder=452`, `arcticblast1=459`.
   - `ItemStatCost.txt`: `hitpoints=6` (`valshift=8`), `maxhp=7` (`valshift=8`), `velocitypercent=67`, `item_fastermovevelocity=96`, `item_fastercastrate=105`.
   - `Skills.txt`: `Fire Bolt=36`, `Charged Bolt=38`, `Ice Bolt=39`, `Inferno=41`, `Frost Nova=44`, `Fire Ball=47`, `Nova=48`, `Lightning=49`, `Chain Lightning=53`, `Teleport=54` (`srvdofunc=27` -> `D2Game + 0x43450` -> `SUNIT_Teleport` `D2Game + 0xE19C0`), `Glacial Spike=55`, `Bone Wall=78`, `Molten Boulder=229`, `Arctic Blast=230`.
