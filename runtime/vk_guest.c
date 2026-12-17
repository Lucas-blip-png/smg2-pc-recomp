// Vulkan by forwarding: Super Mario Galaxy 2 (Hagi's VirtualFlipper) calls Vulkan itself, through the NVIDIA driver
// linked into its ExeFS (subsdk4, not loaded). Each vk* it imports is answered here by the host's Vulkan loader.
//
// Guest addresses are host addresses, and AArch64 and x86-64 lay out Vulkan's structs alike (fixed-width integers,
// 64-bit pointers and non-dispatchable handles, 32-bit enums), so arguments pass unchanged: x0..x7 and the stack
// slots become the host call's first ten integer arguments (vkCmdPipelineBarrier has ten). No imported command takes
// a float or a struct by value. What does not pass unchanged:
//   - allocation callbacks point at guest code, which the host driver cannot call: they are dropped (NULL);
//   - vkGetInstanceProcAddr returns host-function addresses of these thunks, never a host pointer;
//   - the window: VK_NN_vi_surface becomes the host window's surface extensions and vkCreateViSurfaceNN the
//     window's surface (gfx_wsys.h);
//   - device extensions the host device lacks are dropped, each logged;
//   - the swapchain is virtual: the game gets images of the size it asks for (1920x1080 docked), which a Win32
//     surface cannot give unless the window has that size, and each present blits the presented image into the real
//     swapchain of the window, letterboxed (gfx_fit_rect); a layer crop (nn::vi::SetLayerCrop) picks the part blitted.
//     The overlay and the F1 menu draw at that point.
// GALAXY_VK_VALIDATION=1 adds the Khronos validation layer; its errors are logged and counted in gfx_stats.
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "gfx.h"
#include "gfx_wsys.h"
#include "host.h"
#include "platform/platform.h"
#include "ui/menu.h"
#include <vulkan/vulkan.h>

typedef uint64_t (VKAPI_PTR *VkFn10)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t,
                                      uint64_t, uint64_t);

// Every vkQueueSubmit and vkQueuePresentKHR on the shared queue, the game's and the menu's uploads, holds this lock.
static PlatRMutex g_ql;
void vk_queue_lock(void) { plat_rmutex_lock(&g_ql); }
void vk_queue_unlock(void) { plat_rmutex_unlock(&g_ql); }

// The guest's allocation callbacks at argument `at` (-1: the command has none) are dropped, logged once per command.
static void drop_allocator(Cpu *c, int at, const char *name) {
    if (at < 0 || !c->x[at]) return;
    static volatile int32_t logged;
    if (plat_inc32(&logged) <= 8) rt_log("vk guest: %s: the game's allocation callbacks are ignored", name);
    c->x[at] = 0;
}

static void forward(Cpu *c, PFN_vkVoidFunction fn, int alloc_at, const char *name) {
    drop_allocator(c, alloc_at, name);
    if (rt_trace & RT_TRACE_GFX) {
        char lr[96];
        rt_log("vk %s(%#llx, %#llx) from %s", name, (unsigned long long)arg_x(c, 0), (unsigned long long)arg_x(c, 1),
               ldr_describe(c->x[30], lr, sizeof lr));
    }
    ret_x(c, ((VkFn10)(void *)fn)(arg_x(c, 0), arg_x(c, 1), arg_x(c, 2), arg_x(c, 3), arg_x(c, 4), arg_x(c, 5),
                                   arg_x(c, 6), arg_x(c, 7), arg_x(c, 8), arg_x(c, 9)));
}

