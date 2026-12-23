Galaxy Recomp 0.1.4: a fix release for 0.1.0, the first release of a static recompilation of *Super Mario Galaxy 2* (Nintendo Switch, update 1.3.1) to a native Windows exe. The game's ARM64 code is translated to C ahead of time and its Vulkan calls go straight to your driver; there is no emulator at run time. It is still experimental (0.x): expect rough edges, and reports are welcome.

## Since 0.1.3

- **About 2.7 GB less memory committed (#87).** The table that finds the translated function for a game address had a slot for every 4 bytes from the game's first function to the last, including the 2.8 GB of the game's own uninitialised data in between, and Windows counted all of it against the commit limit. It now leaves that gap out: the process commits about 5.1 GB instead of 7.8, which matters on PCs with 16 GB or less and a small page file. Speed is unchanged (Sky Station: 59.97 fps mean).
- **The Linux and macOS packages say what they build (#89).** Their `README-SETUP.txt` and `setup.sh` described Donkey Kong Bananza, from the project this port is built on, and offered a `--nup` option Galaxy's setup does not take. They now ask for Super Mario Galaxy 2's update 1.3.1 ExeFS and the RomFS merged with it, and give each system's real status.

## 0.1.3, since 0.1.2

- **RecompLauncher installs the game on Windows again.** It picks a release's file by the system and processor in its name, and with "windows" alone on the tools zip it took `Galaxy-Launcher.exe` instead, so its setup step found no `Galaxy-Setup.exe` ("setup files is missing?"). The files are now `Galaxy-Setup-<version>-windows-x64.zip` and `Galaxy-Setup-<version>-linux-x86_64.AppImage`. If an earlier install left only the launcher, remove the game in RecompLauncher and install it again.

## 0.1.2, since 0.1.1

- **Linux on Wayland: the first frame no longer fails (#79, #80).** A Wayland surface does not report its size and leaves it to the program; Galaxy passed that "no size" value on, so the driver was asked for an image billions of pixels wide and the game closed with code 70 a few seconds in (`the window's swapchain failed (-2)`). The window swapchain now takes the window's own size, as DKB Recomp's does. Windows and X11 are unchanged. Thanks to No1ncome for the report and the log.

## 0.1.1, since 0.1.0

- **Linux: the game starts again (#76, #77).** Every 0.1.0 start on Linux stopped at once with `loader: 3 modules in the layout` (RecompLauncher showed "closed with code 70 after 0 s"). The Linux packages carry a runtime library built before your game is lifted, and it was sized for two game modules while Galaxy has three. It now takes the count from your install, and a test keeps it that way. Thanks to No1ncome for the report and the log.

Everything below is as in 0.1.0.

## 0.1.0, since the test builds (0.1.0-rc1 and rc2)

- **The storybook prologue and Peach's letter fill the screen.** The game crops its picture to a corner for those scenes (`nn::vi::SetLayerCrop`); rc1 showed them small in the top-left corner beside the 3D scene.
- **A Windows set to Russian, or `lang = pt` in galaxy.ini, no longer crashes the game at start.** The game ships 13 languages; one it lacks now falls back to the nearest it has (Russian and Polish to British English, Thai to American English, Portuguese to Brazilian Portuguese), and F1 > Game lists only the 13.
- **Three CPU cores, as the Switch gives the game** (rc1 gave it the Switch 2's six).
- **F1 > Display > Graphics card picks the GPU again** (it changed nothing in rc1).
- **Fewer Vulkan validation errors**: an intermittent image-layout error and a later Sky Station scene's null texture descriptors.
- **The full performance overlay drops five rows that only measured the old NVN path** and always read 0.
- **F1 lists only what works**: Music volume, Audio channels and Direct mouse camera did nothing for this game and are gone; the Russian menu has its 29 missing texts.

**The packages hold no game data, and no release ever will.** You build the game on your own PC from your own dump of *Super Mario Galaxy 2* for Switch (title 0100FD8022DAA000) with **update 1.3.1**, given as ExeFS and RomFS folders. Other versions are not supported.

## What works

- From the title screen through the new-file menus (Assist or Normal mode), the storybook prologue with its 2D and 3D parts, into **Sky Station Galaxy**, playable full screen.
- 60 fps on the test machine (Ryzen 7 5700X, RTX 5060 Ti 8 GB): 59.99 fps mean, 1% low 59.3 to 59.7, worst frame about 50 ms in most runs to Sky Station, with 0 Vulkan validation errors. A rare frame of 100 to 215 ms has been seen in 2 runs of 12.
- Sound (the game's own mix through the PC's audio output), saves (create, save, reload), keyboard and controller input.
- The Wii pointer: hold R to show it; with no gyro controller the mouse moves it (click the window to capture the mouse).
- The in-game menu (F1) and the performance overlay (`perf_overlay = fps|full`).

## Known issues

- Only the first galaxy has been reached so far; the rest of the game is untested.
- A controller's gyro for the pointer is untested; the mouse is.
- Linux: the packages build and pass their self-test in CI, and 0.1.1 fixes the start-up stop of 0.1.0, but the game has not yet been played on Linux. The macOS package is a compile check only.
- There is no render-resolution or upscaler option yet; the game draws at 1920x1080 and the window scales it.
- The game commits about 8 GB of memory (not all of it RAM); 16 GB of RAM with a system-managed page file is enough.

## Download

| Package | For | Status |
|---|---|---|
| `Galaxy-Setup-<version>-windows-x64.zip` | Windows 10/11 x64 | Supported. Carries its own tools and the installer window: unpack, run `Galaxy-Setup.exe`, pick your ExeFS and RomFS folders. |
| `Galaxy-Launcher.exe` | Windows 10/11 x64 | The simplest way: put it in a folder of its own and start it. It downloads the tools zip above, checks its SHA-256, builds the game from your dump and offers each later release. |
| `galaxy-release.txt` | the launcher | The version, file names, sizes and SHA-256 the launcher checks. |
| `Galaxy-Setup-<version>-linux-x86_64.tar.gz`, `Galaxy-Setup-<version>-linux-x86_64.AppImage` | Linux x86-64 | Untested preview. |
| `Galaxy-Setup-<version>-macos-arm64.zip` | macOS 14.4 or later, Apple silicon | Untested preview. |

## Requirements (Windows)

- NVIDIA GPU with a recent driver (tested on an RTX 5060 Ti). AMD and Intel are untested.
- 16 GB of RAM.
- A controller is recommended; the mouse drives the pointer.

## Reporting a bug

Open an issue with the log (`logs/galaxy.log`), the build line at its top, your GPU and driver, and what you did before it failed. **Never share generated files, keys or screenshots that show game content.** Questions and chat: the [Discord server](https://discord.gg/kCkDsqu37y).

## Support the project

Tips go to [ko-fi.com/lucasblippng](https://ko-fi.com/lucasblippng) or [GitHub Sponsors](https://github.com/sponsors/Lucas-blip-png). A tip pays for time on the project; it buys no game files, builds or early access, and everything stays open source.
