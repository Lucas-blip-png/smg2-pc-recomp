// Between vk_guest.c (the game's surface, its swapchain and the present) and the window system's back end
// (gfx_window_win.c with Win32, gfx_window_sdl.c with SDL). Host threads only.
#pragma once
#include <vulkan/vulkan.h>

// ---- what the back end provides
// The window system's part of device creation (gfx_window_win.c with Win32, gfx_window_sdl.c with SDL): the instance
// extensions a surface needs (their count, at most max), and whether a queue family of pd can present to it.
int gfx_window_vk_extensions(const char **out, int max);
int gfx_window_vk_presentable(VkInstance inst, VkPhysicalDevice pd, uint32_t family);
void gfx_vsync_bind_counter(volatile int32_t *counter);  // host-side stand-in for a bound event: incremented per tick
int wsys_open(void);                       // makes the window (and its thread); 0 on failure. Once.
VkSurfaceKHR wsys_surface(VkInstance inst);   // a new Vulkan surface of the window; VK_NULL_HANDLE on failure
void wsys_client_size(int *w, int *h);     // the drawable area in pixels
int wsys_minimized(void);                  // nothing to present into
void wsys_resize(int w, int h);            // gfx_window_resize: the drawable area becomes w x h
void gfx_window_apply_settings(void);      // GALAXY_FULLSCREEN or GALAXY_WINDOW_SIZE changed: the window follows (ui/menu.h)

// ---- what the back end's window side provides the window system
void gfx_window_mark_dirty(void);          // the window changed size: the next present rebuilds the swapchain
void gfx_window_focus_changed(int in);     // the window gained (1) or lost (0) the focus
void gfx_window_closed(void);              // the player closed the window: saves, then ends the process
void gfx_window_set_refresh(double hz);    // the refresh rate of the window's monitor, 0 unknown
int gfx_cfg_window_mode(void);             // GALAXY_WINDOW_MODE: 0 windowed, 1 borderless, 2 fullscreen
int gfx_cfg_fullscreen(void);              // the window covers the monitor: mode 1 or 2
void gfx_cfg_window_size(int *w, int *h);  // GALAXY_WINDOW_SIZE, the default when unparsable or out of range