// One thunk per imported command: FWD(name, index of its pAllocator argument or -1).
#define FWD(name, alloc_at)                                                                                            \
    static void ov_##name(Cpu *c) { forward(c, (PFN_vkVoidFunction)name, alloc_at, #name); }                           \
    HOST_OVERRIDE(#name, ov_##name);

// ---- instance and physical device
FWD(vkDestroyInstance, 1)
// VkResult vkEnumeratePhysicalDevices(instance, pCount, pDevices): the game takes the device it is given first, so
// GALAXY_GPU_INDEX (F1 > Display > Graphics card; vkEnumeratePhysicalDevices order, as ui/menu.cpp list_gpus counts)
// makes that device the only one; unset, or past the last device, the game sees them all.
static void ov_enumerate_physical_devices(Cpu *c) {
    VkInstance inst = arg_p(c, 0);
    uint32_t *count = arg_p(c, 1);
    VkPhysicalDevice *out = arg_p(c, 2);
    const char *e = cfg_value("GALAXY_GPU_INDEX");
    VkPhysicalDevice all[16];
    uint32_t n = 16;
    VkResult r = *e ? vkEnumeratePhysicalDevices(inst, &n, all) : VK_ERROR_INITIALIZATION_FAILED;
    long want = *e ? strtol(e, NULL, 10) : -1;
    if (r >= 0 && want >= 0 && want < (long)n) {
        static int told;
        if (!told++) {
            VkPhysicalDeviceProperties p;
            vkGetPhysicalDeviceProperties(all[want], &p);
            rt_log("vk guest: gpu_index %ld: the game is given %s alone", want, p.deviceName);
        }
        if (out && *count) out[0] = all[want];
        r = out && !*count ? VK_INCOMPLETE : VK_SUCCESS;
        *count = out ? (*count ? 1 : 0) : 1;
        ret_x(c, (uint64_t)(int64_t)r);
        return;
    }
    if (*e && r >= 0) {
        static int told;
        if (!told++) rt_log("vk guest: gpu_index %s names no device (%u found); the game picks among them all", e, n);
    }
    ret_x(c, (uint64_t)(int64_t)vkEnumeratePhysicalDevices(inst, count, out));
}
HOST_OVERRIDE("vkEnumeratePhysicalDevices", ov_enumerate_physical_devices);
FWD(vkGetPhysicalDeviceFeatures, -1)
FWD(vkGetPhysicalDeviceMemoryProperties, -1)
FWD(vkGetPhysicalDeviceProperties, -1)
FWD(vkGetPhysicalDeviceQueueFamilyProperties, -1)
FWD(vkGetPhysicalDeviceSurfacePresentModesKHR, -1)
FWD(vkGetPhysicalDeviceSurfaceSupportKHR, -1)
// ---- device and queue
FWD(vkGetDeviceQueue, -1)
// ---- memory and resources
FWD(vkAllocateMemory, 2)
FWD(vkFreeMemory, 2)
FWD(vkMapMemory, -1)
FWD(vkUnmapMemory, -1)
FWD(vkCreateBuffer, 2)
FWD(vkDestroyBuffer, 2)
FWD(vkBindBufferMemory, -1)
FWD(vkGetBufferMemoryRequirements, -1)
FWD(vkGetImageMemoryRequirements, -1)
FWD(vkGetImageMemoryRequirements2, -1)
FWD(vkGetImageSubresourceLayout, -1)
FWD(vkCreateImageView, 2)
FWD(vkDestroyImageView, 2)
FWD(vkCreateSampler, 2)
FWD(vkDestroySampler, 2)
// ---- pipelines and descriptors
FWD(vkDestroyShaderModule, 2)
FWD(vkCreatePipelineCache, 2)
FWD(vkDestroyPipelineCache, 2)
FWD(vkGetPipelineCacheData, -1)
FWD(vkMergePipelineCaches, -1)
FWD(vkCreatePipelineLayout, 2)
FWD(vkDestroyPipelineLayout, 2)
FWD(vkCreateGraphicsPipelines, 4)
FWD(vkDestroyPipeline, 2)
FWD(vkCreateDescriptorSetLayout, 2)
FWD(vkDestroyDescriptorSetLayout, 2)
FWD(vkCreateDescriptorPool, 2)
FWD(vkDestroyDescriptorPool, 2)
FWD(vkAllocateDescriptorSets, -1)
FWD(vkFreeDescriptorSets, -1)
FWD(vkCreateFramebuffer, 2)
FWD(vkDestroyFramebuffer, 2)
// ---- synchronization and queries
FWD(vkCreateFence, 2)
FWD(vkDestroyFence, 2)
FWD(vkResetFences, -1)
FWD(vkGetFenceStatus, -1)
FWD(vkWaitForFences, -1)
FWD(vkCreateSemaphore, 2)
FWD(vkDestroySemaphore, 2)
FWD(vkCreateQueryPool, 2)
FWD(vkDestroyQueryPool, 2)
FWD(vkGetQueryPoolResults, -1)
// ---- command buffers
FWD(vkCreateCommandPool, 2)
FWD(vkDestroyCommandPool, 2)
FWD(vkAllocateCommandBuffers, -1)
FWD(vkFreeCommandBuffers, -1)
FWD(vkEndCommandBuffer, -1)
FWD(vkResetCommandBuffer, -1)
FWD(vkCmdBeginQuery, -1)
FWD(vkCmdEndQuery, -1)
FWD(vkCmdWriteTimestamp, -1)
FWD(vkCmdBindPipeline, -1)
FWD(vkCmdBindDescriptorSets, -1)
FWD(vkCmdBindIndexBuffer, -1)
FWD(vkCmdBindVertexBuffers, -1)
FWD(vkCmdPushConstants, -1)
FWD(vkCmdSetViewport, -1)
FWD(vkCmdSetScissor, -1)
FWD(vkCmdDraw, -1)
FWD(vkCmdDrawIndexed, -1)
#undef FWD

// ---- shader modules
// The game's SPIR-V (56 modules in main's rodata, compiled for the Switch's NVIDIA driver) breaks two layout rules
// that driver did not check:
//   - ArrayStride on a structure member whose type is an array: the decoration moves to that array type, where
//     Vulkan wants it (a type that has one already keeps its own);
//   - a matrix member of a push-constant or uniform block without RowMajor or ColMajor: ColMajor is added, GLSL's
//     default, which is what the NVIDIA driver assumed.
// Returns a malloc'd fixed copy and its word count, or NULL when the module needs nothing.
enum { SPV_DECORATE = 71, SPV_MEMBER_DECORATE = 72, SPV_TYPE_MATRIX = 24, SPV_TYPE_ARRAY = 28, SPV_TYPE_STRUCT = 30,
       SPV_ROW_MAJOR = 4, SPV_COL_MAJOR = 5, SPV_ARRAY_STRIDE = 6 };

uint32_t *spirv_fix_layout(const uint32_t *w, size_t n, size_t *out_n) {
    if (n < 5 || w[0] != 0x07230203) return NULL;
    uint32_t bound = w[3];
    if (bound > (1u << 22)) return NULL;
    // per id: 1 matrix, 2 array of matrices, 4 another array; structs' members whose type is one of those and that carry no major order
    uint8_t *kind = calloc(bound, 1);
    if (!kind) return NULL;
    size_t drop = 0, annot_end = 5, nfix = 0, cap = 0, nmove = 0;
    struct { uint32_t s, m; } *fix = NULL;
    struct { uint32_t s, m, stride, type; } move[16];
    uint32_t *stride_of = calloc(bound, sizeof *stride_of);   // array type id -> its ArrayStride (0: none)
    if (!stride_of) { free(kind); return NULL; }
    for (size_t i = 5; i < n;) {
        uint32_t len = w[i] >> 16, op = w[i] & 0xffff;
        if (!len || i + len > n) { free(kind); free(fix); return NULL; }
        if (op == SPV_DECORATE || op == SPV_MEMBER_DECORATE) annot_end = i + len;
        if (op == SPV_MEMBER_DECORATE && len >= 5 && w[i + 3] == SPV_ARRAY_STRIDE) {
            drop++;
            if (nmove < 16) move[nmove].s = w[i + 1], move[nmove].m = w[i + 2], move[nmove].type = 0,
                            move[nmove++].stride = w[i + 4];
        }
        if (op == SPV_DECORATE && len >= 4 && w[i + 2] == SPV_ARRAY_STRIDE && w[i + 1] < bound)
            stride_of[w[i + 1]] = w[i + 3];
        if (op == SPV_TYPE_MATRIX && len >= 2 && w[i + 1] < bound) kind[w[i + 1]] = 1;
        if (op == SPV_TYPE_ARRAY && len >= 3 && w[i + 1] < bound && w[i + 2] < bound)
            kind[w[i + 1]] = (kind[w[i + 2]] & 3) ? 2 : 4;
        if (op == SPV_TYPE_STRUCT)
            for (size_t v = 0; v < nmove; v++)
                if (move[v].s == w[i + 1] && move[v].m + 2 < len) move[v].type = w[i + 2 + move[v].m];
        if (op == SPV_TYPE_STRUCT)
            for (uint32_t m = 0; m + 2 < len; m++) {
                uint32_t t = w[i + 2 + m];
                if (t >= bound || !(kind[t] & 3)) continue;
                int has = 0;   // a RowMajor/ColMajor already on (struct, m)? annotations come before types
                for (size_t j = 5; j < annot_end && !has;) {
                    uint32_t l2 = w[j] >> 16;
                    if ((w[j] & 0xffff) == SPV_MEMBER_DECORATE && l2 >= 4 && w[j + 1] == w[i + 1] && w[j + 2] == m &&
                        (w[j + 3] == SPV_ROW_MAJOR || w[j + 3] == SPV_COL_MAJOR))
                        has = 1;
                    j += l2 ? l2 : 1;
                }
                if (has) continue;
                if (nfix == cap) {
                    cap = cap ? cap * 2 : 8;
                    void *g = realloc(fix, cap * sizeof *fix);
                    if (!g) { free(kind); free(fix); return NULL; }
                    fix = g;
                }
                fix[nfix].s = w[i + 1], fix[nfix++].m = m;
            }
        i += len;
    }
    size_t nadd = 0;   // moved strides that land on an array type without one
    for (size_t v = 0; v < nmove; v++) {
        uint32_t ty = move[v].type;
        if (ty && ty < bound && (kind[ty] & 6) && !stride_of[ty]) stride_of[ty] = move[v].stride, move[nadd++] = move[v];
    }
    free(kind);
    free(stride_of);
    if ((!drop && !nfix) || annot_end == 5) { free(fix); return NULL; }   // no annotation section to extend
    uint32_t *o = malloc((n + 4 * nfix + 4 * nadd) * sizeof *o);
    if (!o) { free(fix); return NULL; }
    size_t k = 0;
    memcpy(o, w, 5 * sizeof *o), k = 5;
    for (size_t i = 5; i < n;) {
        uint32_t len = w[i] >> 16, op = w[i] & 0xffff;
        if (!(op == SPV_MEMBER_DECORATE && len >= 4 && w[i + 3] == SPV_ARRAY_STRIDE))
            memcpy(o + k, w + i, len * sizeof *o), k += len;
        i += len;
        if (i == annot_end) {
            for (size_t f = 0; f < nfix; f++) {
                o[k++] = 4u << 16 | SPV_MEMBER_DECORATE;
                o[k++] = fix[f].s, o[k++] = fix[f].m, o[k++] = SPV_COL_MAJOR;
            }
            for (size_t v = 0; v < nadd; v++) {
                o[k++] = 4u << 16 | SPV_DECORATE;
                o[k++] = move[v].type, o[k++] = SPV_ARRAY_STRIDE, o[k++] = move[v].stride;
            }
        }
    }
    free(fix);
    *out_n = k;
    return o;
}

// Dual-source blending: the game's fragment shaders write the second blend source as an output at Location 1, which
// the Switch's NVIDIA driver took as source 1. Vulkan takes source 1 only from Location 0 with Index 1, so a fragment
// module's Output variables at Location 1 move there (an Index 1 decoration is added). Every render pass of the game
// has one color attachment, so a Location 1 output never fed a second attachment. Edits w in place; returns the
// words to add after the annotations (one OpDecorate per moved variable, at most max/4) in add.
enum { SPV_ENTRY_POINT = 15, SPV_VARIABLE = 59, SPV_LOCATION = 30, SPV_INDEX = 32, SPV_MODEL_FRAGMENT = 4,
       SPV_STORAGE_OUTPUT = 3 };

static size_t spirv_fix_dual_src(uint32_t *w, size_t n, uint32_t *add, size_t max) {
    int frag = 0;
    for (size_t i = 5; i < n && !frag;) {
        uint32_t len = w[i] >> 16;
        if (!len) return 0;
        frag = (w[i] & 0xffff) == SPV_ENTRY_POINT && len >= 2 && w[i + 1] == SPV_MODEL_FRAGMENT;
        i += len;
    }
    if (!frag) return 0;
    size_t k = 0;
    for (size_t i = 5; i < n;) {
        uint32_t len = w[i] >> 16;
        if ((w[i] & 0xffff) == SPV_DECORATE && len == 4 && w[i + 2] == SPV_LOCATION && w[i + 3] == 1 && k + 4 <= max) {
            uint32_t id = w[i + 1];
            for (size_t j = i; j < n;) {   // an Output variable? (variables come after the annotations)
                uint32_t l2 = w[j] >> 16;
                if ((w[j] & 0xffff) == SPV_VARIABLE && l2 >= 4 && w[j + 2] == id) {
                    if (w[j + 3] == SPV_STORAGE_OUTPUT) {
                        w[i + 3] = 0;
                        add[k++] = 4u << 16 | SPV_DECORATE, add[k++] = id, add[k++] = SPV_INDEX, add[k++] = 1;
                    }
                    break;
                }
                j += l2 ? l2 : 1;
            }
        }
        i += len ? len : 1;
    }
    return k;
}

// VkResult vkCreateShaderModule(device, pCreateInfo, pAllocator, pShaderModule)
static void ov_create_shader_module(Cpu *c) {
    const VkShaderModuleCreateInfo *ci = arg_p(c, 1);
    size_t n = 0;
    uint32_t *fixed = spirv_fix_layout(ci->pCode, ci->codeSize / 4, &n);
    if (!fixed && ci->codeSize >= 20 && (fixed = malloc(ci->codeSize))) memcpy(fixed, ci->pCode, ci->codeSize), n = ci->codeSize / 4;
    if (fixed) {   // the dual-source decorations go right after the last annotation
        uint32_t add[16];
        size_t na = spirv_fix_dual_src(fixed, n, add, 16), at = 0;
        for (size_t i = 5; na && i < n;) {
            uint32_t len = fixed[i] >> 16, op = fixed[i] & 0xffff;
            if (!len) { na = 0; break; }
            if (op == SPV_DECORATE || op == SPV_MEMBER_DECORATE) at = i + len;
            i += len;
        }
        uint32_t *g = na && at ? realloc(fixed, (n + na) * 4) : NULL;
        if (g) {
            fixed = g;
            memmove(fixed + at + na, fixed + at, (n - at) * 4);
            memcpy(fixed + at, add, na * 4);
            n += na;
        }
    }
    VkShaderModuleCreateInfo fc = *ci;
    if (fixed) fc.pCode = fixed, fc.codeSize = n * 4;
    VkResult r = vkCreateShaderModule(arg_p(c, 0), &fc, NULL, arg_p(c, 3));
    free(fixed);
    ret_x(c, (uint64_t)(int64_t)r);
}
HOST_OVERRIDE("vkCreateShaderModule", ov_create_shader_module);

// ---- render passes and image layouts
// The game was written for the Switch's NVIDIA driver, which ignores image layouts and lets transfers run inside a
// render pass. Two fixes make its command buffers valid Vulkan:
//   - Every image layout it names (render pass attachments and references, barriers, copies, descriptors) becomes
//     GENERAL; UNDEFINED and PREINITIALIZED, which only say the old contents go, stay. Its render passes name fixed
//     layouts (SHADER_READ_ONLY in and out, COLOR_ATTACHMENT in and PRESENT_SRC out...) that disagree from pass to
//     pass, and it submits command buffers in another order than it records them, so no transition recorded here
//     could know the layout an image is in when the GPU reaches it; in GENERAL that question goes away. Desktop
//     NVIDIA keeps the same compression in GENERAL (what VK_KHR_unified_image_layouts reports).
//   - Hagi records copies (its EFB copies), query pool resets and barriers while a render pass is open. Such a
//     command ends the render pass, runs, and the render pass resumes in a "resume" twin of it: the same attachments
//     with loadOp LOAD, so the pixels drawn so far are kept. Pipeline, descriptor and dynamic state belong to the
//     command buffer and survive the break. Only single-subpass passes are split.
// ponytail: fixed open-addressing tables; a full table stops the split for new objects, never the game.
#define MAX_ATT 8

typedef struct { uint64_t pass, resume; } PassInfo;   // resume: the twin's slot + 1
typedef struct {
    uint64_t cb;
    int active;
    int resume;   // slot in passes[] of the twin of the open render pass, -1 for none
    uint64_t fb;
    VkRect2D area;
    VkSubpassContents contents;
} OpenPass;

static PassInfo passes[1024];
static OpenPass open_rp[256];
#define COUNT(a) (uint32_t)(sizeof(a) / sizeof((a)[0]))

static uint32_t slot_hash(uint64_t key, uint32_t n) { return (uint32_t)((key >> 3) * 0x9E3779B97F4A7C15ull >> 40) % n; }

// The slot of key in a table whose entries start with their uint64_t key; insert claims a free one. -1: absent/full.
static int probe(void *base, size_t stride, uint32_t n, uint64_t key, int insert) {
    if (!key) return -1;
    uint32_t h = slot_hash(key, n);
    for (uint32_t k = 0; k < n; k++, h = (h + 1) % n) {
        uint64_t *slot = (uint64_t *)((char *)base + (size_t)h * stride);
        uint64_t cur = __atomic_load_n(slot, __ATOMIC_ACQUIRE);
        if (cur == key) return (int)h;
        if (cur) continue;
        if (!insert) return -1;
        if (__atomic_compare_exchange_n(slot, &cur, key, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE) || cur == key)
            return (int)h;
    }
    return -1;
}
#define PROBE(table, key, insert) probe(table, sizeof(table)[0], COUNT(table), (uint64_t)(key), insert)

static VkImageLayout general(VkImageLayout l) {
    return l == VK_IMAGE_LAYOUT_UNDEFINED || l == VK_IMAGE_LAYOUT_PREINITIALIZED ? l : VK_IMAGE_LAYOUT_GENERAL;
}

// VkResult vkCreateRenderPass(device, pCreateInfo, pAllocator, pRenderPass): layouts made GENERAL; also makes the
// resume twin.
static void ov_create_render_pass(Cpu *c) {
    VkDevice dev = arg_p(c, 0);
    const VkRenderPassCreateInfo *in = arg_p(c, 1);
    VkRenderPass *out = arg_p(c, 3);
    if (in->attachmentCount > MAX_ATT || in->subpassCount > 4) {
        rt_log("vk guest: a render pass with %u attachments and %u subpasses keeps its layouts", in->attachmentCount,
               in->subpassCount);
        ret_x(c, (uint64_t)(int64_t)vkCreateRenderPass(dev, in, NULL, out));
        return;
    }
    VkAttachmentDescription at[MAX_ATT];
    VkSubpassDescription sp[4];
    VkAttachmentReference refs[4][3 * MAX_ATT + 1];
    for (uint32_t i = 0; i < in->attachmentCount; i++) {
        at[i] = in->pAttachments[i];
        at[i].initialLayout = general(at[i].initialLayout), at[i].finalLayout = general(at[i].finalLayout);
    }
    for (uint32_t s = 0; s < in->subpassCount; s++) {
        sp[s] = in->pSubpasses[s];
        uint32_t k = 0;
#define REFS(field, n)                                                                                                 \
    if (sp[s].field && (n) <= MAX_ATT) {                                                                               \
        for (uint32_t i = 0; i < (n); i++) refs[s][k + i] = sp[s].field[i], refs[s][k + i].layout = general(refs[s][k + i].layout); \
        sp[s].field = &refs[s][k], k += (n);                                                                           \
    }
        REFS(pInputAttachments, sp[s].inputAttachmentCount)
        REFS(pColorAttachments, sp[s].colorAttachmentCount)
        REFS(pResolveAttachments, sp[s].colorAttachmentCount)
        REFS(pDepthStencilAttachment, 1u)
#undef REFS
    }
    VkRenderPassCreateInfo ci = *in;
    ci.pAttachments = at, ci.pSubpasses = sp;
    VkResult r = vkCreateRenderPass(dev, &ci, NULL, out);
    int s = r == VK_SUCCESS ? PROBE(passes, *out, 1) : -1;
    if (s >= 0) passes[s].resume = 0;
    if (s >= 0 && ci.subpassCount == 1) {
        for (uint32_t i = 0; i < ci.attachmentCount; i++) {
            at[i].loadOp = at[i].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            at[i].initialLayout = at[i].finalLayout;
        }
        VkRenderPass resume;
        if (vkCreateRenderPass(dev, &ci, NULL, &resume) == VK_SUCCESS) {
            int t = PROBE(passes, resume, 1);
            if (t >= 0) passes[t].resume = 0, __atomic_store_n(&passes[s].resume, (uint64_t)t + 1, __ATOMIC_RELEASE);
            else vkDestroyRenderPass(dev, resume, NULL);
        }
    }
    ret_x(c, (uint64_t)(int64_t)r);
}
HOST_OVERRIDE("vkCreateRenderPass", ov_create_render_pass);

// void vkDestroyRenderPass(device, renderPass, pAllocator)
static void ov_destroy_render_pass(Cpu *c) {
    VkDevice dev = arg_p(c, 0);
    VkRenderPass pass = (VkRenderPass)arg_x(c, 1);
    int s = PROBE(passes, pass, 0);
    if (s >= 0) {
        uint64_t t = __atomic_exchange_n(&passes[s].resume, 0, __ATOMIC_ACQ_REL);
        if (t) vkDestroyRenderPass(dev, (VkRenderPass)passes[t - 1].pass, NULL);
    }
    vkDestroyRenderPass(dev, pass, NULL);
}
HOST_OVERRIDE("vkDestroyRenderPass", ov_destroy_render_pass);

// VkResult vkBeginCommandBuffer(cb, pBeginInfo): a new recording has no render pass open.
static void ov_begin_command_buffer(Cpu *c) {
    int s = PROBE(open_rp, arg_p(c, 0), 0);
    if (s >= 0) open_rp[s].active = 0;
    ret_x(c, (uint64_t)(int64_t)vkBeginCommandBuffer(arg_p(c, 0), arg_p(c, 1)));
}
HOST_OVERRIDE("vkBeginCommandBuffer", ov_begin_command_buffer);

// void vkCmdBeginRenderPass(cb, pRenderPassBegin, contents)
static void ov_cmd_begin_render_pass(Cpu *c) {
    VkCommandBuffer cb = arg_p(c, 0);
    const VkRenderPassBeginInfo *bi = arg_p(c, 1);
    VkSubpassContents contents = (VkSubpassContents)arg_x(c, 2);
    int ps = PROBE(passes, bi->renderPass, 0), s = PROBE(open_rp, cb, 1);
    if (s >= 0) {
        open_rp[s].resume = ps >= 0 ? (int)__atomic_load_n(&passes[ps].resume, __ATOMIC_ACQUIRE) - 1 : -1;
        open_rp[s].fb = (uint64_t)bi->framebuffer;
        open_rp[s].area = bi->renderArea;
        open_rp[s].contents = contents;
        open_rp[s].active = 1;
    }
    vkCmdBeginRenderPass(cb, bi, contents);
}
HOST_OVERRIDE("vkCmdBeginRenderPass", ov_cmd_begin_render_pass);

// void vkCmdEndRenderPass(cb)
static void ov_cmd_end_render_pass(Cpu *c) {
    int s = PROBE(open_rp, arg_p(c, 0), 0);
    if (s >= 0) open_rp[s].active = 0;
    vkCmdEndRenderPass(arg_p(c, 0));
}
HOST_OVERRIDE("vkCmdEndRenderPass", ov_cmd_end_render_pass);

// Ends cb's open render pass if it has a resume twin; returns the slot to resume, or -1.
static int rp_pause(VkCommandBuffer cb) {
    int s = PROBE(open_rp, cb, 0);
    if (s < 0 || !open_rp[s].active || open_rp[s].resume < 0) return -1;
    vkCmdEndRenderPass(cb);
    open_rp[s].active = 0;
    return s;
}

static void rp_resume(VkCommandBuffer cb, int s) {
    if (s < 0) return;
    int t = open_rp[s].resume;
    VkRenderPassBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
                                .renderPass = (VkRenderPass)passes[t].pass,
                                .framebuffer = (VkFramebuffer)open_rp[s].fb, .renderArea = open_rp[s].area};
    int u = (int)__atomic_load_n(&passes[t].resume, __ATOMIC_ACQUIRE) - 1;
    open_rp[s].resume = u >= 0 ? u : t;   // the twin resumes itself
    open_rp[s].active = 1;
    vkCmdBeginRenderPass(cb, &bi, open_rp[s].contents);
}

