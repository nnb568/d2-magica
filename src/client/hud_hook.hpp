#pragma once

namespace magicka::client {

// Installs the D2CLIENT_DrawGameUI / D2CLIENT_ExitGame trampoline hooks that
// render the Magicka element queue over the Diablo II HUD. Must be called from
// DLL_PROCESS_ATTACH. If D2Client/D2Gfx/D2Cmp are not loaded yet, a 100 ms
// poll thread retries until they are.
void install_hud_hook();

// Stops the poll thread and restores patches when D2Client is still loaded.
// Pass process_terminating = true from DLL_PROCESS_DETACH to return without
// blocking or touching D2Client memory.
void uninstall_hud_hook(bool process_terminating = false);

} // namespace magicka::client
