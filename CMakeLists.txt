cmake_minimum_required(VERSION 3.16)

project(MagickaMod LANGUAGES CXX)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

add_library(MagickaMod SHARED
    src/dllmain.cpp
    src/d2/patcher.cpp
    src/core/magicka_core.cpp
    src/core/monster_tactics.cpp
    src/core/upgrades.cpp
    src/shared/net_protocol.cpp
    src/shared/net_transport.cpp
    src/client/input_hook.cpp
    src/client/vfx_renderer.cpp
    src/client/hud_hook.cpp
    src/client/upgrade_ui.cpp
    src/client/vfx_sprites_atlas.cpp
    src/server/game_tick_hook.cpp
    src/server/upgrade_store.cpp
    src/server/spell_world.cpp
    src/server/damage_hook.cpp
    src/server/spell_executor.cpp
)

target_include_directories(MagickaMod PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

set_target_properties(MagickaMod PROPERTIES
    PREFIX ""
    OUTPUT_NAME "MagickaMod"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
)

target_compile_options(MagickaMod PRIVATE
    -std=c++17
    -masm=intel
    -Wall
    -Wextra
)

target_compile_definitions(MagickaMod PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

target_link_options(MagickaMod PRIVATE
    -static
    -static-libgcc
    -static-libstdc++
    -Wl,--enable-stdcall-fixup
    $<$<CONFIG:Release>:-Wl,-s>
)