// A transfer or reset command, run outside the render pass; the arguments at l1 and l2 (0: none) are image layouts.
#define FWD_OUTSIDE(name, l1, l2)                                                                                      \
    static void ov_##name(Cpu *c) {                                                                                    \
        VkCommandBuffer cb = arg_p(c, 0);                                                                              \
        if (l1) c->x[l1] = general((VkImageLayout)c->x[l1]);                                                           \
        if (l2) c->x[l2] = general((VkImageLayout)c->x[l2]);                                                           \
        int s = rp_pause(cb);                                                                                          \
        forward(c, (PFN_vkVoidFunction)name, -1, #name);                                                               \
        rp_resume(cb, s);                                                                                              \
    }                                                                                                                  \
    HOST_OVERRIDE(#name, ov_##name);
FWD_OUTSIDE(vkCmdCopyImage, 2, 4)
FWD_OUTSIDE(vkCmdCopyImageToBuffer, 2, 0)
FWD_OUTSIDE(vkCmdResetQueryPool, 0, 0)
#undef FWD_OUTSIDE

// void vkUpdateDescriptorSets(device, writeCount, pWrites, copyCount, pCopies): image layouts made GENERAL, also
// PREINITIALIZED ones (Hagi names a fresh texture's layout; its barrier moves the image to GENERAL before any read).
static void ov_update_descriptor_sets(Cpu *c) {
    uint32_t n = (uint32_t)arg_x(c, 1);
    const VkWriteDescriptorSet *in = arg_p(c, 2);
    uint32_t total = 0;
    for (uint32_t i = 0; i < n; i++) total += in[i].pImageInfo ? in[i].descriptorCount : 0;
    VkWriteDescriptorSet *w = malloc(n * sizeof *w + total * sizeof(VkDescriptorImageInfo) + 1);
    if (!w) rt_fatal("vk guest: out of memory for descriptor writes");
    VkDescriptorImageInfo *ii = (VkDescriptorImageInfo *)(w + n);
    for (uint32_t i = 0; i < n; i++) {
        w[i] = in[i];
        if (!in[i].pImageInfo) continue;
        for (uint32_t k = 0; k < in[i].descriptorCount; k++)
            ii[k] = in[i].pImageInfo[k], ii[k].imageLayout = VK_IMAGE_LAYOUT_GENERAL;   // the image is in GENERAL by the time it is read
        w[i].pImageInfo = ii, ii += in[i].descriptorCount;
    }
    vkUpdateDescriptorSets(arg_p(c, 0), n, w, (uint32_t)arg_x(c, 3), arg_p(c, 4));
    free(w);
}
HOST_OVERRIDE("vkUpdateDescriptorSets", ov_update_descriptor_sets);

// ---- the virtual swapchain
// The game's device, its one queue and the window's surface and real swapchain. The queue is shared by the game's
// submits and the ones made here (acquire and present may run on a thread other than the game's submitting one), so
// every vkQueueSubmit and vkQueuePresentKHR on it holds the queue lock (vk_queue_lock, which the menu's uploads take too).
static struct {
    VkInstance inst;
    VkPhysicalDevice pd;
    VkDevice dev;
    VkQueue queue;
    uint32_t family;
    VkSurfaceKHR surface;
    VkSwapchainKHR real;
    VkFormat real_format;
    VkExtent2D real_extent;
    uint32_t nreal;
    VkImage real_img[8];
    VkImageView real_view[8];   // for the menu overlay, drawn after the blit
    VkSemaphore rendered[8];   // per real image: the blit into it is done, the present waits for it
    VkCommandPool pool;
} G;

#define MAX_IMAGES 8
typedef struct {
    uint32_t n, next;
    VkFormat format;
    VkExtent2D extent;
    VkImage img[MAX_IMAGES];
    VkDeviceMemory mem[MAX_IMAGES];
    VkCommandBuffer cmd[MAX_IMAGES];   // the blit of image i
    VkFence done[MAX_IMAGES];          // signalled when that blit finished reading image i (made signalled)
    VkSemaphore acquired[MAX_IMAGES];  // the real swapchain image the blit of image i writes is acquired
} GuestSwap;

static void check(VkResult r, const char *what) {
    if (r != VK_SUCCESS) rt_fatal("vk guest: %s failed (%d)", what, (int)r);
}

static uint32_t memory_type(uint32_t bits, VkMemoryPropertyFlags want) {
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(G.pd, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
        if ((bits >> i & 1) && (mp.memoryTypes[i].propertyFlags & want) == want) return i;
    rt_fatal("vk guest: no memory type for the swapchain images");
}

// The real swapchain of the window at its current size; none while the window is minimised. Under the queue lock.
static void real_destroy(void) {
    if (!G.real) return;
    vkQueueWaitIdle(G.queue);
    for (uint32_t i = 0; i < G.nreal; i++) {
        vkDestroySemaphore(G.dev, G.rendered[i], NULL);
        vkDestroyImageView(G.dev, G.real_view[i], NULL);
    }
    vkDestroySwapchainKHR(G.dev, G.real, NULL);
    G.real = VK_NULL_HANDLE, G.nreal = 0;
}

static int real_create(void) {
    VkSurfaceCapabilitiesKHR caps;
    check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(G.pd, G.surface, &caps), "the window's surface capabilities");
    // A Wayland surface reports currentExtent 0xFFFFFFFF: the swapchain decides its size. Passing that on asks the driver
    // for a 4-billion-pixel image (VK_ERROR_OUT_OF_DEVICE_MEMORY at the first present, #79), so the window's drawable
    // size is used then, within the surface's limits, as DKB Recomp's vk_present.c build_swapchain does.
    VkExtent2D ext = caps.currentExtent;
    if (ext.width == UINT32_MAX) {
        int w = 0, h = 0;
        wsys_client_size(&w, &h);
        ext.width = w < 0 ? 0 : (uint32_t)w, ext.height = h < 0 ? 0 : (uint32_t)h;
        if (ext.width) {
            if (ext.width < caps.minImageExtent.width) ext.width = caps.minImageExtent.width;
            if (ext.width > caps.maxImageExtent.width) ext.width = caps.maxImageExtent.width;
        }
        if (ext.height) {
            if (ext.height < caps.minImageExtent.height) ext.height = caps.minImageExtent.height;
            if (ext.height > caps.maxImageExtent.height) ext.height = caps.maxImageExtent.height;
        }
    }
    if (!ext.width || !ext.height) return 0;   // minimised
    VkSurfaceFormatKHR f[64];
    uint32_t nf = 64;
    vkGetPhysicalDeviceSurfaceFormatsKHR(G.pd, G.surface, &nf, f);
    VkSurfaceFormatKHR pick = f[0];
    for (uint32_t i = 0; i < nf; i++)
        if (f[i].format == VK_FORMAT_B8G8R8A8_UNORM && f[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) pick = f[i];
    uint32_t count = caps.minImageCount + 1;
    if (caps.maxImageCount && count > caps.maxImageCount) count = caps.maxImageCount;
    VkSwapchainCreateInfoKHR ci = {
        .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR, .surface = G.surface, .minImageCount = count,
        .imageFormat = pick.format, .imageColorSpace = pick.colorSpace, .imageExtent = ext,
        .imageArrayLayers = 1, .imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
        .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE, .preTransform = caps.currentTransform,
        .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, .presentMode = VK_PRESENT_MODE_FIFO_KHR, .clipped = VK_TRUE};
    check(vkCreateSwapchainKHR(G.dev, &ci, NULL, &G.real), "the window's swapchain");
    G.nreal = 8;
    check(vkGetSwapchainImagesKHR(G.dev, G.real, &G.nreal, G.real_img), "the window's swapchain images");
    VkSemaphoreCreateInfo si = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (uint32_t i = 0; i < G.nreal; i++) {
        check(vkCreateSemaphore(G.dev, &si, NULL, &G.rendered[i]), "a semaphore");
        VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = G.real_img[i],
                                    .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = pick.format,
                                    .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        check(vkCreateImageView(G.dev, &vi, NULL, &G.real_view[i]), "a window image view");
    }
    G.real_format = pick.format, G.real_extent = ext;
    rt_log("vk guest: window swapchain %ux%u, %u images, format %d", ci.imageExtent.width, ci.imageExtent.height,
           G.nreal, (int)pick.format);
    return 1;
}

// VkResult vkGetPhysicalDeviceSurfaceCapabilitiesKHR(VkPhysicalDevice, VkSurfaceKHR, VkSurfaceCapabilitiesKHR *): the
// window's, except the extent: any size, chosen by the swapchain (the virtual swapchain makes images of that size).
static void ov_surface_caps(Cpu *c) {
    VkSurfaceCapabilitiesKHR *caps = arg_p(c, 2);
    VkResult r = vkGetPhysicalDeviceSurfaceCapabilitiesKHR((VkPhysicalDevice)arg_p(c, 0), (VkSurfaceKHR)arg_x(c, 1), caps);
    if (r == VK_SUCCESS) {
        caps->currentExtent = (VkExtent2D){0xFFFFFFFFu, 0xFFFFFFFFu};
        caps->minImageExtent = (VkExtent2D){1, 1};
        caps->maxImageExtent = (VkExtent2D){16384, 16384};
        if (caps->maxImageCount && caps->maxImageCount < MAX_IMAGES) caps->maxImageCount = MAX_IMAGES;
        // The game asks for INHERIT (the Switch display rotates the layer itself); its images are never rotated.
        caps->supportedTransforms |= VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR | VK_SURFACE_TRANSFORM_INHERIT_BIT_KHR;
        caps->supportedCompositeAlpha |= VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR | VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR |
                                         VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR | VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
        caps->supportedUsageFlags |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                     VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    }
    ret_x(c, (uint64_t)(int64_t)r);
}

// VkResult vkGetPhysicalDeviceSurfaceFormatsKHR(VkPhysicalDevice, VkSurfaceKHR, uint32_t *, VkSurfaceFormatKHR *): the
// formats of the virtual swapchain's images, which the blit converts to the window's. The game asks for
// R8G8B8A8_UNORM, which the Switch's display takes and a Windows surface does not list.
static void ov_surface_formats(Cpu *c) {
    static const VkSurfaceFormatKHR list[] = {
        {VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR},
        {VK_FORMAT_R8G8B8A8_SRGB, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR},
        {VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR},
        {VK_FORMAT_B8G8R8A8_SRGB, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR},
        {VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR},
    };
    const uint32_t total = sizeof list / sizeof list[0];
    uint32_t *count = arg_p(c, 2);
    VkSurfaceFormatKHR *out = arg_p(c, 3);
    if (!out) { *count = total; ret_x(c, VK_SUCCESS); return; }
    uint32_t n = *count < total ? *count : total;
    memcpy(out, list, n * sizeof *out);
    *count = n;
    ret_x(c, (uint64_t)(int64_t)(n < total ? VK_INCOMPLETE : VK_SUCCESS));
}

// The layout the game's swapchain images start in: its first render passes on them take them from
// SHADER_READ_ONLY_OPTIMAL. After that the blit reads each image from its followed layout and returns it there.
#define GAME_IMAGE_LAYOUT VK_IMAGE_LAYOUT_GENERAL   // see "render passes and image layouts"

static void barrier(VkCommandBuffer cb, VkImage img, VkImageLayout from, VkImageLayout to, VkAccessFlags src_access,
                    VkAccessFlags dst_access, VkPipelineStageFlags src, VkPipelineStageFlags dst) {
    VkImageMemoryBarrier b = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = src_access,
                              .dstAccessMask = dst_access, .oldLayout = from, .newLayout = to,
                              .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                              .image = img, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    vkCmdPipelineBarrier(cb, src, dst, 0, 0, NULL, 0, NULL, 1, &b);
}

// VkResult vkCreateSwapchainKHR(VkDevice, const VkSwapchainCreateInfoKHR *, const VkAllocationCallbacks *,
// VkSwapchainKHR *): plain images of the asked format, extent and usage (plus transfer source for the blit and
// sampled, which GAME_IMAGE_LAYOUT needs), moved to GAME_IMAGE_LAYOUT. The
// handle is the GuestSwap's address; the game never passes it to the driver itself.
static void ov_create_swapchain(Cpu *c) {
    drop_allocator(c, 2, "vkCreateSwapchainKHR");
    VkDevice dev = (VkDevice)arg_p(c, 0);
    const VkSwapchainCreateInfoKHR *in = arg_p(c, 1);
    VkSwapchainKHR *out = arg_p(c, 3);
    GuestSwap *s = calloc(1, sizeof *s);
    if (!s) rt_fatal("vk guest: out of memory for a swapchain");
    s->n = in->minImageCount < 2 ? 2 : in->minImageCount > MAX_IMAGES ? MAX_IMAGES : in->minImageCount;
    s->format = in->imageFormat, s->extent = in->imageExtent;
    VkCommandBufferAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = G.pool,
                                      .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = s->n};
    check(vkAllocateCommandBuffers(dev, &ai, s->cmd), "the blit command buffers");
    for (uint32_t i = 0; i < s->n; i++) {
        VkImageCreateInfo ic = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = in->imageFormat,
            .extent = {in->imageExtent.width, in->imageExtent.height, 1}, .mipLevels = 1,
            .arrayLayers = in->imageArrayLayers, .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
            .usage = in->imageUsage | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
        check(vkCreateImage(dev, &ic, NULL, &s->img[i]), "a swapchain image");
        VkMemoryRequirements mr;
        vkGetImageMemoryRequirements(dev, s->img[i], &mr);
        VkMemoryAllocateInfo ma = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size,
                                   .memoryTypeIndex = memory_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
        check(vkAllocateMemory(dev, &ma, NULL, &s->mem[i]), "swapchain image memory");
        check(vkBindImageMemory(dev, s->img[i], s->mem[i], 0), "binding swapchain image memory");
        VkFenceCreateInfo fi = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, .flags = VK_FENCE_CREATE_SIGNALED_BIT};
        check(vkCreateFence(dev, &fi, NULL, &s->done[i]), "a fence");
        VkSemaphoreCreateInfo si = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        check(vkCreateSemaphore(dev, &si, NULL, &s->acquired[i]), "a semaphore");
    }
    VkCommandBuffer cb = s->cmd[0];
    VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                   .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    check(vkResetFences(dev, 1, &s->done[0]), "resetting a fence");
    check(vkBeginCommandBuffer(cb, &bi), "beginning the swapchain setup");
    for (uint32_t i = 0; i < s->n; i++)
        barrier(cb, s->img[i], VK_IMAGE_LAYOUT_UNDEFINED, GAME_IMAGE_LAYOUT, 0, VK_ACCESS_SHADER_READ_BIT,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    check(vkEndCommandBuffer(cb), "ending the swapchain setup");
    VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
    vk_queue_lock();
    check(vkQueueSubmit(G.queue, 1, &si, s->done[0]), "submitting the swapchain setup");
    vk_queue_unlock();
    rt_log("vk guest: game swapchain %ux%u, %u images, format %d, usage %#x", in->imageExtent.width,
           in->imageExtent.height, s->n, (int)in->imageFormat, (unsigned)in->imageUsage);
    *out = (VkSwapchainKHR)(uintptr_t)s;
    ret_x(c, VK_SUCCESS);
}

// void vkDestroySwapchainKHR(VkDevice, VkSwapchainKHR, const VkAllocationCallbacks *)
static void ov_destroy_swapchain(Cpu *c) {
    VkDevice dev = (VkDevice)arg_p(c, 0);
    GuestSwap *s = (GuestSwap *)(uintptr_t)arg_x(c, 1);
    if (!s) return;
    vkWaitForFences(dev, s->n, s->done, VK_TRUE, UINT64_MAX);
    for (uint32_t i = 0; i < s->n; i++) {
        vkDestroyImage(dev, s->img[i], NULL);
        vkFreeMemory(dev, s->mem[i], NULL);
        vkDestroyFence(dev, s->done[i], NULL);
        vkDestroySemaphore(dev, s->acquired[i], NULL);
    }
    vkFreeCommandBuffers(dev, G.pool, s->n, s->cmd);
    free(s);
}

// VkResult vkGetSwapchainImagesKHR(VkDevice, VkSwapchainKHR, uint32_t *count, VkImage *images)
static void ov_swapchain_images(Cpu *c) {
    GuestSwap *s = (GuestSwap *)(uintptr_t)arg_x(c, 1);
    uint32_t *count = arg_p(c, 2);
    VkImage *out = arg_p(c, 3);
    if (!out) { *count = s->n; ret_x(c, VK_SUCCESS); return; }
    uint32_t n = *count < s->n ? *count : s->n;
    memcpy(out, s->img, n * sizeof *out);
    *count = n;
    ret_x(c, (uint64_t)(int64_t)(n < s->n ? VK_INCOMPLETE : VK_SUCCESS));
}

// VkResult vkAcquireNextImageKHR(VkDevice, VkSwapchainKHR, uint64_t timeout, VkSemaphore, VkFence, uint32_t *index):
// the images in turn, each once the blit of its last present has read it; the semaphore and the fence are signalled
// by an empty submit.
static void ov_acquire(Cpu *c) {
    VkDevice dev = (VkDevice)arg_p(c, 0);
    GuestSwap *s = (GuestSwap *)(uintptr_t)arg_x(c, 1);
    VkSemaphore sem = (VkSemaphore)arg_x(c, 3);
    VkFence fence = (VkFence)arg_x(c, 4);
    uint32_t *index = arg_p(c, 5);
    uint32_t i = s->next;
    s->next = (i + 1) % s->n;
    check(vkWaitForFences(dev, 1, &s->done[i], VK_TRUE, UINT64_MAX), "waiting for a swapchain image");
    if (sem || fence) {
        VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .signalSemaphoreCount = sem ? 1 : 0,
                           .pSignalSemaphores = &sem};
        vk_queue_lock();
        VkResult r = vkQueueSubmit(G.queue, 1, &si, fence);
        vk_queue_unlock();
        check(r, "signalling an acquire");
    }
    *index = i;
    ret_x(c, VK_SUCCESS);
}


