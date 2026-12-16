// Adapted from MacNativeGames games/totk/runtime/game_patches.c @ ebe621d (MIT, Copyright (c) 2026 MacNativeGames
// contributors): runtime_frame_step_update (2338bb0: no 1/120 s floor).
// Frame rate: the frame limit and the real-time frame step, the host half of the patch sets fps60, realtime and cloth
// (build tables recomp/patches-<target>.txt).
//
// TotK's adaptive present-interval controller (main+0x8f26c8) turns the main thread's measured work into a number of
// 60 Hz ticks clamped to [minimum, maximum]; shipping data sets the minimum to 2 (30 fps), the set fps60 lowers it to
// 1. The controller still raises the interval when a frame does not fit. Shipping code then steps the game by whole
// vsyncs (VFR step main+0x7ede6c: ratio = interval * 0.5, seconds = interval / 60; global ratio at main+0x8f2394), so
// game speed is right only when frames take exactly their interval. With the set realtime both read the patch page
// instead: +0 ratio = seconds * 30, +4 seconds (1.4.3: +8 interval = seconds * 60, the producer's nominal interval
// before its half-step coefficient), the moving average of the last 5 display intervals, at most 1/15 s
// (slower frames slow the game down, as on the console), no lower bound, so a higher frame-rate cap only changes the
// pacer (frame_step_cap_ns, GALAXY_FPS_LIMIT). The set cloth gives hair and cloth the same clock and needs realtime.
//
// The sample is the display time the pacer gives each present (nvnQueuePresentTexture), so the step follows the
// frames as shown, pacing waits included. With the step on, the pacer ignores the game's interval and holds a frame
// only to the frame limit (nvn_api_obj.c present_period): the controller's 2 or 3 vsyncs would only add latency. The
// vsync event stays at 60 Hz whatever the limit: the game does not wait for it each frame (1.4.3 shows its title at 144
// fps with the event at 60 Hz).
// One 64-bit and one 32-bit store per present; the guest reads the floats on its own threads, and each stays finite
// and in range whichever store it sees.
//
// The world clock (frame_step_world_us) sums the game time stepped (the patch page's step, whole vsyncs without the
// real-time step) from the first present that finds the player actor away from the origin, where the title screen
// keeps it: the end of the first save load (Bananza: the first present). Recorded and scripted input
// (input.c) runs on it, so a replay presses at the same game time at any frame rate and after a first load of any
// length; a later load (fast travel) still shifts what follows by its length.
//
// GALAXY_TRACE=perf adds a line per 120 presents: fps, the game seconds stepped against wall seconds, and with
// GALAXY_SPEED_PROBE=1 the player's position and ground speed (an independent check: Link runs at the same speed at
// any frame rate when game time follows wall time).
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

#define STEP_SAMPLES 5
#define STEP_MAX_S (1.0 / 15.0)    // longest step; a longer frame slows the game down
#define STEP_RESET_S 0.25          // a gap this long (loading, a debugger) restarts the average
#define STEP_FIRST_S (1.0 / 60.0)

static _Atomic uint64_t *step_word;   // patch page +0: ratio (low float), seconds (high float)
static double step_now = STEP_FIRST_S;   // the step the patch page holds: what the game steps each frame
static float step_min;   // Bananza's configured minimum dynamic step; zero without the ceiling (not Bananza, or the fixed step)
static double min_period_s, step_advance;   // the same period rounded to pacer ns; extra game time to repay
static _Atomic uint32_t *step_interval;   // patch page +8: seconds * 60 (patch set realtime)
static uint64_t last_ns, last_phase_ns;
static double samples[STEP_SAMPLES];
static unsigned sample_count, sample_next;

