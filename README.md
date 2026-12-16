<div align="center">

<img src="https://raw.githubusercontent.com/erluza/MCPE-EV/main/data/images/gui/title.png" width="360" alt="MCPE-EV">

# Minecraft Pocket Edition: Erluza's Version

**A native PlayStation 2 port of Minecraft Pocket Edition 0.6.1, built for the Emotion Engine and Graphics Synthesizer.**

<p align="center">
  <a href="https://github.com/erluza/MCPE-EV/actions/workflows/build.yml"><img alt="Build Status" src="https://shields.io/github/actions/workflow/status/erluza/MCPE-EV/build.yml?branch=main&style=flat&labelColor=111111&logo=github&logoColor=grey"></a>
  <img src="https://shields.io/badge/version-1A-46B884?style=flat&labelColor=111111">
  <a href="LICENSE"><img alt="License: GPL v3" src="https://shields.io/badge/license-GPL%20v3-46B884?style=flat&labelColor=111111"></a>
</p>

</div>

Minecraft Pocket Edition: Erluza's Version (MCPE-EV) brings the classic Pocket Edition experience to the PlayStation 2 with world generation, survival and creative modes, mobs, crafting, furnaces, chests, armor, TNT, the Nether Reactor, skins, audio, and Memory Card/USB saving.

## Features

- PlayStation 2 native port running from `mcpe.elf` + `assets.pak`.
- MCPE 0.6.1-based gameplay with the 0.8.1 feature set.
- Single `assets.pak` container (MCPK v1) for textures, sounds, music, language files, and skin packs.
- Saves on Memory Card (`mc0:`), USB (`mass:`), or host filesystem (`host:`) with a startup save-location prompt.
- DualShock 2 controls using Layout 4 by default, with configurable sensitivity and dead zone.
- 30 FPS Cap enabled by default, plus optional Debug Overlay (off by default).
- Compatible with loose `data/` files as a fallback if `assets.pak` is missing or incomplete.

## Controls

| Button | Action |
| --- | --- |
| Left Stick | Move |
| Right Stick | Look |
| D-Pad | Navigate menus |
| Cross | Jump / Confirm |
| Circle | Drop / Back |
| Square | Crafting |
| Triangle | Inventory |
| L1 / R1 | Previous / Next hotbar slot |
| L2 / R2 | Place / Mine |
| L3 / R3 | Camera mode / Sneak |
| START | Pause / Resume |

## Build

Requirements: [ps2dev](https://github.com/ps2dev/ps2dev) (`PS2DEV`, `PS2SDK`, gsKit), CMake 3.21+, Ninja, and Python 3.

```bash
export PS2DEV=/usr/local/ps2dev
export PS2SDK=$PS2DEV/ps2sdk
export PATH=$PS2DEV/ee/bin:$PS2DEV/ps2sdk/bin:$PS2DEV/bin:$PATH

cmake -B build/ps2-release -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=cmake/ps2_toolchain.cmake \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_MAKE_PROGRAM=ninja \
  -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY \
  -DPLATFORM=PS2

cmake --build build/ps2-release --parallel
```

The build produces:

- `bin/ps2/mcpe.elf` — game executable
- `bin/ps2/assets.pak` — packed game assets

GitHub Actions builds and packages both files automatically for pushes and pull requests.

## Run

Copy `mcpe.elf` and `assets.pak` together into the same folder, for example `mass:/MCPE/` on a USB drive, and launch `mcpe.elf` with wLaunchELF/uLaunchELF.

For PCSX2, set the HostFs root to a folder containing both files, boot `mcpe.elf`, and choose a save location when prompted.

To rebuild `assets.pak` manually:

```bash
python3 scripts/make_pak.py data bin/ps2/assets.pak
```

## Credits & License

Based on the Minecraft Pocket Edition 0.6.1/0.8.1 source port and community work; see the repository history and contributors for details.

This is an unofficial homebrew project, not affiliated with or endorsed by Mojang AB, Microsoft, or Sony. Game assets remain the property of their respective owners. The original port code is licensed under the GNU General Public License v3.0 — see [LICENSE](LICENSE).
