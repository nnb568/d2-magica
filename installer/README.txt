Diablo II: Magicka - Release Quick Start
========================================

Requirements
------------
- Diablo II: Lord of Destruction 1.13c
- PlugY 14.03
- Optional: D2GL (glide/ddraw wrapper) for smoother rendering

Installation
------------
Extract this ZIP to any temporary folder, then run the installer:

  Windows:       double-click Install.bat
  Linux / Wine:  ./install.sh --game-dir "/path/to/Diablo II"

Two modes are supported:
  - Copy mode (default, recommended): creates a separate "Diablo II - Magicka"
    copy next to your Diablo II 1.13c directory so your vanilla installation
    and saves stay untouched.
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
- Right Mouse Button (hold)    : Force cast (tap) / Channel beam (hold)
- Middle Mouse Button          : Self cast (shield / armor / ward on self)
- Shift + Left Mouse Button    : Weapon cast (imbue your weapon)
- Space                        : cast the selected Magick (Magick wheel)
- V                            : toggle Overcharge
- T / K                        : open the Magicka Grimoire (tabs: Skills,
  Magicks, Arcana)

Multiplayer (TCP/IP)
--------------------
All players must use the exact same mod version (same ZIP / release tag)
so that spell, status and HUD packets stay compatible. Host via Diablo II
TCP/IP game and have clients join with the same mod installed.

Uninstall
---------
1. Delete MagickaMod.dll from the game directory.
2. Remove the mod data folder (data/global/AnimData.d2, CHARS/,
   excel/{CharStats,Missiles,MonStats,Sounds,States}.txt,
   missiles/magicka/, sfx/magicka/, ui/magicka/).
3. Delete any data/global/excel/*.bin cache files so the game rebuilds
   vanilla tables on next launch.
4. Back up and restore your save/ folder if needed, and revert any
   PlugY.ini changes made for -direct -txt if you no longer want the mod.

Disclaimer
----------
Diablo II: Lord of Destruction and all original game assets are the
property of Blizzard Entertainment. This is a non-commercial fan-made mod;
Magicka assets and concepts belong to their respective owners. Use at your
own risk and only with a legally owned copy of the game.
