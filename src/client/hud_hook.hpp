#pragma once

namespace magicka::client {

// Installs the D2CLIENT_DrawGameUI / D2CLIENT_ExitGame trampoline hooks that
// render the Magicka element queue over the Diablo II HUD. Must be called from
// DLL_PROCESS_ATTACH. If D2Client/D2Gfx/D2Cmp are not loaded yet, a 100 ms
// poll thread retries until they are.
void install_hud_hook();

// Stops the poll thread (without waiting), unloads the element cell file,
// restores both patches and frees the trampolines. Safe to call from
// DLL_PROCESS_DETACH (never blocks under the loader lock).
void uninstall_hud_hook();

} // namespace magicka::client
