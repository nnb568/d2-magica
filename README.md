<div align="center">

![Diablo II: Magicka Banner](docs/media/banner.jpg)

# Diablo II: Magicka

**Magicka 1's spellcasting combat system ported to Diablo II: Lord of Destruction 1.13c.**

[![CI](https://img.shields.io/github/actions/workflow/status/nnb568/d2-magica/ci.yml?branch=main&label=CI&style=flat-square)](https://github.com/nnb568/d2-magica/actions/workflows/ci.yml)
[![Latest Release](https://img.shields.io/github/v/release/nnb568/d2-magica?include_prereleases&label=Release&color=b8860b&style=flat-square)](https://github.com/nnb568/d2-magica/releases)
![Diablo II LoD 1.13c](https://img.shields.io/badge/Diablo%20II-LoD%201.13c-8b0000?style=flat-square)
![Platform](https://img.shields.io/badge/Platform-Windows%20%7C%20Linux%20(Wine)-2b5b84?style=flat-square)
![Multiplayer](https://img.shields.io/badge/Multiplayer-1%E2%80%938p%20TCP%2FIP-4b3b8f?style=flat-square)
[![License](https://img.shields.io/badge/License-MIT-2ea043?style=flat-square)](LICENSE)

[Gameplay & Screenshots](#gameplay--screenshots) · [Features](#features) · [Controls](#controls) · [Compatibility](#compatibility--recommended-stack) · [Installation](#installation) · [Multiplayer](#multiplayer-tcpip--lan) · [FAQ](#troubleshooting--faq) · [Building from Source](#building-from-source)

</div>

---

**Diablo II: Magicka** is a 32-bit C++ DLL mod for **Diablo II: Lord of Destruction 1.13c**. Combine elements into custom spells, cast them as beams, projectiles, shields, armors, wards, or weapon imbuements, and fight solo or with up to 8 players in native TCP/IP multiplayer.

> Design and engineering documentation is available in [`docs/`](docs/) — see [Documentation](#documentation).

> [!WARNING]
> **Very Early Prototype:** This mod is in a super early experimental stage. It has **not** been tested beyond the first couple of locations — and honestly, it hasn't been thoroughly tested even there. Expect bugs, crashes, balance issues, and rough edges. Use **Copy mode** (default) and back up your `save/` folder before trying it.

> [!NOTE]
> **AI-Assisted ("Vibe-Coded") Project:** The codebase, asset pipeline scripts, installers, documentation, and repository artwork were largely written with AI coding agents under human direction, playtesting, and iterative review. All Diablo II 1.13c offsets are verified against real binaries ([`offsets/d2_113c_verified.md`](offsets/d2_113c_verified.md)) and core logic is covered by 157 automated unit tests in CI.

## Gameplay & Screenshots

https://github.com/user-attachments/assets/b07bba7c-2aff-4f63-a412-863d3d63ccd6

<sub><b>33s gameplay highlight (720p with sound):</b> Arcane+Fire Mines, Fire Spray &amp; Area Nova, Shield Barrier beam reflection, <code>WET</code> + Lightning self-shock, Self-Heal, Charged Earth Boulder, Wards, Haste afterimage trail, Chain Lightning, and Arcane+Lightning / Arcane+Fire beams.</sub>

<table>
  <tr>
    <td width="50%" align="center">
      <img src="docs/media/screenshot_grimoire.jpg" alt="Magicka Grimoire UI and Ice-Fire Mines" />
      <br />
      <sub><b>Magicka Grimoire &amp; Elemental Mines</b> — Native D2 skill tree replacement with 3D Stone Armor and Ice/Fire barrier mines</sub>
    </td>
    <td width="50%" align="center">
      <img src="docs/media/screenshot_beam_reflect.jpg" alt="Arcane-Fire Beam reflecting off a Shield Barrier" />
      <br />
      <sub><b>Shield Barrier &amp; Beam Reflection</b> — Reflecting an Arcane+Fire beam off a placed Shield wall</sub>
    </td>
  </tr>
  <tr>
    <td width="50%" align="center">
      <img src="docs/media/screenshot_fire_nova.jpg" alt="Area Fire Nova and 3D Stone Armor" />
      <br />
      <sub><b>Area Fire Nova &amp; 3D Stone Armor</b> — 5-element Fire Area blast in Cold Plains with active Stone Armor</sub>
    </td>
    <td width="50%" align="center">
      <img src="docs/media/screenshot_grease_fire.jpg" alt="Burning Grease fire patch and status effects" />
      <br />
      <sub><b>Burning Grease &amp; Statuses</b> — Classic D2 fire sprites on ignited Grease, <code>BURN</code> status, and Magick bar</sub>
    </td>
  </tr>
</table>

## Features

- **8 Elements, 5-Slot Spell Queue** — Water (`Q`), Life (`W`), Shield (`E`), Cold (`R`), Lightning (`A`), Arcane (`S`), Earth (`D`), Fire (`F`). Elements fuse into Steam and Ice, and opposite elements annihilate each other.
- **4 Cast Modes** — Force (RMB, tap or hold to charge/channel), Area (Shift+RMB), Self (MMB), and Weapon Imbue (Shift+LMB). Also includes element shields, 3D Stone/Ice armor, wards, mines, walls with native D2 `Room1->Coll` pathfinding collision, and beams.
- **14 Playable Magicks** — Cast with `Space` + mouse wheel. Includes a native Grimoire upgrade UI (`T`/`K`) with three tabs: Skills, Magicks, and Arcanum. Supports Overcharge (`V`), Mana Shield, and per-character sidecar saves.
- **Elemental Statuses & Tactical Monsters** — Wet, Cold, Frozen (with 3D crystal visuals), Burning (D2 fire sprites on burning Grease), Poisoned, and Greased. Monsters react tactically: Undead invert Life/Arcane, Elites use wards, and enemies display a 4-tier granite Stone Bastion (S/M/L/XL).
- **Native 1–8 Player Multiplayer** — TCP/IP and LAN play over D2Net packets with no extra ports, compatible with PlugY 14.03, and with town Friendly Fire protection.
- **Custom Assets** — Converted Magicka Wizard sprites, VFX atlases, and sound effects. D2GL compatible.

## Controls

| Input | Action |
| :--- | :--- |
| `Q` `W` `E` `R` `A` `S` `D` `F` | Select elements (Water, Life, Shield, Cold, Lightning, Arcane, Earth, Fire) |
| Right Mouse Button | Force cast — tap to cast, hold to charge / channel |
| Shift + Right Mouse Button | Area cast |
| Middle Mouse Button | Self cast (shield / armor / ward on self) |
| Shift + Left Mouse Button | Weapon Imbue cast |
| `Space` | Cast the selected Magick (mouse wheel cycles Magicks) |
| `V` | Toggle Overcharge |
| `T` / `K` | Open the Magicka Grimoire (Skills, Magicks, Arcanum) |

## Compatibility & Recommended Stack

| Component | Status | Notes |
| :--- | :--- | :--- |
| **Diablo II: LoD 1.13c** | Required | `D2Client.dll` version `1.0.13.60` |
| [**PlugY 14.03**](https://github.com/haxifix/PlugY/releases) | Required | Loads `MagickaMod.dll` via `PlugY.ini` `DllToLoad=` |
| [**D2GL**](https://github.com/bayaraa/d2gl) | Tested & Recommended | OpenGL renderer, shaders, 60+ FPS; includes `0xAC` dark-panel fix |
| [**D2FPS**](https://github.com/Jarcho/d2-rs) / [**SGD2FreeRes**](https://github.com/mir-diablo-ii-tools/SlashGaming-Diablo-II-Free-Resolution) | Tested & Supported | High FPS and widescreen HUD/Grimoire layout |
| [**D2DX**](https://github.com/bolrog/d2dx) | Untested | Uses standard D2gfx/D2Win calls — should work, feedback welcome |

## Installation

**Prerequisite:** Make sure you have **Diablo II: LoD 1.13c** with [**PlugY 14.03**](https://github.com/haxifix/PlugY/releases) installed in your game directory (the installer checks for `PlugY.exe` / `PlugY.ini` and guides you if it is missing).

Download the latest `d2-magica-vX.Y.Z.zip` from the [**Releases** page](https://github.com/nnb568/d2-magica/releases/latest).

The archive includes installer scripts and supports two installation modes:

- **Copy mode (default, recommended)** — installs the mod into a separate game copy, leaving your base Diablo II installation untouched. Re-running over an existing copy updates the mod while preserving your user configs and saves.
- **In-Place mode** — installs directly into your existing Diablo II folder with an automatic backup (`.magicka_backup`) and an uninstall script (`Uninstall_Magicka.bat` / `uninstall_magicka.sh`) to restore the original state.

### Windows

Extract the ZIP, open the extracted `d2-magica-vX.Y.Z` folder, and double-click `Install.bat`.

### Linux / Wine / Steam Deck

Extract the ZIP, enter the extracted directory, and run the installer:

```bash
cd d2-magica-vX.Y.Z
./install.sh --game-dir "/path/to/Diablo II"
```

After installation, launch the game from the installed directory with `Play.bat` on Windows or `./play.sh` on Linux/Wine.

## Multiplayer (TCP/IP & LAN)

1. All players must install the **same mod version** (same release archive/tag).
2. The host starts a Diablo II **TCP/IP** game and shares the host address.
3. Other players join the TCP/IP game with the same mod installed.

Spell traffic uses native D2Net packets (`0x66` / `0xAE`), so no extra ports are required and it coexists cleanly with PlugY 14.03. Up to 8 players per game are supported, with Friendly Fire protection in town.

## Troubleshooting / FAQ

<details>
<summary><b>How do I verify my Diablo II is version 1.13c?</b></summary>

Right-click `D2Client.dll` → **Properties** → **Details** → File version should be **`1.0.13.60`**.
</details>

<details>
<summary><b>Spells or patched tables did not load</b></summary>

Make sure `Param=-direct -txt` is present under `[LAUNCHING]` in `PlugY.ini` (and `DllToLoad=MagickaMod.dll` under `[GENERAL]`), and delete any stale `data/global/excel/*.bin` cache files so the patched Excel tables are regenerated.
</details>

<details>
<summary><b>Where is Grimoire progression stored?</b></summary>

In `save/<CharName>.magicka.json`, next to the character's `.d2s` file.
</details>

<details>
<summary><b>Windows Defender flags MagickaMod.dll as a false positive</b></summary>

`MagickaMod.dll` is an open-source MinGW 32-bit DLL. Verify the download against the attached `.sha256` file, or build the DLL yourself via GitHub Actions CI / the build steps below.
</details>

<details>
<summary><b>The game crashes or the mod does not initialize</b></summary>

Check `magicka_mod.log` next to `Game.exe` / `PlugY.exe` for hook and asset errors, and attach it to a [bug report](https://github.com/nnb568/d2-magica/issues/new/choose).
</details>

## Building from Source

Requires MinGW-w64 32-bit (`g++-mingw-w64-i686`), CMake, and Make on Linux (or MSYS2/MinGW on Windows).

Steps **1** and **2** work directly from a fresh `git clone` and produce `build/MagickaMod.dll`, which you can drop straight into an already installed release directory to test code changes.

**1. Cross-compile the 32-bit Release DLL:**

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=cmake/mingw32-toolchain.cmake
cmake --build build -j"$(nproc)"
```

**2. Run the native unit tests (157 tests, no Wine or D2 required):**

```bash
g++ -std=c++17 -O2 -Isrc \
  src/core/magicka_core.cpp \
  src/core/upgrades.cpp \
  src/core/monster_tactics.cpp \
  src/shared/net_protocol.cpp \
  src/tests/test_core.cpp \
  -o /tmp/d2_magicka_test_core
/tmp/d2_magicka_test_core
```

**3. Package a full standalone release archive (requires local assets):**

Compiled mod assets (`assets_d2/data/`) are intentionally excluded from Git history. To run the release packager, first populate `assets_d2/data/` either from an existing release ZIP or by running the asset pipeline scripts in `tools/` against legally owned copies of Diablo II 1.13c and Magicka 1:

```bash
scripts/package_release.sh --version v0.1.2
```

This runs the unit tests, builds `build/MagickaMod.dll`, and creates `dist/d2-magica-v0.1.2.zip` along with its `.sha256` checksum.

## Documentation & Contributing

Design and engineering docs live in [`docs/`](docs/) and [`offsets/`](offsets/):

- [`docs/magicka_spec.md`](docs/magicka_spec.md) — specification index, `src/` mapping, and implementation status
- [`docs/CHANGELOG_STATE.md`](docs/CHANGELOG_STATE.md) — recent session summaries, open audit items, and known issues
- [`docs/CODE_INDEX.md`](docs/CODE_INDEX.md) — section and function index with line numbers for large C++ files
- [`docs/spec/`](docs/spec/) — detailed element, spell, status, Magick, VFX, and progression specs
- [`offsets/d2_113c_verified.md`](offsets/d2_113c_verified.md) — verified Diablo II 1.13c offsets, ordinals, and structure layouts
- [`CONTRIBUTING.md`](CONTRIBUTING.md) — build, test, and pull request guidelines
- [`SECURITY.md`](SECURITY.md) — reporting security issues

## Credits & Acknowledgments

- **Diablo II Modding Community / Phrozen Keep** — decades of 1.13c reverse-engineering documentation and classic reference headers (`offsets/D2Ptrs.h` / `offsets/D2Structs.h`, including offset macros adapted from `lord2800`).
- [**PlugY**](https://github.com/haxifix/PlugY) (Yohann / haxifix) — DLL loading and QoL foundation for 1.13c.
- [**D2GL**](https://github.com/bayaraa/d2gl) (bayaraa) — modern OpenGL renderer for Diablo II.

## Legal / Fan-Mod Disclaimer

This is a non-commercial fan project. No Diablo II executables, MPQ archives, or standalone game installations are distributed in this repository or its releases — a legally owned copy of **Diablo II: Lord of Destruction 1.13c** is required to run the mod.

The Git repository contains only C++ source code, build/asset tooling, and documentation; release packages contain the compiled mod DLL, patched mod data tables, and converted fan-mod assets.

Diablo II is a trademark of Blizzard Entertainment. Magicka is a trademark of Paradox Interactive / Arrowhead Game Studios. All original game assets and trademarks remain the property of their respective owners.

## License

The C++ source code, build scripts, and tooling authored in this repository are licensed under the [MIT License](LICENSE).
