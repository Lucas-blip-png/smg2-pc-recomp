# Galaxy Recomp plan

Goal: *Super Mario Galaxy 2* (Nintendo Switch, from the *Super Mario Galaxy* + *Super Mario Galaxy 2* release,
title 0100FD8022DAA000, update 1.3.1) playable on Windows and Linux as a static recompilation, built on DKB Recomp
(itself built on TotK Recomp 0.2.8). No game files in the repository: each user dumps their own copy and the build
runs on their machine.

The finish line is the DKB Recomp standard: installs through the installer and RecompLauncher; plays from the title
screen to the end of the first galaxy with controller, audio, saves and movies; a steady 60 fps on a Ryzen 7 5700X +
RTX 5060 Ti 8 GB; 0 Vulkan validation errors; F1 menu and performance overlay; Windows and Linux builds.

Each phase ends in a milestone someone else can check. Open items are `[ ]`; done items say what was measured.

## What the game is (findings, 15/12/2026)

- **Native ARM64 code, no PowerPC at run time.** The base RomFS (6,751 files, 2,750,881,700 bytes, all six IVFC
  levels verified) has no `.dol`, `.elf`, `.iso`, `.gcm` or apploader. `hagi.config` names an IPL at
  `data/boot/boot.elf` that is not in the RomFS, and sets `Cpu.Jit = false`, `Cpu.Statifier = true`: the Wii code was
  converted to native code at build time ("statified"). Hagi, the Wii hardware layer around it (GX through
  "VirtualFlipper", DSP with HLE, DI, AI, PE, PI), still runs. `data/dsp/{irom,drom}.bin` ship for the DSP.
- **`main` 1.3.1**: text 7,235,600 bytes, bss 2,813,645,896 bytes. `DT_NEEDED`: multimedia, glslc, nnPcm, opengl,
  vulkan, nnSdk. 471 imports: 251 `nn::`, 99 `vk*`, 15 `movie::` (multimedia = subsdk0), 2 `nv::`
  (`InitializeGraphics`, `SetGraphicsAllocator`), 71 libc, 33 libc++. No `glslc*` or `gl*` import.
- **Shaders are SPIR-V.** `main`'s rodata holds 56 SPIR-V 1.0 modules (vertex, fragment, geometry) importing
  `GLSL.std.450`; that is where the "GLSL" strings come from. `vkCreateShaderModule` gets SPIR-V, so it can go to the
  host driver unchanged. The RomFS adds `data/database/pip/pipelineDB.pip` (pipeline list for warm-up) and two NVIDIA
  Vulkan pipeline caches (`data/database/vulkan/*.cache`, device-specific: the host must not feed them to its driver).
- **Movies** go through `movie::` in subsdk0 (NvMM, H.264, mkv). **Textures**: `data/texture_replace/*.har/.hix`,
  HD texture packs Hagi swaps in.
- `ScreenResolutionInfo.txt` lists per-galaxy resolution scales (one galaxy at 0.56).

## F0 — CPU: lifter and build

- [x] Repo `repo/` (branch `galaxy`) from DKB Recomp `bananza` 2c63badc, history kept; GPL-3.0-or-later.
- [ ] Game pinning: `tools/data/expected-smg2v0.json` and `expected-smg2v131.json` (title id, ExeFS hashes,
      RomFS file count); `tools/extract.py` and `tools/build_game.py` know the two versions.
- [ ] Lift `main` + `sdk` + `subsdk2` of 1.3.1 (not subsdk1/3/4: NVIDIA's compiler and drivers; subsdk0 is replaced
      by HLE). Census of unsupported instructions.
- [ ] Support whatever the census finds, each class with a differential test against Unicorn.
- [ ] Imports of the skipped modules (`vk*`, `movie::`, `nv::`, `nnPcm`) resolve to host stubs so the link closes.
- **Milestone:** all of `main` + `sdk` + `subsdk2` lift with no unsupported instruction, compile and link.

## F1 — OS: Horizon

- [ ] Loader and memory layout with the 2.8 GB bss (`recomp/layout.py`, guest = host addresses below 2^39).
- [ ] DKB's host (threads, IPC, fs/RomFS, time, account, applet, hid) with the services SMG2 asks for; log every
      unknown call.
- [ ] `nv::InitializeGraphics`/`SetGraphicsAllocator` as host no-ops; `vi` layer and native window as the host
      window.
- **Milestone:** the game leaves `nnMain`, mounts the RomFS, reads `hagi.config` and reaches its first
  `vkCreateInstance`.

## F2 — Vulkan by forwarding

- [ ] Each of the 99 `vk*` imports becomes a thunk into the host Vulkan loader. ARM64 and x86-64 are both LP64, so
      structs share their layout; only pointers (if guest != host), callbacks (allocators, debug) and handles of
      dispatchable objects need care.
- [ ] WSI: `vkCreateViSurfaceNN` becomes a host surface (SDL3/Win32); swapchain and present follow the host window.
- [ ] Device features and extensions: ask the host only for what the game enables; drop NVIDIA-only ones.
- **Milestone:** first picture (Nintendo logo or title screen) with 0 validation errors.

## F3 — Shaders

- [ ] Every shader module of the first stage accepted by the host driver (`spirv-val` + validation layers).
- [ ] Pipeline cache: the game's NVIDIA caches are not passed to the host; our own cache lives in the install.

## F4 — Playable

- [ ] Controls: Wii pointer from gyro or mouse (`docs/controls.md`), Joy-Con/Pro layouts.
- [ ] Audio: Hagi's DSP HLE output into the audio renderer (`runtime/audren.c`).
- [ ] Saves.
- [ ] Movies: `movie::` HLE with a host H.264 decoder, as `runtime/ov_codec.c` does for `nn::codec`.
- **Milestone:** title screen to the end of the first galaxy.

## F5+ — Finish

- [ ] Stability (crash-free first galaxy, several runs).
- [ ] Performance: steady 60 fps on the target machine, measured with the perf overlay.
- [ ] Picture: resolution scale, widescreen.
- [ ] Linux build.
- [ ] Installer and RecompLauncher entry.
- [ ] F1 menu, mods.
