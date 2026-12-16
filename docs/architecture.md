# Architecture

How the Switch release of *Super Mario Galaxy 2* becomes a native x86-64 program for Windows and Linux. The upstream
projects it builds on are listed under Credits in the [README](../README.md); the plan and the findings with numbers
are in [galaxy-plan.md](galaxy-plan.md).

## The game on the Switch

The Switch release (title 0100FD8022DAA000, update 1.3.1) is not an emulator in the usual sense: Nintendo's Wii code
was statically translated to ARM64 and runs inside Hagi, a Wii hardware layer linked into the same executable. Hagi
draws the Wii's GX output with Vulkan, through the NVIDIA driver that ships in the ExeFS (`subsdk4`), and plays the
Wii DSP's mix through `nn::audio` AudioOut. So the program this port lifts is an ordinary Switch ARM64 application
that talks to Vulkan, not to NVN.

## Pipeline

### 1. Input

- The ExeFS of update 1.3.1 (`main`, `subsdk2`, `sdk`, `main.npdm`) and the RomFS with the base and the update merged,
  as folders, from the player's own dump. No keys are needed.
- Verification: `tools/data/expected-smg2v131.json` holds the SHA-256 of each ExeFS module; any other build is refused.
- The RomFS (6757 files: `arc`, `png`, `aw`, `ast`, ...; no movie files) is packed into `romfs.bin` with an index, or
  read in place.

### 2. CPU: lift ARM64 to C

- Modules: `main`, `subsdk2` and `sdk` (46,564 + 58 + 39,761 functions). `rtld` is dropped and linking is done by the
  host. `subsdk4` (the NVIDIA driver) is not loaded: its Vulkan entry points are answered by the host (below).
- The lifter is DKB Recomp's, from LAS Recomp's decoder (`lifter.py`) and NEON/FP lowering (`simd_c.py`, `simd.h`), MIT:
  one C function per guest function, direct calls for `BL`, an address-keyed table for indirect branches, jump tables
  resolved by our own symbolic pass, NZCV and the most used registers kept in C locals (`recomp/flags.py`,
  `recomp/regs.py`).
- Memory: guest address equals host address, `main` at 0x7000000000, all below 2^39. `recomp/layout.py` alone decides
  module bases.
- Indirect branches go through `rt_dispatch` (`runtime/dispatch.c`), which looks the target up in the address table and
  tail-calls it.
- Testing: the differential harness checks every lifted instruction class against Unicorn (test-only, never linked
  into the game).
- Patches (`recomp/patches-smg2v131.txt`): 42 spin-wait gates for loops that poll another thread's writes (the
  DSPInit wait at main+0x53fa44 hung without one).

### 3. Host

- Horizon services at the `nn::*` function level, from DKB Recomp: threads and synchronisation, memory, fs/RomFS and
  save storage, time, account, applet, HID and AudioOut (`runtime/ov_audio_out.c`, interleaved PCM16 at 48 kHz).
  Overrides replace guest functions by symbol (`HOST_OVERRIDE(sym, fn)`).
- `movie::MediaData` and its allocator are stubbed (`runtime/ov_movie_media.c`); the game has no movie files.
- Input: SDL3 gamepads, keyboard and mouse mapped onto the Npad state the game reads (`runtime/input.c`,
  `runtime/ov_input.c`). The Wii pointer comes from the six-axis state the game reads through GetQuaternion: a
  controller's gyro, or the mouse fed as a gyro into the same fusion (`runtime/motion_fusion.c`,
  `motion_feed_mouse`). The game reads only the orientation; an exact identity means "no pointer".
- Settings and menu: every key with its default is in one table (`runtime/cfg.c`), read from `galaxy.ini` and
  `GALAXY_*` variables and written back when the in-game menu changes it. The menu and the performance overlay are
  Dear ImGui (`runtime/ui/`); their text is in `runtime/ui_text.c`.
- OS calls the host makes go through `runtime/platform/` (`win32.c`, `linux.c`, `darwin.c`).

#### Threads and cores

Every guest thread is a host thread. The game assumes Horizon's scheduler: three application cores, a thread runs only
on a core in its affinity mask, and a higher-priority thread takes a core from a lower-priority one.

- Three virtual cores. A guest thread runs guest code only while it holds a core; the others wait in a
  priority-ordered list.
- Preemption: when a waiting thread has a better priority than a holder on a core it may use, the holder is flagged and
  gives the core up at its next SVC or indirect call; one that runs too long without either is interrupted
  asynchronously (`GALAXY_ASYNC_PREEMPT`).
- Host work gives the core back: queue submits, presents and `nn::fs` calls run without a core, as the Switch blocks
  those threads in IPC.
- Spin waits: loops that only another thread can end send their back-edges through `rt_spin_gate`, which pauses the
  core once per pass and hands it to a waiter.

### 4. Graphics: Vulkan by forwarding

- Each of the game's 99 `vk*` imports is a thunk into the host's Vulkan loader (`runtime/vk_guest.c`). Guest pointers
  are host pointers and AArch64 and x86-64 lay out Vulkan's structs alike, so most calls pass their integer arguments
  through unchanged. Allocation callbacks (guest code) are dropped; device extensions the host lacks are dropped.
- The window: `vkCreateViSurfaceNN` becomes the host window's surface. The game gets a virtual swapchain of the size it
  asks for (1920x1080, 2 images); each present blits it, letterboxed, into the window's real swapchain. The F1 menu
  and the performance overlay draw after that blit, with dynamic rendering.
- What the game does that the validation layer rejects is fixed on the way through: render passes split around copies,
  query resets and barriers, image layouts made GENERAL, barrier stage masks widened, mapped ranges aligned, and the
  game's SPIR-V patched for layout and dual-source blending (`spirv_fix_layout`, `spirv_fix_dual_src`). A run from the
  title to Sky Station Galaxy has 0 validation errors (`GALAXY_VK_VALIDATION=1`).
- The game's NVIDIA pipeline cache data is passed to the host driver, which ignores what it cannot use; a cold and a
  warm driver cache give the same frame times.

### 5. Toolchain

- Generated C: Clang + LLD (MSYS2 UCRT64 for development, a bundled llvm-mingw in the setup). The generated code uses
  GNU extensions (`__int128`, `musttail`, vector types) that `cl.exe` cannot compile.
- Host code: the same Clang, C11; the menu is C++ (Dear ImGui).
- Builds: `tools/build_game.py` writes a Ninja file and runs Ninja.
- Players: the installer ([installer.md](installer.md)) lifts and builds the game code on the player's machine, so no
  recompiled code is ever distributed.
