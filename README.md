# Galaxy Recomp

[![License: GPL-3.0-or-later](https://img.shields.io/badge/license-GPL--3.0--or--later-blue)](LICENSE)

**Galaxy Recomp** is a work-in-progress static recompilation of *Super Mario Galaxy 2* (the Nintendo Switch release)
into a native PC application for Windows and Linux. The game's ARM64 code is translated to C ahead of time and
compiled into one executable; its Vulkan calls go straight to your PC's Vulkan driver. It is built on
[DKB Recomp](https://github.com/Lucas-blip-png/dkb-pc-recomp), which grew out of
[TotK Recomp](https://github.com/valentderah/totk-pc-recomp).

> [!IMPORTANT]
> **No game files are included, and none ever will be.** You need your own copy of the game, dumped from your own
> console. Instructions for obtaining those files will not be provided.

## Status

Early work: the game boots to its title screen. Nothing is playable and there is no release yet. Progress and findings are in [docs/galaxy-plan.md](docs/galaxy-plan.md).

## License

GPL-3.0-or-later ([LICENSE](LICENSE)). Files that came from TotK Recomp keep their MIT terms
([LICENSE-MIT](LICENSE-MIT)); third-party code is listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
