# Installer

The setup turns the player's own copy of *Super Mario Galaxy 2* into a playable folder. The release carries no game
data and no code derived from the game: the setup lifts and compiles the game on the player's machine.

## Super Mario Galaxy 2, update 1.3.1

The setup takes the ExeFS of update 1.3.1 (`main`, `subsdk2`, `sdk`, `main.npdm`) and the RomFS with the base and the
update merged, as folders (`--exefs`, `--romfs`, or `--source` for a folder holding `exefs/` and `romfs/`). No keys
are needed. One build is supported, pinned by the SHA-256 of its ExeFS (`smg2v131`,
`tools/data/expected-smg2v131.json`); any other ExeFS fails this check before the setup creates output or logs.

## What the player does

1. Unpacks `Galaxy-Setup-<version>-windows-x64.zip` anywhere and starts `Galaxy-Setup.exe` (or starts
   `Galaxy-Launcher.exe`, below).
2. Picks the ExeFS and RomFS folders, the game language and the install folder.
3. Waits: about two minutes on an 8-core CPU. The window shows each step and its progress.
4. Plays `galaxy.exe` from the install folder.

The install folder (`main.c` `portable_paths()` reads this layout; it stays portable):

```
<install folder>/
  galaxy.exe, SDL3.dll, libusb-1.0.dll, libopus-0.dll
  galaxy.ini                     language; the other keys as commented defaults (galaxy.ini.example)
  exefs/                         main.npdm and the three lifted modules, copied from the player's folder
  romfs/romfs.bin, index.json    the packed RomFS (or none, with --romfs-in-place)
  romfs-index.bin                the RomFS index the game reads
  profile/                       saves
  mods/                          RomFS mods (docs/mods.md)
  logs/                          galaxy.log of the last run, galaxy.1.log to galaxy.4.log of the runs before it
  renhdrum.dll and its licenses  optional (--renhdrum off skips it)
  galaxy-install.json            what built this folder: release version, input hashes, finished steps
```

A measured install from the dump: 106 s on a Ryzen 7 5700X with `--jobs 6`, 2.7 GB.

## Setup steps

`installer/galaxy.py`, run by `installer/runner.py`:

1. **check**: before writing anything, the ExeFS hashes, free space on the install and temp disks, an x86-64-v2 or
   newer CPU (the game builds for x86-64-v3 with AVX2 when the CPU has it) and a Vulkan 1.3 GPU. Each failure is one clear message.
2. **dkb_data**: copies the ExeFS and packs the RomFS into `romfs/romfs.bin` with its index (or records the folder to
   read in place), checking every file.
3. **lift**: the ExeFS to C (`recomp/gen.py`, `recomp/patches-smg2v131.txt`) in the temp folder, with any code patches
   of the installed mods (`installer/exefs_patch.py`).
4. **compile**: the generated C and the whole runtime, from source, into `galaxy.exe` (`tools/build_game.py`).
5. **dkb_renhdrum**: RenHDrum's library and its license files (`installer/renhdrum.py`); a failed download only warns.
6. **dkb_verify**: writes `galaxy.ini` with the chosen language and runs `galaxy.exe --selftest`.
7. **cleanup**: removes the temp folder's generated C and objects.

Each step records a key over its inputs; a step with the recorded key and intact output is skipped, so resume after a
cancel or failure and update to a newer release are one rule.

## Command line

```
python -m installer --exefs DIR --romfs DIR --dest DIR [--lang CODE] [--jobs N] [--romfs-in-place] [--renhdrum on|off]
python -m installer --source DIR --dest DIR      a folder holding exefs/ and romfs/
python -m installer --dest DIR                   resume or update a recorded install
python -m installer --dest DIR --verify|--clean|--uninstall [--delete-saves]
```

- stdout: one JSON event per line (`installer/events.py`): `start`, `plan`, `step`, `progress`, `space`, `warning`,
  `error`, `end`. Messages are ids with parameters; `installer/text/<lang>.json` holds their text. With `--prepare`
  (RecompLauncher) it prints `progress <0..1> <text>` lines instead.
- Exit codes: 0 done, 1 failed, 2 bad command line, 3 cancelled.
- Window: `python -m installer.gui` (`installer/gui.py` draws, `installer/guilogic.py` decides); `--selftest` builds
  every screen in each language and closes itself.
- Tests: `tests/installer_test.py` (bookkeeping), `tests/installer_galaxy_test.py` (the steps),
  `tests/installer_gui_test.py` (the window); `tools/test.py --area installer` runs them.