static void step_store(float seconds) {
    if (seconds < step_min) seconds = step_min;   // a period rounded to ns can fall just below the guest's float
    step_now = seconds;
    float ratio = seconds * 30.0f, interval = seconds * 60.0f;
    uint32_t lo, hi, iv;
    memcpy(&lo, &ratio, 4);
    memcpy(&hi, &seconds, 4);
    memcpy(&iv, &interval, 4);
    atomic_store_explicit(step_word, (uint64_t)lo | (uint64_t)hi << 32, memory_order_release);
    atomic_store_explicit(step_interval, iv, memory_order_release);
}

static void frame_limit_live(void);
static int no_table;   // this game version has no realtime patch table in this build
// GALAXY_FIXED_STEP=1 (with the real-time step): every present steps the game 1/60 s whatever its display time, so game
// time is presents / 60 and a scripted run (input.c) steps the same game time per frame in every run. The game slows
// down when frames take longer than 1/60 s and speeds up above 60 fps; meant for A/B and image tests.
static int fixed_step;

void frame_step_init(void) {
    int realtime = rt_patch_set("realtime"), cloth = rt_patch_set("cloth");
    if (realtime < 0) {
        no_table = 1;
        rt_log("frame rate: no timing patch table; using the game's original frame timing");
        return;
    }
    if (!rt_patch_enabled(realtime) && rt_patch_enabled(cloth)) {
        rt_patch_disable(cloth);
        rt_log("frame rate: cloth clock off, it needs the real-time step (GALAXY_REALTIME=0)");
    }
    if (rt_patch_enabled(realtime)) {
        step_word = (_Atomic uint64_t *)rt_patch_page();
        step_interval = (_Atomic uint32_t *)((uint8_t *)rt_patch_page() + 8);
        step_store((float)STEP_FIRST_S);
    }
    const char *fx = cfg_get("GALAXY_FIXED_STEP");
    if (fx && !strcmp(fx, "1")) {
        fixed_step = step_word != NULL;
        rt_log("frame rate: %s", fixed_step ? "fixed step, 1/60 s of game time per present (GALAXY_FIXED_STEP=1)"
               : "GALAXY_FIXED_STEP=1 needs the real-time step (GALAXY_REALTIME=1); the game keeps its own timing");
    }
    frame_limit_live();   // GALAXY_FPS_LIMIT decides the set fps60 from the start
    rt_log("frame rate: Bananza %s", step_word ? "experimental dynamic step; host-paced frames" :
           "original game timing (GALAXY_REALTIME=1 opts into experimental dynamic timing)");
}

int frame_step_realtime(void) { return step_word != NULL; }

// The frame limit (menu, GALAXY_FPS_LIMIT, live): 30, 60, 90, 120, 144, any whole rate from 30 to 360, display (the
// refresh rate of the window's monitor), match (that rate divided evenly, match_hz) or unlimited (no pacer wait: nvn_api_obj.c pace() treats the period 0 as
// "present at once"; with GALAXY_VK_PRESENT=fifo the display still caps the rate). Unset, the older GALAXY_FPS60=0 still means 30. A limit of 30 switches the set
// fps60 off (the shipping minimum interval 2), every other limit switches it on; the controller reads its minimum
// interval from the patched sites each frame. With the real-time step the pacer holds frames to the limit.
// Without it the game steps whole 60 Hz vsyncs and the pacer follows the game's interval, so the limit stops at 60.
#define LIMIT_MIN_HZ 30
#define LIMIT_MAX_HZ 360
#define LIMIT_NONE (-2)   // limit_hz for unlimited; 0 is display and -1 is "not read yet"
#define LIMIT_MATCH (-3)  // limit_hz for match
static int fps60_set = -2;
static unsigned limit_seen;
static int limit_read;
static int limit_hz = -1;   // 0: display; LIMIT_NONE: unlimited; -1 before the first read
// Bananza with the real-time step: the highest frame rate the pacer allows, whatever the limit (GALAXY_REALTIME_MAX_FPS,
// default 120, 30 to 240). The ceiling cannot be lifted: issue #411's reporter played the 3.2.0 Emerald Rush challenge
// through at every ceiling from 120 to 240 and crashed in the draw-record merge only without one, where very short
// frames (a level transition) hand the game steps of 1 to 4 ms. So 0 or a value above 240 means 240.
#define REALTIME_MAX_HZ 240
static int rt_max_hz;

