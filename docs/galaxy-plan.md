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
- [x] Game pinning (#1): `tools/data/expected-smg2v0.json` and `expected-smg2v131.json` (title id, ExeFS hashes,
      base RomFS file count 6,751), written by `tools/game_expected.py`. DKB's NSP extractor
      `tools/extract.py` went with the TotK setup path (#20); the installer reads ExeFS/RomFS folders.
- [x] Lift `main` + `sdk` + `subsdk2` of 1.3.1 (not subsdk0/1/3/4): 46,564 + 39,761 + 58 functions, 248 MB of C in
      38 s, **0 unsupported instructions**.
- [x] Support whatever the census finds: nothing to add, the DKB lifter covers SMG2's code.
- [x] Imports of the skipped modules resolve at load time: unresolved ones become stubs that stop with their name.
- [x] The lifter checks on Galaxy (tier 3, smg2v131). `diff-func` (#70): the harness read the 2.8 GB main image
      with a 32-bit ftell and stopped before any case; now 768 functions picked, 3888 cases on 602 functions, 0
      failing (jump_table 137, calls 391, loop 264, simd 141). `jumptables_check.py` (#71): a definition Capstone
      cannot decode is now "not a constant"; main 470 resolved, 372 agree, 0 disagree (6 oracle wrong, 92 only
      ours); sdk 598 resolved, 497 agree, 0 disagree.
- **Milestone reached (15/12/2026):** 251 objects compile in 75.9 s and link in 0.4 s into a 91.6 MiB exe.

## F1 — OS: Horizon

- [x] Memory layout with the 2.8 GB bss: the module window is 4 GiB (kernel region and host-function window moved
      to 0x71_0000_0000), the dispatch table covers 4 GiB of guest span, and MapMemory takes thread stacks from module
      bss.
- [x] DKB's host with what SMG2 asks for: `oe` recording, `account` open users, RomFS cache size and directory
      listing, cache storage 0, directory entry count/clean/rename, and the hid calls for touch, six-axis, hold type
      and single `GetNpadState`.
- [x] `nv::InitializeGraphics`/`SetGraphicsAllocator`: DKB's overrides already cover them.
- **Milestone reached (15/12/2026):** the game leaves `nnMain`, mounts the RomFS, save and cache storage, opens
  the user and the controllers and stops at its first Vulkan call, `vkGetInstanceProcAddr`.

## F2 — Vulkan by forwarding

- [x] Each of the 99 `vk*` imports becomes a thunk into the host Vulkan loader (#3, `runtime/vk_guest.c`). Guest
      pointers are host pointers and structs share their layout, so most calls pass their ten integer arguments
      through; allocators are dropped and `vkGetInstanceProcAddr` returns our thunks. `vkCmdPipelineBarrier` widens
      stage masks that miss their access masks (the game pairs HOST with TRANSFER_WRITE).
- [x] WSI (#3): `vkCreateViSurfaceNN` becomes the host window's surface. The game gets a virtual swapchain of its own
      size and format (1920x1080, R8G8B8A8, 2 images); each present blits it, letterboxed, into the window's FIFO
      swapchain. Title screen at about 52 presents a second (2100 by 40 s, muted).
- [x] Device features and extensions (#3): extensions the host lacks are dropped; the RTX 5060 Ti takes the rest.
- Also needed on the way (#3): AudioOut HLE (`runtime/ov_audio_out.c`, PCM16 48 kHz 6 ch), `movie::MediaData`
  stubs, and 42 spin-wait gates (`recomp/patches-smg2v131.txt`, the DSPInit wait at main+0x53fa44 hung without one).
- [x] 0 validation errors: 83 in a 30 s run before, 0 in a 65 s run now (runtime/vk_guest.c: render passes split
      around copies, query resets and barriers; every image layout made GENERAL; game SPIR-V layout and dual-source
      fixes; mapped ranges aligned). The NVIDIA driver no longer crashes with validation on.
      Seen once since (16/12, one 35 s run of about 30): vkQueueSubmit expected an image in PREINITIALIZED that was
      in GENERAL. Fixed in #55: the host moves each PREINITIALIZED image to GENERAL once, ahead of the next game submit,
      and the game's barriers start from GENERAL; 0 errors in 7 short runs and 2 runs to Sky Station since.
      A later Sky Station scene (a dialogue near frame 31000, reached in one run of eight) drew with combined image
      sampler descriptors whose image view is null: 10 validation errors. #62 enables VK_EXT_robustness2's
      nullDescriptor at vkCreateDevice, which makes those valid (they read zero, as on the Switch driver); the scene
      has not been reached again to see it.
- **Milestone (reached):** first picture (Nintendo logo or title screen) with 0 validation errors.

## F3 — Shaders

- [x] Every shader module of the first stage accepted by the host driver (`spirv-val` + validation layers): the
      validation layer checks each one, 0 errors through the title screen after the SPIR-V fixes in
      `runtime/vk_guest.c` (`spirv_fix_layout`, `spirv_fix_dual_src`).
- [x] Pipeline cache: not needed. The game's vkCreatePipelineCache data is the Switch's NVIDIA cache, which the host
      driver ignores (header mismatch). Measured 15/12 through the prologue into Sky Station with the driver's disk
      cache off (`__GL_SHADER_DISK_CACHE=0`) and on: the same 60.0 fps mean, the same 1% lows (51.9-55.6) and the same
      worst frames at the same frame numbers (21438: 40-41 ms, 24148: 51-52 ms), so the hitches are the game's own
      loads, not pipeline builds.
      Seen meanwhile: 4 runs (out of about 40) stopped after the swapchain was made, with no logo by 30 s, most of
      them right after a rebuild. Not the driver's shader cache: 5 runs with `__GL_SHADER_DISK_CACHE=0` and 9 more
      (one right after a rebuild) with the stall watchdog at 20 s all reached the logo. When it comes back, the
      watchdog (`GALAXY_STALL_DUMP`, armed by the guest presents since #9) logs who holds each core.

## F4 — Playable

- [x] Controls: Wii pointer from gyro or mouse (`docs/controls.md`), Joy-Con/Pro layouts.
      Buttons reach the game (#11): the style-set update event is signalled at its bind, without which Galaxy never
      called GetNpadState; A on the title opens the file select ("Press R" for the pointer). GALAXY_INPUT_SCRIPT runs on
      the forwarded path (its clock steps on each present). Next: the pointer (R, gyro or mouse).
      Pointer, first attempt (stalled once): the mouse fed as gyro reaches the sensor ("first six-axis read with live
      motion"), and on the file select the game reads the stored states (main+0x5bcf50, 7133 calls in 46 s), but no
      pointer is drawn, with or without R. main+0x5bc7d0 polls GetSixAxisSensorState per sensor; main+0x5bc8a8 only
      remaps the axes for a single Joy-Con (style bits 3/4), FullKey passes unchanged. Next: find the vtable caller of
      main+0x5bcf50 and what it needs (direction, angle, or a style other than FullKey).
      Pointer, second attempt (stalled; sent to the reviewer, branch pr/pointer-at-rest): main+0x5bcf50 is slot 3
      of a sensor class (vtable main+0x98bab8: count, state[i], IsSixAxisSensorAtRest(handle[i]), handle[i]); the
      at-rest answer was a constant true and now follows the live gyro, and the mouse feeds the gyro, but the file
      select still draws no pointer.
      Pointer shown (#27): the game takes an exactly identity orientation for an unreported sensor, and the fusion
      reports exactly that face up; live states now carry a 1e-6 rad yaw. Holding R shows the pointer, and the mouse
      (no pad gyro) moves it right and left and it holds (120 counts: 63 px of 480, held 3 s; 0 validation errors).
      Vertical (#30): the "left instead of down" was the input script's R hold recentring mid-test; the reviewer also
      found that yaw about the controller's own z rolls a pitched controller, so mouse yaw now turns about the reference
      up. All four directions follow the mouse and hold (right 120 counts +58 px, down 60 +28 px, left 210 -100 px,
      up 120 -57 px, of 480x270; 0 validation errors). Pad gyro: a player on 0.1.0 (RecompLauncher report, RTX 5070)
      aims the pointer with a controller's gyro and turns "Gyro-Motion Control" off to hide it. Single Joy-Con
      styles stay untested (no Joy-Con here).
      The SDK counter: rt_tick_hz returned the Switch 2's 31.25 MHz for Galaxy while CNTFRQ_EL0 reads 19.2 MHz, so the
      SDK's time ran 1.63x fast; Galaxy now uses 19.2 MHz (#12).
- [x] Audio: Hagi mixes its DSP itself and plays the mix through AudioOut (`runtime/ov_audio_out.c`, PCM16 48 kHz,
      6 channels), not the audio renderer. The level log (#25) shows the game's sound arriving in real time: the first
      sound 5.6 s after the first buffer, then 469-471 buffers of 1,024 frames per 10 s, peaks 16,494-20,529 of
      32,768 on the title and the file select. Runs stay muted; the mix has not been judged by ear.
- [x] Saves. A new game file goes through the host save (`profile-smg2v131/save`, committed with each nn::fs Commit):
      from the file select (D-pad right and A, "create a new file?" Yes, an icon) the game wrote MarioGalaxy/GameData.bin
      (12,448 bytes, 3 commits of 5-9 ms) and started the storybook prologue; the next run's file select shows file 1
      with Mario's icon. 0 validation errors. The file select also answers the D-pad without the pointer.
- [x] Movies: none. The RomFS has no movie files, so the VP9 decoders and libvpx were removed.
- **Milestone:** title screen to the end of the first galaxy.
  Reached 15/12 (muted, scripted input, fresh save): new file in Normal mode (the Switch release asks Assist or
  Normal), the storybook prologue with its 2D and 3D parts (spin = Y held about 20 frames; a 6-frame press does not
  spin), Bowser's attack, then Sky Station Galaxy playable full screen: Mario runs, spins, collects, the HUD shows.
  About 10 min per run at 60.0 fps mean, 1% low 52-56, no frame over 100 ms, 0 validation errors, no crash in five
  runs. Left: the rest of the galaxy to its Power Star, played by hand.

## F5+ — Finish

- [ ] Our own code base, nothing left of DKB but the credits (README, THIRD_PARTY_NOTICES.md). Measured 15/12: 3419
      `GALAXY_` names, 36 files named dkb/bananza, 685 "Bananza" mentions in 172 files. One PR each:
      Decision (15/12): strip the runtime to what Galaxy runs, not only rename. The NVN-to-Vulkan path (about 57k of
      the runtime's 266k lines, with DLSS/FSR/frame generation tied to it), the Bananza and TotK targets and their
      patches go; upscalers and frame generation come back later, written for the forwarded path (git keeps the old
      code for reference).
  - [x] Bananza's camera, HUD and map screen modules, and the menu's Bananza-only picture rows (draw distance,
        shadows, HUD) (#13).
  - [ ] Bananza's widescreen (dkb_wide), its installer (with the shader translator tools/xlate, the shader census and
        cache scripts, fsr4fi), patches-dkb*, the dkb targets; the dkb-* workflows become galaxy-*.
        Done so far: the FSR 4, FSR 4 frame generation pack and DLSS steps (#18); TotK's NSP setup path with
        extract.py, hactool and the totk release game (#20, 2,483 lines out); the shader translator and shader
        preparation (#21, 73,248 lines out); Bananza's wide and button prompt overlays (#22); the setup targets
        smg2v131 from an exefs/romfs folder (#23: a real install from the dump runs in 128 s with the lift and the
        compile, 2.7 GB with the packed RomFS, and the installed game reaches the file select at 26 s with 0
        validation errors). Left: .nup/.nx readers outside the installer, patches-dkb*, workflow names, a
        llvm-mingw toolchain the setup finds by itself (this machine needed --toolchain and --deps).
  - [x] The NVN path and what only it uses: the NVN front end, the NVN-to-Vulkan back end, the shader translator's
        runtime side, ASTC, the upscalers and frame generation, Metal, the start-up screen, the flight recorder, the
        `--shot`/`GALAXY_SHOTS` captures, `GALAXY_GPU`, the graphics probes and their tests; the menu lost its Graphics tab
        and the NVN rows of the others. 587 files, 203,790 lines out. vk_guest.c is the only graphics path;
        `--seconds S` now ends a Galaxy run (10 s: 601 frames, 0 validation errors). File select still at 26 s.
  - [x] The NVN analysis tools: flight_view, hdr_frame_stats, geometry_body_footprint, the native asset converters,
        xlate_smoke and replay_shader_failure, with their 5 tests (tier 0: 30 pass, 3 skip, 1 xfail). The translator
        (tools/xlate), the shader census and cache scripts and fsr4fi feed the Bananza installer and go with it below.
  - [x] Menu texts (ui_text) and cfg keys left without a reader: 248 cfg keys and the preset table out, 257 text ids
        (1027 entries) out, galaxy.ini.example 276 lines shorter. File select at 26 s, 0 validation errors, F1 tabs draw.
  - [x] The TotK targets and patches, and boot.c's TotK checkpoints: `rt_game_version`, `RT_V111`/`RT_V143` and every
        branch on them, the TotK init/checkpoint checks, the TotK SDK audio client probe, the player-position probe,
        patches-v111/v121/v143 and the TotK expected hashes. `--probe-loader` now checks Galaxy's own counts (11
        failures to 1: the 7 `movie::` imports still unresolved); `--probe-ipc` passes. The TotK installer, extractor
        and release tooling leave with the installer item.
  - [x] Rename the `DKB_` prefix (settings, environment, tests, docs, scripts) to `GALAXY_` (#40: 140 files, 1584 lines;
        the history docs and tools/vendor keep theirs).
  - [x] `--probe-services` for Galaxy. Was Bananza's: 215 failures, then a fatal for nvnBootstrapLoader.
        Overrides no relocation of Galaxy's modules takes (`--probe-loader`, 263 installed throughout): 83. #59
        removed the 20 named in no module; #60 the 50 more that only sdk exports (oe, prepo, time, pl shared fonts,
        hid GetNpadStates/keyboard/mouse, hardware Opus, nfp GetState, swkbd, nv devtools allocator, nifm, bcat, aoc,
        account) with the probe cases that called them, the jcms-abi and system_services tests, and 29 Russian menu
        texts that were missing (Amiibo, controller device, shortcuts). The probe now runs to the end: 36 of 2170
        checks fail, every one an override Galaxy binds with no probe case yet. #61 adds those cases (AudioOut
        without a device: open, append, release with its event, close; the public hid six-axis and vibration names,
        touch, hold type, Joy-Con assignment, the style-set event; nfp Unmount; oe exit-request and recording;
        account open users) and the probe passes: 123 of 123 probed overrides bound and called (tier 3
        exe-probe-services no longer a known failure). Left: the 12 nn::fs and _longjmp no relocation takes.
  - [ ] Rewrite what still says Bananza or DKB in comments and docs. Done (15/12): the leftover DKB files, hashes and
        default build paths (#41), the installer module and release key (#42), testing.md (#43), the NVN-era docs
        and requirements.md (#44), architecture.md (#45), F1 > Controls' button texts in four languages (#46) and
        controls.md (#47). Left: 109 "Bananza" lines in 48 files (installer.md most) and 347 "dkb" lines in 55
        files, mostly comments and internal names. The Amiibo tab stays: main imports 14 `nn::nfp` functions.
        23/12: the Linux and macOS packages' README-SETUP, setup.sh and .desktop texts described Bananza (#89);
        Bananza's scenario runner, save warp and scenarios, broken since --shot left with the NVN path (#90); the
        third-party notices named dkb.exe (#92). Left: internal ids (installer message ids `dkb.*`, step ids
        `dkb_*`, the `dkb_ovr` section, the `dkb-prof` header) and provenance comments.
  - [x] Systems only Bananza used (23/12-25/12): the direct mouse camera (#97); the audio renderer with its mixer,
        effects and the Eglantine resampler (#98: Galaxy makes no IPC call, a traced 20 s run has no SVC 0x1F, 0x21
        or 0x22, and it plays through AudioOut; `--probe-ipc` passes and is no longer a known failure); 33 menu text
        ids no code read (#100, 132 strings); 16 settings no code read (#101). The kernel probe's arbiter check
        expected the wrong value for SignalAndModifyByWaitingCountIfEqual and failed on DKB's builds too (#99, with
        Horizon's rule as Eden has it: `--probe-kernel` 3 of 3).

- [ ] Stability (crash-free first galaxy, several runs).
- [ ] Performance: steady 60 fps on the target machine, measured with the perf overlay. Title screen (#9,
      `GALAXY_TRACE=perf`, muted): 59.0-60.7 fps per 60 frames, 16.7 ms average, single frames up to 27-40 ms.
      Prologue and Sky Station Galaxy (15/12, user's 5700X + 5060 Ti, muted): 60.0 fps mean per 60 s window,
      1% low 52-56, at most 3 frames over 25 ms per minute, none over 100 ms; GPU about 5 %.
      16/12, with GALAXY_TRACE=perf and validation, ten runs to Sky Station: mean 59.99 fps, 1% window 59.3-59.7,
      worst 50-54 ms in eight; two had 3-4 windows with frames of 100-215 ms (frames 18420-18600 in one, 36480-36960
      in the other, with Mario taking damage), all of it outside the forwarded calls (the game's own CPU time). Two
      700 s runs with the sampling profiler (GALAXY_PROFILE_SLOW=80, which writes the threads' stacks of any frame
      over 80 ms) caught none: worst 56.5 and 60.5 ms, the profiler itself costing about 5 fps of 1% low. Open: catch
      one with the profiler on (tools/prof_report.py reads the dump).
      23/12, four 300 s runs to Sky Station: two clean (59.97 fps mean, worst window 57.2), two with a slow stretch:
      about 70 windows at 35-55 fps (frames 9300-11000; the render thread busy 22.65 ms a frame instead of 16.70, no
      shader, texture, pipeline or fence wait), and one of 17 windows down to 45.5. A run with GALAXY_PROFILE_SLOW=28
      wrote 28 dumps, but the sampler itself stalled (`tgap ... stop 2086.7`: 2.1 s suspending one thread), slowing
      the game to frame 3960 in 300 s, so they show the profiler, not the game. Third attempt without a result;
      next: GALAXY_PROFILE_FRAMES over a slow stretch's window, or ETW (wpr) from outside the process.
      GALAXY_CORE_DIAG=1 (two runs, one with a stretch at frames 17040-17340, 42-48 fps): in the stretch the ready
      threads wait 5.3-6.2 ms per frame behind owners of equal or better priority ("eq", 0.8 ms before it); the owners
      are the game's main thread 0x1001 (p45, 1.7-2.3 ms/frame) and 0x1006 (p58, 1.3 ms/frame) running game code, not
      host calls; host-call waits rise only to 0.9 ms. So the game's threads need more core time there, as if the
      guest cores ran slower. Not SMT: with GALAXY_ONE_PER_CORE=1 (one logical processor per physical core) one run in
      four still had a stretch (opc2: 58.18 fps mean, worst window 31.3, 23 windows under 55; the others 59.96-60.00).
      Fourth attempt without a fix; next: per-thread CPU time (plat_thread_cpu_ns) of the core threads across a
      stretch, to tell slower cores from more work.
- [x] Memory: the process commits 8.2 GB (GALAXY_MEM_REPORT, 16/12): modules 2706 MiB (main's bss), other private
      5018-5375 MiB, image 439-460. Of the private part, one 2702 MiB run is runtime/dispatch.c's flat table (4 bytes
      per 4 guest bytes from main's first function to sdk's last, so it spans main's 2.8 GB bss; about 13 MB of it is
      code). It is commit charge, not RAM (the gap is never written). The game's own Vulkan allocations are about 1.7
      GB (1369 MiB device-local, 288 MiB host-visible), its heap 7 MiB whatever the pool says. Done (23/12): the
      table leaves out the largest run of slots without a function start (main's bss), one subtraction and compare
      in runtime/dispatch.c slot_of; the table is 14.9 MiB instead of 2702, the process commits 5102 MiB at exit of a
      60 s run instead of 7804. Lookup bench 11.4-15.2 ns per start (base 11.7-12.3, noise); Sky Station 300 s:
      59.97 fps mean, worst window 57.2 (base 59.59, 45.5); 0 validation errors; selftest and tier 0-1 pass.
- [ ] Picture: resolution scale, widescreen.
      Layer crop (#52): nn::vi::SetLayerCrop is honoured. The game keeps a 1920x1080 swapchain and crops it to
      1104x816 (start-up) and 1200x960 (the storybook prologue, Peach's letter); the window showed those scenes in the
      top-left corner over the 3D scene, now scaled to the whole picture as the Switch does. 0 validation errors.
      Resolution (17/12): Hagi reads its render scale from the RomFS's hagi.config, `Hagi > Nx > Gpu > Console|
      Handheld > Upscale` (main+0x67520 reads it; main+0x669e8 and main+0x5cd4c0 store it at +0x4f2e80 of the GX
      object), times the Wii's 640-wide frame: the shipped 3 gives the 1920x1584 EFB and the 1920x1080 picture. A mod
      replacing hagi.config with 2 renders everything at 2/3 (1280x1056, 1280x720), so the value is live; 6 (what
      `Oz`, the Switch 2 block, ships) still renders at 3, clamped somewhere not found yet. A mod adding
      hagi-override.config (which the game also opens) with only that key changed nothing. Why 6 stays at 3: the EFB
      images are created at a fixed 1920x1584 (main+0x62dbec/0x62dbf0, `mov w2, #0x630; mov w1, #0x780`, then the
      image setup main+0x7b354, three images through main+0x4ec78), the 3x size; the scale only picks how much of
      them a frame uses. Open: a higher scale needs those sizes and the 1920x1080 output patched in
      recomp/patches-smg2v131.txt, and the clamp found; nothing to gain below 3 (the GPU is 5 % busy).
      Scale 6 tried (23/12, a patch set off by default, not merged): the clamp is `scale = x == 0 ? 1 : min(x, 3)`
      at main+0x62d6a0/0x62d6bc (the EFB setup) and main+0x59c5c/0x59c60 (a copy of the settings); with those raised
      to 6 and the EFB at 3840x3168, the frame renders at 3840x3168 and its output at 3840x2160, 0 validation errors,
      but the game's swapchain stays 1920x1080 (created at main+0x71038, `mov w4, #0x780; mov w5, #0x438`; docked or
      handheld sizes picked at main+0x70900 and main+0x5c09ec; a 1920x1080 cap at main+0x558), so only the top-left
      quarter of the picture reaches the window, the rest stale. Speed at Sky Station with the larger EFB: 59.34 fps
      mean, windows down to 46. Stuck twice: a 4K mode needs all of those sites together and an output check, and
      the RTX 5060 Ti does not hold 60 there; left for later.
- [ ] Linux build. CI (15/12, galaxy-linux.yml, run 49696421476): the runtime compiles for Linux in the compile gate
      and the self-contained AppImage builds and passes its `--selftest` under xvfb (#34). Players run it now: 0.1.1
      fixed the start ("loader: 3 modules in the layout", #76, #77) and 0.1.2 the first frame on Wayland (the surface's
      0xFFFFFFFF extent passed on, VK_ERROR_OUT_OF_DEVICE_MEMORY, #79, #80). Open: a Linux run of our own (WSL needs
      virtualization switched on in the firmware and "Virtual Machine Platform" enabled, 23/12), and the SteamOS
      report below.
- [x] Installer and RecompLauncher entry. 0.1.0-rc1 published as a GitHub pre-release (15/12, #37: Windows zip,
      launcher, manifest, Linux tarball and AppImage, macOS zip). Setup from the dump: 106 s, 2.7 GB, the installed
      game runs with 0 validation errors. RecompLauncher's own steps, run by hand on a release folder from
      make_release.py (16/12): `Galaxy-Setup.exe --prepare --source=<folder with exefs/ and romfs/> --dest
      <install>/game` exits 0 in 107 s and writes `.galaxy-setup-done`; `--play <install>/game` starts the game,
      the script's presses land, 0 validation errors. The setup refuses junctions in the source on purpose.
      Open: the launcher installs only a full release; a pre-release reaches it only as a beta its team opens
      (its DEVELOPERS.md, "Betas"), so the in-app install waits for the user to ask for a beta or publish a full
      release. 0.1.0 (17/12) is the first full release, 0.1.1 to 0.1.4 its fixes; RecompLauncher counts 1,283
      downloads and 61 PCs in 90 days (23/12). RecompLauncher picks a release's file by the system and processor in
      its name: with "windows" alone on the tools zip it took Galaxy-Launcher.exe (an 87 KB download, a player's
      "setup files is missing?"); since 0.1.3 the files are `-windows-x64.zip` and `-linux-x86_64.AppImage` (#84).
      The release workflow no longer fetches refs/, whose Eglantine host answered 403 to the AppImage job (#91).
- [ ] Player reports (RecompLauncher, 25/12: 10 reports on the page, score 52 "Mixed"). The logs players attach are
      in the developer hub (the user's login):
      - RX 7900 XT, graphical glitches and no wide or ultrawide picture (0.1.1): its RomFS has 6,772 files
        (2,831,277,837 bytes packed), not the 6,757 of the base game merged with 1.3.1, so it comes from another
        update or has files added, and it ran with 1.3.1's code; setup only warned that extra files are used as they
        are. The window was 5120x1369 (a super-ultrawide monitor); 58-60 fps, no error lines.
      - Radeon 780M, setup problems and graphical bugs (0.1.1): the right RomFS (6,757 files, read in place from a
        folder); 25 minutes at 60 fps after a first minute at 38.9 fps (1% low 13.4), the first sound 45 s after the
        first buffer; no error lines and no word on what the glitches look like.
      - SteamOS, Ryzen Z1 Extreme with 12 GB (0.1.1): setup stopped at "Compiling galaxy" with exit code 1 after
        88 s, no compile log attached. The installer passes a fixed `--jobs 6`, which overrides build_game.py's
        memory budget (768 MiB a job within 80 % of RAM).
      - Windows, RTX 4060 Ti, "setup files is missing?" (0.1.1, no log): the file names 0.1.3 fixed (#84).
      - macOS on an M2 (0.1.1): runs after the player's own fixes, with the right RomFS.
      - Good runs on an RTX 3060, an RTX 5070 and an RTX 4060 (0.1.4).
      AMD and SteamOS are untested here (one NVIDIA machine). Open: what the AMD glitches are with a 1.3.1 RomFS,
      and ultrawide (the Picture item).
- [ ] Update 1.4.0 (#81): the game now has update 1.4.0; setup refuses it by hash. Needs a 1.4.0 dump to lift and
      check (layout, patch table, hashes); none here yet.
- [x] F1 menu, mods. The menu and the perf overlay draw over the forwarded path (#10: after the window blit, with
      dynamic rendering; the instance asks for API 1.3), in the galaxy theme with the port's star; 0 validation
      errors with both open. Done since: the Controls tab describes Galaxy's buttons (#46); the Graphics options left
      with the NVN path, and the rows that did nothing went (HDR #59, Music volume and Audio channels #66, Direct
      mouse camera #67); the GPU choice works again (#58); the full overlay's five NVN wait rows, always 0 here, go
      (#72). Mods: a RomFS mod in the mods folder replacing hagi.config loads ("RomFS mods: scale6 (scale6): 1 files
      (1 replace, 0 add)") and takes effect (Upscale 2 renders at 1280x720, 17/12 and 23/12).
      Checked 15/12 on the installed build: F1 opens and closes over the game ("Galaxy Recomp 0.1.0+c62717f, jogo
      1.3.1"), 0.12 ms CPU per open frame, 0 validation errors. The full overlay shows 60 FPS 16.7 ms (max 17.3),
      GPU 5 %, VRAM 2.9 of 8 GB, game CPU 14 %, game RAM 1.8 GB; its GPU breakdown rows (frame preparation, busy,
      pipeline and shader waits) read 0 on the forwarded path; #72 removes them.

## F6 — The whole game (the 1.0.0 line)

Versions stay 0.x until the game can be finished from start to end and is stable; that release is 1.0.0.

- [ ] Every world reached. The furthest point played here is World 1's first galaxy (Sky Station); past it, players'
      reports are the main source. Each galaxy reached, with the version and any fault seen, goes here.
- [ ] Saves across a long play: several worlds, quitting and reloading at each.
