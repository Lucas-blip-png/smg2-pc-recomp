Galaxy Recomp 0.1.0-rc1: the first test build of a static recompilation of *Super Mario Galaxy 2* (Nintendo Switch, update 1.3.1) to a native Windows exe. The game's ARM64 code is translated to C ahead of time and its Vulkan calls go straight to your driver; there is no emulator at run time. This is a pre-release for testers: expect rough edges.

**The packages hold no game data, and no release ever will.** You build the game on your own PC from your own dump of *Super Mario Galaxy 2* for Switch (title 0100FD8022DAA000) with **update 1.3.1**, given as ExeFS and RomFS folders. Other versions are not supported.

## What works

- From the title screen through the new-file menus (Assist or Normal mode), the storybook prologue with its 2D and 3D parts, into **Sky Station Galaxy**, playable full screen.
- 60 fps on the test machine (Ryzen 7 5700X, RTX 5060 Ti 8 GB): 60.0 fps mean over each minute, 1% low 52 to 56, with 0 Vulkan validation errors.
- Sound (the game's own mix through the PC's audio output), saves (create, save, reload), keyboard and controller input.
- The Wii pointer: hold R to show it; with no gyro controller the mouse moves it (click the window to capture the mouse).
- The in-game menu (F1) and the performance overlay (`perf_overlay = fps|full`).

## Known issues

- Only the first galaxy has been reached so far; the rest of the game is untested.
- A controller's gyro for the pointer is untested; the mouse is.
- The Linux packages build and pass their self-test in CI, but the game has not been run on Linux yet. The macOS package is a compile check only.
- The Graphics options of F1 (render resolution, upscalers, frame generation) do not apply to this game yet.

## Download

| Package | For | Status |
|---|---|---|
| `Galaxy-Setup-<version>-windows.zip` | Windows 10/11 x64 | Test build. Carries its own tools and the installer window: unpack, run `Galaxy-Setup.exe`, pick your ExeFS and RomFS folders. |
| `Galaxy-Launcher.exe` | Windows 10/11 x64 | The launcher does not offer pre-releases; use the zip for this one. |
| `galaxy-release.txt` | the launcher | The version, file names, sizes and SHA-256 the launcher checks. |
| `Galaxy-Setup-<version>-linux-x86_64.tar.gz`, `Galaxy-Setup-<version>-x86_64.AppImage` | Linux x86-64 | Untested preview. |
| `Galaxy-Setup-<version>-macos-arm64.zip` | macOS 14.4 or later, Apple silicon | Untested preview. |

## Requirements (Windows)

- NVIDIA GPU with a recent driver (tested on an RTX 5060 Ti). AMD and Intel are untested.
- 16 GB of RAM.
- A controller is recommended; the mouse drives the pointer.

## Reporting a bug

Open an issue with the log (`logs/galaxy.log`), the build line at its top, your GPU and driver, and what you did before it failed. **Never share generated files, keys or screenshots that show game content.** Questions and chat: the [Discord server](https://discord.gg/kCkDsqu37y).

## Support the project

Tips go to [ko-fi.com/lucasblippng](https://ko-fi.com/lucasblippng) or [GitHub Sponsors](https://github.com/sponsors/Lucas-blip-png). A tip pays for time on the project; it buys no game files, builds or early access, and everything stays open source.
