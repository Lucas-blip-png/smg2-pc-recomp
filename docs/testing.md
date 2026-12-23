# Testing Galaxy Recomp

This guide is for running Galaxy Recomp on your own PC and reporting what happens. You build it with your own copy of
the game. Nothing from the game is in this repository, and nothing you build from it may be shared: not the
executable, not the generated code, not the RomFS pack.

## What you need

- Windows 10 or 11 on an x86-64 CPU with AVX2, or Linux x86-64 (preview, untested in game).
- 16 GB of RAM.
- A GPU with Vulkan 1.3 and a current driver. Tested on an NVIDIA RTX 5060 Ti; AMD and Intel are untested.
- About 5 GB free for the install (2.7 GB with the packed RomFS), besides the space your dump takes.
- *Super Mario Galaxy 2* for Switch (title 0100FD8022DAA000) with update 1.3.1, dumped from your own console: the
  ExeFS of the update (`main`, `subsdk2`, `sdk`, `main.npdm`) and the RomFS with the base and the update merged, as
  folders. This project does not explain how to dump the game.

## Install

The release zip carries the setup: unpack `Galaxy-Setup-<version>-windows-x64.zip`, run `Galaxy-Setup.exe`, pick the two
folders and an install folder. It lifts and compiles the game on your PC in about two minutes ([installer.md](installer.md)).

To build from source instead, install the toolchain from [building.md](building.md) and run the commands in the README,
"Building from source". The executable ends up in `build\smg2v131\galaxy.exe`.

## Run

Start `galaxy.exe` in the install folder (or `build\smg2v131\galaxy.exe`). F1 opens the menu; Esc closes it. The game's
own controls are in [controls.md](controls.md); the Wii pointer shows while R is held, and with no gyro controller the
mouse moves it once you click the window to capture the mouse.

Useful settings, as environment variables (`set NAME=value` in the same Command Prompt) or `galaxy.ini` keys without
the `GALAXY_` prefix:

| Setting | Effect |
| --- | --- |
| `GALAXY_PROFILE_DIR=<folder>` | Use this folder for the save and settings. A new, empty folder gives a fresh start, which is what reports should use. |
| `GALAXY_VOLUME=0..100` | Output volume; `0` mutes the game while its audio keeps running, so its timing does not change. |
| `GALAXY_PERF_OVERLAY=fps\|full` | The performance overlay: frame rate, or frame time, GPU, VRAM, CPU and RAM. Also in F1 > Display. |
| `GALAXY_TRACE=perf` | Log the frame time and what holds frames back every 60 frames. For stalls and low frame rates. |
| `GALAXY_VK_VALIDATION=1` | Load the Vulkan validation layer (it must be installed) and log its messages. Reports of validation errors are welcome. |
| `GALAXY_INPUT_SCRIPT=<file>` | Play a button script ([controls.md](controls.md), "Scripted input"). |
| `GALAXY_INPUT_RECORD=<file>` | Record what you press, to replay a bug with `GALAXY_INPUT_SCRIPT`. |
| `GALAXY_STALL_DUMP=N` | On by default (`5`); `0` turns it off. When no frame has been presented for N seconds, the log gets `stall:` lines with the state of every game thread. |
| `GALAXY_DEBUG_MENU=1` | Adds a Debug tab to F1 with live numbers the runtime already measures. |
| `GALAXY_AUDIO_DUMP=<file>` | Write the game's mix to a raw file (float32, 48000 Hz), even with `GALAXY_VOLUME=0`. For noise or wrong sound. |
| `GALAXY_HEADLESS=1` | No window: frames are drawn but never shown. For automated runs. |
| `GALAXY_VULKAN_DRIVER=<file>` | Linux only: the ICD `.json` of a Vulkan driver of your own for this game only. |
| `GALAXY_MEM_REPORT=N` | Log the memory the process commits every N frames, and once at exit. |

Command-line options: `--seconds S` stops the run after S seconds of game time. `--set KEY=VALUE` (repeatable) gives a
`galaxy.ini` key a value for this run only; an unknown key stops with exit code 2. `--help` lists the options,
`--version` prints the port version and the game update.

### Which functions run only in one game state

`GALAXY_FNPROF=1` counts how often each lifted guest function is entered. A `<frame> MARK <label>` line in the input
script ends the current window; at each mark and at exit the counts are appended to `GALAXY_FNPROF_OUT` (default
`fnprof.tsv` in the log folder). `tools/fnprof_diff.py logs/fnprof.tsv --in <label> --out <other labels>` lists the
functions hit in one window and never in the others. The tsv holds addresses of the game and stays out of reports and
the repo.

## Mods

Mods are folders in `mods` next to `galaxy.exe` (`GALAXY_ROMFS_MODS` names another folder, `0` turns mods off); F1 >
Mods orders and switches them ([mods.md](mods.md)). No Galaxy mod has been tried yet.

## Linux checklist

Linux stays a preview until someone with the game confirms on Linux, and the release notes say on what:

- the AppImage or the source package (`setup.sh`) builds the game from the ExeFS and RomFS folders;
- the game reaches Sky Station Galaxy on an AMD GPU with RADV and on an NVIDIA GPU, each with its driver version;
- a save made there loads after a restart, and the menu (F1) opens and closes;
- sound plays without crackling, and a controller works.

CI covers what needs no game: the runtime compiles for Linux and the AppImage passes its window self-test
(`galaxy-linux.yml`), and the installer tests run at every push (`installer-tests.yml`).

## Detailed haptics with RenHDrum (optional)

[RenHDrum](https://github.com/trzz1214/RenHDrum) plays HD vibration on a DualSense, a Switch Pro Controller or an Xbox
pad. The setup downloads its pinned library next to the game (`--renhdrum off` skips it) and F1 > Controls switches it
(`renhdrum = auto`; off by default). The log says `input: RenHDrum loaded (...)` or why it was not used. Whether
*Super Mario Galaxy 2* sends HD vibration through it has not been checked.

## What to report

Open an issue with the issue form:

- the release you downloaded, or the commit you built (`git rev-parse --short HEAD`);
- GPU, driver version and operating system;
- how far the game got and what you did just before it stopped;
- the log, `logs\galaxy.log` next to `galaxy.exe`, as an attachment. After a crash, copy it before you start the game
  again: the next run renames it to `galaxy.1.log`. Or attach one zip instead: F1 > Advanced > Save bug report writes
  `reports\galaxy-report-<date>-<time>.zip` beside `galaxy.exe` with the system info, the logs, `galaxy.ini` and the
  input recording, with your home folder replaced by `~`. No saves or screenshots go in.

Never attach game files, keys or builds, and never paste key values into a log or an issue. A crash also writes a
minidump, `logs\crash-<pid>-<tick>.dmp`. It holds memory of the game's threads, so it stays on your PC: send it only
privately when a developer asks for it.