// One present of image i of s: after the game's semaphores, its image (in PRESENT_SRC, where the game's last pass
// left it) is blitted, letterboxed, into an acquired image of the window's swapchain, which is then presented. With no
// window swapchain (minimised) only the waits run. Under the queue lock.
// The layer crop (nn::vi::SetLayerCrop, ov_gfx.c): x, y, w, h packed as four int16, 0 before the game set one. A crop
// applies from the next present on, as the Switch display takes it at its next frame.
static uint64_t g_crop;
void vk_guest_layer_crop(int x, int y, int w, int h) {
    uint64_t v = (uint64_t)(uint16_t)x << 48 | (uint64_t)(uint16_t)y << 32 | (uint64_t)(uint16_t)w << 16 | (uint16_t)h;
    if (__atomic_exchange_n(&g_crop, v, __ATOMIC_RELAXED) != v) rt_log("vk guest: layer crop %d,%d %dx%d", x, y, w, h);
}
// The part of image s that the display shows: the layer crop clamped to the image, or the whole image without one
static void crop_rect(const GuestSwap *s, int out[4]) {
    uint64_t v = __atomic_load_n(&g_crop, __ATOMIC_RELAXED);
    int x = (int16_t)(v >> 48), y = (int16_t)(v >> 32), w = (int16_t)(v >> 16), h = (int16_t)v;
    int ew = (int)s->extent.width, eh = (int)s->extent.height;
    if (x < 0) w += x, x = 0;
    if (y < 0) h += y, y = 0;
    if (x + w > ew) w = ew - x;
    if (y + h > eh) h = eh - y;
    if (w <= 0 || h <= 0) x = y = 0, w = ew, h = eh;
    out[0] = x, out[1] = y, out[2] = w, out[3] = h;
}

