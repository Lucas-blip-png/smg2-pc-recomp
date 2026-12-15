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
//     swapchain of the window, letterboxed (gfx_fit_rect). The overlay and the F1 menu will draw at that point.
// DKB_VK_VALIDATION=1 adds the Khronos validation layer; its errors are logged and counted in gfx_stats.
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "gfx.h"
#include "gfx_wsys.h"
#include "host.h"
#include "platform/platform.h"
#include "vk.h"

typedef uint64_t (VKAPI_PTR *VkFn10)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t,
                                      uint64_t, uint64_t);

extern GfxStats gfx_counters;

// The guest's allocation callbacks at argument `at` (-1: the command has none) are dropped, logged once per command.
static void drop_allocator(Cpu *c, int at, const char *name) {
    if (at < 0 || !c->x[at]) return;
    static volatile int32_t logged;
    if (plat_inc32(&logged) <= 8) rt_log("vk guest: %s: the game's allocation callbacks are ignored", name);
    c->x[at] = 0;
}

static void forward(Cpu *c, PFN_vkVoidFunction fn, int alloc_at, const char *name) {
    drop_allocator(c, alloc_at, name);
    ret_x(c, ((VkFn10)(void *)fn)(arg_x(c, 0), arg_x(c, 1), arg_x(c, 2), arg_x(c, 3), arg_x(c, 4), arg_x(c, 5),
                                   arg_x(c, 6), arg_x(c, 7), arg_x(c, 8), arg_x(c, 9)));
}

// One thunk per imported command: FWD(name, index of its pAllocator argument or -1).
#define FWD(name, alloc_at)                                                                                            \
    static void ov_##name(Cpu *c) { forward(c, (PFN_vkVoidFunction)name, alloc_at, #name); }                           \
    HOST_OVERRIDE(#name, ov_##name);

// ---- instance and physical device
FWD(vkDestroyInstance, 1)
FWD(vkEnumeratePhysicalDevices, -1)
FWD(vkGetPhysicalDeviceFeatures, -1)
FWD(vkGetPhysicalDeviceMemoryProperties, -1)
FWD(vkGetPhysicalDeviceProperties, -1)
FWD(vkGetPhysicalDeviceQueueFamilyProperties, -1)
FWD(vkGetPhysicalDeviceSurfacePresentModesKHR, -1)
FWD(vkGetPhysicalDeviceSurfaceSupportKHR, -1)
// ---- device and queue
FWD(vkDestroyDevice, 1)
FWD(vkGetDeviceQueue, -1)
// ---- memory and resources
FWD(vkAllocateMemory, 2)
FWD(vkFreeMemory, 2)
FWD(vkMapMemory, -1)
FWD(vkUnmapMemory, -1)
FWD(vkFlushMappedMemoryRanges, -1)
FWD(vkInvalidateMappedMemoryRanges, -1)
FWD(vkCreateBuffer, 2)
FWD(vkDestroyBuffer, 2)
FWD(vkBindBufferMemory, -1)
FWD(vkGetBufferMemoryRequirements, -1)
FWD(vkCreateImage, 2)
FWD(vkDestroyImage, 2)
FWD(vkBindImageMemory, -1)
FWD(vkGetImageMemoryRequirements, -1)
FWD(vkGetImageMemoryRequirements2, -1)
FWD(vkGetImageSubresourceLayout, -1)
FWD(vkCreateImageView, 2)
FWD(vkDestroyImageView, 2)
FWD(vkCreateSampler, 2)
FWD(vkDestroySampler, 2)
// ---- pipelines and descriptors
FWD(vkCreateShaderModule, 2)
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
FWD(vkUpdateDescriptorSets, -1)
FWD(vkCreateRenderPass, 2)
FWD(vkDestroyRenderPass, 2)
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
FWD(vkBeginCommandBuffer, -1)
FWD(vkEndCommandBuffer, -1)
FWD(vkResetCommandBuffer, -1)
FWD(vkCmdBeginQuery, -1)
FWD(vkCmdEndQuery, -1)
FWD(vkCmdResetQueryPool, -1)
FWD(vkCmdWriteTimestamp, -1)
FWD(vkCmdBeginRenderPass, -1)
FWD(vkCmdEndRenderPass, -1)
FWD(vkCmdBindPipeline, -1)
FWD(vkCmdBindDescriptorSets, -1)
FWD(vkCmdBindIndexBuffer, -1)
FWD(vkCmdBindVertexBuffers, -1)
FWD(vkCmdPushConstants, -1)
FWD(vkCmdSetViewport, -1)
FWD(vkCmdSetScissor, -1)
FWD(vkCmdDraw, -1)
FWD(vkCmdDrawIndexed, -1)
FWD(vkCmdCopyImage, -1)
FWD(vkCmdCopyImageToBuffer, -1)
#undef FWD

// ---- the virtual swapchain
// The game's device, its one queue and the window's surface and real swapchain. The queue is shared by the game's
// submits and the ones made here (acquire and present may run on a thread other than the game's submitting one), so
// every vkQueueSubmit and vkQueuePresentKHR on it holds qlock.
static struct {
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
    VkSemaphore rendered[8];   // per real image: the blit into it is done, the present waits for it
    VkCommandPool pool;
    PlatMutex qlock;
} G = {.qlock = PLAT_MUTEX_INIT};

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

// The real swapchain of the window at its current size; none while the window is minimised. Under qlock.
static void real_destroy(void) {
    if (!G.real) return;
    vkQueueWaitIdle(G.queue);
    for (uint32_t i = 0; i < G.nreal; i++) vkDestroySemaphore(G.dev, G.rendered[i], NULL);
    vkDestroySwapchainKHR(G.dev, G.real, NULL);
    G.real = VK_NULL_HANDLE, G.nreal = 0;
}

static int real_create(void) {
    VkSurfaceCapabilitiesKHR caps;
    check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(G.pd, G.surface, &caps), "the window's surface capabilities");
    if (!caps.currentExtent.width || !caps.currentExtent.height) return 0;   // minimised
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
        .imageFormat = pick.format, .imageColorSpace = pick.colorSpace, .imageExtent = caps.currentExtent,
        .imageArrayLayers = 1, .imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
        .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE, .preTransform = caps.currentTransform,
        .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, .presentMode = VK_PRESENT_MODE_FIFO_KHR, .clipped = VK_TRUE};
    check(vkCreateSwapchainKHR(G.dev, &ci, NULL, &G.real), "the window's swapchain");
    G.nreal = 8;
    check(vkGetSwapchainImagesKHR(G.dev, G.real, &G.nreal, G.real_img), "the window's swapchain images");
    VkSemaphoreCreateInfo si = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (uint32_t i = 0; i < G.nreal; i++) check(vkCreateSemaphore(G.dev, &si, NULL, &G.rendered[i]), "a semaphore");
    G.real_format = pick.format, G.real_extent = caps.currentExtent;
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

