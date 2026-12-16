// nn::vi::SetLayerCrop (runtime/ov_gfx.c ov_vi_crop): the four ints reach vk_guest_layer_crop as the game passed them,
// negative values included (w1..w4 sign-extended), the result is 0, and the callee-saved registers are untouched.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "host.h"

static GuestFn crop;
#undef HOST_OVERRIDE
#define HOST_OVERRIDE(sym, fn) \
    static void __attribute__((constructor)) RT_CAT(register_vi_, __COUNTER__)(void) { \
        if (!strcmp(sym, "_ZN2nn2vi12SetLayerCropEPNS0_5LayerEiiii")) crop = fn; \
    }
#include "../runtime/ov_gfx.c"

void nvn_procs_register(void) {}
// Host services ov_gfx.c links against; the test is single-threaded and reads no settings.
int cfg_bool(const char *name) { (void)name; return 0; }
const char rt_game_target[] = "smg2v131", rt_game_display[] = "1.3.1";
void rt_log(const char *fmt, ...) { (void)fmt; }
const char *ldr_describe(uint64_t a, char *buf, int n) { (void)a; (void)n; return buf; }
int plat_mem_read(uint64_t addr, void *out, size_t n) { (void)addr; (void)out; (void)n; return 0; }
void plat_mutex_lock(PlatMutex *m) { (void)m; }
void plat_mutex_unlock(PlatMutex *m) { (void)m; }
static int got[4], calls;
void vk_guest_layer_crop(int x, int y, int w, int h) { got[0] = x, got[1] = y, got[2] = w, got[3] = h, calls++; }

int main(void) {
    if (!crop) {
        fputs("missing SetLayerCrop binding\n", stderr);
        return 1;
    }
    Cpu c = {0};
    uint64_t layer[4] = {0};
    c.x[0] = (uintptr_t)layer;
    c.x[1] = 0, c.x[2] = 0, c.x[3] = 1200, c.x[4] = 960;
    for (int i = 19; i < 31; i++) c.x[i] = 0xc000 + i;
    crop(&c);
    assert(calls == 1 && got[0] == 0 && got[1] == 0 && got[2] == 1200 && got[3] == 960 && c.x[0] == 0);
    c.x[0] = (uintptr_t)layer;
    c.x[1] = 0xfffffff0u, c.x[2] = 0x100000008ull, c.x[3] = 1920, c.x[4] = 1080;   // w1 = -16; only w2's low half counts
    crop(&c);
    assert(calls == 2 && got[0] == -16 && got[1] == 8 && got[2] == 1920 && got[3] == 1080 && c.x[0] == 0);
    for (int i = 19; i < 31; i++) assert(c.x[i] == (uint64_t)(0xc000 + i));
    puts("SetLayerCrop ABI passed");
    return 0;
}