// "match": the monitor's rate divided by the smallest whole number that brings it to the ceiling or below (the real-time
// step's ceiling, 120 by default), so every frame stays on screen for the same number of refreshes: a 144 Hz monitor
// gets 72 fps, 165 Hz 82.5, 240 Hz 120, 60 and 120 Hz their own rate. "display" capped at 120 on a 144 Hz monitor
// shows frames for one or two refreshes in turn, which judders on a monitor without variable refresh. Super Odyssey
// (super-odyssey-pc-recomp, docs/OPTIMIZATIONS.md, "Match display") offers the same choice.
static double match_top(void) { return rt_max_hz ? rt_max_hz : 120; }
static double match_hz(double refresh) { return refresh / ceil(refresh / match_top() - 1e-6); }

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
    const char *mx = cfg_get("GALAXY_REALTIME_MAX_FPS");
    int asked = mx && *mx ? atoi(mx) : 120, max_hz = asked;
    if (asked <= 0 || asked > REALTIME_MAX_HZ) max_hz = REALTIME_MAX_HZ;
    else if (asked < LIMIT_MIN_HZ) max_hz = LIMIT_MIN_HZ;
    if (!step_word) max_hz = 0;   // without the real-time step: no ceiling to hold
    int hz = limit_parse();
    if (hz == limit_hz && max_hz == rt_max_hz) return;
    if (max_hz != rt_max_hz) {
        step_min = max_hz && !fixed_step ? 1.0f / max_hz : 0.0f;
        min_period_s = step_min ? round(1e9 / max_hz) * 1e-9 : 0;
        step_advance = 0;
        // A newly enabled ceiling applies even on the first present or through a loading gap that keeps the old step.
        if (step_now < step_min) step_store(step_min);
        sample_count = sample_next = 0;
        if (max_hz && (asked <= 0 || asked > REALTIME_MAX_HZ))
            rt_log("frame rate: GALAXY_REALTIME_MAX_FPS=%d no longer lifts the ceiling; %d fps at most (#411: without a "
                   "minimum step the 3.2.0 Emerald Rush record merge crashes)", asked, max_hz);
        else if (max_hz) rt_log("frame rate: real-time step held to %d fps at most (GALAXY_REALTIME_MAX_FPS)", max_hz);
        else rt_log("frame rate: no real-time step ceiling (not Bananza with the real-time step)");
    }
    rt_max_hz = max_hz;
    limit_hz = hz;
    if (fps60_set == -2) fps60_set = rt_patch_set("fps60");
    if (fps60_set >= 0) rt_patch_switch(fps60_set, hz != 30);
    if (hz == LIMIT_NONE) {
        if (!step_word) rt_log("frame rate: unlimited needs the real-time step (GALAXY_REALTIME=1); 60 fps");
        else rt_log("frame rate: no limit (unlimited)%s", strcmp(cfg_value("GALAXY_VK_PRESENT"), "fifo") ? "" :
                    "; GALAXY_VK_PRESENT=fifo still caps it at the monitor's rate, use mailbox or immediate");
    } else if ((hz > 60 || hz == 0 || hz == LIMIT_MATCH) && !step_word)
        rt_log("frame rate: limits above 60 need the real-time step (GALAXY_REALTIME=1); 60 fps");
    else if (hz && hz < 60 && no_table)
        rt_log("frame rate: this game version has no real-time frame-rate support in this build; limit %d fps cannot be held", hz);
    else if (hz && hz < 60 && !step_word)
        // Bananza's own controller picks the present interval and the pacer follows it, so a lower limit is not held
        // without the real-time step (issue #118: a 30 fps limit still ran at 60).
        rt_log("frame rate: limit %d fps needs the real-time step (GALAXY_REALTIME=1, 'Allow higher frame rates'); the game keeps its own timing", hz);
    else if (hz == LIMIT_MATCH)
        rt_log("frame rate: limit at the monitor's refresh rate divided evenly to %.0f fps at most (%.3f Hz now)",
               match_top(), gfx_window_refresh_hz());
    else if (hz) rt_log("frame rate: limit %d fps", hz);
    else if (gfx_window_refresh_hz() > 0) rt_log("frame rate: limit at the monitor's refresh rate (%.3f Hz now)", gfx_window_refresh_hz());
    else rt_log("frame rate: limit at the monitor's refresh rate (60 until the window measures it)");
}