static void present_one(GuestSwap *s, uint32_t i, uint32_t nwait, const VkSemaphore *wait) {
    if (gfx_window_take_dirty()) real_destroy();
    if (!G.real) real_create();
    uint32_t ri = 0;
    VkResult r = G.real ? vkAcquireNextImageKHR(G.dev, G.real, UINT64_MAX, s->acquired[i], VK_NULL_HANDLE, &ri)
                        : VK_ERROR_OUT_OF_DATE_KHR;
    if (r == VK_ERROR_OUT_OF_DATE_KHR && G.real) {
        real_destroy();
        r = real_create() ? vkAcquireNextImageKHR(G.dev, G.real, UINT64_MAX, s->acquired[i], VK_NULL_HANDLE, &ri)
                          : VK_ERROR_OUT_OF_DATE_KHR;
    }
    int show = r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR;
    // The F1 menu and the perf overlay: laid out before recording (the first open starts ImGui's Vulkan back end and
    // uploads the font), drawn over the blitted picture
    const char *shot = NULL;
    int crop[4];
    crop_rect(s, crop);
    MenuTarget mt = {G.inst, G.pd, G.dev, G.family, G.queue, G.real_format, G.real_extent.width, G.real_extent.height,
                     crop[2], crop[3], 1, NULL};
    int overlay = show && menu_overlay_frame(__atomic_load_n(&gfx_counters.frames, __ATOMIC_RELAXED), &mt, &shot);
    VkCommandBuffer cb = s->cmd[i];
    check(vkResetFences(G.dev, 1, &s->done[i]), "resetting a fence");
    check(vkResetCommandBuffer(cb, 0), "resetting the blit");
    VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                   .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    check(vkBeginCommandBuffer(cb, &bi), "beginning the blit");
    if (show) {
        VkImage dst = G.real_img[ri];
        VkImageLayout game = GAME_IMAGE_LAYOUT;
        barrier(cb, s->img[i], game, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT);
        barrier(cb, dst, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkClearColorValue black = {{0, 0, 0, 1}};
        VkImageSubresourceRange all = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdClearColorImage(cb, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &all);
        barrier(cb, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT);
        int rect[4];
        // The crop is scaled to the whole layer, as the Switch display does: the window shows the image's own aspect
        gfx_fit_rect((int)s->extent.width, (int)s->extent.height, (int)G.real_extent.width, (int)G.real_extent.height,
                     rect);
        VkImageBlit blit = {
            .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .srcOffsets = {{crop[0], crop[1], 0}, {crop[0] + crop[2], crop[1] + crop[3], 1}},
            .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .dstOffsets = {{rect[0], rect[1], 0}, {rect[0] + rect[2], rect[1] + rect[3], 1}}};
        vkCmdBlitImage(cb, s->img[i], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       1, &blit, VK_FILTER_LINEAR);
        barrier(cb, s->img[i], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, game,
                VK_ACCESS_TRANSFER_READ_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
        VkImageLayout last = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        if (overlay) {
            barrier(cb, dst, last, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
                    VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
            VkRenderingAttachmentInfo ca = {.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                                            .imageView = G.real_view[ri],
                                            .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                            .loadOp = VK_ATTACHMENT_LOAD_OP_LOAD, .storeOp = VK_ATTACHMENT_STORE_OP_STORE};
            VkRenderingInfo ri2 = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = {{0, 0}, G.real_extent},
                                   .layerCount = 1, .colorAttachmentCount = 1, .pColorAttachments = &ca};
            vkCmdBeginRendering(cb, &ri2);
            menu_overlay_draw(cb);
            vkCmdEndRendering(cb);
            last = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        }
        barrier(cb, dst, last, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                overlay ? VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT : VK_ACCESS_TRANSFER_WRITE_BIT, 0,
                overlay ? VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT : VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
    }
    check(vkEndCommandBuffer(cb), "ending the blit");
    VkSemaphore waits[17];
    VkPipelineStageFlags stages[17];
    uint32_t nw = 0;
    for (uint32_t k = 0; k < nwait && nw < 16; k++) waits[nw] = wait[k], stages[nw++] = VK_PIPELINE_STAGE_TRANSFER_BIT;
    if (show) waits[nw] = s->acquired[i], stages[nw++] = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .waitSemaphoreCount = nw, .pWaitSemaphores = waits,
                       .pWaitDstStageMask = stages, .commandBufferCount = 1, .pCommandBuffers = &cb,
                       .signalSemaphoreCount = show ? 1 : 0, .pSignalSemaphores = &G.rendered[ri]};
    check(vkQueueSubmit(G.queue, 1, &si, s->done[i]), "submitting the blit");
    if (!show) return;
    VkPresentInfoKHR pi = {.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, .waitSemaphoreCount = 1,
                           .pWaitSemaphores = &G.rendered[ri], .swapchainCount = 1, .pSwapchains = &G.real,
                           .pImageIndices = &ri};
    r = vkQueuePresentKHR(G.queue, &pi);
    if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR) gfx_window_mark_dirty();
    else check(r, "presenting to the window");
}

// VkResult vkQueuePresentKHR(VkQueue, const VkPresentInfoKHR *): each virtual swapchain's image goes to the window;
// the game's wait semaphores are waited by the first blit.
static void ov_queue_present(Cpu *c) {
    const VkPresentInfoKHR *pi = arg_p(c, 1);
    vk_queue_lock();
    for (uint32_t k = 0; k < pi->swapchainCount; k++) {
        present_one((GuestSwap *)(uintptr_t)pi->pSwapchains[k], pi->pImageIndices[k], k ? 0 : pi->waitSemaphoreCount,
                    pi->pWaitSemaphores);
        if (pi->pResults) pi->pResults[k] = VK_SUCCESS;
    }
    vk_queue_unlock();
    uint64_t n = __atomic_add_fetch(&gfx_counters.frames, 1, __ATOMIC_RELAXED);
    if (n == 1 || n % 3600 == 0) rt_log("vk guest: %llu presents", (unsigned long long)n);
    perf_present(n);   // frame times, the perf overlay and the stall watchdog
    uint64_t now = plat_now_ns();
    frame_step_present(now, now, 1);   // the game clock of GALAXY_INPUT_SCRIPT and the world clock: one 60 Hz tick per present
    rt_frame_presented(n);             // --seconds S ends the run here
    ret_x(c, VK_SUCCESS);
}

// ---- PREINITIALIZED images
// Hagi creates the linear images the CPU fills (usage TRANSFER_SRC | TRANSFER_DST, about 1000 in the first 4 minutes)
// in PREINITIALIZED, and its barriers move them out of it. It submits command buffers in another order than it records
// them, so a barrier from PREINITIALIZED could reach the GPU after another one had moved the image to GENERAL (the
// validation layer saw it once in about 30 runs). Instead each such image goes to GENERAL once, here, in a command
// buffer submitted ahead of the first game submit after its memory is bound, and the game's barriers then name GENERAL
// as its old layout (ov_pipeline_barrier). PREINITIALIZED to GENERAL keeps the contents the CPU wrote.
// ponytail: linear lists; a few thousand live images at most.
static struct { VkImage *made, *bound; uint32_t nmade, cmade, nbound, cbound; } PI;   // under the queue lock
static struct { VkCommandBuffer cb; VkFence fence; int used; VkImage *imgs; uint32_t n, cap; } pi_ring[4];   // imgs: in cb
static uint32_t pi_next;
static VkCommandPool pi_pool;   // its own: G.pool's command buffers are the present path's

static void pi_push(VkImage **a, uint32_t *n, uint32_t *cap, VkImage img) {
    if (*n == *cap) {
        *cap = *cap ? *cap * 2 : 256;
        *a = realloc(*a, *cap * sizeof **a);
        if (!*a) rt_fatal("vk guest: out of memory for the PREINITIALIZED image list");
    }
    (*a)[(*n)++] = img;
}
static int pi_take(VkImage *a, uint32_t *n, VkImage img) {
    for (uint32_t i = 0; i < *n; i++)
        if (a[i] == img) return a[i] = a[--*n], 1;
    return 0;
}

// VkResult vkCreateImage(device, pCreateInfo, pAllocator, pImage)
static void ov_create_image(Cpu *c) {
    const VkImageCreateInfo *ci = arg_p(c, 1);
    VkImage *out = arg_p(c, 3);
    VkResult r = vkCreateImage(arg_p(c, 0), ci, NULL, out);
    // Depth and stencil formats keep the game's own barriers: the transition below names the colour aspect
    int color = ci->format < VK_FORMAT_D16_UNORM || ci->format > VK_FORMAT_D32_SFLOAT_S8_UINT;
    if (r == VK_SUCCESS && ci->initialLayout == VK_IMAGE_LAYOUT_PREINITIALIZED && color) {
        vk_queue_lock();
        pi_push(&PI.made, &PI.nmade, &PI.cmade, *out);
        vk_queue_unlock();
    }
    ret_x(c, (uint64_t)(int64_t)r);
}
HOST_OVERRIDE("vkCreateImage", ov_create_image);

// VkResult vkBindImageMemory(device, image, memory, offset)
static void ov_bind_image_memory(Cpu *c) {
    VkImage img = (VkImage)arg_x(c, 1);
    VkResult r = vkBindImageMemory(arg_p(c, 0), img, (VkDeviceMemory)arg_x(c, 2), (VkDeviceSize)arg_x(c, 3));
    vk_queue_lock();
    if (r == VK_SUCCESS && pi_take(PI.made, &PI.nmade, img)) pi_push(&PI.bound, &PI.nbound, &PI.cbound, img);
    vk_queue_unlock();
    ret_x(c, (uint64_t)(int64_t)r);
}
HOST_OVERRIDE("vkBindImageMemory", ov_bind_image_memory);

// void vkDestroyImage(device, image, pAllocator): an image in a transition still on the GPU waits for that one (an
// image the game used waited for its own submit, which comes after; one it never used may not have)
static void ov_destroy_image(Cpu *c) {
    VkImage img = (VkImage)arg_x(c, 1);
    vk_queue_lock();
    if (img && !pi_take(PI.made, &PI.nmade, img) && !pi_take(PI.bound, &PI.nbound, img))
        for (int i = 0; i < 4; i++)
            if (pi_ring[i].used && pi_take(pi_ring[i].imgs, &pi_ring[i].n, img)) {
                vkWaitForFences(G.dev, 1, &pi_ring[i].fence, VK_TRUE, UINT64_MAX);
                break;
            }
    vk_queue_unlock();
    vkDestroyImage(arg_p(c, 0), img, NULL);
    ret_x(c, 0);
}
HOST_OVERRIDE("vkDestroyImage", ov_destroy_image);

// Under the queue lock, before a game submit: the bound PREINITIALIZED images go to GENERAL
static void pi_flush(void) {
    if (!PI.nbound) return;
    typeof(pi_ring[0]) *s = &pi_ring[pi_next++ % 4];
    if (!pi_pool) {
        VkCommandPoolCreateInfo pc = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                      .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = G.family};
        check(vkCreateCommandPool(G.dev, &pc, NULL, &pi_pool), "the PREINITIALIZED transition pool");
    }
    if (!s->cb) {
        VkCommandBufferAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pi_pool,
                                          .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
        check(vkAllocateCommandBuffers(G.dev, &ai, &s->cb), "the PREINITIALIZED transition");
        VkFenceCreateInfo fi = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        check(vkCreateFence(G.dev, &fi, NULL, &s->fence), "the PREINITIALIZED transition fence");
    } else if (s->used) {
        vkWaitForFences(G.dev, 1, &s->fence, VK_TRUE, UINT64_MAX);
    }
    vkResetFences(G.dev, 1, &s->fence);
    vkResetCommandBuffer(s->cb, 0);
    VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                   .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    check(vkBeginCommandBuffer(s->cb, &bi), "beginning the PREINITIALIZED transition");
    for (uint32_t i = 0; i < PI.nbound; i += 64) {
        VkImageMemoryBarrier b[64];
        uint32_t k = PI.nbound - i < 64 ? PI.nbound - i : 64;
        for (uint32_t j = 0; j < k; j++)
            b[j] = (VkImageMemoryBarrier){.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                                          .srcAccessMask = VK_ACCESS_HOST_WRITE_BIT,
                                          .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
                                          .oldLayout = VK_IMAGE_LAYOUT_PREINITIALIZED, .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                                          .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                          .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = PI.bound[i + j],
                                          .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0,
                                                               VK_REMAINING_ARRAY_LAYERS}};
        vkCmdPipelineBarrier(s->cb, VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, k, b);
    }
    check(vkEndCommandBuffer(s->cb), "ending the PREINITIALIZED transition");
    VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &s->cb};
    check(vkQueueSubmit(G.queue, 1, &si, s->fence), "submitting the PREINITIALIZED transition");
    s->used = 1;
    VkImage *a = s->imgs;   // the slot keeps the list it transitions; PI.bound takes the slot's old array
    uint32_t cap = s->cap;
    s->imgs = PI.bound, s->n = PI.nbound, s->cap = PI.cbound;
    PI.bound = a, PI.cbound = cap, PI.nbound = 0;
}

