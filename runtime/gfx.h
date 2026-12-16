// Interface of the graphics layer: the window, vsync and focus, and the game's own Vulkan device (vk_guest.c), which
// draws Galaxy: its vk* imports are forwarded to the host driver and its swapchain is blitted into the window.
#pragma once
#include <stdint.h>
#include "host.h"

// ---- moved from ov.h
enum { OE_MSG_FOCUS_STATE_CHANGED = 15, OE_MSG_OPERATION_MODE_CHANGED = 30, OE_MSG_PERFORMANCE_MODE_CHANGED = 31 };
void oe_push_message(uint32_t message);                   // ov_system.c
void oe_set_focus(int in_focus);                          // ov_system.c: GetCurrentFocusState; GALAXY_ASSUME_FOCUS pins 1
typedef struct { uint64_t alloc, free, realloc, user; } OvNvAllocator;
typedef struct { OvNvAllocator graphics, devtools; uint64_t memory, memory_size; int initialized; } OvNvState;
const OvNvState *ov_nv_state(void);                        // ov_gfx.c

// ---- window, vsync, focus (gfx_window.c, the window back end gfx_wsys.h and the chosen back end). Host threads only;
// never run guest code.
// Before plat_exit, after the saves: the window is let go under the start lock; parks if another exit is under way.
void gfx_exit_release(void);
void gfx_window_start(void);                               // the window (vk_guest.c gfx_guest_window_start); idempotent
void gfx_window_resize(int client_w, int client_h);        // programmatic resize
int gfx_window_exiting(void);                              // an exit released the device: present and start drop out
int gfx_window_closing(void);                              // the exit has started: the swapchain and the present passes are being freed
int gfx_window_dirty(void);                                // the window changed size since the last take; leaves the mark
int gfx_window_take_dirty(void);                           // the window changed size since the last call; clears the mark
void gfx_window_settings_live(void (*backend)(int first)); // the present path: apply a settings change (gfx_window.c)
// The rectangle {x, y, w, h} a cw x ch picture is presented in inside a dw x dh image (GALAXY_ASPECT); the rest is black.
void gfx_fit_rect(int cw, int ch, int dw, int dh, int out[4]);
#ifdef __APPLE__
// macOS runs SDL's video calls (and AppKit's) on the process's main thread, so that thread runs the window's event
// loop and the game boots on a thread of its own (boot.c rt_boot). Called on the main thread; does not return.
void gfx_window_main_thread(void);
#endif
void gfx_vsync_bind(uint64_t system_event);                // nn::vi vsync event; signalled at 60 Hz
uint64_t gfx_vsync_ticks(void);                            // ticks since start
uint64_t gfx_vsync_time_ns(uint64_t tick);                 // kern_now_ns() time of a tick (pacing)
double gfx_vsync_hz(void);                                 // the vsync rate: 60, or the monitor's within 0.5% of it
double gfx_window_refresh_hz(void);                        // refresh rate of the window's monitor; 0 unknown
int gfx_window_hdr10(void);                                // the swapchain is HDR10 now; 0 before one and on SDR
int gfx_window_focused(void);                              // the window has the focus (nn::oe's focus state follows it)
unsigned gfx_window_focus_messages(void);                  // OE_MSG_FOCUS_STATE_CHANGED pushes made by the window thread

// ---- the game's Vulkan (vk_guest.c)
void vk_guest_layer_crop(int x, int y, int w, int h);       // nn::vi::SetLayerCrop: the part of the image the display shows
void gfx_guest_window_start(void);                         // opens the window the game's surface is made on
const char *gfx_window_present_mode(void);                 // "game": the game picks its swapchain's present mode

// ---- statistics and frames (vk_guest.c counts the presents; boot.c prints them)
typedef struct { uint64_t frames, validation_errors; } GfxStats;
extern GfxStats gfx_counters;
GfxStats gfx_stats(void);
void rt_frame_presented(uint64_t n);                       // boot.c: --seconds S ends the run at the first present past S
void vk_queue_lock(void);                                  // vk_guest.c: the shared queue's lock (recursive)
void vk_queue_unlock(void);
