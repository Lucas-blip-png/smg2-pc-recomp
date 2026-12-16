// Adapted from MacNativeGames games/totk/runtime/game_patches.c @ ebe621d (MIT, Copyright (c) 2026 MacNativeGames
// contributors): runtime_frame_step_update (2338bb0: no 1/120 s floor).
// Frame rate: the frame limit, the game clock of scripted input and the GALAXY_TRACE=perf fps lines.
//
// Super Mario Galaxy 2 steps its world by whole 60 Hz vsyncs and its patch table has no timing sets, so the host only
// paces presents: the limit (GALAXY_FPS_LIMIT) holds frames at 60 fps or below, and a present advances the game clock
// by its interval of vsyncs. (TotK and Bananza had a real-time step written to a patch page; Galaxy's code has nothing
// that reads one, so that half is gone.)
//
// The world clock (frame_step_world_us) sums the game time stepped from the first present. Recorded and scripted input
// (input.c) runs on it, so a replay presses at the same game time at any frame rate and after a first load of any
// length; a later load still shifts what follows by its length.
//
// GALAXY_TRACE=perf adds a line per 120 presents: fps and how many presents took 1, 2 or 3+ vsyncs.
#include <math.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "gfx.h"
#include "host.h"
#include "layout.h"
#include "platform/platform.h"

void frame_step_init(void) { rt_log("frame rate: whole 60 Hz vsyncs, the game's own timing"); }

int frame_step_realtime(void) { return 0; }

// The frame limit (menu, GALAXY_FPS_LIMIT, live): 30, 60, any whole rate from 30 to 60, display (the refresh rate of
// the window's monitor) or match (that rate divided evenly, match_hz), all held at 60 at most because the game steps
// whole vsyncs. Unset, the older GALAXY_FPS60=0 still means 30. unlimited and limits above 60 run at 60.
#define LIMIT_MIN_HZ 30
#define LIMIT_MAX_HZ 360
#define LIMIT_NONE (-2)   // limit_hz for unlimited; 0 is display and -1 is "not read yet"
#define LIMIT_MATCH (-3)  // limit_hz for match
static unsigned limit_seen;
static int limit_read;
static int limit_hz = -1;   // 0: display; LIMIT_NONE: unlimited; -1 before the first read

// "match": the monitor's rate divided by the smallest whole number that brings it to 120 or below, so every frame stays
// on screen for the same number of refreshes (a 144 Hz monitor gets 72, 165 Hz 82.5; the limit then holds 60).
static double match_hz(double refresh) { return refresh / ceil(refresh / 120.0 - 1e-6); }

static int limit_parse(void) {
    const char *e = cfg_get("GALAXY_FPS_LIMIT"), *old = cfg_get("GALAXY_FPS60");
    if (!e || !*e) return old && !strcmp(old, "0") ? 30 : 60;
    if (!strcmp(e, "display")) return 0;
    if (!strcmp(e, "unlimited")) return LIMIT_NONE;
    if (!strcmp(e, "match")) return LIMIT_MATCH;
    char *end;
    long n = strtol(e, &end, 10);
    if (!*end && n >= LIMIT_MIN_HZ && n <= LIMIT_MAX_HZ) return (int)n;
    rt_log("frame rate: GALAXY_FPS_LIMIT=%s is not 30..360, display, match or unlimited; 60", e);
    return 60;
}

static void frame_limit_live(void) {
    unsigned v = cfg_version();
    if (limit_read && v == limit_seen) return;
    limit_read = 1;
    limit_seen = v;
    int hz = limit_parse();
    if (hz == limit_hz) return;
    limit_hz = hz;
    if (hz == LIMIT_NONE || hz > 60 || hz == 0 || hz == LIMIT_MATCH)
        rt_log("frame rate: the game steps whole 60 Hz vsyncs; 60 fps at most");
    else rt_log("frame rate: limit %d fps", hz);
}

double frame_step_match_hz(void) {
    double r = gfx_window_refresh_hz();
    return match_hz(r < LIMIT_MIN_HZ ? 60 : r);
}