// void vkDestroyDevice(device, pAllocator): the PREINITIALIZED transitions' objects go first
static void ov_destroy_device(Cpu *c) {
    vk_queue_lock();
    if (pi_pool) {
        vkDeviceWaitIdle(G.dev);
        for (int i = 0; i < 4; i++) {
            if (pi_ring[i].fence) vkDestroyFence(G.dev, pi_ring[i].fence, NULL);
            free(pi_ring[i].imgs);
            pi_ring[i] = (typeof(pi_ring[0])){0};
        }
        vkDestroyCommandPool(G.dev, pi_pool, NULL);
        pi_pool = VK_NULL_HANDLE;
    }
    vk_queue_unlock();
    vkDestroyDevice(arg_p(c, 0), NULL);
    ret_x(c, 0);
}
HOST_OVERRIDE("vkDestroyDevice", ov_destroy_device);

// VkResult vkQueueSubmit(VkQueue, uint32_t, const VkSubmitInfo *, VkFence): the game's, under the queue lock, after
// the PREINITIALIZED transitions it may need
static void ov_queue_submit(Cpu *c) {
    vk_queue_lock();
    static int other_queue;
    if ((VkQueue)arg_p(c, 0) != G.queue && !other_queue++)
        rt_log("vk guest: the game submits on a second queue; the PREINITIALIZED transitions go on the first");
    pi_flush();
    VkResult r = vkQueueSubmit((VkQueue)arg_p(c, 0), (uint32_t)arg_x(c, 1), arg_p(c, 2), (VkFence)arg_x(c, 3));
    vk_queue_unlock();
    if (r != VK_SUCCESS) rt_log("vk guest: the game's vkQueueSubmit failed (%d)", (int)r);
    ret_x(c, (uint64_t)(int64_t)r);
}