## Release layout

`tools/make_release.py --game galaxy` assembles the Windows folder and `--zip` packs it as
`Galaxy-Setup-<version>-windows-x64.zip`:

```
Galaxy-Setup.exe      starts python/pythonw.exe -m installer.gui (installer/launcher/launcher.c, no console)
installer/            the setup: steps, CLI, window, text catalogs
python/               Python 3.14.9 embeddable with the installer's packages (+ tkinter for the window)
recomp/, tools/       the lifter and the build scripts the steps run
llvm/                 llvm-mingw, x86_64-only subset (Apache-2.0 with LLVM exception; mingw-w64 parts permissive)
runtime/              every runtime source and header; the setup compiles the runtime at install time
bin/                  SDL3.dll, libusb-1.0.dll, libopus-0.dll, ninja.exe
THIRD_PARTY_NOTICES.md, LICENSE, LICENSE-MIT, galaxy.ini.example, VERSION
```

Beside the zip it writes `Galaxy-Launcher.exe` and `galaxy-release.txt`, the manifest the launcher installs from.
SDL3 is built from the upstream source release with the folder's llvm-mingw (`make_release.py` `build_sdl`). Every
bundled third-party piece has a row in `THIRD_PARTY_NOTICES.md`, and `make_release.py` runs `tools/check_content.py`
over the folder before it finishes.

## Launcher and updates (Windows)

`Galaxy-Launcher.exe` on the release page is the one file a player downloads (about 100 KB). It is the same program as
the zip's `Galaxy-Setup.exe`: beside a `python\` folder it starts the setup window as before and passes its own arguments
on, anywhere else it is the launcher. It is built from three files in `installer/launcher/`:

- `launcher.c` (MIT, from TotK Recomp): the setup, the start of the installed version (`current.txt`, else
  `previous.txt`), the arguments and the catalog strings. 
- `manifest.c` (MIT): reads `galaxy-release.txt`, accepting exactly what `installer/update.py parse_manifest` accepts
  (`ManifestParsersTest` feeds both the same files).
- `fetch.c` (GPL-3.0-or-later): the first install, that is the download, the checks, the unpack and the progress
  window. It is adapted from Longshot's and Project ReLink's setup programs (`THIRD_PARTY_NOTICES.md`), and only the
  Galaxy build compiles it (`tools/make_release.py launcher_sources`).

What the player does:

1. Puts `Galaxy-Launcher.exe` in a folder of its own (for example `C:\Games\Galaxy\`) and starts it.
2. The first start asks before it downloads anything, then reads `galaxy-release.txt` of the latest release, downloads
   the tools zip it names (the same `Galaxy-Setup-<version>-windows-x64.zip`), checks its size and SHA-256 and unpacks it
   with Windows' own `tar.exe`. A file that does not match is deleted and nothing is unpacked or run. Closing the
   progress window cancels: during the download at once, during the unpack once `tar.exe` is done; either way nothing
   is kept or started. A second launcher started meanwhile waits for the first one's install and then starts it.
3. The setup window opens with the install folder proposed beside the launcher's folder; the player
   picks the ExeFS and RomFS folders, as with the zip, and the setup builds the game.
4. From then on the launcher opens on its home screen: Play (starts `galaxy.exe` from the install folder and closes the
   launcher), Open folder, Install or rebuild (the form), and the release check.

Everything the launcher keeps is in `Galaxy-Recomp` beside it (`installer/update.py` describes each file):

```
Galaxy-Recomp/
  launcher.json            the install folder and the "look for a new release at start" setting
  versions/current.txt     the version that starts; previous.txt the one before it
  versions/<tag>/          an unpacked release zip (its own Python, LLVM, sources and installer)
  downloads/               the zip while it downloads; deleted once unpacked
  temp/                    the setup's work folder, shared by every version (--temp)
  logs/launcher.log        what each check, download, verification and update did
```

The game folder stays as described above: saves in `profile/`, `galaxy.ini`, the packed RomFS, all beside `galaxy.exe`.

**The check.** At each start the window asks GitHub's API for the latest release of this repository (when the API
does not answer, for instance past its 60 requests an hour, it reads `galaxy-release.txt` from the release's download
link instead). That is the only request; it carries a generic User-Agent and no personal data, and nothing is
downloaded until the player clicks Update. The home screen then says one of: a newer release is available, with its
notes as GitHub has them and an Update button; this is the latest release; the latest release is older (no update
offered, unless the window was started with `--allow-downgrade`); or GitHub could not be asked (offline: Play still
works). A release made before the launcher (no `galaxy-release.txt`) is offered with its page only. Versions compare by
their numbers (0.10.0 is newer than 0.9.9, the commit after `+` does not count); pre-releases and drafts are never
offered. The tick box under it turns the check at start off (`launcher.json` `"check_updates": false`); Check now still
asks once. `--no-update-check` and `GALAXY_NO_UPDATE_CHECK=1` turn it off as well.

**The update**, on one click:

1. The window checks that the release's `galaxy-release.txt` names the release's own tag and that the API lists both
   files with the manifest's sizes (and, where GitHub gives one, the same SHA-256 digest).
2. It downloads the tools zip to `downloads/<sha256>.zip.part`, three tries, counting the bytes and hashing as they
   come; a file longer than the manifest says, cut short, or with another SHA-256 is deleted. Only a match is renamed
   to `<sha256>.zip`.
3. It unpacks the zip into `versions/<tag>.part`. Every member must lie under the zip's one top folder (no absolute
   path, no `..`, no link) and have a name Windows keeps as it is (no `<>:"|?*` or control character, no trailing dot
   or space, no device name such as `CON` or `NUL.txt`). The members together may unpack to at most 20 times the zip's
   size, never less than 1 GiB and never more than 64 GiB (`update.unpack_limit`). It then checks that the result holds
   the manifest's `VERSION`, its Python and the installer, and renames it to `versions/<tag>`. Any failure removes the
   `.part` folder; the installed version is untouched. Cancel stops the download at its next block and deletes its
   `.part` file; a Cancel that comes as the last block arrives deletes the checked zip without unpacking it, one
   during the unpack keeps the unpacked folder for the next try; nothing starts in either case. Closing the window
   during the update asks first, then does the same and closes once the worker is done.
