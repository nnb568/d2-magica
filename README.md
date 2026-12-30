<div align="center">

![Diablo II: Magicka Banner](docs/media/banner.jpg)

<img src="docs/media/logo.png" width="88" alt="Diablo II: Magicka logo">

# Diablo II: Magicka

**Magicka 1's spellcasting combat system ported to Diablo II: Lord of Destruction 1.13c.**

[![CI](https://github.com/nnb568/d2-magica/actions/workflows/ci.yml/badge.svg)](https://github.com/nnb568/d2-magica/actions/workflows/ci.yml)
[![Latest Release](https://img.shields.io/github/v/release/nnb568/d2-magica?include_prereleases&label=Release&color=b8860b&style=flat-square)](https://github.com/nnb568/d2-magica/releases)
![Diablo II LoD 1.13c](https://img.shields.io/badge/Diablo%20II-LoD%201.13c-8b0000?style=flat-square)
![Platform](https://img.shields.io/badge/Platform-Windows%20%7C%20Linux%20(Wine)-2b5b84?style=flat-square)
![Multiplayer](https://img.shields.io/badge/Multiplayer-1%E2%80%938p%20TCP%2FIP-4b3b8f?style=flat-square)
[![License](https://img.shields.io/badge/License-MIT-2ea043?style=flat-square)](LICENSE)

[Features](#features) · [Controls](#controls) · [Compatibility](#compatibility--recommended-stack) · [Installation](#installation) · [Multiplayer](#multiplayer-tcpip--lan) · [FAQ](#troubleshooting--faq) · [Building from Source](#building-from-source)

</div>

---

**Diablo II: Magicka** is a 32-bit C++ DLL mod for **Diablo II: Lord of Destruction 1.13c**. Combine elements into custom spells, cast them as beams, projectiles, shields, armors, wards, or weapon imbuements, and fight solo or with up to 8 players in native TCP/IP multiplayer.

> Design and engineering documentation is available in [`docs/`](docs/) — see [Documentation](#documentation).

> [!NOTE]
> **AI-Assisted ("Vibe-Coded") Project:** The codebase, asset pipeline scripts, installers, documentation, and repository artwork were largely written with AI coding agents under human direction, playtesting, and iterative review. All Diablo II 1.13c offsets are verified against real binaries ([`offsets/d2_113c_verified.md`](offsets/d2_113c_verified.md)) and core logic is covered by 151 automated unit tests in CI — still, expect quirks, use **Copy mode** (default), and keep backups of your `save/` folder.

## Features

- **8 Elements, 5-Slot Spell Queue** — Water (`Q`), Life (`W`), Shield (`E`), Cold (`R`), Lightning (`A`), Arcane (`S`), Earth (`D`), Fire (`F`). Elements fuse into Steam and Ice, and opposite elements annihilate each other.
- **4 Cast Modes** — Force (RMB, tap or hold to charge/channel), Area (Shift+RMB), Self (MMB), and Weapon Imbue (Shift+LMB). Also includes element shields, 3D Stone/Ice armor, wards, mines, walls with native D2 `Room1->Coll` pathfinding collision, and beams.
- **14 Playable Magicks** — Cast with `Space` + mouse wheel. Includes a native Grimoire upgrade UI (`T`/`K`) with three tabs: Skills, Magicks, and Arcanum. Supports Overcharge (`V`), Mana Shield, and per-character sidecar saves.
- **Elemental Statuses & Tactical Monsters** — Wet, Cold, Frozen (with 3D crystal visuals), Burning (D2 fire sprites on burning Grease), Poisoned, and Greased. Monsters react tactically: Undead invert Life/Arcane, Elites use wards, and enemies display a 4-tier granite Stone Bastion (S/M/L/XL).
- **Native 1–8 Player Multiplayer** — TCP/IP and LAN play over D2Net packets with no extra ports, compatible with PlugY 14.03, and with town Friendly Fire protection.
- **Custom Assets** — Original Magicka Wizard sprites, VFX atlases, and sounds. D2GL compatible.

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
| **D2FPS / SGD2FreeRes** | Tested & Supported | High FPS and widescreen HUD/Grimoire layout |
| [**D2DX**](https://github.com/bolrog/d2dx) | Untested | Uses standard D2gfx/D2Win calls — should work, feedback welcome |

## Installation

Download the latest `d2-magica-vX.Y.Z.zip` from the [**Releases** page](https://github.com/nnb568/d2-magica/releases/latest).

The archive includes installer scripts and supports two installation modes:

- **Copy mode (default, recommended)** — installs the mod into a separate game copy, leaving your base Diablo II installation untouched.
- **In-Place mode** — installs directly into your existing Diablo II folder with an automatic backup and an uninstall script to restore the original state.

### Windows

Extract the ZIP and double-click `Install.bat`.

### Linux / Wine / Steam Deck

Extract the ZIP and run:

```bash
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

Make sure `-direct -txt` is present on the PlugY launch line in `PlugY.ini`, and delete any stale `data/global/excel/*.bin` cache files so the patched Excel tables are regenerated.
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

Check `magicka_mod.log` next to `Game.exe` / `PlugY.exe` for hook and asset errors, and attach it to a [bug report](../../issues/new).
</details>

## Building from Source

Requires MinGW-w64 32-bit (`g++-mingw-w64-i686`), CMake, and Make on Linux (or use MSYS2/MinGW on Windows).

**1. Cross-compile the 32-bit DLL:**

```bash
cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=cmake/mingw32-toolchain.cmake
cmake --build build -j"$(nproc)"
```

**2. Run the native unit tests (151 tests, no Wine or D2 required):**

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

**3. Package a release archive:**

```bash
scripts/package_release.sh --version v0.1.0
```

This builds `build/MagickaMod.dll`, runs the tests, and creates `dist/d2-magica-v0.1.0.zip` along with its `.sha256` checksum.

## Documentation

Design and engineering docs live in [`docs/`](docs/) and [`offsets/`](offsets/):

- [`docs/magicka_spec.md`](docs/magicka_spec.md) — specification index, `src/` mapping, and implementation status
- [`docs/CHANGELOG_STATE.md`](docs/CHANGELOG_STATE.md) — recent session summaries, open audit items, and known issues
- [`docs/CODE_INDEX.md`](docs/CODE_INDEX.md) — section and function index with line numbers for large C++ files
- [`docs/spec/`](docs/spec/) — detailed element, spell, status, Magick, VFX, and progression specs
- [`offsets/d2_113c_verified.md`](offsets/d2_113c_verified.md) — verified Diablo II 1.13c offsets, ordinals, and structure layouts

## Legal / Fan-Mod Disclaimer

This is a non-commercial fan project. No Diablo II base game files are distributed in this repository. A legally owned copy of Diablo II: Lord of Destruction 1.13c is required to run the mod.

Diablo II is a trademark of Blizzard Entertainment. Magicka is a trademark of Paradox Interactive / Arrowhead Game Studios. All original game assets and trademarks remain the property of their respective owners.

## License

The C++ source code, build scripts, and tooling in this repository are licensed under the [MIT License](LICENSE).
