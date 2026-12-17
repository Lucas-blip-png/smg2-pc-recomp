# Galaxy Recomp

Static recompilation of *Super Mario Galaxy 2* (Switch, ARM64, title 0100FD8022DAA000, update 1.3.1) into a native Windows and Linux x86-64 exe, built on DKB Recomp (*Donkey Kong Bananza*), itself built on TotK Recomp. The game's code is native ARM64 (Nintendo's Wii code statified at build time) running inside Hagi, a Wii hardware layer; Hagi draws with Vulkan, so graphics are forwarded to the host Vulkan driver instead of going through DKB's NVN path. Plan and findings: [docs/galaxy-plan.md](docs/galaxy-plan.md). Design inherited from DKB: [docs/architecture.md](docs/architecture.md). Toolchain, build commands and tests: [docs/building.md](docs/building.md).

## Game content boundary

This repository is public. Game data lives outside it and every derived file stays in ignored folders.

- The user's game and key paths are in `config.local.toml` (ignored). Pass the keys file path to tools; the tools read it themselves. Key values stay out of your output, logs, commands and files.
- Everything extracted or generated goes under `build/` or `generated/`.
- Every file the code generator emits carries the marker defined as `GENERATED_MARKER` in `tools/check_content.py`.
- Run `python tools/check_content.py --staged` before proposing a commit. It is the same check CI runs.

## Reusing code

`refs/` holds the upstream checkouts (`tools/fetch_refs.sh` recreates it). Read-only.

- Copy only MIT, BSD, ISC, zlib or Apache-2.0 code, keep its header, and add a row to `THIRD_PARTY_NOTICES.md`.
- Galaxy Recomp is GPL-3.0-or-later as a whole (LICENSE); it carries GPL code from Eglantine (Eden), such as the
  audio resampler tables in `runtime/third_party/eglantine/`. GPL-3.0-compatible code (Eden, Eglantine, yuzu and
  the like) may be copied with its header kept, a row in `THIRD_PARTY_NOTICES.md` and the upstream commit. Files that
  came from TotK Recomp keep their MIT terms (`LICENSE-MIT`); a fix meant for TotK Recomp itself must not use GPL code.
- `tools/vendor/` stays byte-identical to upstream.

## Code

- Build C with MSYS2 UCRT64 Clang (`C:\msys64\ucrt64\bin`). Generated C uses GNU extensions, so `cl.exe` is out. Call Ninja from that directory by full path or put it first on PATH.
- Two Python environments: `.venv` (3.12) for the lifter and the build, `.venv-py314` for the extraction and shader scripts, which need `compression.zstd`.
- Generated C is never edited by hand: change the generator (`recomp/`).
- Every lifter change passes the differential tests against Unicorn ([docs/building.md](docs/building.md), "Checks"). After changing `recomp/jumptables.py`, `tests\jumptables_check.py` reports 0 disagreements on Galaxy's main and sdk (1.3.1).
- `recomp/layout.py` alone decides module bases.
- Graphics bugs: the game draws with its own Vulkan calls (`runtime/vk_guest.c` forwards them), so compare with Dolphin for GX behaviour and with the validation layer (`GALAXY_VK_VALIDATION=1`) before suspecting the driver.
- Galaxy bugs: read how DKB Recomp and TotK Recomp solved the same part first. For Hagi and GX behaviour, Dolphin is the reference (GPL, read only); for engine names, the Super Mario Galaxy decompilation (Petari, SMGCommunity).
- Comments say what the code does and why, in words that stand on their own. Cite our code by file plus function (a line number may follow as a hint) and upstream code by project, file and function: `refs/` moves, so its line numbers rot. Commit hashes belong to the attribution of copied code.

## Writing

Code, comments, docs and commit messages are in English. Commit messages are plain sentences without type prefixes.