4. It starts the new version's window with `--after-update` and waits until that window confirms its start: it writes
   its own tag to `current.txt` and the old one to `previous.txt`. If the new window exits first, `current.txt` still
   names the old version, the old window says so and the next start of the launcher runs the old version.
5. The new window replaces the launcher exe with its own `Galaxy-Setup.exe` when they differ (the file came in the checked
   zip): a copy, `Galaxy-Launcher.exe.new`, is checked again and renamed over the launcher in one step, which works because
   the launcher has exited by then. A launcher that still runs (started a second time) cannot be overwritten but can be
   renamed: it becomes `Galaxy-Launcher.exe.old`, deleted at a later start, and the copy takes its name. No `.new` copy is
   left behind.
6. It runs the setup on the recorded install folder (`--dest` only, as a resume). The step keys decide what runs
   again: a release that changes the runtime recompiles, one that changes the lifter relifts, one that changes nothing
   game-derived skips the build. For 3.2.0 the generated code and objects in the shared `temp/` are reused. If the
   recorded dump is unavailable, setup verifies and reuses the installed ExeFS and packed RomFS. Saves (`profile/`)
   and the `galaxy.ini` settings are kept, as on every setup run.

A failure in the tools part (steps 1 to 4) changes nothing that runs: the installed version and the game folder are
as they were. A failure or cancel of the setup run in step 6 leaves what the setup's resume handles. Before a rerun
step finishes (the runner records a step only once it is done, and compile copies `galaxy.exe` in at its end) the old
game still plays and Play stays. After a rerun compile step, until the final check (`dkb_verify`) has
run again, the home screen shows the game as not built (`guilogic.install_state`) and Install or rebuild finishes it
from the steps already done. Steps the check does not depend on (RenHDrum) never hold Play back. The previous version folder stays until the next update and is the one the launcher starts when the current one
has lost its Python (an antivirus removing files). Older version folders are removed when a new version confirms its
start; a folder still in use stays and goes at a later start.

**Going back.** While `previous.txt` names a version whose folder still holds its Python, the home screen offers
"Go back to <tag>". After the player confirms, the window starts that version with `--after-update`, exactly as an
update does with a new one. Its start (`update.confirm_start`) makes it `current.txt` and the running version
`previous.txt`, and its setup run brings the game folder back to it. Nothing is downloaded and both folders stay, so
the next check offers the newer version again, unpacked already.

**Uninstall.** Delete the install folder (it holds the saves), `Galaxy-Recomp` and `Galaxy-Launcher.exe`. The launcher
writes nothing to the registry, the Start menu or AppData; the GPU driver's own shader cache stays in the driver's
folder.