// void vkDestroySurfaceKHR(VkInstance, VkSurfaceKHR, const VkAllocationCallbacks *): the window swapchain goes first
static void ov_destroy_surface(Cpu *c) {
    vk_queue_lock();
    if (G.dev) real_destroy();
    if ((VkSurfaceKHR)arg_x(c, 1) == G.surface) G.surface = VK_NULL_HANDLE;
    vk_queue_unlock();
    vkDestroySurfaceKHR((VkInstance)arg_p(c, 0), (VkSurfaceKHR)arg_x(c, 1), NULL);
}

HOST_OVERRIDE("vkGetPhysicalDeviceSurfaceCapabilitiesKHR", ov_surface_caps);
HOST_OVERRIDE("vkGetPhysicalDeviceSurfaceFormatsKHR", ov_surface_formats);
HOST_OVERRIDE("vkCreateSwapchainKHR", ov_create_swapchain);
HOST_OVERRIDE("vkDestroySwapchainKHR", ov_destroy_swapchain);
HOST_OVERRIDE("vkGetSwapchainImagesKHR", ov_swapchain_images);
HOST_OVERRIDE("vkAcquireNextImageKHR", ov_acquire);
HOST_OVERRIDE("vkQueuePresentKHR", ov_queue_present);
HOST_OVERRIDE("vkQueueSubmit", ov_queue_submit);
HOST_OVERRIDE("vkDestroySurfaceKHR", ov_destroy_surface);

// ---- mapped memory ranges
// VkResult vkFlushMappedMemoryRanges / vkInvalidateMappedMemoryRanges(device, count, pRanges): the game flushes exact
// byte ranges (1500, 1596 bytes), which Vulkan wants in whole nonCoherentAtomSize units. Each range starts at its atom
// and runs to the end of the mapping (VK_WHOLE_SIZE), which covers the bytes asked for.
static void map_ranges(Cpu *c, VkResult (VKAPI_PTR *fn)(VkDevice, uint32_t, const VkMappedMemoryRange *)) {
    static VkDeviceSize atom;
    if (!atom) {
        VkPhysicalDeviceProperties pp;
        vkGetPhysicalDeviceProperties(G.pd, &pp);
        atom = pp.limits.nonCoherentAtomSize ? pp.limits.nonCoherentAtomSize : 1;
    }
    uint32_t n = (uint32_t)arg_x(c, 1);
    const VkMappedMemoryRange *in = arg_p(c, 2);
    VkMappedMemoryRange r[16];
    VkResult res = VK_SUCCESS;
    for (uint32_t done = 0; done < n && res == VK_SUCCESS;) {
        uint32_t k = n - done < 16 ? n - done : 16;
        for (uint32_t i = 0; i < k; i++) {
            r[i] = in[done + i];
            r[i].offset -= r[i].offset % atom;
            r[i].size = VK_WHOLE_SIZE;
        }
        res = fn(arg_p(c, 0), k, r);
        done += k;
    }
    ret_x(c, (uint64_t)(int64_t)res);
}
static void ov_flush_ranges(Cpu *c) { map_ranges(c, vkFlushMappedMemoryRanges); }
static void ov_invalidate_ranges(Cpu *c) { map_ranges(c, vkInvalidateMappedMemoryRanges); }
HOST_OVERRIDE("vkFlushMappedMemoryRanges", ov_flush_ranges);
HOST_OVERRIDE("vkInvalidateMappedMemoryRanges", ov_invalidate_ranges);

// ---- barriers
// The stages that can perform each access (Vulkan's "supported access types" table), for the ones the game uses.
static VkPipelineStageFlags access_stages(VkAccessFlags a) {
    VkPipelineStageFlags s = 0;
    const VkPipelineStageFlags shaders = VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                                         VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    if (a & VK_ACCESS_INDIRECT_COMMAND_READ_BIT) s |= VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT;
    if (a & (VK_ACCESS_INDEX_READ_BIT | VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT)) s |= VK_PIPELINE_STAGE_VERTEX_INPUT_BIT;
    if (a & (VK_ACCESS_UNIFORM_READ_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT)) s |= shaders;
    if (a & VK_ACCESS_INPUT_ATTACHMENT_READ_BIT) s |= VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    if (a & (VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT))
        s |= VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    if (a & (VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT))
        s |= VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    if (a & (VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT)) s |= VK_PIPELINE_STAGE_TRANSFER_BIT;
    if (a & (VK_ACCESS_HOST_READ_BIT | VK_ACCESS_HOST_WRITE_BIT)) s |= VK_PIPELINE_STAGE_HOST_BIT;
    return s;
}

// stages, widened so that every access bit of a is supported by one of them
static VkPipelineStageFlags widen(VkPipelineStageFlags stages, VkAccessFlags a) {
    if (stages & VK_PIPELINE_STAGE_ALL_COMMANDS_BIT) return stages;
    for (VkAccessFlags bit = 1; bit && bit <= a; bit <<= 1) {
        VkPipelineStageFlags need = (a & bit) ? access_stages(bit) : 0;
        if (need && !(stages & need)) stages |= need;
    }
    return stages;
}

// void vkCmdPipelineBarrier(cb, srcStageMask, dstStageMask, dependencyFlags, memoryBarrierCount, pMemoryBarriers,
// bufferMemoryBarrierCount, pBufferMemoryBarriers, imageMemoryBarrierCount, pImageMemoryBarriers): the game names
// accesses its stage masks cannot perform (a transfer write after the HOST stage, a shader read before the TRANSFER
// stage), which the NVIDIA driver accepts and validation rejects. The stage masks are widened to the stages those
// accesses need, which only orders more work and keeps every dependency the game asked for.
static void ov_pipeline_barrier(Cpu *c) {
    VkAccessFlags src = 0, dst = 0;
    const VkMemoryBarrier *m = arg_p(c, 5);
    const VkBufferMemoryBarrier *b = arg_p(c, 7);
    const VkImageMemoryBarrier *im = arg_p(c, 9);
    for (uint32_t i = 0; i < (uint32_t)arg_x(c, 4); i++) src |= m[i].srcAccessMask, dst |= m[i].dstAccessMask;
    for (uint32_t i = 0; i < (uint32_t)arg_x(c, 6); i++) src |= b[i].srcAccessMask, dst |= b[i].dstAccessMask;
    uint32_t ni = (uint32_t)arg_x(c, 8);
    VkImageMemoryBarrier gi[64];   // layouts made GENERAL (see "render passes and image layouts")
    for (uint32_t i = 0; i < ni && i < 64; i++) {
        src |= im[i].srcAccessMask, dst |= im[i].dstAccessMask;
        gi[i] = im[i], gi[i].oldLayout = general(im[i].oldLayout), gi[i].newLayout = general(im[i].newLayout);
        if (gi[i].oldLayout == VK_IMAGE_LAYOUT_PREINITIALIZED) gi[i].oldLayout = VK_IMAGE_LAYOUT_GENERAL;   // pi_flush
    }
    int s = rp_pause((VkCommandBuffer)arg_p(c, 0));
    vkCmdPipelineBarrier((VkCommandBuffer)arg_p(c, 0), widen((VkPipelineStageFlags)arg_x(c, 1), src),
                         widen((VkPipelineStageFlags)arg_x(c, 2), dst), (VkDependencyFlags)arg_x(c, 3),
                         (uint32_t)arg_x(c, 4), m, (uint32_t)arg_x(c, 6), b, ni < 64 ? ni : 64, gi);
    for (uint32_t i = 64; i < ni; i += 64) {   // the images past the first 64, rewritten the same way
        uint32_t k = ni - i < 64 ? ni - i : 64;
        for (uint32_t j = 0; j < k; j++) {
            gi[j] = im[i + j], gi[j].oldLayout = general(im[i + j].oldLayout), gi[j].newLayout = general(im[i + j].newLayout);
            if (gi[j].oldLayout == VK_IMAGE_LAYOUT_PREINITIALIZED) gi[j].oldLayout = VK_IMAGE_LAYOUT_GENERAL;
        }
        vkCmdPipelineBarrier((VkCommandBuffer)arg_p(c, 0), widen((VkPipelineStageFlags)arg_x(c, 1), src),
                             widen((VkPipelineStageFlags)arg_x(c, 2), dst), (VkDependencyFlags)arg_x(c, 3), 0, NULL, 0,
                             NULL, k, gi);
    }
    rp_resume((VkCommandBuffer)arg_p(c, 0), s);
}
HOST_OVERRIDE("vkCmdPipelineBarrier", ov_pipeline_barrier);

// ---- validation (GALAXY_VK_VALIDATION)
static VKAPI_ATTR VkBool32 VKAPI_CALL validation_cb(VkDebugUtilsMessageSeverityFlagBitsEXT sev,
                                                    VkDebugUtilsMessageTypeFlagsEXT type,
                                                    const VkDebugUtilsMessengerCallbackDataEXT *d, void *user) {
    (void)type, (void)user;
    int err = (sev & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) != 0;
    if (err) __atomic_add_fetch(&gfx_counters.validation_errors, 1, __ATOMIC_RELAXED);
    static volatile int32_t logged;
    if (plat_inc32(&logged) <= 500) rt_log("vk validation %s: %s", err ? "error" : "warning", d->pMessage);
    return VK_FALSE;
}

