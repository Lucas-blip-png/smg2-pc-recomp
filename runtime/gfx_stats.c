// The graphics statistics: vk_guest.c counts the game's presents in gfx_counters; boot.c and the overlay read them.
#include "gfx.h"

GfxStats gfx_counters;

GfxStats gfx_stats(void) {
    return (GfxStats){__atomic_load_n(&gfx_counters.frames, __ATOMIC_RELAXED),
                      __atomic_load_n(&gfx_counters.validation_errors, __ATOMIC_RELAXED)};
}