// VkResult vkCreateSwapchainKHR(VkDevice, const VkSwapchainCreateInfoKHR *, const VkAllocationCallbacks *,
// VkSwapchainKHR *): plain images of the asked format, extent and usage (plus transfer source for the blit). The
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
            .usage = in->imageUsage | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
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
        plat_mutex_lock(&G.qlock);
        VkResult r = vkQueueSubmit(G.queue, 1, &si, fence);
        plat_mutex_unlock(&G.qlock);
        check(r, "signalling an acquire");
    }
    *index = i;
    ret_x(c, VK_SUCCESS);
}

static void barrier(VkCommandBuffer cb, VkImage img, VkImageLayout from, VkImageLayout to, VkAccessFlags src_access,
                    VkAccessFlags dst_access, VkPipelineStageFlags src, VkPipelineStageFlags dst) {
    VkImageMemoryBarrier b = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = src_access,
                              .dstAccessMask = dst_access, .oldLayout = from, .newLayout = to,
                              .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                              .image = img, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    vkCmdPipelineBarrier(cb, src, dst, 0, 0, NULL, 0, NULL, 1, &b);
}

// One present of image i of s: after the game's semaphores, its image (in PRESENT_SRC, where the game's last pass
// left it) is blitted, letterboxed, into an acquired image of the window's swapchain, which is then presented. With no
// window swapchain (minimised) only the waits run. Under qlock.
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
    VkCommandBuffer cb = s->cmd[i];
    check(vkResetFences(G.dev, 1, &s->done[i]), "resetting a fence");
    check(vkResetCommandBuffer(cb, 0), "resetting the blit");
    VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                   .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    check(vkBeginCommandBuffer(cb, &bi), "beginning the blit");
    if (show) {
        VkImage dst = G.real_img[ri];
        barrier(cb, s->img[i], VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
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
        gfx_fit_rect((int)s->extent.width, (int)s->extent.height, (int)G.real_extent.width, (int)G.real_extent.height,
                     rect);
        VkImageBlit blit = {
            .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .srcOffsets = {{0, 0, 0}, {(int32_t)s->extent.width, (int32_t)s->extent.height, 1}},
            .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .dstOffsets = {{rect[0], rect[1], 0}, {rect[0] + rect[2], rect[1] + rect[3], 1}}};
        vkCmdBlitImage(cb, s->img[i], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       1, &blit, VK_FILTER_LINEAR);
        barrier(cb, s->img[i], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                VK_ACCESS_TRANSFER_READ_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
        barrier(cb, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                VK_ACCESS_TRANSFER_WRITE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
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
    plat_mutex_lock(&G.qlock);
    for (uint32_t k = 0; k < pi->swapchainCount; k++) {
        present_one((GuestSwap *)(uintptr_t)pi->pSwapchains[k], pi->pImageIndices[k], k ? 0 : pi->waitSemaphoreCount,
                    pi->pWaitSemaphores);
        if (pi->pResults) pi->pResults[k] = VK_SUCCESS;
    }
    plat_mutex_unlock(&G.qlock);
    uint64_t n = __atomic_add_fetch(&gfx_counters.frames, 1, __ATOMIC_RELAXED);
    if (n == 1 || n % 3600 == 0) rt_log("vk guest: %llu presents", (unsigned long long)n);
    ret_x(c, VK_SUCCESS);
}

// VkResult vkQueueSubmit(VkQueue, uint32_t, const VkSubmitInfo *, VkFence): the game's, under qlock
static void ov_queue_submit(Cpu *c) {
    plat_mutex_lock(&G.qlock);
    VkResult r = vkQueueSubmit((VkQueue)arg_p(c, 0), (uint32_t)arg_x(c, 1), arg_p(c, 2), (VkFence)arg_x(c, 3));
    plat_mutex_unlock(&G.qlock);
    if (r != VK_SUCCESS) rt_log("vk guest: the game's vkQueueSubmit failed (%d)", (int)r);
    ret_x(c, (uint64_t)(int64_t)r);
}

// void vkDestroySurfaceKHR(VkInstance, VkSurfaceKHR, const VkAllocationCallbacks *): the window swapchain goes first
static void ov_destroy_surface(Cpu *c) {
    plat_mutex_lock(&G.qlock);
    if (G.dev) real_destroy();
    if ((VkSurfaceKHR)arg_x(c, 1) == G.surface) G.surface = VK_NULL_HANDLE;
    plat_mutex_unlock(&G.qlock);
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
    for (uint32_t i = 0; i < (uint32_t)arg_x(c, 8); i++) src |= im[i].srcAccessMask, dst |= im[i].dstAccessMask;
    vkCmdPipelineBarrier((VkCommandBuffer)arg_p(c, 0), widen((VkPipelineStageFlags)arg_x(c, 1), src),
                         widen((VkPipelineStageFlags)arg_x(c, 2), dst), (VkDependencyFlags)arg_x(c, 3),
                         (uint32_t)arg_x(c, 4), m, (uint32_t)arg_x(c, 6), b, (uint32_t)arg_x(c, 8), im);
}
HOST_OVERRIDE("vkCmdPipelineBarrier", ov_pipeline_barrier);

// ---- validation (DKB_VK_VALIDATION)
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
    int validate = cfg_bool("DKB_VK_VALIDATION");
    if (validate && !layer_installed(layers[0])) {
        rt_log("vk guest: DKB_VK_VALIDATION set but %s is not installed; continuing without", layers[0]);
        validate = 0;
    }
    if (validate && !has(ext, n, VK_EXT_DEBUG_UTILS_EXTENSION_NAME)) ext[n++] = VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
    VkInstanceCreateInfo ci = *in;
    ci.enabledExtensionCount = n, ci.ppEnabledExtensionNames = ext;
    if (validate) ci.enabledLayerCount = 1, ci.ppEnabledLayerNames = layers;
    const VkApplicationInfo *app = in->pApplicationInfo;
    rt_log("vk guest: vkCreateInstance by %s, API %u.%u, %u extensions (%u asked for)%s",
           app && app->pApplicationName ? app->pApplicationName : "(unnamed)",
           app ? VK_API_VERSION_MAJOR(app->apiVersion) : 1, app ? VK_API_VERSION_MINOR(app->apiVersion) : 0, n,
           in->enabledExtensionCount, validate ? ", validation on" : "");
    VkResult r = vkCreateInstance(&ci, NULL, out);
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
// the extensions the host device lacks are dropped (the Switch driver's own, such as VK_NN_*), each logged.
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
