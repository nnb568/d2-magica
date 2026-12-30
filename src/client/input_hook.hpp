#pragma once

#include <array>
#include <cstdint>

#include "core/magicka_core.hpp"

namespace magicka::client {

// Snapshot of the scroll-wheel Magick selector (read by the HUD renderer).
struct MagickWheelSnapshot {
    bool visible = false;
    int count = 0;
    int selectedIndex = 0;
    std::uint32_t lastActivityMs = 0;
    std::array<MagickType, 34> items{};
};

MagickWheelSnapshot magick_wheel_snapshot(std::uint32_t now_ms);

// Installs the Win32 window-proc subclass that turns Magicka-style element
// keybinds and mouse casts into ElementQueue/EvaluateSpell calls. Must be
// called from DLL_PROCESS_ATTACH.
void install_input_hook();

// Removes the subclass and stops the HWND polling thread. Safe to call from
// DLL_PROCESS_DETACH (never blocks under the loader lock).
// Pass process_terminating = true from DllMain DLL_PROCESS_DETACH to return
// immediately without joining threads or touching the loader lock.
void uninstall_input_hook(bool process_terminating = false);

// Shared element queue populated by keyboard input and consumed by casts.
ElementQueue& element_queue();

// Thread-safe copy of the element queue for cross-thread readers.
ElementQueue element_queue_snapshot();

// 0..1 progress of the RMB hold-to-charge (saturates after ~1.2 s). Returns 0
// while not charging. Cheap enough to sample every draw frame.
float current_charge_progress();

// Refreshes live cursor aim and charge progress inside the shared
// ClientInputSnapshot. Meant to be called every frame by the HUD hook so
// channeled beams stay aimed and the charge bar keeps filling even when the
// mouse is stationary while RMB is held.
void update_live_input_from_hud();

// Resets transient input state (charging, channeling, magick wheel, target)
// when leaving a game session.
void reset_input_state_on_exit();

} // namespace magicka::client
