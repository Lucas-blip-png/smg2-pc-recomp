# Galaxy Recomp

[![License: GPL-3.0-or-later](https://img.shields.io/badge/license-GPL--3.0--or--later-blue)](LICENSE)
[![Content guard](https://github.com/Lucas-blip-png/smg2-pc-recomp/actions/workflows/content-guard.yml/badge.svg?branch=galaxy)](https://github.com/Lucas-blip-png/smg2-pc-recomp/actions/workflows/content-guard.yml)
[![Stars](https://img.shields.io/github/stars/Lucas-blip-png/smg2-pc-recomp?style=flat)](https://github.com/Lucas-blip-png/smg2-pc-recomp/stargazers)
[![Help wanted](https://img.shields.io/github/issues/Lucas-blip-png/smg2-pc-recomp/help%20wanted?label=help%20wanted)](https://github.com/Lucas-blip-png/smg2-pc-recomp/issues?q=is%3Aopen+label%3A%22help+wanted%22)
[![Discussions](https://img.shields.io/github/discussions/Lucas-blip-png/smg2-pc-recomp)](https://github.com/Lucas-blip-png/smg2-pc-recomp/discussions)
[![Ko-fi](https://img.shields.io/badge/Ko--fi-support%20the%20work-ff5e5b?logo=ko-fi&logoColor=white)](https://ko-fi.com/lucasblippng)
[![GitHub Sponsors](https://img.shields.io/badge/GitHub%20Sponsors-support-ea4aaa?logo=githubsponsors&logoColor=white)](https://github.com/sponsors/Lucas-blip-png)
[![Discord](https://img.shields.io/badge/Discord-join-5865F2?logo=discord&logoColor=white)](https://discord.gg/kCkDsqu37y)

**Galaxy Recomp** is a static recompilation of *Super Mario Galaxy 2* (the Nintendo Switch release) into a native PC
application for Windows and Linux. There is no emulator at run time: the game's ARM64 code is translated to C ahead of
time and compiled into one executable, and its Vulkan calls go straight to your PC's Vulkan driver. It is built on
[DKB Recomp](https://github.com/Lucas-blip-png/dkb-pc-recomp), which grew out of
[TotK Recomp](https://github.com/valentderah/totk-pc-recomp).

> [!IMPORTANT]
> **No game files are included, and none ever will be.** You need your own copy of the game, dumped from your own
> console. Instructions for obtaining those files will not be provided. The game itself will never be downloadable:
> everyone builds it from their own dump.

## Status

**Playable into the first galaxy; the current release is
[0.1.4](https://github.com/Lucas-blip-png/smg2-pc-recomp/releases/latest), which fixes the game's start on Linux, Wayland included, and its install through RecompLauncher, and commits about 2.7 GB less memory.** From the title screen through the new-file menus and the storybook prologue (its 2D and 3D
parts) into Sky Station Galaxy, played full screen. On a Ryzen 7 5700X with an RTX 5060 Ti: 60.0 fps mean over each
minute, 1% low 52 to 56, 0 Vulkan validation errors. What works:

- The CPU: `main`, `sdk` and `subsdk2` of update 1.3.1 (46,564 + 39,761 + 58 functions) lifted by DKB Recomp's
  lifter, unchanged.
- The OS: DKB Recomp's Horizon host, with the 2.8 GB bss, the services the game asks for and 42 spin-wait gates for
  loops that poll another thread's writes.
- The GPU: each of the game's 99 `vk*` imports forwarded to the host's Vulkan loader, the game's swapchain made
  virtual and drawn into the window.
- Sound through `nn::audio` AudioOut, saves, keyboard and controller input, and the Wii pointer (hold R; the mouse
  moves it when no controller gyro is there).
- The in-game menu (F1) and the performance overlay.
- The installer builds the game from your ExeFS and RomFS folders in about two minutes; the Linux packages build and
  pass their self-test in CI.

The game installs through RecompLauncher too (since 0.1.3). Next is the rest of the game played by hand (only the
first galaxy has been played here), the reports from AMD cards and SteamOS, and a Linux run of our own. The
[roadmap](https://github.com/Lucas-blip-png/smg2-pc-recomp/issues/4) tracks it, and
[docs/galaxy-plan.md](docs/galaxy-plan.md) has the plan and the findings with numbers.

## How it works

```mermaid
flowchart LR
    subgraph offline["At build time, on your PC"]
        exefs["Your dump: main + sdk + subsdk2<br/>(ARM64)"] --> lifter["Lifter<br/>recomp/"] --> c["C code"] --> clang["Clang"] --> exe["galaxy.exe"]
    end
    subgraph runtime["At run time"]
        exe --> host["Horizon host<br/>threads, files, audio, input"]
        exe --> hagi["Hagi, the game's Wii layer<br/>(statified Wii code, GX, DSP)"] --> vk["Your Vulkan driver<br/>runtime/vk_guest.c"]
    end
```

The game's code is native ARM64: Nintendo converted the Wii code to native code when they built the Switch release,
and Hagi, the Wii hardware layer around it, draws with Vulkan and ships its shaders as SPIR-V. So where DKB Recomp
implements a whole graphics API, Galaxy Recomp forwards the game's own Vulkan calls to the host driver and fixes what
the Switch's driver let through. The longer version is in [docs/galaxy-plan.md](docs/galaxy-plan.md), "What the game
is", and [docs/architecture.md](docs/architecture.md) (shared with DKB Recomp and TotK Recomp).

## How to help

Each open problem is a separate, well-bounded job with its own issue. Pick one, say in the issue that you are on it,
and keep each pull request to one topic. Issues labelled
[`in progress`](https://github.com/Lucas-blip-png/smg2-pc-recomp/issues?q=is%3Aopen+label%3A%22in+progress%22) are
already taken, and the top of the [roadmap](https://github.com/Lucas-blip-png/smg2-pc-recomp/issues/4) says what is
being worked on right now.

**Code** ([help wanted](https://github.com/Lucas-blip-png/smg2-pc-recomp/issues?q=is%3Aopen+label%3A%22help+wanted%22)):
the open items of the roadmap, from the Vulkan validation errors to the Wii pointer on a controller. People who know
Dolphin, Hagi or GX are especially welcome.

Before you open a pull request, read [CONTRIBUTING.md](CONTRIBUTING.md). Its hard rule: nothing that came out of the
game goes into the repository, not in commits, issues or pull requests. Run `python tools/check_content.py --staged`
before committing; CI runs the same check. Questions go to
[Discussions](https://github.com/Lucas-blip-png/smg2-pc-recomp/discussions) or the
[Discord server](https://discord.gg/kCkDsqu37y) (#smg2-help, #smg2-bugs, #smg2-development, and #brasil in Portuguese). Everyone taking part
follows the [code of conduct](CODE_OF_CONDUCT.md).

## Support the project

If you want to support the work without writing code, tips go to
[ko-fi.com/lucasblippng](https://ko-fi.com/lucasblippng) or [GitHub Sponsors](https://github.com/sponsors/Lucas-blip-png),
once or monthly. The current goal, US$20 a month, pays for the Claude Pro plan used for reviews, tests and much of the
code; its progress bar is on both pages. A tip pays for time on the project; it buys no game files, builds or early
access, and everything stays open source here.

Help that costs nothing counts as much: star the repository and share it with people who know Vulkan, the Wii or the
Switch.

## Building from source

The toolchain is DKB Recomp's ([docs/building.md](docs/building.md)): MSYS2 UCRT64 Clang, Ninja and Python 3.12. With
the ExeFS of update 1.3.1 and the RomFS (base merged with the update) from your own dump:

```
.venv\Scripts\python recomp\gen.py --exefs <exefs> --out generated\smg2v131 --modules main,subsdk2,sdk --patches recomp\patches-smg2v131.txt
.venv\Scripts\python tools\build_game.py --version smg2v131 --expected tools\data\expected-smg2v131.json --exefs <exefs> --romfs <romfs>
```

Everything the build writes stays under `build\` and `generated\`, which git ignores. The release zip carries the
installer (`Galaxy-Setup.exe`), which runs these steps for you.

## FAQ

**Can I play it?** As a tester: the prologue and the start of Sky Station Galaxy play; the rest of the game is
untested. Follow the [roadmap](https://github.com/Lucas-blip-png/smg2-pc-recomp/issues/4).

**Is there a download?** The [latest release](https://github.com/Lucas-blip-png/smg2-pc-recomp/releases/latest)
carries the installer, never the game: the executable is made from the game's own code, so everyone builds it from
their own dump.

**Which version of the game?** The Nintendo Switch release (title 0100FD8022DAA000), with update 1.3.1. Other
versions are refused by their hashes ([tools/data/expected-smg2v131.json](tools/data/expected-smg2v131.json)).

**Linux?** As a preview: RecompLauncher installs the AppImage, and players' reports led to 0.1.1 (the start) and
0.1.2 (the first frame on Wayland). The packages build and pass their self-test in CI; the game has not been played
on Linux here yet.

**Why GPL?** It carries GPL-3.0-or-later code from Longshot and Hookshot: the launcher's download, the Amiibo tag
files and a few runtime pieces ([THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)). Files that came from TotK Recomp
keep their MIT terms.

**How is AI used?** Most of the code and documentation is written by AI coding agents (Claude Code), as in DKB Recomp
and TotK Recomp, and checked by running the game and the tests. AI-assisted pull requests are welcome; you are
responsible for having read and run them.

## Credits and origin

Galaxy Recomp is built on [DKB Recomp](https://github.com/Lucas-blip-png/dkb-pc-recomp), which is built on
[TotK Recomp](https://github.com/valentderah/totk-pc-recomp) by valentderah and its contributors (MIT, kept in
[LICENSE-MIT](LICENSE-MIT)), and on the projects listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

- [Dolphin](https://github.com/dolphin-emu/dolphin) for what is known about the Wii's hardware (read for reference,
  no code copied).
- The [Super Mario Galaxy decompilation](https://github.com/SMGCommunity/Petari) for the engine's names.
- [Switchbrew](https://switchbrew.org) and the Switch homebrew community.

## License

Galaxy Recomp as a whole is under the [GNU GPL v3 or later](LICENSE). The files that came from TotK Recomp keep their
[MIT License](LICENSE-MIT); third-party code keeps its own license ([THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)).
The license grants nothing for Nintendo's game.

Galaxy Recomp is an independent, non-commercial fan project, not affiliated with or endorsed by Nintendo. *Super Mario
Galaxy 2* and *Nintendo Switch* are trademarks of Nintendo.