uint64_t frame_step_cap_ns(void) {
    frame_limit_live();
    if (limit_hz == LIMIT_NONE && step_word && !rt_max_hz) return 0;   // pace() presents at once
    double hz = limit_hz > 0 ? limit_hz : limit_hz == LIMIT_NONE ? LIMIT_MAX_HZ : gfx_window_refresh_hz();
    if (hz < LIMIT_MIN_HZ) hz = 60;   // display rate unknown (no window yet)
    if (limit_hz == LIMIT_MATCH) hz = match_hz(hz);
    if (hz > LIMIT_MAX_HZ) hz = LIMIT_MAX_HZ;
    if (rt_max_hz && hz > rt_max_hz) hz = rt_max_hz;
    return (uint64_t)(1e9 / hz + 0.5);
}

double frame_step_match_hz(void) {
    double r = gfx_window_refresh_hz();
    return match_hz(r < LIMIT_MIN_HZ ? 60 : r);
}

// The frame rate the limit gives, for the performance overlay: the setting, the monitor's rate for "display", 0 for unlimited, 60 at
// most without the real-time step; 0 before the first frame read the setting.
double frame_step_limit_hz(void) {
    int hz = limit_hz;
    if (hz == LIMIT_NONE && rt_max_hz) return rt_max_hz;
    if (hz < 0 && hz != LIMIT_MATCH) return 0;   // not read yet, or unlimited: the overlay shows no limit
    double r = hz > 0 ? hz : gfx_window_refresh_hz();
    if (r < LIMIT_MIN_HZ) r = 60;
    if (hz == LIMIT_MATCH) r = match_hz(r);
    if (rt_max_hz && r > rt_max_hz) r = rt_max_hz;
    return !step_word && r > 60 ? 60 : r > LIMIT_MAX_HZ ? LIMIT_MAX_HZ : r;
}

// ---- GALAXY_TRACE=perf speed lines
static uint64_t win_t0, win_frames, win_hist[4];   // win_hist: frames by present interval 1, 2, 3+ ([0] unused)
static uint64_t win_ab;                             // GALAXY_AB: frames of the window in B blocks (rt_ab), for A/B runs
                                                    // without GALAXY_TRACE=perf
static double win_game;

static void speed_report(uint64_t now, double step, int interval) {
    if (!win_t0) {
        win_t0 = now;
        return;
    }
    win_frames++;
    win_game += step;
    win_hist[interval < 1 ? 1 : interval > 3 ? 3 : interval]++;
    win_ab += (uint64_t)rt_ab();
    if (win_frames < 120) return;
    double wall = (double)(now - win_t0) * 1e-9;
    char pos[200] = "";
    if (cfg_get("GALAXY_AB")) {
        size_t o = strlen(pos);
        snprintf(pos + o, sizeof pos - o, "; ab %llu/%llu; world %.1f s", (unsigned long long)win_ab,
                 (unsigned long long)win_frames, (double)frame_step_world_us() * 1e-6);
    }
    if (step_word)
        rt_log("fps: %llu frames in %.3f s (%.1f fps), %.3f s game stepped, speed %.3f; interval 1/2/3+ %llu/%llu/%llu%s",
               (unsigned long long)win_frames, wall, (double)win_frames / wall, win_game, win_game / wall,
               (unsigned long long)win_hist[1], (unsigned long long)win_hist[2], (unsigned long long)win_hist[3], pos);
    else
        rt_log("fps: %llu frames in %.3f s (%.1f fps), whole-vsync steps; interval 1/2/3+ %llu/%llu/%llu%s",
               (unsigned long long)win_frames, wall, (double)win_frames / wall, (unsigned long long)win_hist[1],
               (unsigned long long)win_hist[2], (unsigned long long)win_hist[3], pos);
    win_t0 = now;
    win_frames = 0;
    win_game = 0;
    win_ab = 0;
    memset(win_hist, 0, sizeof win_hist);
}

