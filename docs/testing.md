# Testing DKB Recomp

This guide is for running DKB Recomp on your own PC and reporting what happens. You build it from source with your own
copy of the game. Nothing from the game is in this repository, and nothing you build from it may be shared: not the
executable, not the generated code, not the shader cache.

## What you need

- Windows 10 or 11 on an x86-64 CPU with AVX2.
- 16 GB of RAM plus a large page file (32 GB is comfortable). The game commits about 14 GB (13.5 GiB at the start, 13.75 GiB after 40 minutes in the tutorial and first mine,
  rising about 6 MB per minute, peak 15.3 GiB; sessions over an hour are untested), so close other large programs first.
- A GPU with Vulkan 1.3 and a current driver.
- About 15 GB free for the build (the packed RomFS is about 9 GB), besides the space your dump takes.
- *Donkey Kong Bananza* base version 1.0.0 or update 3.2.0 (title version 458752), dumped from your own Switch 2: the
  ExeFS (`main`, `sdk`, `main.npdm`) and the RomFS as a folder, or a `.nup` file. The installer picks the target by the
  `main` hash and, for 3.2.0 only, keeps the generated C and objects in `temp/gen` and `temp/build` so a second install
  does not relift or recompile; the base install removes them. This project does not explain how to dump the game.
  A `.nup` file (the container Eglantine and Eden load) goes straight to the installer (`--nup`, [installer.md](installer.md)).
  For a build by hand, `tools/extract_nup.py` writes the folders: `python tools\extract_nup.py <game>.nup --list` shows
  the packages, and `python tools\extract_nup.py <game>.nup --select latest --out build\extracted\dkb-dump` writes
  `exefs` and `romfs` there as Eglantine runs them (the newest update's ExeFS, the base RomFS with the update's laid
  over it; `--select base` for 1.0.0), checking every file's SHA-256. Pass those two folders to the commands in the
  README, with `dkb458752` and `recomp\patches-dkb458752.txt` in place of `dkb100` for 3.2.0.

On Apple Silicon macOS the same steps work ([building.md](building.md), "macOS"): the commands use
`.venv/bin/python`, the executable is `build/smg2v131/dkb`, and the renderer is MoltenVK. The game boots to the mode
select, but the destructible terrain is not drawn yet, because Metal has no geometry stage.

## Build

Install the toolchain from [building.md](building.md) (MSYS2 UCRT64 Clang, Ninja, Python 3.12 in `.venv`, .NET SDK),
then run the commands in the README, "Building from source". The executable ends up in `build\smg2v131\galaxy.exe`.

The generation command must include `--patches recomp\patches-dkb100.txt`. This enables the controller setup patch
that bypasses the game's HID server proxy, which the host does not implement. If you generated the code without
that argument, rerun the README's generation command with it and then rebuild with `tools\build_game.py`.
Rebuilding alone leaves the unpatched generated code in place and the game stops during controller setup.

## Run

```
build\smg2v131\galaxy.exe
```

Run it from inside the repository: it finds the shader translator (`build\xlate\dkb_xlate.exe`) by looking up from
its own folder. The first run translates every shader it meets and is slow; later runs use the cache.

Prepare the shaders once (the Bananza installer does this as its `dkb_shaders` step): the game's own shader files hold
about 18,800 shader stages, and translating one the first time a draw needs it takes about 35 ms, with the draw waiting.
On a first visit to an area that adds up to seconds. These two steps translate them all up front, from your own game
files:

```
.venv\Scripts\python tools\dkb_shader_census.py --version dkb100 --out build\smg2v131
build\smg2v131\galaxy.exe --prepare-shaders
```

The first reads the shader folders of the extracted RomFS (4 seconds) and writes `seed-nvn2.bin` (about 187 MiB) next to
`galaxy.exe`; the second lowers and translates every stage into the shader cache. Each stage is translated with the default
answers (every texture a 2D texture, float vertex inputs and colour outputs), and each vertex stage again for the integer
vertex layouts met so far (Locations 6, 6 and 7, 3 and 4) plus any layout your own `shader-answers.bin` recorded. That
takes about 150 seconds on 20 threads and about 2.9 GB of cache. The pack is deleted afterwards by the installer.
`--prepare-shaders` also builds the driver's pipeline libraries in the same process. The installer instead runs
`--translate-shaders` (translation only) and then `--warm-shaders` (libraries only), so a driver crash in the second
cannot fail the first.

In a cold run of the first area this cut the shaders translated during play from 714 to 62, the worst translation stall
from 6.6 s to 0.34 s, and the 1% low of the last window from 24 to 39 fps. What is left is about 1.4% of the stages the
game loads: 38 embedded in `main` and about 50 whose code is in no file the census reads. They translate on first use, and
play records them. `GALAXY_ANSWER_STATS=1` logs each translation made in play with what made it necessary.

Useful settings, as environment variables (`set NAME=value` in the same Command Prompt):

