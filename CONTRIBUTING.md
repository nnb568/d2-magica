# Contributing to Diablo II: Magicka

Thank you for your interest in contributing to **Diablo II: Magicka**!

## Development Prerequisites

- **Linux / macOS / WSL / MSYS2** with:
  - `g++` (C++17) for running native unit tests
  - 32-bit MinGW-w64 (`g++-mingw-w64-i686`), `cmake`, and `make` for cross-compiling `MagickaMod.dll`
  - `python3` (only if modifying scripts in `tools/`)

## Building & Testing

You do **not** need Diablo II or Magicka 1 game assets just to compile `MagickaMod.dll` and run the unit test suite.

1. **Run the native unit tests (`-O2` and sanitizers):**

   ```bash
   g++ -std=c++17 -O2 -Isrc \
     src/core/magicka_core.cpp \
     src/core/upgrades.cpp \
     src/core/monster_tactics.cpp \
     src/shared/net_protocol.cpp \
     src/tests/test_core.cpp \
     -o /tmp/d2_magicka_test_core && /tmp/d2_magicka_test_core

   g++ -std=c++17 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -Isrc \
     src/core/magicka_core.cpp \
     src/core/upgrades.cpp \
     src/core/monster_tactics.cpp \
     src/shared/net_protocol.cpp \
     src/tests/test_core.cpp \
     -o /tmp/d2_magicka_test_core_san && /tmp/d2_magicka_test_core_san
   ```

2. **Cross-compile the 32-bit Release DLL:**

   ```bash
   cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=cmake/mingw32-toolchain.cmake
   cmake --build build -j"$(nproc)"
   ```

3. **Testing in-game:** drop your compiled `build/MagickaMod.dll` into an existing release installation (installed from [Releases](https://github.com/nnb568/d2-magica/releases/latest)) and check `magicka_mod.log` for initialization or hook messages.

> Note: Compiled game assets (`assets_d2/data/`) are intentionally excluded from Git history. Only commit source code, scripts, and documentation — never copyrighted Diablo II or Magicka binary assets, save files, or personal configs.

## Code & Architecture Guidelines

- **Pure core logic (`src/core/`, `src/shared/net_protocol.*`):** keep free of Windows/Diablo II headers so it compiles and tests natively under Linux and sanitizers.
- **Verified D2 1.13c offsets only:** never guess RVAs, ordinals, or calling conventions. Verify every new symbol against real 1.13c binaries and document it in [`offsets/d2_113c_verified.md`](offsets/d2_113c_verified.md) and [`src/d2/d2_113c.hpp`](src/d2/d2_113c.hpp).
- **Safe hooking & cleanup:** apply code patches exclusively via `src/d2/patcher.cpp`, maintain rollback in `uninstall_*_hook()`, keep trampolines W^X, and avoid Loader-Lock violations in `DllMain`.
- **Multiplayer authority:** keep `C2S` packets strictly intent-based and validate/clamp all incoming client data on the server.
- **Documentation sync:** update [`docs/magicka_spec.md`](docs/magicka_spec.md), [`docs/CODE_INDEX.md`](docs/CODE_INDEX.md), or [`README.md`](README.md) when adding features or changing behavior.

## Pull Requests & Issues

- Use the [Bug Report](https://github.com/nnb568/d2-magica/issues/new?template=bug_report.md) or [Feature Request](https://github.com/nnb568/d2-magica/issues/new?template=feature_request.md) templates for issues.
- For setup help, compatibility questions, or ideas, use [GitHub Discussions](https://github.com/nnb568/d2-magica/discussions).
- Keep pull requests focused and include unit tests for any core combat, progression, or network protocol changes.
