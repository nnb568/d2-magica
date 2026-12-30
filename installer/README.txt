Diablo II: Magicka - Release Quick Start
========================================

Requirements
------------
- Diablo II: Lord of Destruction 1.13c (D2Client.dll 1.0.13.60)
- PlugY 14.03
- Optional: D2GL (OpenGL wrapper) for smoother rendering

Installation
------------
Extract this ZIP to any temporary folder, enter the extracted directory,
then run the installer:

  Windows:       double-click Install.bat
  Linux / Wine:  ./install.sh --game-dir "/path/to/Diablo II"

Two modes are supported:
  - Copy mode (default, recommended): creates a separate "Diablo II - Magicka"
    copy next to your Diablo II 1.13c directory so your vanilla installation
    and saves stay untouched. Re-running over an existing copy updates the mod
    while preserving your user configs and saves.
  - In-place mode: installs directly into your existing Diablo II 1.13c
    directory with an automatic backup (.magicka_backup) and an uninstall
    script (Uninstall_Magicka.bat / uninstall_magicka.sh).

Only the five modified Excel tables (CharStats, Missiles, MonStats, Sounds,
States) are installed, and stale .bin caches are cleared automatically.

Launch the game from the installed game directory:
  Windows:       Play.bat  (or PlugY.exe -3dfx -direct -txt)
  Linux / Wine:  ./play.sh

Controls
--------
- Q / W / E / R / A / S / D / F : select elements (Water, Life, Shield,
  Cold, Lightning, Arcane, Earth, Fire)
- Right Mouse Button           : Force cast (tap) / Charge or channel (hold)
- Shift + Right Mouse Button   : Area cast
- Middle Mouse Button          : Self cast (shield / armor / ward on self)
- Shift + Left Mouse Button    : Weapon cast (imbue your weapon)
- Space                        : cast the selected Magick (mouse wheel cycles
  Magicks)
- V                            : toggle Overcharge
- T / K                        : open the Magicka Grimoire (tabs: Skills,
  Magicks, Arcanum)

Multiplayer (TCP/IP)
--------------------
All players must use the exact same mod version (same ZIP / release tag)
so that spell, status, and HUD packets stay compatible. Host via Diablo II
TCP/IP game and have clients join with the same mod installed.

Uninstall
---------
- Copy mode: simply delete the copied "Diablo II - Magicka" directory (back up
  its save/ folder first if you want to keep characters).
- In-place mode: run the generated Uninstall_Magicka.bat (Windows) or
  ./uninstall_magicka.sh (Linux/Wine) from the game directory.

Manual uninstall fallback:
1. Delete MagickaMod.dll from the game directory.
2. Remove the mod data files (data/global/AnimData.d2, CHARS/,
   excel/{CharStats,Missiles,MonStats,Sounds,States}.txt,
   missiles/magicka/, sfx/magicka/, ui/magicka/).
3. Delete any data/global/excel/*.bin cache files so the game rebuilds
   vanilla tables on next launch.
4. Revert PlugY.ini changes (DllToLoad / Param) if you no longer want the mod.

Disclaimer
----------
This is a non-commercial fan-made mod. No Diablo II executables, MPQ archives,
or standalone game installations are distributed with this release; a legally
owned copy of Diablo II: Lord of Destruction 1.13c is required. Diablo II is
a trademark of Blizzard Entertainment and Magicka is a trademark of Paradox
Interactive / Arrowhead Game Studios. All original game assets and trademarks
remain the property of their respective owners. Use at your own risk.