| Setting | Effect |
| --- | --- |
| `GALAXY_PROFILE_DIR=<folder>` | Use this folder for the save and settings. A new, empty folder gives a fresh start, which is what reports should use. |
| `GALAXY_GPU_NAME=<text>` | Use the first GPU whose name contains this text, on machines with more than one. |
| `GALAXY_GPU=null` | Run without a picture (no Vulkan). Useful to tell CPU and OS bugs from graphics bugs. |
| `GALAXY_GPU=metal` | macOS 26 or later: the native Metal back end in progress ([building.md](building.md), "macOS"). It plays the game with the menu, the window scaling filters, SMAA, the colour settings and the CRT filters; the destructible terrain is not drawn yet. `GALAXY_REPLAY_ASYNC=0` replays on the submitting thread instead of the Metal back end's replay thread, `GALAXY_PIPE_PREBUILD=0` skips its warm-up of the recorded pipelines at boot. |
| `GALAXY_TRACE=perf` | Log the frame time, what holds frames back and the GPU time every 60 frames. For stalls and low frame rates. |
| `GALAXY_TRACE=dirty` | Without the device-local mirror (integrated GPUs, `memory = import`): count the pages the CPU wrote in buffer-bound pools before each submit, logged as `mem: dirty` every 60 frames. A study for the mirror; its write-watch queries cost several ms a frame on a laptop CPU, so `perf` no longer includes it. |
| `GALAXY_AMIIBO=<file>`, `GALAXY_AMIIBO_DIR=<folder>`, `GALAXY_AMIIBO_FOLDER=<subfolder>` | The amiibo tag file at the game's NFC reader (a `.bin` dump of 540, 532 or 572 bytes, or a Flipper Zero `.nfc` file) and the folder the menu's Amiibo tab lists such files from (default: `amiibo` next to the program; `GALAXY_AMIIBO_FOLDER` is the subfolder shown, written by the menu). Unset, `nn::nfp` reports no NFC reader, as before. The file is read each time the game starts looking for a tag, so both are live. `runtime/ov_nfp.c`; [amiibo.md](amiibo.md). |
| `GALAXY_STALL_DUMP=N` | On by default (`5`); `0` turns it off. When no frame has been presented for N seconds after the first 60 frames, a watchdog thread logs the scheduler state as `stall:` lines, then again every 10 s while the stall lasts: each virtual core's owner with its host rip (sampled twice, and whether it is in lifted code), the threads waiting for a core, and every other guest thread's wait (`wkind`, `waddr`, `wobj`, `target`), with priorities, core masks and preempt requests (`kernel.c` `stall_dump`). For hangs: the log then shows what each thread was doing when the game stopped presenting. It only reads under the scheduler lock and reports a lock it cannot get within 200 ms. |
| `GALAXY_DEBUG_MENU=1` (`debug_menu = 1`) | Adds a Debug tab to the settings menu (F1), hidden by default. It shows live numbers from what the runtime already measures: frame rate and frame time, replay time, draws per frame, pipelines built and queued, VRAM used and total, stalls the watchdog reported, the device profile, the active mods and the game version; the rows for `fix_vs_fault`, `vk_validation`, `stall_dump`, `trace` and `flight` (the ones that need a restart say so, as in Advanced); and the Save bug report and Open log folder buttons. The counters run only while the tab is shown. |
| `GALAXY_CORE_WAITS=1` | Off by default (`0`; `ab` switches it with the A/B blocks). Classifies each virtual-core wait by what holds the cores the waiter may run on (`worse-waker`, `worse-game`, `worse-host`, `equal`, `better`, `nocore`, `wake`, `lock`), tracks critical-path waits on the main thread and the threads whose signals wake it, and counts directed hand-offs, pre-sleep polls and process CPU time (`kernel.c`). With `GALAXY_TRACE=perf`, logs one `kernel: core waits` line per slow frame (`GALAXY_PERF_SLOW_MS`), every 60 presents and at exit. |
| `GALAXY_SCHED_HANDOFF=1` | Off by default; `ab` switches it with the A/B blocks. When a guest thread's SVC wakes a thread of strictly better priority that may run on the caller's virtual core and finds no free one (a mutex handed over by ArbitrateUnlock, a condition variable or address signal), the caller gives it its core as the SVC returns, as Horizon reschedules there, instead of at its next SVC or indirect call; in any blocking SVC that already woke a candidate (`WaitProcessWideKeyAtomic`, `ArbitrateLock`, `WaitSynchronization`, etc.), the core goes to the woken thread rather than to a worse core waiter. A successful hand-off re-kicks waiting threads (`core_kick`) so waiters targeting the waker's core do not go stale, and a caller inside an SDK spin lock (TLR+0x100) or with a preemption deferred to SVC 0x36 keeps its core. After every SVC it also honours a preempt request that came during the SVC (`kernel.c` "directed core hand-off"). `--probe-kernel` prints how long a better waiter waits for a released mutex's core in both cases. On the reload route (`build/bench/hills-dig3.txt`, `GALAXY_FIXED_STEP=1`, 3.2.0, one run per arm) the main thread's waits on the priority-53 thread of the mutex convoys went from 2-188 ms per layer reload (two of four reloads had a convoy) to 2-71 ms, and at the checkpoint at 44 s from 152 to 43 ms; the steady state stayed within the run-to-run spread (in-run A/B on the standard route +0.54 ms against +0.41-0.47 ms for a switch that does nothing measurable). |
| `GALAXY_MUTEX_SPIN=<us>` | Unset, `20` on Windows with the core gate on, with at most usable logical processors minus 8 threads polling at once (16 LP: 8; 12: 4; 10: 2; 8 or fewer: off), so the six core holders and the render, window and audio threads keep their processors; off on Linux and macOS (not measured) and under a handheld `device_profile`, where the CPU and GPU share one power budget. `0` turns it off, at most 1000; set explicitly, the cap is half the usable processors. A guest thread about to sleep in a mutex or condition variable wait, or in a wait for a virtual core, first polls that many microseconds without the kernel lock (`kernel.c` `mspin`), so a hand-off that comes within it costs no host sleep and wake-up (3-4 us each on Windows, `--probe-kernel`; a mutex convoy pays two per pass). The polling thread holds no virtual core, only a host core; at most the cap above poll at once (`g_mspin_cap`), and the loop yields periodically (`plat_yield()`) so a descheduled holder on the same core can run. On the reload route with `20` (3.2.0, one valid run; with `GALAXY_SCHED_HANDOFF=1` too, four), the convoys all but went: the main thread's waits on the priority-53 thread were 3-11 ms per layer reload against 2-188 ms off, and the checkpoint hitch at 44 s 0-25 ms against 152 ms. About 70% of the mutex and condition variable polls and 60% of the core polls ended in time; all polls together took about 10 s of CPU time in a 130 s run. Steady state within the run-to-run spread. The route's game state is sensitive to load timing: one run of `20` and one with both knobs reached fewer layer reloads in the 235 s. Breaking terrain on 3.2.0 (#570) passes a mutex between the priority-53 thread and another 2,200-3,400 times in a frame. Over 1,900 frames of punching on a 5700X (16 LP; four runs with `20`, two without), frames with over 1,000 critical-path lock hand-offs went from 2-3 per run to none (worst 34.6 ms to 29.7-31.5 ms), and the process CPU time stayed within the run-to-run spread (166-183 s against 177-178 s in 94 s). Hosts with fewer than 16 logical processors are not measured. |
| `GALAXY_AP_SAFE=0` | On (`1`) by default; `0` interrupts threads as before, `ab` for an in-run A/B. With asynchronous preemption, a thread stopped while Windows dispatches an exception (the lazy heap's first touch of each chunk) or in a system call is no longer sent to `kern_ap_stub`: the context write is overwritten when the handler continues, so the redirect was lost, and a lost redirect left its thread uninterruptible for the rest of the run (`kernel.c` `ap_try`; `--probe-kernel` loses about 2% of such redirects without the check and none with it). The waiter tries again a millisecond later. A redirect still pending after 2 ms is expired as lost once the thread runs lifted code again. The counters (`kernel: frame N: asynchronous preemption: ...` every 600 presents and at exit) count the redirects that reached the stub, fault-handler redirects, refusals by reason and losses. |
| `GALAXY_AP_FAULT=0` | On (`1`) by default (`0` turns it off; `ab` for an in-run A/B), Windows x86-64 only. When `fault_veh` finishes handling a page fault on a guest thread executing lifted code with a pending preemption request and preemption enabled, it rewrites the exception's saved `Rip` to `kern_ap_stub` (`win32.c` `plat_mem_fault_ret_hook`, `kernel.c` `kern_ap_fault`), so `NtContinue` enters the yield stub on the thread's normal stack without blocking in the exception handler even during back-to-back lazy-heap faults where `ap_try` refuses stops inside exception dispatch. |
| `GALAXY_LAZY_CHUNK_KB=<KiB>` | Windows lazy-heap fault commit chunk size (power of two in `64..4096`, default `64`; `memory.c` `heap_lazy_chunk_init`, `win32.c` `lazy_commit_mbi`). Larger values reduce fault count and `VirtualQuery` frequency during initial heap-touch bursts in exchange for higher commit granularity. With `GALAXY_HEAP_LAZY=1`, each fault reuses its initial `VirtualQuery` result rather than re-querying twice inside `lazy_commit` and post-commit verification. |
| `GALAXY_MEM_REPORT=N` | Logs `mem: commit frame F: guest heap+stack, alias, modules, kernel, other private, mapped, image; process commit (limit)` every N presents (0, the default, off), and once at exit with `exit`. One walk of the address space (`memory.c` `mem_commit_report`), with the GPU side (device-local, mirrors, staging pool, usnap arenas) appended. For where the process's commit goes. Windows only. |
| `GALAXY_HEAP_LAZY=0` | On by default (1) since the layer -101 runs (54.3 fps against 53, worst frame about 470 ms against 750), Windows only; `0` commits the whole heap up front as before. For 16 GB machines with a small page file, where the commit limit is what ends the game: the guest heap (the game asks for about 9 GiB with SetHeapSize, about 4.2 GiB of it ever resident) stays reserved and each 64 KiB chunk is committed when first touched (`win32.c` `fault_veh`), or by `mem_touch` before a file read or a Vulkan host-pointer import. See the effect with `GALAXY_MEM_REPORT=N`: `process commit` and `guest heap+stack` drop, and a `lazy heap` line counts the commit faults. |
| `GALAXY_WW_FAST=0` | On by default on Linux 6.10 or later (ignored on older kernels, Windows and macOS); `0` gives the write-watch queries the full filter as before, `ab` alternates with the A/B blocks of `GALAXY_AB`. `platform/linux.c` `plat_mem_written` asked `PAGEMAP_SCAN` for written pages that are present or swapped and not the zero page, which makes the kernel classify every page table entry (`fs/proc/task_mmu.c` `pagemap_page_category`); with `PAGE_IS_WRITTEN` alone it takes a fast path that tests only the write-protect bit. In a test program with the runtime's userfaultfd mode (`WP_ASYNC`, `WP_UNPOPULATED`; 512 MiB, Ryzen 7 5700X3D, Linux 7.3) a query cost 0.6-1.0 us per scanned MiB against 3.2-4.0, with the same pages reported over 50 rounds of random writes. The fast path also reports pages never populated, or dropped by `MADV_DONTNEED`, since their last protection; the query protects them as it reports them, so each is one extra copy once, never a missed write. Before 6.10 that path read the write-protect bit of a swapped-out page wrongly, hence the gate. On the heavy wide view of the Lagoon Layer (3.2.0, RX 7900 XT, RADV, 4K output, 120 fps limit, in-run A/B, frames with 6,000 draws or more) the write-watch queries went from 2.30 to 1.54 ms a frame for the same 450 queries over 380 MiB (the shadow sync's from 1.67 to 1.22 ms, the snapshots' from 0.58 to 0.27) and the replay from 11.96 to 11.70 ms; the frame rate over the 3-minute run rose 3.2% without the perf trace and stayed within noise with it. With `GALAXY_MEMORY=verify` (and `GALAXY_SHADOW_SNAP=1`, `GALAXY_PAR_FB=1`) 44.4 million mirror pages compared, 0 mismatches. The pages reported once show at a level entry: booting a save into its level (same card, RADV, Linux 7.3.6, 4K, 120 fps limit, two launches per arm in the order off, on, on, off), the 60 frames holding the entry found 4,600-5,000 written pages a frame against 3,300-3,400 off, yet their queries took 1.65-1.92 ms a frame against 6.43-6.77 (the shadow sync's share 0.7-1.0 against 3.5-3.7) and the replay 7.7-8.5 ms a frame against 12.6-19.7; the entry frame took 226 and 346 ms against 272 and 613 (the slowest off launch built pipelines in it, the slowest on launch entered 500 frames late and had a slower first minute throughout). `--probe-gfx-abi` passes either way: it drains what its freshly committed heap reports before it counts single pages (`gfx_abi_probe.c` `ww_drain`). |
| `GALAXY_MIRROR_STAGED=<MiB>`, `<KiB>k`, `all`, `auto` or `0`, `GALAXY_STAGED_WB=fault\|fence` | `auto` by default (unset): `all` on Windows with an NVIDIA GPU in mirror mode, off elsewhere and with `GALAXY_STAGED_WB=fence`; the `mem: imported pools ...` line says `GALAXY_MIRROR_STAGED=auto` when it took it. Windows only because elsewhere the GPU's bytes go back at every fence (`fence` below, about half the frame rate on the Hilltop Layer); NVIDIA only because no AMD or Intel discrete GPU has run it. `0` turns it off; `all`, `<MiB>` or `<KiB>k` turn it on where `auto` does not (an integrated GPU runs in import mode, where it is ignored with a line). In mirror mode, an imported pool of at least that size (`all`: every lazily imported pool, the small ones too) is never imported for its VRAM mirror: a resolve leaves it unimported, so paths that only read guest memory (the uniform snapshot, the indirect-reset list, counter words) import nothing, and its first buffer use (or copy, fill or update) makes the mirror. The mirror is zeroed on the GPU and gets the pages the write-watch ever saw written (a page never written still holds the zeros it was committed with, and reading the rest cost a page fault each): a pool over 16 MiB from the thread that made it, through 16 MiB staging buffers of the upload batch, each piece submitted at once (`vk_memory.c` `staged_fill`); a smaller one in the prologue of the part that first used it, with that prologue's other staged uploads (`staged_upload`), so the hundreds of small pools a layer's first frame uses cost no submission of their own. After that the prologue copies the written pages from guest memory into staging buffers of at most 16 MiB and from there into the mirror (`staged_upload`). Its pages the CPU never touched, which an import would have committed, are committed by a thread of their own about 2 s after the mirror is made, 2 MiB at a time (`memory.c` `mem_commit_later`), so the 2 MiB regions over the pool can be frozen and skipped by the write-watch queries again; the frame that first uses the pools waits for none of it. `galaxy.exe --probe-commit-later` (Windows, no game files, about 5 s) checks those commits against a heap shrink that comes before a range is due and one that comes while it is being committed: no page beyond the new heap end may be left committed or marked in the commit map. A staged pool that was never imported is released without the GPU wait of `vk_pool_fini` (`GALAXY_POOL_FINI_WAIT`): the GPU never touched its storage. With `fault`, a pool released while its mirror still owns GPU-written bytes drops them unfetched (`staged_forget`): the guest storage keeps its older bytes there, where an import would have the GPU's. NVN lets a game read them after `nvnMemoryPoolFinalize`; the read probe on the Hilltop Layer saw no CPU access to the arena's GPU-written bytes at all, and the `mem: frame N: staged pools` line counts the pools and MiB each frame's releases dropped. What the GPU writes into such a pool: with `GALAXY_STAGED_WB=fault` (the default) it stays in the mirror; at the submission's fence its pages become `PAGE_NOACCESS`, and the first CPU access, or a host path that hands the pages to the kernel, fetches the GPU's bytes of that 64 KiB block from the mirror and opens the pages (`staged_fetch`, Windows only; elsewhere it falls back to `fence`); later GPU writes to a fetched page go back at the fence. `fence` copies every write-back into guest memory at the fence through a readback buffer (`staged_wb_record`, `staged_wb_done`), which uploads the touched pages again at their next sync. A pool whose mirror is refused (budget, no write watch, allocation, overlap; with `fault` also a mirror that would share a 4 KiB page with another pool), or first used on a `GALAXY_REPLAY_PAR` helper thread, is imported after all (`mem: staged pool ... imported after all` for the first 32, and counted by reason). When that import fails as well, the pool is left unbacked, as a pool whose first-use import failed: the draws, binds, copies and indirect resets that reach it are skipped instead of stopping the game (`mem: staged pool ... has neither a mirror nor an import` for the first 32, and counted in the staged lines). Aimed at the 450 MiB terrain arena of each Surf Hills layer, whose import stalled the frame of its first use (#397): try `64`; `all` also takes the about 276 small pools (73 MiB) that frame imported in 36-42 ms, about 0.1 ms of `vkAllocateMemory` each, and the about 215 of each reload. Log: a `mem: staged mirror of N MiB ... first fill` line per `staged_fill` (the first 32); a `mem: frame N: staged pools` line for each frame in which staged pools got a mirror, were imported after all or were released (the first 256: mirrors filled in a prologue with their MiB and CPU copy time, imports by reason, releases and their time); and with the mirror summary a `mem: staged frame` line (uploads, fence write-backs), a `mem: staged pools frame` line with the same totals since the start and the owned bytes released pools dropped unfetched, and, with `fault`, `mem: staged own frame` lines (owned bytes, protection changes, fetches, fetches inside `staged_wb_done`, copy-back pages found owned again; the first 32 fetches get a `mem: staged fetch` line with the host rip, and the first 16 pages `VirtualProtect` refused a line each: their owned bytes are fetched at once and they go to the fence copy-back). `GALAXY_MEMORY=verify` skips owned pages and counts them. Ignored without the mirror, with shadow storage or with `GALAXY_POOL_LAZY=0`: an explicit value logs a line there, `auto` stays quiet. On an RTX 5060 Ti 8 GB (layer -101, 1080p, two runs each) the default took the worst frame from 444 and 419 ms to 230 and 238 ms and the first minute's 1% low from 32 and 30 fps to 41 and 43. Measured on the Hilltop Layer of Surf Hills (3.2.0, RTX 5090, on 9ed1784, one run each): with `fault` the frame of the layer's first use took 193 ms against 307 ms off, with no fetch and about 0 protection changes a frame after the first; frame rate within the launch spread (68.5 against 69.1 fps). With `fence` every frame got about 3,000 page uploads and 5,000 write-back copy regions, 29-34 fps instead of 54-67 (3 runs off, 4 on). With `all` (same layer and card, on 9ed1784, one run per arm): the frame of the layer's first use took 115-125 ms in four runs (replay 100-111 ms) against 242-280 ms off (replay 227-265, of it 110-118 ms importing 280-287 pools) and 162 ms with `64` (40 ms importing 276 small pools); nothing was imported, and that frame's prologues filled 196 small mirrors (54 MiB, 50 MiB of written pages copied in 3.2 ms of CPU time). Steady state 89.9 fps against 86.5 off and 89.0 with `64`; game threads fetched GPU-owned bytes of small pools 336 times in 80 s, 0.4 ms each on average and 5.7 ms at most. The staged bookkeeping on the replay thread, measured later with `GALAXY_PERF_PARTS=1` (same layer, 144 fps cap, `scene_res` 1.5, two runs per arm, alternating): the replay took 8.34-8.36 ms a frame against 8.18-8.38 off, where it had taken 9.13-9.29 before the sort moved to a thread of its own (`vk_memory.c` `st_sort_job`), the blocked bytes were looked up instead of rebuilt (`st_blocked`), the staged write-backs got lists of their own and the untouched pages of the staged pools were committed in the background; 93.7-93.8 fps against 94.2-96.3 off and 87.3-88.9 before. On the reload route (`build/bench/hills-dig3.txt`, `GALAXY_FIXED_STEP=1`), a layer reload's frame took 72-172 ms (replay 48-63 ms: 100-105 small mirrors filled in its prologue, the new arena's first fill 11-24 ms for the 88-97 MiB its memory had ever had written) against 137-295 ms off (replay 112-135 ms, of it 66-80 ms importing 209-219 pools); the release of about 1,400 pools before each reload took 8-10 ms with no GPU wait, and the frame off spent 58-97 ms in the replay there did not occur. The run dropped 108 MiB of GPU-owned bytes unfetched at releases. `GALAXY_MEMORY=verify` compared 28.7 million pages with no mismatch (the zero fills included); `GALAXY_STAGED_FETCH_TEST=4` made 6,905 fetches, none inside `staged_wb_done`, and compared 81 MiB with no mismatch. Before the default (3.2.0, RTX 5090, driver 621.24, 144 fps cap, `scene_res` 1.5, DLSS, on 72b1c89, one run per arm): Lake Level (`build/bench/route-wait.txt`, the first load from the title and a walk, `GALAXY_FIXED_STEP=1`): the frame entering the level took 185 ms (replay 146) against 334 (295) off, and in ten boots with the default 182-230 ms; steady frames the same (8.33 ms, paced), replay 4.20 ms against 3.93; peak commit 12.8 GB against 13.2, peak working set 7.3 GB against 7.9; `GALAXY_MEMORY=verify` compared 16.9 million pages with no mismatch (17.2 million off). Hilltop Layer: entry 134 ms (replay 118) against 226 (210), 117-169 ms in ten boots with the default; steady 10.43 ms against 10.05 (95.8 against 99.5 fps; with the two runs per arm above, 2.4% fewer fps on average); working set 6.5 GB against 7.0, commit the same. Reload route, four reloads in both runs: the level's entry 122 ms against 252, the reloads' longest frames 101-217 ms against 228-284 (replay 77-86 against 111-130). `GALAXY_MIRROR_STAGED=64` there: entries 160 ms (Hilltop) and 263 ms (Lake), steady replay at or below off. `GALAXY_STAGED_INJECT=sort` with verify on the Hilltop Layer: 27.4 million pages, no mismatch. Twenty boots with the default (ten per save) ended clean. On the integrated Radeon of a Ryzen 7 9800X3D (AMD driver, `GALAXY_GPU_INDEX=1`, 1280x720, `GALAXY_MEMORY=mirror` forced: auto runs it in import mode, where the knob is ignored) the Hilltop Layer ran at 14.4 fps against 13.7 off, entry 723 ms against 796, and verify found no mismatch in 8.9 million pages. |
| `GALAXY_STAGED_READ_PROBE=1`| Diagnostic, Windows only, with `GALAXY_MIRROR_STAGED` and `GALAXY_STAGED_WB=fence`: once the completion thread has copied a submission's write-back bytes into a staged pool (`vk_memory.c` `staged_wb_done`), their pages become `PAGE_NOACCESS`, and the first access to each faults into `memory.c` `probe_fault`, which opens the page again and counts it (read or write, game or runtime thread, on the written bytes or beside them). The host paths that hand guest memory to the kernel or a driver open the pages first and are counted apart: `mem_thaw` (file reads, imports, pool release), `mem_touch` (file writes, imports) and `plat_mem_read`; `plat_mem_readable` takes the probe's pages as readable. The staged upload copies re-sent pages without opening them. Each staged line gets a `mem: read probe frame` line, and the first 32 faults and releases get one each with the frame, address, thread kind and host rip (an exe offset for the build's map, where a lifted function is named by its guest address). Frame times are meaningless with it. On the Hilltop Layer of Surf Hills (on 9ed1784, one idle run, one with 35 s of punching that broke terrain), no game or runtime thread touched those pages; `GALAXY_MEMORY=verify`, whose compares read them, is the check that the probe counts. |
| `GALAXY_FRZ_LAZY=0` | On (`1`) by default, Windows only; `0` leaves a 2 MiB region with a lazy-heap reserved hole or a settled GPU-owned page unfrozen, as before. An idle region of that kind is frozen as `FRZ_HOLES`: only its committed pages become read-only, reserved holes and settled owned (`PAGE_NOACCESS`) pages stay as they are, and a region that is all reserved is frozen with no protection call. The lazy heap's commit of a hole thaws the region first and checks again after (`memory.c` `lazy_commit_thaw`, `win32.c` `lazy_commit_mbi`). A claimed or read-probed page still refuses the freeze. In the Hilltop Layer of Surf Hills (3.2.0, two interleaved 75 s pairs) the frozen memory rose by about 168 MiB, the write-watch scan fell from 238 to 73 MiB a frame (0.34 to 0.24 ms) and the refused freezes from 80 to 4 every 60 frames, with no thaw by a write in steady state. |
| `GALAXY_HOSTFN_FAST=0` | On (`1`) by default; `0` takes every host function call through `g_host` and `hostfn_entry` as before, `ab` alternates with the A/B blocks of `GALAXY_AB`. A call to a registered host function jumps straight from `rt_dispatch` to `hostfn_entry_fast`, which reads a read-only `{fn, blocking}` table, counts the call in a thread-private cache line (the per-slot atomic only with `GALAXY_TRACE=host`) and updates the host depth inline (`hostfn.c`, `dispatch.c` `dispatch_slow`). In the Hilltop Layer of Surf Hills (3.2.0, two launches, 11 and 8 A/B pairs) the guest side of a frame took 0.15 to 0.25 ms less (5 to 7%) and the frame rate rose 1.5 to 2.9%. |
| `GALAXY_PERF_SLOW_MS=<ms>` | With `GALAXY_TRACE=perf`, a frame at least this long (default 50) gets a `perf: slow frame N: ...` line with the render thread's blocked times and the replay time, and a second line, `perf: slow frame N replay by part: R ms on the recording thread (cpu C); <part> T (count, longest L[, cpu X]); ...; rest of the walk W; outside the replay O of the F ms frame`, that splits the replay by wall clock (`perf.c` `ph_frame`): pool imports on first use, mirrors made on first use, mirror pre-snapshot and syncs, write-watch queries, texture uploads and ASTC decode, texture images made, shader lookups and translation, pipeline waits, fence waits, recorder drains, DLSS feature creation and evaluation, the temporal inputs, SPIR-V hashes of the upscaler match, slice worker start, waits for slices, part submits, the uniform snapshot and VRAM budget queries. Each part's time is its own, the parts timed inside it taken out, so the parts and the rest add up to the replay; `cpu` is the recording thread's CPU time in that part (`QueryThreadCycleTime`), which tells a wait (in the kernel or for a lock) from work. `rest of the walk` is everything no part names, printed so nothing hides. The line ends with the passes of 256 draws or more left unsliced because their targets had no history (`vk_exec.c` `par_start`: a layer's first frame draws into render targets made for it), their draws and their time with the parts inside them. A third line, `perf: slow frame N slice workers by part: ...`, splits the slices the workers recorded the same way, summed over the workers (they run side by side): the replay thread sees their work only as `waits for slices`. With `GALAXY_REPLAY_ASYNC` the replay runs beside the render thread, so replay and outside need not add up to the frame. |
| `GALAXY_PERF_PARTS=1` | With `GALAXY_TRACE=perf`, off by default: every 60 frames a `perf: frame N: replay by part per frame: R ms on the recording thread (cpu C, B ms inside the brackets); <part> T (count, cpu X); ...; rest of the walk W` line with the parts of `GALAXY_PERF_SLOW_MS` above summed over the window and divided by its frames, and a `slice workers by part per frame` line for the slices, so the steady state, where no frame is slow, splits the same way. Five parts are only in these lines and the slow-frame ones: `mirror prologues` (the copies a split part's prologue records, `vk_sync.c` `prologue`; the submission's last prologue comes after the recording and only the mirror line's `prologues N (cpu T ms)` counts it), `mirror end (write-back recording)` (`vk_memory.c` `vk_mem_mirror_end`) with two parts inside it, `write-back lists taken` (the slice threads' lists moved into the submission's, after the held parts' write-back jobs) and `staged write-backs split and recorded` (`staged_split_own` and `staged_wb_record`), and `held parts' write-back checks` (`vk_mem_mirror_wb_held`, which counts the bytes a held part's write-back would take). With the trace on, the mirror line also gives every prologue's CPU time, the `mem: staged frame` line splits the staged uploads' CPU copy into the lookups of the blocked bytes (owned bytes and write-backs in flight, `vk_memory.c` `st_blocked`: the upload ranges looked up and the pieces found), the staging buffers taken and the copies out of guest memory, and gives the time of the staged write-backs' split by page for the own lists (`staged_split_own`, with the ranges and pieces) and of their sort, which a thread of its own does (`st_sort_job`), with the waits for it by the uploads and at the fence, and the `mem: write-watch frame` line gives the freezes refused by reason (a guarded page, held after a thaw, never frozen, page states) and the staged pools' pages committed in the background (`memory.c` `mem_commit_later`: ranges, MiB, time, ranges dropped). |
| `GALAXY_PROFILE=<path>`, `GALAXY_PROFILE_SLOW=<ms>`, `GALAXY_PROFILE_VQ=1` | The sampling profiler (`prof_win.c`, read by `tools/prof_report.py`). With `GALAXY_PROFILE_SLOW` every thread is sampled about once a millisecond and a frame at least that long writes `<path>.f<frame>`: `tstack <tid> <ms> <rips>` per sample, `tstall` for a thread that took over 2 ms to stop, and `tgap <ms> <ms> wait .. list .. dump .. loop .. worst <tid> <step> <ms>` for a sampler round that took over 5 ms, so a hole in the samples says where the sampler was. The thread list comes from a thread of its own every 64 ms: made by the sampler itself every 64 rounds, `CreateToolhelp32Snapshot` took 27 to 41 ms, a hole in every thread's samples about every 100 ms (the "40 ms gap" of the Hilltop Layer's first-frame dumps). A thread's stack is copied up to its TEB's stack base; `GALAXY_PROFILE_VQ=1` asks `VirtualQuery` for every copy as before, which takes the address-space lock while the sampled thread is held stopped. |
| `GALAXY_ZSTD_NATIVE=1`, `GALAXY_ZSTD_CHECK=1` | Off by default. Decodes the RomFS `.zs` files with the host's libzstd instead of the game's lifted zstd (`ov_zstd.c` `dkb_continue`, set `zstd` on both versions); `GALAXY_ZSTD_CHECK=1` decodes each step both ways and logs `zstd check: stream MISMATCH` lines. A warp from the tutorial cave to the Hilltop Layer decodes 756 MiB in 12,288 steps: 707 ms in libzstd against about 770 ms lifted, with no difference in check mode on 1.0.0 and 3.2.0. `galaxy.log` gets a `zstd: N calls on the host` line every 4,096 steps. |
| `GALAXY_DUMP=key`| Frame dump on a key: press F9 in the game window and the frame after next is dumped to `dump\` (`passes.txt`, one PNG per pass target; `GALAXY_DUMP=<frame>` dumps a fixed frame instead). With `GALAXY_DUMP_UBO=1`, `passes.txt` also lists each pipeline's uniform blocks; it always lists the vertex inputs. The PNGs show the game: never attach them publicly. One dump per run. |
| `GALAXY_TEX_HASH=0`| Uploads a texture again on every check its storage pages cannot answer, as before (#116). Without a write watch (macOS), the default hashes the storage bytes before each upload and skips the next upload while the hash is unchanged. With `GALAXY_TRACE=perf` the `texture re-uploads` line counts the uploads kept. The hash runs on any platform for a check the write watch cannot answer (on Windows when `GetWriteWatch` fails for a range, on Linux without the write-tracking descriptor); where the watch answers, nothing changes. |
| `GALAXY_FRZ_WHOLE=0` | Thaws every frozen 2 MiB region with a `VirtualQuery` per read-only run, from the bottom of the range up, as before. By default a region that was committed throughout when it froze (`memory.c` `freeze_locked`, nearly all of them) is thawed without a query, up to 64 adjacent ones with one `VirtualProtect`, and a range is thawed from the top down. A query reports the whole run of read-only pages after the address, all the frozen regions above it, and costs more the longer that run: on the reload route of Surf Hills (3.2.0, `hills-dig3.txt`, `GALAXY_FIXED_STEP=1`), each layer exit's release of the 450 MiB terrain pool thawed its 220 to 226 regions with a query each, 63 to 98 ms on the game thread under the freeze lock, and the replay thread's next write-watch query (`GetWriteWatch`) waited 58 to 98 ms for it, in a 65 to 105 ms frame. By default the thaw takes 4 to 7 ms, the longest write-watch query of an exit window 0.1 to 6 ms, and the slowest frame of that window 11 to 18 ms, with the heap committed lazily or not (`GALAXY_HEAP_LAZY=0`). For A/B runs. |
| `GALAXY_TOUCH_MAP=0`, `=verify` | On by default (`1`), Windows with `GALAXY_HEAP_LAZY` only. `mem_touch` (before a file read into guest memory or a host-pointer import) skips the 64 KiB chunks of the lazy heap that the platform's commit map knows to be committed, without a system call (`win32.c` `lazy_map`, set by the fault handler and by `mem_touch` itself), and asks `VirtualQuery` only about the others. A `VirtualQuery` of a committed page reports the whole run of like pages after it, and on the first frame of the Hilltop Layer the replay thread's `mem_touch` calls for its first-use imports were about a third of their time. Measured there (3.2.0, RTX 5090, one run each): the touch of the frame's ~280 first-use imports fell from 15.3 ms to 0.5 ms, but their `vkAllocateMemory` took about 9 ms longer, so the imports took 36.4 ms instead of 40.0 (and 40.3 with `verify`); a run with `verify` and `GALAXY_MEMORY=verify` found no chunk the map held reserved and no mirror mismatch. `0` queries every chunk as before; `verify` queries the chunks the map answered too, logs each one found reserved (`mem: mem_touch: the commit map holds ...`) and commits it. The census adds a `mem: mem_touch:` line with the calls, the chunks answered from the map, those queried and those `verify` found reserved. |
| `python tests/cfg_settings_test.py [--exe build/smg2v131-la/galaxy.exe]` | Settings table check (`runtime/cfg.c`): every row is in `known[]` and `sections[]`, defaults satisfy their own values, menu keys have rows; docs naming unknown `GALAXY_` keys are printed as warnings. With `--exe` it copies the exe and DLLs to a scratch folder and, through `GALAXY_PROBE_CFG_INI=<file> galaxy.exe --probe-cfg` (prints `key = value` per row), writes every accepted value of every row (list entries, range min/middle/max) into a `galaxy.ini` and checks it reads back; a range value that does not parse must give the default. List values are not validated by `cfg.c`, so a bad list entry is not tested. |
| `GALAXY_HEADLESS=1` | No window and no event loop: SDL's video driver is not started, and the presenter's "swapchain" is a pool of four plain images at the `window_size` size that the present path blits and overlays as usual but never presents to a surface (`vk_present.c` `build_offscreen`). Frame capture (`GALAXY_SHOTS`), input scripts and the menu overlay run unchanged, so a run can be driven and checked headlessly, on a machine without a display or where the on-screen window is broken. Off by default. |
| `GALAXY_VULKAN_DRIVER=<file>` (or `vulkan_driver = <file>`) | Linux only: the Vulkan driver of your own for this game only, usually a Mesa build outside the system's folders: the path of its ICD `.json` file (for example `~/.local/mesa-26.2/share/vulkan/icd.d/radeon_icd.x86_64.json`; `~` expands). Empty uses the system's drivers. `vk_driver_env.c` `vk_driver_env_apply` sets `VK_DRIVER_FILES` and `VK_ICD_FILENAMES` to the file's absolute path at the start of `main`, after the settings are read and before the Vulkan loader lists the drivers, so no wrapper script is needed. A `VK_DRIVER_FILES` or `VK_ICD_FILENAMES` already in the environment wins. The log says `vk: Vulkan driver from vulkan_driver: <path>`, `vk: VK_DRIVER_FILES or VK_ICD_FILENAMES is set in the environment, it wins over vulkan_driver` or `vk: vulkan_driver '<path>' is not a file, the system's Vulkan drivers stay`; no line means the setting is empty. Needs a restart. For hangs on the system's Mesa (the `ring gfx timeout` of #204 and #122), try a newer Mesa this way: a system Mesa 26.0.8 hung an RX 7900 XTX, a self-built 26.2.7 did not. |
| `GALAXY_HDR_NATIVE=1` (`hdr_native = 1`, the menu's "Game's own HDR" under HDR), with `hdr = 1` | Game 3.2.0 only, untested on 1.0.0, where it stays off; checked by eye on one HDR TV so far, so reports from other displays are welcome. Tells the game the display is HDR while the swapchain is HDR10 (`ov_gfx.c` `hdr_answer`), so it renders its own Rec. 2020 PQ picture into an A2B10G10R10 window texture that the present copies onto the HDR10 swapchain without FSR, SMAA or the colour adjustment. On a fallback to SDR the game is told so and goes back to its SDR picture. `spirv_hdr_shoulder.c` takes its composite's highlights up to the peak (`hdr_peak_nits`, at most the game's own 1400 nits), which the display is also told; the game's own curve stops at about 1.36 times `hdr_game_nits`. Existing `GALAXY_SPV_OVERRIDE` files keyed by hash stop matching the rewritten composite. The rewrite is tested by `tests/hdr_shoulder_spirv_test.py --cc clang --spirv-val spirv-val --out <dir>`. To check a picture without an HDR display, dump a bright frame (`GALAXY_DUMP=key`, F9) and run `tools/hdr_frame_stats.py <dump folder>`: peak, paper white share, clipping and gamut in nits. See `docs/hdr-native-plan.md`. |
| `GALAXY_HDR_TRACE=1` (`hdr_trace = 1`) | Logs the game's HDR and colour-space calls (`hdr-trace:` lines: the first 20 of each, then every 600th, with the caller) and the window texture's format when it changes. |
| `GALAXY_FIX_LIST_CAP=0` | Turns off the fix for #428 (on by default, 1.0.0 and 3.2.0): the once-a-frame walk of a GPU buffer list in `main+0x3bf7d0` (3.2.0 `main+0x377064`) stops at the list's 256 entries, so a busy frame whose count passes 256 no longer calls through an entry read from past the list (`recomp/patches-dkb100.txt` and `recomp/patches-dkb458752.txt`, set `listcap`). |
| `GALAXY_AUDIO_DUMP=<file>` | Write the game's mix (the device sink, before any volume, so it works with `GALAXY_VOLUME=0`) to a raw file: float32, the output channel count, 48000 Hz, as the log line says. For noise or wrong sound (#576): the spectrum shows what the ear reports. |
| `GALAXY_MUSIC_VOLUME=0..100` (`music_volume`, F1 Sound, Music volume; default `100`, live) | Bananza (1.0.0 and 3.2.0), asked for on the Discord. The game's renderer has 15 submixes in two chains: 1 -> 4 -> 3 -> final, the only one sounding at the title screen (music only) and back once a stage's music starts, and 10, 11, 12 -> 13 -> final, silent at the title and active in play. The gain goes on submix 3's way into the final mix (`audio_mixer.c` `music_mix`), and only while the renderer has that layout; otherwise one line says the music stays as it is. Checked with `GALAXY_AUDIO_MIX_LOG` at `music_volume = 0`: the final mix at the title screen falls from -41 dB to silence, and in play it follows the effects chain alone. Menu sounds the game sends straight into the final mix are not music and stay. |
| `GALAXY_AUDIO_MIX_LOG=1` | Diagnostic: about every 5 s, each submix's level (RMS of its buffers in dB), where it goes and its volume, with 0 the final mix (`audio_mixer.c` `audio_mixer_render`). Works with `GALAXY_VOLUME=0`. Used to find the music's submix. |

The settings keep TotK Recomp's `GALAXY_` names, so its fixes apply without a rename. Each one can also be written with
`GALAXY_` in its place (`GALAXY_GPU=null`); when both are set, the `GALAXY_` one wins.

Command-line options: `--seconds S` stops the run after S seconds of game time, and `--shot frame.png` with it saves
that frame. A shot is for your own debugging; do not post it if it shows game content.
`--set KEY=VALUE` (repeatable) gives a `galaxy.ini` key, or a full `GALAXY_` variable name, a value for this run
only, the way the environment would; `galaxy.ini` is not changed, and an unknown key stops with exit code 2. A frontend
can start the game with `galaxy.exe --set output_res=2560x1440 --set fps_limit=120`. `--help` lists the options,
`--version` prints the port version and the game update.

`GALAXY_SHOTS=<lo>-<hi>:<step>` saves every step-th present from lo to hi as `f<n>.png` in `GALAXY_SHOTS_DIR` (the
current folder by default), box-filtered to 480x270 (`GALAXY_SHOTS_FULL=1`: full size); `GALAXY_SHOTS=w<lo>-<hi>:<step>`
takes them by seconds of game time instead (`boot.c` `series_shot`). The presented texture may be 8-bit RGBA or BGRA,
or RGB10A2, which 3.2.0 presents with its own HDR output (`hdr_native` on an HDR10 display): its PQ codes are decoded,
averaged as light, taken to Rec. 709 and tone mapped to sRGB with the paper white at 203 nits (`shot_pixels`), a
picture for comparing runs, not a colour-exact one. Another format gets one line and no files. For pictures of the
same game moment in two runs, step the game a fixed 1/60 s a frame (`GALAXY_FIXED_STEP=1` with `GALAXY_REALTIME=1`,
[controls.md](controls.md)), give the runs the same input script and compare the k-th shots of `w` series (their
present numbers can differ by one). Loading still takes a different number of frames in each run, so a scene after a
load drifts by a second or more: on the Hilltop reload route two runs of one build differed by 14-18 dB PSNR, as
much as two builds did, and a draw whose pipeline is still building is skipped (the shots do not wait for builds).

### The start-up screen

From the moment the window opens to the game's first picture, the window shows the start-up screen (`splash` in
`galaxy.ini`, the `GALAXY_SPLASH` rows above): a scene drawn by a compute shader from arithmetic alone, with the step the
start is in, its percentage and count, and on a long start about how long the step has left. The default, `splash = 1`,
is a canyon at sunrise. The pictures below come from `galaxy.exe --probe-splash` at 1280x720, scaled to 960x540.

![The canyon while the start builds pipelines](images/splash-canyon.jpg)

On a first start, with minutes of shaders to prepare, the canyon begins in the blue light before sunrise; the sun comes
up behind the mesas as the start goes on:

![The canyon as the start begins to prepare shaders](images/splash-canyon-start.jpg)

`splash = 2` is a cavern under the ground, lit from an opening in its roof, and `splash = 3` a dawn over a jungle ridge:

![The cavern while the start builds pipelines](images/splash-cavern.jpg)

![The jungle ridge while the start prepares shaders](images/splash-jungle.jpg)

### Scripted runs without anyone playing

`tools/scenario.py` starts the game from a private save, plays a button script into it and says how the run ended
(completed, crashed, device lost, hung) and whether it was slow, from the frame times (`tools/perf_check.py`). A
scenario is `tests/scenarios/<name>.toml`; its save is a copy of one of your profiles in `build/saves/<name>/` and is
never committed. `tests/scenarios/README.md` says how to make one.

    python tools/scenario.py --list
    python tools/scenario.py tutorial-cave --build build/smg2v131 --repeat 3
    python tools/scenario.py tutorial-cave --warp HillLevelStage      start in another stage (tools/save_warp.py)
    python tools/scenario.py tutorial-cave --sweep "LevelStage$"      once per matching stage

`--warp` rewrites the stage in the run's copy of the save, so one save reaches every stage
(`python tools/save_warp.py --stages` lists them). Each run's log, last frame and verdict go to `build/scenarios/`; they
are derived from the game, so keep them out of reports unless you have checked they show nothing of it.

#### Scenario suites

A suite is a batch of scenarios, `tests/scenarios/suites/<name>.toml`, with `[[entry]]` tables that each name a
scenario (or a recording's folder) and may set `seconds`, `env`, `sweep`, `repeat` and `build` (a folder under `build/` that replaces `--build` for that
entry, for a scenario whose save needs one game version). `release.toml` is the check before a release tag: the cave at
its own length, the 20 layers at 25 s each, then 70 s of the 3.2.0 open world from #411's save in `build/dkb458752`
(about 19 minutes on one GPU; that entry is skipped without the save). It needs your saves, so it runs locally; CI
cannot.

    python tools/scenario.py --suite release --build build/smg2v131 --baseline save      once, on a build you trust
    python tools/scenario.py --suite release --build build/smg2v131-pr70                 later: compares with that baseline

`build/scenarios/<stamp>-suite-release/summary.md` (and `summary.json`) has one row per run: stage, outcome, mean fps,
1% low, worst frame, frames over `hitch_ms`, the near-black and in-scene checks, and the run folder. Against a baseline
it adds the deltas and flags a regression: a crash, device loss or hang the baseline did not have, a mean fps down
over 5 %, a 1% low down over 10 %, more hitches. Exit code 1 on a regression, 77 when every entry skipped (no saves).
Baselines are `build/scenarios/baselines/<suite>-<build folder>.json` and `latest-<suite>.json`.

### Which functions run only in one game state

`GALAXY_FNPROF=1` counts how often each lifted guest function is entered (a relaxed atomic add per call on a fixed table of
262,144 slots; a function that finds no slot within 32 probes goes to a dropped total, written as a `#dropped` line).
Unset, it costs the predicted-false branch every lifted function already has. A `<frame> MARK <label>` line in the
`GALAXY_INPUT_SCRIPT` (frame or `@ms`, like any event) logs `input: mark <label> at frame N` and ends the current window; the
first window is called `start`. At each mark and at exit the cumulative counts are appended to `GALAXY_FNPROF_OUT` (default
`fnprof.tsv` in the log folder) as `<label>\t<module+offset>\t<count>`, the label being the window that just ended.
`tools/fnprof_diff.py` subtracts consecutive dumps. For the 3D map (#637): a script that marks `before`, presses the
button that opens the map, marks `map`, closes it and marks `after`, then

    GALAXY_FNPROF=1 GALAXY_INPUT_SCRIPT=map.txt galaxy.exe
    python tools/fnprof_diff.py logs/fnprof.tsv --in map --out before,after

lists the functions hit in `map` and never in `before` or `after`, most-called first (`--reverse` swaps the sides). The
tsv holds addresses of the game and stays out of reports and the repo.

## Add-on content (untested in game)

Nothing in the game has been run with add-on content (DLC) yet: the reader (`runtime/aoc_romfs.c`) is checked on a
synthetic pack (`tests/aoc_romfs_test.py`) and by `--probe-aoc` on a real one, and that is all. Update 3.2.0 is the
same: the installer builds it and it boots, and nobody has played it. If you try either, say so in the report.

The reader looks for `aoc-<index>/` folders next to `galaxy.exe` (`<index>` is 0 to 31), each holding `romfs.bin` and
`aoc-index.bin`. The installer writes them when it is given a `.nup` that holds add-on content: each add-on content
package (kind `addon` in `extract_nup.py --list`) with a RomFS becomes `aoc-<n>`, where `<n>` is its title id minus the
application id minus `0x1000` (0 to 31; others are ignored, with a warning), and the install log has one `aoc: index <n>: <files> files`
line per pack. A pack that fails is skipped with a warning; the install goes on. With the add-on content extracted to
a folder, give it with `--dlc <folder>` (beside a game `.nup` or beside ExeFS and RomFS folders): the folder's `romfs/`
child is the RomFS root if it has one, else the folder itself. The index `<n>` is read from a 16-digit title id in the
folder's path (`(title id & 0x1FFF) - 0x1000`, so `...13001` is 1), else it is 1; one outside 0 to 31 is refused. The
step `dkb_aoc_folder` packs it again only when the folder's files change, logs the same `aoc: index <n>: <files> files`
line, and a later setup without `--dlc` leaves the installed `aoc-<n>` alone. The same by hand, with `<dlc>` the RomFS
root and `<n>` its index:

```
.venv\Scripts\python tools\dkb_pack_romfs.py --dir <dlc> --out build/aoc-pack
.venv\Scripts\python tools\romfs_index.py --romfs build/aoc-pack --out build/aoc-pack/index
mkdir "<exe folder>\aoc-<n>"
copy build\aoc-pack\romfs.bin "<exe folder>\aoc-<n>\romfs.bin"
copy build\aoc-pack\index\romfs-index.bin "<exe folder>\aoc-<n>\aoc-index.bin"
```

`dkb_pack_romfs.py` writes `romfs.bin` and `index.json`; `romfs_index.py` turns those into the TOTKRFS1 file
`romfs-index.bin`, which the reader wants under the name `aoc-index.bin`. Then `galaxy.exe --probe-aoc` mounts the first
pack and reads up to 64 files back whole; with `GALAXY_AOC_SOURCE=<dlc>` it also compares them with the folder.

## Experimental ultrawide mode

Bananza 1.0.0 supports an optional wider horizontal camera view with proportional UI.
The title/main-menu background fills the wider viewport: its wall and atmosphere are
enlarged uniformly and cropped vertically, while the logo and text keep their proportions.
Corner HUD elements, including saving/loading indicators, can move to the screen edges
or remain in a centered 16:9 area. Menu controls and world markers remain centered.

Open F1 → Display → Resolution to set **Render resolution**. The **Ultrawide** section on the Display tab contains the wide view toggle and **HUD position**.
The **Graphics** tab contains **Render Options**, **Color**, and **HDR**.
Ultrawide is off by default; HUD placement defaults to **Screen edges** when enabled.
All three settings currently require a restart. Available resolution presets are:

| Ultrawide | Aspect-ratio group | Presets |
| --- | --- | --- |
| Off | 16:9 | 1280x720, 1600x900, 1920x1080, 2560x1440, 2880x1620, 3840x2160 |
| Off | 16:10 | 1280x800, 1920x1200, 2560x1600 |
| On | 21:9 class | 2560x1080, 3440x1440, 3840x1600, 5120x2160 |
| On | 32:9 | 3840x1080, 5120x1440 |

A render resolution from 16:10 to 16:9 (1920x1200, 2560x1600; no ultrawide setting needed) is Vert+: the
camera keeps the horizontal view of 16:9 and shows more above and below, and the HUD and menus stay whole in a
centred 16:9 area with square pixels (the 1920x1080 UI canvas is not stretched to the taller screen). Patch set
`dkbtall` (`recomp/patches-dkb*.txt`) calls `dkb_wide.c` `vert_plus` in the camera's projection update and reset,
which widens the vertical field of view so that its tangent is divided by aspect / 16:9 (and multiplied by `fov` / 100
when `fov` is not 100: the same sites, on for any display shape then, `dkb_wide.c` `dkb_wide_fov`); the `dkbwide` UI sites divide
the UI projection's y row by 16:9 / aspect instead of its x row. `galaxy.log` says `ultrawide off, Vert+ (HUD in a
centred 16:9 area)`. In play the 3D fills the whole screen. On screens made only of UI (the title menu, loading
tips) the overlay `romfs-patches-<w>x<h>` fills the bands above and below the 16:9 area: `tools/dkb_wide_layout.py`
extends the background panes downwards (flat colours and captures) or in both axes (art), and the setup makes it for
1280x800, 1680x1050, 1920x1200 and 2560x1600. Without it those bands show the game's clear colour (a light purple).
The edge HUD is for wider screens only. Shapes
taller than 16:10 (4:3, 5:4) are not accepted.

The original virtual-display functions return 2880x1620 (16:9); this remains the
default when no resolution is selected. These dimensions do not establish the native
3D rendering resolution or the Switch 2 screen's resolution. Window size controls the
host window separately. Use **Black bars** (`GALAXY_ASPECT=fit`) to preserve proportions
when the window and game have different aspect ratios.

The installer prepares matching background overlays and both HUD variants for every wide preset automatically.
Rerun setup to add them to an older installation or repair missing/changed overlays; this does not change your
resolution or HUD choice. Select **Centered** under HUD position for the central 16:9 HUD and restart.
If generation fails, setup warns and finishes without new overlays; see the named log and rerun setup to retry.

For a manual build, use the game's patch table and generate matching overlays from your own packed
RomFS (Python 3.14+ has built-in zstd; older Python needs `zstandard`). For 3440x1440, generate both HUD variants:

The commands below default to 1.0.0. Add `--version dkb458752` for 3.2.0: its confirmation-dialog layout and
title-effect archive differ. The installer selects this automatically from the verified ExeFS version.

```powershell
python tools/dkb_wide_layout.py --romfs build/extracted/dkb100-packed/romfs --out build/ultrawide/romfs-patches-3440x1440 --aspect 3440x1440
python tools/dkb_wide_layout.py --romfs build/extracted/dkb100-packed/romfs --out build/ultrawide/romfs-patches-3440x1440-hud-edges --aspect 3440x1440 --hud edges
build/ultrawide/galaxy.exe
```

Repeat for each installed ultrawide resolution, placing the folders beside `romfs-index.bin`.
The overlays contain game data and must stay private: manual generation stays under `build/`, while setup uses its
owned build staging folder and copies validated overlays into the installation. Regenerate older overlays or rerun
setup to include the title-background fix; updating the executable alone is insufficient.
Missing edge-HUD overlays fall back to the centered variant with a log message.

Environment equivalents are `GALAXY_ULTRAWIDE=0|1`, `GALAXY_OUTPUT_RES=<width>x<height>`,
and `GALAXY_HUD_POSITION=edges|centered`. Overrides lock the corresponding F1 controls;
otherwise choices are saved in `galaxy.ini` (an existing `totk.ini` is copied to it on the first run; `GALAXY_*` environment variables still work). Turning Ultrawide off allows the 16:9 presets
and skips the wide overlay. Invalid sizes fall back to the original 2880x1620 dimensions.

`scene_res` (`GALAXY_SCENE_RES`, `auto|full`, read at start, F1 "3D scene resolution") controls the size of the 3D scene.
`auto` keeps the game's own ratio of 1.5, so the scene is two thirds of the render resolution on each side (1280x720
at 1920x1080) and is then upscaled. The game's dynamic-resolution step does not move it: with 40 ms written into every
frame time of its GPU stress checker (`agl::fctr::GPUStressChecker`, which the controller averages) at a 7680x4320
output, where the GPU took 22.6 ms a frame, the GPU time stayed the same. That checker reads 0 ms here anyway, as the
frame's TIMESTAMP_TOP and TIMESTAMP reports share their submission's entry tick (`vk_exec_xfer.c` `counter_cb`). `full` (or a ratio from
1.0 to 4.0) patches the controller (main 3c12b4 on 1.0.0) to store that ratio: the scene is drawn at the whole render
resolution (more GPU cost, the render-target pool grows by (1.5/ratio)^2) and the game's upscaler, and so DLSS, is not
dispatched. `galaxy.log` says `Bananza resolution: 3D scene ratio ...`.
On update 3.2.0 the game also makes each display's 3D image two thirds of the display (a scale in its render
parameters, read at main 79024), and the ratio divides that image, so the controller alone gives a scene of the
display x 2/3 / ratio: `full` drew 1920x1080 at a 2880x1620 render resolution and stretched it. There `scene_res` also
sets that scale to 1.0 (set `render3d`), so the scene is the render resolution divided by the ratio, as on 1.0.0. A ratio
keeps the upscaler: `scene_res = 1.5` at 3840x2160 draws the scene at 2560x1440 and DLSS outputs 3840x2160
(`dlss: Quality 2560x1440 -> 3840x2160`), where `auto` with the game's own upscaler outputs 2560x1440. With
`upscaler = dlss`, `fsr3` or `fsr4` and `dlss_mode = auto`, `auto` on 3.2.0 is the ratio 2.25 (below), so the upscaler
writes 3840x2160 there too.

`dlss_mode` (`GALAXY_DLSS_MODE`, `auto|dlaa|quality|balanced|performance|ultra_performance`, read at start, F1 "Upscaler
quality mode") names the 3D scene ratio for `upscaler = dlss`, `fsr3` or `fsr4`, as `scene_res` would: dlaa 1.0, quality
1.5, balanced 1.724, performance 2.0, ultra_performance 3.0 (`vk_dlss.c` `quality` then names the same DLSS mode). It applies
only while `scene_res` is `auto`: a `scene_res` the player set wins. `dlss_mode = auto` on update 3.2.0 is the ratio
2.25 (`dkb_wide.c` `dkb_scene_ratio`): the game's own control settles at 1.5 on a 3D image of two thirds of the display,
and the display divided by 2.25 is about that input (1138x640 at 2560x1440), so the upscaler writes the whole display
and the 1.5x stretch of two thirds, HUD included, is gone (#649). The game's control was measured not to move under the
recomp (0 size changes after the first in four heavy runs). The ratio is read at start, so a change of upscaler in the
menu applies to it at the next start; with the game's own upscaler `auto` keeps the game's two-thirds image, and 1.0.0
is unchanged. `dlss_preset` takes `auto|j|k|l|m` (F1 > Display, "DLSS model"). `galaxy.log` says `Bananza resolution: dlss_mode = ...`.

`preset` (`GALAXY_PRESET`, `custom|recommended|1|2|3|4|5|lowspec`, read at start, F1 "Performance preset") is a defaults table
layered like the device profiles (`cfg.c` `PRESETS`): below the environment and `galaxy.ini`, above the built-in
defaults, so an option the player set by hand wins. `custom` (the default) changes nothing; a device profile (Steam Deck, ROG Ally,
Legion Go, MSI Claw)
keeps its own table and ignores the preset. `recommended` takes the lowest of three levels, from the largest
device-local Vulkan heap (under 4.8 GiB 1, 6.7 GiB 2, 9.7 GiB 3, 11.5 GiB 4, else 5), the RAM (under 10.7 GiB 1, 22.5 GiB 4,
else 5) and the logical processors the process may use (4 or fewer 2, under 8 3, under 12 4, else 5), at most 2 on an
integrated GPU; `galaxy.log` says `[host] preset: recommended -> N (VRAM ..., RAM ..., ... logical ...)`. `lowspec` (not in the menu; from
evolis-game's low-spec fork) is a table of its own for an integrated GPU, see [low-end.md](low-end.md), "Integrated GPU profile".

On Bananza `output_res` is the game's virtual display (built-in 2880x1620); under `scene_res = auto` the game draws the
3D smaller and upscales it (at the built-in output on update 3.2.0, `galaxy.log` says `dlss: Quality 1280x720 -> 1920x1080`).
The Windows build picks DLSS on an NVIDIA GPU with `nvngx_dlss.dll` next to `galaxy.exe`, the Linux build on an NVIDIA GPU with the proprietary driver and `libnvidia-ngx-dlss.so.<version>` next to `dkb`. Other configurations use FSR 3.1.

| Level | Output | Scene | Upscaler | ASTC to BC3 | Frame generation | Aimed at |
| - | - | - | - | - | - | - |
| 1 Minimum | 1280x720 | auto | fsr | on | off | 4 GB VRAM, 8 GB RAM, 4 logical processors |
| 2 Low | 1920x1080 | auto | fsr | on | off | 4-6 GB VRAM, 16 GB RAM |
| 3 Medium | built-in (2880x1620) | auto | DLSS or FSR 3.1 | off | off | 8 GB VRAM, 16 GB RAM, 6+ logical |
| 4 High | 2560x1440 | full | DLSS or FSR 3.1 | off | off | 10-12 GB VRAM, 8+ logical |
| 5 Ultra | 3840x2160 | auto | DLSS or FSR 3.1 | off | auto | 12 GB+ VRAM, 32 GB RAM, 12+ logical |

Native anti-aliasing (update 3.2.0): `scene_res = full` with `upscaler = fsr3`, `fsr4` or `dlss` runs that upscaler at
100% (input and output the same size), as FSR 3.1, FSR 4 and DLSS in DLAA mode, which anti-alias the 3D scene alone.
At a full-size 3D the game skips the dispatch of its upscale step (its upscaler level, in the settings at +0x10, is 0
there and 2 at a scaled 3D), so there was nothing for the upscaler to replace. The patch set `dkbnative`
(`recomp/patches-dkb458752.txt`) reads the level as 2 at the two loads of the step (main f_7000325a80), so the
dispatch runs from the 3D to an image of the same size, and `dkb_wide.c` `dkb_native_aa_live` turns the set on while
one of the three upscalers is chosen and the scene ratio in effect is 1.0. The setting is live: the Upscaler row
switches it. `game_upscaler` (`vk_exec_draw.c`) keeps its rule that the output is larger than the input, because an
equal-size dispatch of the same shape is also any post-process pass; only while the set is on does it take an
equal-size dispatch, and only one issued from the wrapper main f_7000325f30 (the return address 0x7000325fc4 on 3.2.0,
`dkb_wide.c` `dkb_native_aa_issued_by`). The three upscalers accept equal sizes: `vk_fsr3.c` and `vk_fsr4.c` check only
that the input is not larger than the output, and `vk_dlss.c` names a scale under 1.1 DLAA. DLSS runs on
an NVIDIA GPU on Windows and Linux, FSR 4 where AMD's library is (Windows) or a Vulkan FSR 4 build (Linux,
"FSR 4"), and FSR 3.1 runs anywhere. The default upscaler (`fsr`, the game's own) and `bilinear` leave `full` as
it was, and 1.0.0 has no `dkbnative` set (no addresses for it yet), so `full` stays as before there. A run with it
has `Bananza resolution: native anti-aliasing on (fsr4 with the 3D at the output size: ...)` in `galaxy.log`, then
`upscaler: compute shader ... is taken for the game's upscaler by its images (WxH -> WxH: the same size, native
anti-aliasing, issued at 0x7000325fc4)` and the upscaler's own line at equal sizes (`fsr3: ...`, `fsr4: ...`,
`dlss: DLAA WxH -> WxH, preset K`). The patch set needs the generated code to be made with this `patches-dkb458752.txt`.
The render-target pool is carved from the game's GSys heap, 518144 KiB (506 MiB) in
`System/HeapSize/Product.Nin_Ounce_NVN2.HeapDef.byml.zs`. A pool GSys cannot hold crashed the game before it showed
anything (access violation reading 0xa0 in main+0x128d40 on 3.2.0): at 3840x2160, pools of 474 MiB ran and 514 MiB
crashed, and so did a 5760x3240 output on `auto` (800 MiB). GSys now grows by what the pool adds to the stock
200 MiB, as TotK's texture heap does (`resolution: HeapDef GSys ... KiB` and a `RomFS overlay` line in `galaxy.log`),
and the application pool by the same amount, so no other heap shrinks. On 3.2.0 at 3840x2160, `full` (802 MiB),
`1.25` (514 MiB) and 5760x3240 on `auto` (800 MiB) run. When the table cannot be rewritten, `scene_res` keeps the
pool within 474 MiB instead, raising the ratio as far as needed, and says so.

5120x1440 (32:9) and 3840x2160 used to fail during render-resource creation because the game's
render-target pool is a fixed 200 MiB; a patch grows it with the output size. Both now run on 1.0.0
on an RTX 5060 Ti (short runs); 3840x2160 also runs on update 3.2.0 (pools of 356 MiB, 90 s at 60 fps).
5120x1440 on 3.2.0 and other GPUs are untested.

Run the layout, projection/register-preservation, and configuration checks with:

```powershell
python tests/dkb_wide_layout_test.py
python tests/dkb_wide_projection_test.py
python tests/dkb_wide_projection_test.py --table recomp/patches-dkb458752.txt
clang -O2 -march=x86-64-v3 -I runtime tests/dkb_wide_test.c -o build/dkb-wide-test.exe
build/dkb-wide-test.exe
clang -O2 -I runtime tests/res_upscaler_test.c -o build/res-upscaler-test.exe
build/res-upscaler-test.exe
build/ultrawide/galaxy.exe --probe-cfg
```

The 3.2.0 patch table is generated from the 1.0.0 one. After touching `recomp/patches-dkb100.txt` or the tool, run
`python tools/port_patches.py --from dkb100 --to dkb458752 --sibling 5ad9f0=5ada00` again and diff the result against
the committed `recomp/patches-dkb458752.txt` (it prints every loose, sibling and re-targeted site to stderr for
review), and run `python tools/port_patches.py --self-check` (the 1.0.0 table mapped onto itself must have no
deltas).

## Mods

Mods are folders in `mods` next to `galaxy.exe` (`GALAXY_ROMFS_MODS` names another folder, `0` turns mods off); F1 > Mods
orders and switches them. The layouts, `mod.toml`, priority and conflicts are in [mods.md](mods.md).

## Linux release checklist

Linux stays a preview until a release passes these checks by hand. CI covers what needs no game: the runtime compiles
for Linux (`dkb-linux.yml`), the AppImage starts its window self-test, and the installer's tier-0 tests run at every
push (`installer-tests.yml`). Before a release, someone with the game confirms on Linux, and the release notes say
which were done and on what:

- the AppImage, the Linux source package (`setup.sh`) and the macOS one each build the game from a `.nup`;
- the game reaches the first level and plays 10 minutes on an AMD GPU with RADV and on an NVIDIA GPU, each with its
  driver version named;
- a save made there loads after a restart, and the menu (F1) opens and closes;
- sound plays without crackling, and a controller works;
- `--play DIR` starts the game, and running the setup again on the same folder updates it without rebuilding it all.

## Detailed haptics with RenHDrum (optional)

[RenHDrum](https://github.com/trzz1214/RenHDrum) plays the game's HD vibration on a DualSense (USB or Bluetooth HD
haptics), a Switch Pro Controller (HD rumble) and an Xbox pad (four motors). The setup downloads its library from the
[RenHDrum v0.7.2 release](https://github.com/trzz1214/RenHDrum/releases/tag/v0.7.2) next to the game with its license
files: `renhdrum.dll` on Windows, `librenhdrum.so` on Linux (which needs glibc 2.34 or later).
The installer verifies each file against its pinned SHA-256 (`installer/renhdrum.py`). A
failed download is a warning and the game runs without it. `--renhdrum off` (the window's "Download RenHDrum" box) stops fetching it and leaves files already there alone. For a portable copy, download it from that release yourself
and put it next to the game. The setting is also in F1 > Controls (Detailed haptics). At start-up the log has
the line `input: RenHDrum loaded (...)`, `input: RenHDrum not used (<reason>)` or `input: RenHDrum off (...)`.

- `renhdrum = auto` (`GALAXY_RENHDRUM`, or F1 > Controls) enables the 0.7.x bridge. Use the pinned 0.7.2 library.
  Later 0.x versions can pass the version check, but their compatibility is unverified. A missing library or one that
  fails the version check falls back to normal rumble. The default is `renhdrum = off` because some
  third-party pads drop their connection on receiving HD packets. Restart the game to apply a change.
- With the library loaded, the game's raw vibration values of player 1 go to RenHDrum for the pads it claims, and those
  pads get no vibration from the paths in docs/controls.md. Other pads (player 2, a Switch 2 controller over Bluetooth,
  an unsupported pad) are unchanged. `rumble = 0` or `rumble_strength = 0` silences RenHDrum too; its own settings are in
  `renhdrum.ini` next to the exe.
- For a physical USB Switch 2 Pro Controller, look for `renhdrum: Switch 2 Pro Controller (USB, experimental)`.
  The bridge claims the pad after SDL accepts a silent HD Rumble 2 report. DKB skips two-motor rumble while the
  bridge owns the pad. DKB's virtual Bluetooth Switch 2 pads keep their native rumble path.
- On a DualSense or DualSense Edge, the bridge's trigger director uses the game's rumble strength to drive
  the L2/R2 adaptive triggers. `renhdrum_speaker` (`GALAXY_RENHDRUM_SPEAKER`, F1 > Controls > Controller > Controller
  speaker volume (DualSense); `0..100`, default `60`, live) sets the DualSense controller speaker volume for
  RenHDrum's detailed haptics; `0` mutes the speaker while keeping haptic vibration and adaptive triggers.
- RenHDrum sends HD packets to any 057E:2009 pad regardless of `rumble_hd`; a third-party Switch Pro pad that drops with
  `rumble_hd = auto` will do the same here, so set `renhdrum = off`.
- On Linux the bridge needs a DualSense or Switch Pro Controller as a `/dev/hidraw*` device (the `steam-devices`
  package's udev rules; otherwise the log says `renhdrum: pad ... not opened through hidraw`), and a USB DualSense
  plays through its own sound card, which must be at 100% volume (PipeWire may start it lower; see
  [controls.md](controls.md#detailed-haptics-renhdrum-windows-and-linux)). The log names the reason when
  `librenhdrum.so` does not load.
- The bridge is `runtime/third_party/renhdrum/` (MIT OR Apache-2.0, see THIRD_PARTY_NOTICES.md), with
  `renhdrum_posix.h` for the Win32 calls on Linux. Other systems build without it and keep the existing rumble.

## What to report

Open an issue with the issue form, or comment on [#3](https://github.com/Lucas-blip-png/dkb-pc-recomp/issues/3)
(GPU testing):

- the release you downloaded, or the commit you built (`git rev-parse --short HEAD`), and the game version (1.0.0 or
  3.2.0);
- GPU, driver version and operating system;
- how far the game got and what you did just before it stopped;
- the log, `logs\galaxy.log` next to `galaxy.exe` (`logs\galaxy.log` in builds before the rename), as an attachment. After a crash, copy it before you start the game
  again: the next run renames it to `galaxy.1.log`.
  Or attach one zip instead: F1 > Advanced > Save bug report writes `reports\galaxy-report-<date>-<time>.zip` beside
  `galaxy.exe` and opens the folder. It holds the system info, every `dkb*.log` (each cut to its last 32 MiB), `galaxy.ini` and
  the input recording when `GALAXY_INPUT_RECORD` names one, with your home folder replaced by `~`. No saves, screenshots
  or shader dumps go in.
- for a bug you can repeat: a scenario folder. Set Input recording in F1 > Advanced (or `GALAXY_INPUT_RECORD=<file>`), play
  to the bug and quit the game; `scenarios/<date>-<time>/` beside `galaxy.exe` then holds the input with its `wait file`
  lines, the save you started from and a `scenario.toml`. Zip it and attach it (it has your save, no game files).
  To replay one: `python tools/scenario.py path/to/that/folder --build build/smg2v131` ([controls.md](controls.md),
  "Scripted input").

Never attach game files, keys, builds or the shader cache, and never paste key values into a log or an issue.
A crash also writes a minidump, `logs\crash-<pid>-<tick>.dmp` (the log's `minidump:` line names it; the newest five
are kept). It holds memory of the game's threads, so it stays on your PC: never attach it to an issue, and send it only
privately when a developer asks for it.