// The frame rate the limit gives, for the performance overlay: the setting, the monitor's rate for "display", at most 60;
// 0 before the first frame read the setting, and for unlimited (the overlay shows no limit).
double frame_step_limit_hz(void) {
    int hz = limit_hz;
    if (hz < 0 && hz != LIMIT_MATCH) return 0;
    double r = hz > 0 ? hz : gfx_window_refresh_hz();
    if (r < LIMIT_MIN_HZ) r = 60;
    if (hz == LIMIT_MATCH) r = match_hz(r);
    return r > 60 ? 60 : r;
}

// ---- GALAXY_TRACE=perf speed lines
static uint64_t win_t0, win_frames, win_hist[4];   // win_hist: frames by present interval 1, 2, 3+ ([0] unused)
static uint64_t win_ab;                             // GALAXY_AB: frames of the window in B blocks (rt_ab), for A/B runs
                                                    // without GALAXY_TRACE=perf

static void speed_report(uint64_t now, int interval) {
    if (!win_t0) {
        win_t0 = now;
        return;
    }
    win_frames++;
    win_hist[interval < 1 ? 1 : interval > 3 ? 3 : interval]++;
    win_ab += (uint64_t)rt_ab();
    if (win_frames < 120) return;
    double wall = (double)(now - win_t0) * 1e-9;
    char pos[200] = "";
    if (cfg_get("GALAXY_AB"))
        snprintf(pos, sizeof pos, "; ab %llu/%llu; world %.1f s", (unsigned long long)win_ab,
                 (unsigned long long)win_frames, (double)frame_step_world_us() * 1e-6);
    rt_log("fps: %llu frames in %.3f s (%.1f fps), whole-vsync steps; interval 1/2/3+ %llu/%llu/%llu%s",
           (unsigned long long)win_frames, wall, (double)win_frames / wall, (unsigned long long)win_hist[1],
           (unsigned long long)win_hist[2], (unsigned long long)win_hist[3], pos);
    win_t0 = now;
    win_frames = 0;
    win_ab = 0;
    memset(win_hist, 0, sizeof win_hist);
}

static _Atomic int64_t world_us = -1;
static _Atomic uint64_t game_us;   // game time stepped since the first present (frame_step_ticks)
static uint64_t presents;

int64_t frame_step_world_us(void) { return atomic_load_explicit(&world_us, memory_order_relaxed); }
uint64_t frame_step_ticks(void) { return atomic_load_explicit(&game_us, memory_order_relaxed) * 60 / 1000000; }

// game: the game time this present stepped, the same amount frame_step_ticks adds
static void world_clock(double game) {
    presents++;
    int64_t w = atomic_load_explicit(&world_us, memory_order_relaxed);
    if (w < 0) {
        // The clock starts at the first present.
        rt_log("frame step: world clock starts at present %llu, %.2f s after the guest started",
               (unsigned long long)presents, rt_guest_start_ns ? (kern_now_ns() - rt_guest_start_ns) / 1e9 : 0.0);
        atomic_store_explicit(&world_us, 0, memory_order_relaxed);
        return;
    }
    atomic_store_explicit(&world_us, w + (int64_t)(game * 1e6 + 0.5), memory_order_relaxed);
}

void frame_step_present(uint64_t display_ns, uint64_t phase_ns, int interval) {
    (void)phase_ns;
    frame_limit_live();
    // The game clock of untimed script lines: the whole vsyncs this present took
    double game = (interval > 0 ? interval : 1) / 60.0;
    atomic_store_explicit(&game_us, atomic_load_explicit(&game_us, memory_order_relaxed) + (uint64_t)(game * 1e6 + 0.5),
                          memory_order_relaxed);
    world_clock(game);
    // GALAXY_AB alone (no GALAXY_TRACE=perf) also gets the fps lines, with the world clock: an in-run A/B without the
    // perf trace's own costs.
    static int ab_lines = -1;
    if (ab_lines < 0) ab_lines = cfg_get("GALAXY_AB") != NULL;
    if ((rt_trace & RT_TRACE_PERF) || ab_lines) speed_report(display_ns, interval);
}