static int has(const char *const *list, uint32_t n, const char *name) {
    for (uint32_t i = 0; i < n; i++)
        if (!strcmp(list[i], name)) return 1;
    return 0;
}

static int layer_installed(const char *name) {
    VkLayerProperties l[64];
    uint32_t n = 64;
    vkEnumerateInstanceLayerProperties(&n, l);
    for (uint32_t i = 0; i < n; i++)
        if (!strcmp(l[i].layerName, name)) return 1;
    return 0;
}

static VkDebugUtilsMessengerEXT g_messenger;

// VkResult vkCreateInstance(const VkInstanceCreateInfo *, const VkAllocationCallbacks *, VkInstance *): the game's
// request with VK_NN_vi_surface swapped for the host window's surface extensions, plus validation when asked for.
static void ov_create_instance(Cpu *c) {
    drop_allocator(c, 1, "vkCreateInstance");
    const VkInstanceCreateInfo *in = arg_p(c, 0);
    VkInstance *out = arg_p(c, 2);
    const char *ext[64], *layers[1] = {"VK_LAYER_KHRONOS_validation"};
    uint32_t n = 0;
    for (uint32_t i = 0; i < in->enabledExtensionCount && n < 48; i++)
        if (strcmp(in->ppEnabledExtensionNames[i], "VK_NN_vi_surface")) ext[n++] = in->ppEnabledExtensionNames[i];
    const char *win[8];
    int nw = gfx_window_vk_extensions(win, 8);
    for (int i = 0; i < nw; i++)
        if (!has(ext, n, win[i])) ext[n++] = win[i];
    if (!has(ext, n, VK_KHR_SURFACE_EXTENSION_NAME)) ext[n++] = VK_KHR_SURFACE_EXTENSION_NAME;
    int validate = cfg_bool("GALAXY_VK_VALIDATION");
    if (validate && !layer_installed(layers[0])) {
        rt_log("vk guest: GALAXY_VK_VALIDATION set but %s is not installed; continuing without", layers[0]);
        validate = 0;
    }
    if (validate && !has(ext, n, VK_EXT_DEBUG_UTILS_EXTENSION_NAME)) ext[n++] = VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
    VkInstanceCreateInfo ci = *in;
    ci.enabledExtensionCount = n, ci.ppEnabledExtensionNames = ext;
    // API 1.3 (the game asks for 1.0): the menu overlay draws with dynamic rendering, as on DKB's own path
    VkApplicationInfo ai = in->pApplicationInfo ? *in->pApplicationInfo
                                                : (VkApplicationInfo){.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO};
    if (ai.apiVersion < VK_API_VERSION_1_3) ai.apiVersion = VK_API_VERSION_1_3;
    ci.pApplicationInfo = &ai;
    if (validate) ci.enabledLayerCount = 1, ci.ppEnabledLayerNames = layers;
    const VkApplicationInfo *app = in->pApplicationInfo;
    rt_log("vk guest: vkCreateInstance by %s, API %u.%u, %u extensions (%u asked for)%s",
           app && app->pApplicationName ? app->pApplicationName : "(unnamed)",
           app ? VK_API_VERSION_MAJOR(app->apiVersion) : 1, app ? VK_API_VERSION_MINOR(app->apiVersion) : 0, n,
           in->enabledExtensionCount, validate ? ", validation on" : "");
    VkResult r = vkCreateInstance(&ci, NULL, out);
    if (r == VK_SUCCESS) G.inst = *out;
    if (r == VK_SUCCESS && validate) {
        PFN_vkCreateDebugUtilsMessengerEXT f =
            (PFN_vkCreateDebugUtilsMessengerEXT)vkGetInstanceProcAddr(*out, "vkCreateDebugUtilsMessengerEXT");
        VkDebugUtilsMessengerCreateInfoEXT mi = {
            .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
            .messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
            .messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT,
            .pfnUserCallback = validation_cb};
        if (f) f(*out, &mi, NULL, &g_messenger);
    }
    if (r != VK_SUCCESS) rt_log("vk guest: vkCreateInstance failed (%d)", (int)r);
    ret_x(c, (uint64_t)(int64_t)r);
}

// VkResult vkCreateDevice(VkPhysicalDevice, const VkDeviceCreateInfo *, const VkAllocationCallbacks *, VkDevice *):
// the extensions the host device lacks are dropped (the Switch driver's own, such as VK_NN_*), each logged. The game
// writes some combined image sampler descriptors with a null image view, which the Switch driver reads as zero but
// Vulkan allows only with VK_EXT_robustness2's nullDescriptor; the game asks for neither, so the host enables that one
// feature when the device has it (reads of a null descriptor return zero, nothing else changes).
static void ov_create_device(Cpu *c) {
    drop_allocator(c, 2, "vkCreateDevice");
    VkPhysicalDevice pd = (VkPhysicalDevice)arg_p(c, 0);
    const VkDeviceCreateInfo *in = arg_p(c, 1);
    VkDevice *out = arg_p(c, 3);
    VkExtensionProperties have[512];
    uint32_t nh = 512;
    vkEnumerateDeviceExtensionProperties(pd, NULL, &nh, have);
    const char *ext[64];
    uint32_t n = 0;
    for (uint32_t i = 0; i < in->enabledExtensionCount && n < 64; i++) {
        const char *e = in->ppEnabledExtensionNames[i];
        int found = 0;
        for (uint32_t k = 0; k < nh && !found; k++) found = !strcmp(have[k].extensionName, e);
        if (found) ext[n++] = e;
        else rt_log("vk guest: device extension %s is not on the host device; dropped", e);
    }
    VkDeviceCreateInfo ci = *in;
    ci.enabledExtensionCount = n, ci.ppEnabledExtensionNames = ext;
    ci.enabledLayerCount = 0, ci.ppEnabledLayerNames = NULL;   // device layers are deprecated
    VkPhysicalDeviceDynamicRenderingFeatures dr = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES,
                                                   .pNext = (void *)in->pNext, .dynamicRendering = VK_TRUE};
    ci.pNext = &dr;   // the menu overlay's rendering (the game's own chain follows)
    VkPhysicalDeviceRobustness2FeaturesEXT rb = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT};
    int has_rb = 0;
    for (uint32_t k = 0; k < nh && !has_rb; k++) has_rb = !strcmp(have[k].extensionName, VK_EXT_ROBUSTNESS_2_EXTENSION_NAME);
    for (uint32_t i = 0; i < n && has_rb; i++) has_rb = strcmp(ext[i], VK_EXT_ROBUSTNESS_2_EXTENSION_NAME) != 0;
    if (has_rb && n < 64) {
        VkPhysicalDeviceFeatures2 f2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &rb};
        vkGetPhysicalDeviceFeatures2(pd, &f2);
        if (rb.nullDescriptor) {
            rb = (VkPhysicalDeviceRobustness2FeaturesEXT){.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT,
                                                          .pNext = (void *)ci.pNext, .nullDescriptor = VK_TRUE};
            ci.pNext = &rb;
            ext[n++] = VK_EXT_ROBUSTNESS_2_EXTENSION_NAME;
            ci.enabledExtensionCount = n;
            rt_log("vk guest: null descriptors enabled (VK_EXT_robustness2 nullDescriptor)");
        }
    }
    VkPhysicalDeviceProperties p;
    vkGetPhysicalDeviceProperties(pd, &p);
    VkResult r = vkCreateDevice(pd, &ci, NULL, out);
    if (r == VK_SUCCESS) {
        G.pd = pd, G.dev = *out, G.family = in->pQueueCreateInfos[0].queueFamilyIndex;
        vkGetDeviceQueue(G.dev, G.family, 0, &G.queue);
        VkCommandPoolCreateInfo pc = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                      .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
                                      .queueFamilyIndex = G.family};
        check(vkCreateCommandPool(G.dev, &pc, NULL, &G.pool), "the blit command pool");
    }
    rt_log("vk guest: vkCreateDevice on %s, %u queue families, %u extensions: %d", p.deviceName,
           in->queueCreateInfoCount, n, (int)r);
    ret_x(c, (uint64_t)(int64_t)r);
}

// VkResult vkCreateViSurfaceNN(VkInstance, const VkViSurfaceCreateInfoNN *, const VkAllocationCallbacks *,
// VkSurfaceKHR *): the host window's surface. The game's vi window (nn::vi::GetNativeWindow) is DKB's placeholder.
static void ov_create_vi_surface(Cpu *c) {
    drop_allocator(c, 2, "vkCreateViSurfaceNN");
    VkInstance inst = (VkInstance)arg_p(c, 0);
    VkSurfaceKHR *out = arg_p(c, 3);
    gfx_window_start();
    *out = wsys_surface(inst);
    G.surface = *out;
    rt_log("vk guest: vkCreateViSurfaceNN: %s", *out ? "the host window's surface" : "no surface");
    ret_x(c, (uint64_t)(int64_t)(*out ? VK_SUCCESS : VK_ERROR_INITIALIZATION_FAILED));
}

// PFN_vkVoidFunction vkGetInstanceProcAddr(VkInstance, const char *name): the thunk of name. Only the imported commands
// have thunks; any other name gets NULL, which the Vulkan rules allow for an unsupported command, and is logged.
static void ov_get_instance_proc_addr(Cpu *c) {
    const char *name = arg_p(c, 1);
    uint64_t a = name ? hostfn_address(name) : 0;
    if (!a && name) rt_log("vk guest: vkGetInstanceProcAddr(%s): no thunk, NULL", name);
    ret_x(c, a);
}

HOST_OVERRIDE("vkCreateInstance", ov_create_instance);
HOST_OVERRIDE("vkCreateDevice", ov_create_device);
HOST_OVERRIDE("vkCreateViSurfaceNN", ov_create_vi_surface);
HOST_OVERRIDE("vkGetInstanceProcAddr", ov_get_instance_proc_addr);

// ---- the "guest" graphics back end (gfx_null.c chooses it by default): DKB's window, no device of its own. The
// game's Vulkan instance makes the surface and swapchain on that window (ov_create_vi_surface).
void gfx_guest_window_start(void) {
    static int opened;
    if (!opened) opened = wsys_open() ? 1 : -1;
    if (opened < 0) rt_fatal("vk guest: the window could not be opened");
}