**Publishing.** `tools/make_release.py --game galaxy --zip` writes `Galaxy-Launcher.exe` and `galaxy-release.txt` beside the
zip (`write_launcher_release`). The manifest is plain text, so the C launcher reads it without a JSON parser:

```
galaxy-release 1
version 0.4.2+abc1234
tag v0.4.2
tools <sha256> <bytes> Galaxy-Setup-0.4.2+abc1234-windows-x64.zip Galaxy-Setup
launcher <sha256> <bytes> Galaxy-Launcher.exe
```

The release workflow (`.github/workflows/galaxy-release.yml`) uploads all three as the Windows artifact. On a `v*` tag,
`tools/check_release.py` then checks that the manifest reads as the launcher reads it, names the tag and gives the size
and SHA-256 of the files about to be published, and the job publishes them. A tag `v` plus the repository's `VERSION`
becomes the latest release. A pre-release tag (`v0.4.2-rc1`; its manifest names `v0.4.2`) becomes a pre-release,
which neither the launcher nor the window ever offers. Only that publish job may write to the repository; the build
jobs only read it. Older releases have no manifest: the launcher's first start then says so and points to the release
page.

**Testing without a release.** A launcher built with `-DGALAXY_LAUNCHER_TEST` (never a release: the release build has no
such variables) reads `GALAXY_LAUNCHER_BASE` in place of the `Galaxy-Recomp` folder, `GALAXY_LAUNCHER_MANIFEST` and
`GALAXY_LAUNCHER_DOWNLOAD` in place of the manifest link and the download prefix (http is accepted only for 127.0.0.1),
and with `GALAXY_LAUNCHER_LOG` set it shows no window: its messages go to that file and its questions are answered yes.
`tests/installer_update_test.py` covers the manifest (good, tampered, truncated), the check (newer, same,
older, downgrade, offline, API fallback, mismatching digests), the download (good, tampered, truncated, interrupted,
too long, cancelled), the unpack (good, members leaving the folder, wrong version, damaged zip), the switch of versions
(confirmed, failed, slow start), the launcher's replacement and the window's settings, all with an injected opener and
no network. `python -m installer.gui --selftest --shots DIR` draws the home and update screens in every language.
`tests/launcher_e2e.py` (`launcher-e2e` in `tools/test.py`, tier 1: Windows, MSYS2 clang, under a minute) runs
against a fake release server on 127.0.0.1. It does the first install of a release A with a `-DGALAXY_LAUNCHER_TEST`
launcher for real, with a stub in place of Python and a junk `winhttp.dll` and `bcrypt.dll` beside the launcher,
then the update to a release B in A's window: an `installer.gui.App` on a hidden Tk root whose check, Update and Go
back run as a click runs them, its requests going through `update.http_open`, and B's start code
(`gui.start_launcher`) in B's own folder. Both include the failure paths: a tampered zip, a cancel, two launchers at
once, a window that never confirms, a kill between the two pointer files, and going back. GitHub's TLS and redirects
are the part it does not cover.

## Linux and macOS packages

Preview: they build and pass their checks in CI, but the game has not been run from them yet.

- `Galaxy-Setup-<version>-linux-x86_64.tar.gz` and `-macos-arm64.zip` (`tools/make_release_posix.py`): sources only.
  `./setup.sh --check` lists the system packages that are missing with the command that installs them; then
  `./setup.sh --exefs DIR --romfs DIR --dest DIR` creates `.venv` with uv and runs the same setup with the system's
  clang and ninja. It never uses sudo.
- `Galaxy-Setup-<version>-linux-x86_64.AppImage` (`tools/make_release_linux.py --game galaxy`): self-contained, with
  Python, LLVM and a Steam Runtime "sniper" sysroot (glibc 2.31 for what it compiles; the setup itself needs glibc
  2.34). The release workflow builds it against `tools/ci/stub/smg2v131` and runs its window self-test under xvfb.
- RecompLauncher installs the source package and reads its `recomplauncher.json` (`tools/release/`): it asks for a
  folder holding `exefs/` and `romfs/`, runs `setup.sh --prepare --source <copy> --dest <package folder>/game`, then
  starts `play.sh`, which runs `game/galaxy`, and backs up `game/profile/`.

## Constraints

- The setup steps contain no Win32 calls: Linux and macOS run the same steps with their own compiler.
- Paths may hold any Unicode characters. Every exe the setup runs or builds reads its arguments as UTF-8, and
  `build_game.py` quotes paths with spaces on its Ninja command lines.
- Unsigned exe: SmartScreen warns on first start.
