# Recharged NX — Nintendo Switch Edition

[![Nintendo Switch](https://img.shields.io/badge/Nintendo%20Switch-Homebrew%20(Deko3D)-E60012?style=for-the-badge&logo=nintendoswitch&logoColor=white)](docs/SWITCH.md)
[![Author](https://img.shields.io/badge/Switch%20Port%20%26%2060fps-markaurel13-1F1F1F?style=for-the-badge&logo=github)](https://github.com/markaurel13/recharged_nx)
[![License CC0 1.0](https://img.shields.io/badge/license-CC0%201.0-lightgrey?style=for-the-badge)](LICENSE)

**Mario Strikers Charged natively on Nintendo Switch (Homebrew / CFW).**  
Maintained by [**markaurel13**](https://github.com/markaurel13) as a Switch-focused fork of [previouslevelgames/recharged](https://github.com/previouslevelgames/recharged).

This is **not an emulator**: the game's reconstructed C++ source from [mscharged-decomp](https://github.com/yannicksuter/mscharged-decomp) is compiled natively for `aarch64` (Horizon OS) with a custom **Deko3D** graphics backend (`uam` + `SPIRV-Cross`), running at **up to 60 FPS** at stock Nintendo Switch clocks (720p Handheld / 1080p Docked).

<p align="center">
  <img src="docs/images/match.jpg" width="840" alt="Mario starts his Super Ability during a match at Bowser Stadium">
</p>

> [!IMPORTANT]
> **The downloads contain no game files.** You need your own, legally obtained copy of the game as an `.iso`, `.rvz` or `.wbfs` disc image: USA (`R4QE01`, revision 1), Europe (`R4QP01`, revision 1 or 2), Japan (`R4QJ01`) or Korea (`R4QK01`). This project cannot help you obtain one.

## Switch Highlights (`nx-60fps-custom`)

- **Native Deko3D GPU Backend**: Built directly on `libdeko3d`, `uam`, and `SPIRV-Cross` with a pre-warmed persistent SQLite pipeline cache (eliminating shader stutter during matches).
- **60 FPS Performance at Stock Clocks**:
  - Optimized GX FIFO/display-list paths, lock-free frame allocation, fast THP movie decoding, and multi-core `aarch64` scheduling — no overclock required.
  - Optional `performance_mode` in `recharged.ini` for smooth 60 FPS in heavy 4-player stadiums.
- **Native Switch Controls & Multiplayer**:
  - Supports Handheld mode, Docked mode (1080p), Pro Controllers, Dual Joy-Cons, and **single horizontal Joy-Cons** for local 4-player multiplayer.
  - Automatically suppresses attached Handheld Joy-Cons when an external controller is connected.
  - **Mega Strike Defence Boost**: Stick pointer speed increases (`1.5x`) automatically while defending Mega Strikes during active matches.
- **Full Game + Extras**: All four regions (`US`, `EU`, `JP`, `KR`), all game modes, optional tweaks, bug fixes, and Dolphin-compatible texture packs.

## Installation (Nintendo Switch)

1. Download the latest `recharged-nx-switch-aarch64.zip` from the [**Actions**](https://github.com/markaurel13/recharged_nx/actions) artifacts (from branch `nx-60fps-custom`) or [Releases](https://github.com/markaurel13/recharged_nx/releases).
2. Extract the archive to your Switch SD card (`/switch/recharged/`).
3. Place your legally dumped game image (`.iso`, `.rvz`, or `.wbfs`) into `/switch/recharged/` (or configure the path in `recharged.ini`).
4. Launch **Recharged** via hbmenu (title override recommended for full RAM access, or use the forwarder).
5. See the full [Nintendo Switch guide](docs/SWITCH.md) for controls, `recharged.ini` options, and troubleshooting.

> [!TIP]
> Press **`L + R + D-Pad Down`** in-game to toggle the live Switch FPS / performance overlay.

## Documentation

| Switch & Playing | Technical |
| --- | --- |
| [Nintendo Switch guide](docs/SWITCH.md) | [Architecture](docs/ARCHITECTURE.md) |
| [Features and controls](docs/FEATURES.md) | [Building from source](docs/BUILDING.md) |
| [Settings (`recharged.ini`)](docs/SETTINGS.md) | [Dependencies](extern/README.md) |
| [Troubleshooting](docs/TROUBLESHOOTING.md) | [Licenses](LICENSES/README.md) |

## Credits

- **Nintendo Switch Port, Deko3D Backend & 60 FPS Optimizations**: [**markaurel13**](https://github.com/markaurel13)
- **Upstream Recharged**: [previouslevelgames/recharged](https://github.com/previouslevelgames/recharged)
- **Game Decompilation**: [mscharged-decomp](https://github.com/yannicksuter/mscharged-decomp) ([Jasu14](https://github.com/Jasu14), [vZylev](https://github.com/vZylev), [GoldenPalazzo](https://github.com/GoldenPalazzo))
- **Platform & Graphics**: [Aurora](https://github.com/encounter/aurora), [Dawn](https://dawn.googlesource.com/dawn), [devkitPro / libnx / deko3d / uam](https://devkitpro.org/), [SPIRV-Cross](https://github.com/KhronosGroup/SPIRV-Cross), [SDL](https://libsdl.org), [Dear ImGui](https://github.com/ocornut/imgui), [nod](https://github.com/encounter/nod)

## License

Original Recharged code, tools and documentation use [CC0 1.0 Universal](LICENSE). Third-party libraries and dependencies retain their respective licenses; see [LICENSES/README.md](LICENSES/README.md).

Mario Strikers Charged was developed by Next Level Games and published by Nintendo. Recharged NX is an unofficial fan project, unaffiliated with either company. No game files are included or distributed.
