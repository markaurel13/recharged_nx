# Recharged NX — Offline 60 FPS Switch Build

[![Nintendo Switch](https://img.shields.io/badge/Nintendo%20Switch-Homebrew%20(Deko3D)-E60012?style=for-the-badge&logo=nintendoswitch&logoColor=white)](docs/SWITCH.md)
[![Offline 60 FPS](https://img.shields.io/badge/Build-Offline%2060%20FPS%20(Stock%20Clocks)-2EA44F?style=for-the-badge)](docs/SWITCH.md)
[![License CC0 1.0](https://img.shields.io/badge/license-CC0%201.0-lightgrey?style=for-the-badge)](LICENSE)

**Mario Strikers Charged natively on Nintendo Switch (Homebrew / CFW).**  
This is a Switch-focused fork of [**previouslevelgames/recharged**](https://github.com/previouslevelgames/recharged) featuring the native **Deko3D** graphics backend and **60 FPS** optimizations by [**markaurel13**](https://github.com/markaurel13).

> [!NOTE]
> **Why this Offline 60 FPS branch exists:**  
> Several of the key performance optimizations that bring the Switch version to **60 FPS at stock clocks** modify shared code used by all platforms (PC, Steam Deck, macOS, Switch). To avoid breaking cross-platform rollback netcode or causing online desyncs before Online is ready to test, those shared optimizations were temporarily removed from the upstream PR in `previouslevelgames/recharged` (where the clean build currently runs around 30–40 FPS until each optimization can be tested one by one in Switch-vs-PC online matches).  
> **This `nx-60fps-custom` branch is an Offline build that keeps all of those 60 FPS Switch optimizations active** so Switch players don't have to wait.

This is **not an emulator**: the game's reconstructed C++ source from [mscharged-decomp](https://github.com/yannicksuter/mscharged-decomp) is compiled natively for `aarch64` (Horizon OS) with a native **Deko3D** backend (`uam` + `SPIRV-Cross`).

<p align="center">
  <img src="docs/images/match.jpg" width="840" alt="Mario starts his Super Ability during a match at Bowser Stadium">
</p>

> [!IMPORTANT]
> **The downloads contain no game files.** You need your own, legally obtained copy of the game as an `.iso`, `.rvz` or `.wbfs` disc image: USA (`R4QE01`, revision 1), Europe (`R4QP01`, revision 1 or 2), Japan (`R4QJ01`) or Korea (`R4QK01`). This project cannot help you obtain one.

## Switch Highlights (`nx-60fps-custom`)

- **Native Deko3D GPU Backend**: Built directly on `libdeko3d`, `uam`, and `SPIRV-Cross` with a pre-warmed persistent SQLite pipeline cache (eliminating shader stutter during matches).
- **60 FPS Performance at Stock Clocks (Offline Build)**:
  - Includes all Switch-tuned optimizations (GX FIFO/display-list fast paths, lock-free frame allocation, shared memory/host metadata caches, DSP/interrupt paths, `-O2`/`-O3` game-code flags, fast THP movie decoding, and multi-core `aarch64` scheduling) — no overclock required.
  - Optional `performance_mode` in `recharged.ini` for smooth 60 FPS in heavy 4-player stadiums.
- **Native Switch Controls & Multiplayer**:
  - Supports Handheld mode (720p), Docked mode (1080p), Pro Controllers, Dual Joy-Cons, and **single horizontal Joy-Cons** for local 4-player multiplayer.
  - Automatically suppresses attached Handheld Joy-Cons when an external controller is connected.
  - **Mega Strike Defence Boost**: Stick pointer speed increases (`1.5x`) automatically while defending Mega Strikes during active matches.
- **Full Game + Extras**: All four regions (`US`, `EU`, `JP`, `KR`), all game modes, optional tweaks, bug fixes, and Dolphin-compatible texture packs.

## Installation (Nintendo Switch)

1. Download the latest `recharged-nx-switch-aarch64.zip` from [**Actions**](https://github.com/markaurel13/recharged_nx/actions) (branch `nx-60fps-custom`) or [Releases](https://github.com/markaurel13/recharged_nx/releases).
2. Unpack the archive to the **root** of your Switch SD card. This creates `/switch/recharged/` with `recharged.nro`.
3. Copy your legally dumped game image (`.rvz`, `.wbfs`, or `.iso`) into **`/switch/recharged/game/`** (FAT32 holds files up to 4 GB, so `.rvz` or `.wbfs` fits on FAT32; `.iso` requires exFAT or a split `.wbfs`/`.wbf1`).
4. Launch **Recharged** from the Homebrew Menu in **title mode** (hold **R** while starting any game from the HOME Menu — Album mode does not have enough RAM).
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

- **Original Project & Nintendo Switch Port**: [**previouslevelgames/recharged**](https://github.com/previouslevelgames/recharged)
- **Deko3D Backend, 60 FPS Switch Optimizations & Custom Offline Build**: [**markaurel13**](https://github.com/markaurel13)
- **Game Decompilation**: [mscharged-decomp](https://github.com/yannicksuter/mscharged-decomp) ([Jasu14](https://github.com/Jasu14), [vZylev](https://github.com/vZylev), [GoldenPalazzo](https://github.com/GoldenPalazzo))
- **Platform & Graphics**: [Aurora](https://github.com/encounter/aurora), [Dawn](https://dawn.googlesource.com/dawn), [devkitPro / libnx / deko3d / uam](https://devkitpro.org/), [SPIRV-Cross](https://github.com/KhronosGroup/SPIRV-Cross), [SDL](https://libsdl.org), [Dear ImGui](https://github.com/ocornut/imgui), [nod](https://github.com/encounter/nod)

## License

Original Recharged code, tools and documentation use [CC0 1.0 Universal](LICENSE). Third-party libraries and dependencies retain their respective licenses; see [LICENSES/README.md](LICENSES/README.md).

Mario Strikers Charged was developed by Next Level Games and published by Nintendo. Recharged is an unofficial fan project, unaffiliated with either company. No game files are included or distributed.
