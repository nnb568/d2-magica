#pragma once

#include <windows.h>

namespace d2::v113c {
struct Modules;
}

namespace magicka::client::upgrade_ui {

bool is_open() noexcept;
void set_open(bool open) noexcept;
void toggle_open() noexcept;
bool contains_point(int mouse_x, int mouse_y) noexcept;
bool handle_keydown(WPARAM vk) noexcept;
bool handle_mouse(UINT msg, int mouse_x, int mouse_y) noexcept;
void draw_skill_tree(const d2::v113c::Modules& modules) noexcept;
void unload_sprites(const char* reason) noexcept;

// Kept for the existing HUD hook call site; panel state and geometry are native.
void draw(const d2::v113c::Modules& modules, unsigned screen_w,
          unsigned screen_h, void* elements_cell) noexcept;

} // namespace magicka::client::upgrade_ui