static _Atomic int64_t world_us = -1;
static _Atomic uint64_t game_us;   // game time stepped since the first present (frame_step_ticks)
static uint64_t presents;

int64_t frame_step_world_us(void) { return atomic_load_explicit(&world_us, memory_order_relaxed); }
uint64_t frame_step_ticks(void) { return atomic_load_explicit(&game_us, memory_order_relaxed) * 60 / 1000000; }

// game: the game time this present stepped, the same amount frame_step_ticks adds. The world clock once summed the
// display time without the real-time step and skipped the frames of a step reset (first frame, a long gap) with it,
// so a load or a shader-compile stall moved every later timed script event by a few frames between runs.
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
    frame_limit_live();
    double step = 0, dt = last_ns ? (double)(display_ns - last_ns) * 1e-9 : 0;
    if (step_word && fixed_step) {
        step = STEP_FIRST_S;   // the patch page keeps the 1/60 s frame_step_init stored
    } else if (step_word && last_ns) {
        // After an almost full-period overrun the next display can be under 1 ms away even though the pacer
        // advanced a whole slot. Keep that catch-up in the guarded average; a clock discontinuity still resets it.
        int catchup = step_min && display_ns > last_ns && phase_ns > last_phase_ns && phase_ns - last_phase_ns >= 1000000;
        if (dt > STEP_RESET_S || (dt < 0.001 && !catchup)) {
            sample_count = sample_next = 0;
            step_advance = 0;
        } else {
            if (dt > STEP_MAX_S) dt = STEP_MAX_S;
            samples[sample_next++ % STEP_SAMPLES] = dt;
            if (sample_count < STEP_SAMPLES) sample_count++;
            double sum = 0;
            for (unsigned i = 0; i < sample_count; i++) sum += samples[i];
            step = sum / sample_count;
            if (step_min) {
                // A short average borrows time from a later longer step. Carry at most one period across ordinary
                // frames, and use the nanosecond period so rounding on a steady pacer never accumulates debt.
                step -= step_advance;
                step_advance = fmin(min_period_s, fmax(0.0, min_period_s - step));
                if (step < min_period_s) step = min_period_s;
            }
            step_store((float)step);
        }
    }
    last_ns = display_ns;
    last_phase_ns = phase_ns;
    // The game clock of untimed script lines: what the game stepped this frame, the patch page's step with the
    // real-time step (kept through a reset), whole vsyncs without it.
    double game = step_word ? step_now : (interval > 0 ? interval : 1) / 60.0;
    atomic_store_explicit(&game_us, atomic_load_explicit(&game_us, memory_order_relaxed) + (uint64_t)(game * 1e6 + 0.5),
                          memory_order_relaxed);
    world_clock(game);
    // GALAXY_AB alone (no GALAXY_TRACE=perf) also gets the fps lines, with the world clock: an in-run A/B without the
    // perf trace's own costs (its per-query CPU-time reads in the replay).
    static int ab_lines = -1;
    if (ab_lines < 0) ab_lines = cfg_get("GALAXY_AB") != NULL;
    if ((rt_trace & RT_TRACE_PERF) || ab_lines) speed_report(display_ns, step_min ? game : step, interval);
}
