#pragma once

#ifndef MAGICKA_SERVER_DAMAGE_HOOK_HPP
#define MAGICKA_SERVER_DAMAGE_HOOK_HPP

namespace magicka::server {

// Hooks D2Game's SunitDmgApplyDamage (D2Game + 0xDE0C0) so incoming damage can
// be filtered through magicka::server::world::filter_incoming_damage()
// (Personal Shield, Stone/Ice Armor, Elemental Wards, Wet/Frozen/Greased).
void install_damage_hook();

// Re-installs onto a reloaded D2Game.dll (safe to call every tick; fast-paths
// via an atomic base check when already hooked).
void ensure_damage_hook_installed();

// Restores the original prologue, frees the trampoline and stops the loader.
void uninstall_damage_hook();

} // namespace magicka::server

#endif // MAGICKA_SERVER_DAMAGE_HOOK_HPP
