// Vulkan renderer. All entry points are loaded at runtime from the platform's Vulkan loader.
#include "vkr.h"
#include "platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const uint32_t SPV_VERT[] =
#include "fullscreen.vert.inc"
    ;
static const uint32_t SPV_FRAG[] =
#include "scene.frag.inc"
    ;
static const uint32_t SPV_VIS_VERT[] =
#include "vis.vert.inc"
    ;
static const uint32_t SPV_VIS_FRAG[] =
#include "vis.frag.inc"
    ;
static const uint32_t SPV_VISN_VERT[] =
#include "visnear.vert.inc"
    ;
static const uint32_t SPV_VISN_FRAG[] =
#include "visnear.frag.inc"
    ;

#define VK_GLOBAL(F) F(vkCreateInstance) F(vkEnumerateInstanceExtensionProperties) F(vkEnumerateInstanceLayerProperties)
#define VK_INSTANCE(F) \
    F(vkDestroyInstance) F(vkEnumeratePhysicalDevices) F(vkGetPhysicalDeviceProperties) \
    F(vkGetPhysicalDeviceQueueFamilyProperties) F(vkGetPhysicalDeviceMemoryProperties) F(vkCreateDevice) \
    F(vkGetDeviceProcAddr) F(vkDestroySurfaceKHR) F(vkGetPhysicalDeviceSurfaceSupportKHR) \
    F(vkGetPhysicalDeviceSurfaceCapabilitiesKHR) F(vkGetPhysicalDeviceSurfaceFormatsKHR) \
    F(vkGetPhysicalDeviceSurfacePresentModesKHR) F(vkEnumerateDeviceExtensionProperties)
#define VK_DEVICE(F) \
    F(vkDestroyDevice) F(vkGetDeviceQueue) F(vkDeviceWaitIdle) F(vkCreateSwapchainKHR) F(vkDestroySwapchainKHR) \
    F(vkGetSwapchainImagesKHR) F(vkAcquireNextImageKHR) F(vkQueuePresentKHR) F(vkQueueSubmit) F(vkCreateImageView) \
    F(vkDestroyImageView) F(vkCreateImage) F(vkDestroyImage) F(vkGetImageMemoryRequirements) F(vkAllocateMemory) \
    F(vkFreeMemory) F(vkBindImageMemory) F(vkCreateBuffer) F(vkDestroyBuffer) F(vkGetBufferMemoryRequirements) \
    F(vkBindBufferMemory) F(vkMapMemory) F(vkUnmapMemory) F(vkCreateRenderPass) F(vkDestroyRenderPass) \
    F(vkCreateFramebuffer) F(vkDestroyFramebuffer) F(vkCreateShaderModule) F(vkDestroyShaderModule) \
    F(vkCreatePipelineLayout) F(vkDestroyPipelineLayout) F(vkCreateGraphicsPipelines) F(vkDestroyPipeline) \
    F(vkCreateDescriptorSetLayout) F(vkDestroyDescriptorSetLayout) F(vkCreateDescriptorPool) \
    F(vkDestroyDescriptorPool) F(vkAllocateDescriptorSets) F(vkUpdateDescriptorSets) F(vkCreateCommandPool) \
    F(vkDestroyCommandPool) F(vkAllocateCommandBuffers) F(vkBeginCommandBuffer) F(vkEndCommandBuffer) \
    F(vkResetCommandBuffer) F(vkCmdBeginRenderPass) F(vkCmdEndRenderPass) F(vkCmdBindPipeline) \
    F(vkCmdBindDescriptorSets) F(vkCmdDraw) F(vkCmdSetViewport) F(vkCmdSetScissor) F(vkCmdPipelineBarrier) \
    F(vkCmdBlitImage) F(vkCmdClearColorImage) F(vkCmdCopyImageToBuffer) F(vkCreateFence) F(vkDestroyFence) F(vkCreateSampler) F(vkDestroySampler) F(vkCmdPushConstants) F(vkWaitForFences) \
    F(vkResetFences) F(vkCreateSemaphore) F(vkDestroySemaphore)

#define DECLFN(n) static PFN_##n n;
VK_GLOBAL(DECLFN)
VK_INSTANCE(DECLFN)
VK_DEVICE(DECLFN)
#undef DECLFN

#define CHECK(x)                                                                          \
    do {                                                                                  \
        VkResult r_ = (x);                                                                \
        if (r_ != VK_SUCCESS) { fprintf(stderr, "%s failed: %d\n", #x, (int)r_); return false; } \
    } while (0)

enum { FRAMES = 2, MAXIMG = 8 };

static VkInstance s_inst;
static VkSurfaceKHR s_surf;
static VkPhysicalDevice s_phys;
static VkPhysicalDeviceProperties s_props;
static VkDevice s_dev;
static VkQueue s_queue;
static uint32_t s_qfam;
static VkSwapchainKHR s_swap;
static VkFormat s_swapFmt;
static VkExtent2D s_ext;
static uint32_t s_nimg;
static VkImage s_img[MAXIMG];
static VkSemaphore s_renderDone[MAXIMG];
static VkPresentModeKHR s_present;
static bool s_vsync;

static VkRenderPass s_rp, s_rpFar;
static VkPipeline s_pipe, s_pipeFar, s_pipeNear;
static VkSampler s_samp;
static const VkFormat FAR_FMT = VK_FORMAT_R32G32_UINT;   // visibility buffer: hit distance, object image
static const VkFormat DEPTH_FMT = VK_FORMAT_D32_SFLOAT;
static int s_draw[5];   // visible room copies, spheres, boxes, beams, near copies (drawn first)
static VkPipelineLayout s_layout;
static VkDescriptorSetLayout s_dsl;
static VkDescriptorPool s_dpool;
static VkCommandPool s_cpool;

struct Frame {
    VkCommandBuffer cmd;
    VkFence fence;
    VkSemaphore acquired;
    VkBuffer ubo;
    VkDeviceMemory uboMem;
    void *uboMap;
    VkDescriptorSet ds;
    VkImage off;
    VkDeviceMemory offMem;
    VkImageView offView;
    VkFramebuffer fb;
    uint32_t offW, offH;
    // far layer: distant copies traced at half resolution, sampled by the main pass
    VkImage far;
    VkDeviceMemory farMem;
    VkImageView farView;
    VkFramebuffer farFb;
    uint32_t farW, farH;
    VkImage depth;
    VkDeviceMemory depthMem;
    VkImageView depthView;
};
static Frame s_fr[FRAMES];
static uint32_t s_frame;
static size_t s_uboSize = 512 * 1024;  // scene buffer (the uniform view covers the first 64 KB)
static float s_curScale = -1;

static uint32_t find_mem(uint32_t bits, VkMemoryPropertyFlags want) {
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(s_phys, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
        if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want) return i;
    if (want & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) return find_mem(bits, want & ~VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    return 0;
}

static bool make_buffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags props, VkBuffer *b,
                        VkDeviceMemory *m) {
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = size;
    bi.usage = usage;
    CHECK(vkCreateBuffer(s_dev, &bi, NULL, b));
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(s_dev, *b, &req);
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = find_mem(req.memoryTypeBits, props);
    CHECK(vkAllocateMemory(s_dev, &ai, NULL, m));
    CHECK(vkBindBufferMemory(s_dev, *b, *m, 0));
    return true;
}

static void destroy_swapchain() {
    for (uint32_t i = 0; i < s_nimg; i++) {
        if (s_renderDone[i]) vkDestroySemaphore(s_dev, s_renderDone[i], NULL);
        s_renderDone[i] = 0;
    }
    if (s_swap) vkDestroySwapchainKHR(s_dev, s_swap, NULL);
    s_swap = 0;
}

static bool create_swapchain() {
    VkSurfaceCapabilitiesKHR caps;
    CHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(s_phys, s_surf, &caps));
    VkExtent2D ext = caps.currentExtent;
    if (ext.width == 0xFFFFFFFFu) { ext.width = g_plat.width; ext.height = g_plat.height; }
    if (ext.width == 0 || ext.height == 0) return false;
    uint32_t n = caps.minImageCount + 1;
    if (caps.maxImageCount && n > caps.maxImageCount) n = caps.maxImageCount;
    if (n > MAXIMG) n = MAXIMG;
    VkSwapchainCreateInfoKHR ci = {VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    ci.surface = s_surf;
    ci.minImageCount = n;
    ci.imageFormat = s_swapFmt;
    ci.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    ci.imageExtent = ext;
    ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.preTransform = caps.currentTransform;
    ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    ci.presentMode = s_present;
    ci.clipped = VK_TRUE;
    ci.oldSwapchain = s_swap;
    VkSwapchainKHR ns;
    CHECK(vkCreateSwapchainKHR(s_dev, &ci, NULL, &ns));
    destroy_swapchain();
    s_swap = ns;
    s_ext = ext;
    s_nimg = MAXIMG;
    CHECK(vkGetSwapchainImagesKHR(s_dev, s_swap, &s_nimg, s_img));
    VkSemaphoreCreateInfo si = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (uint32_t i = 0; i < s_nimg; i++) CHECK(vkCreateSemaphore(s_dev, &si, NULL, &s_renderDone[i]));
    return true;
}

static void destroy_offscreen(Frame &f) {
    if (f.fb) vkDestroyFramebuffer(s_dev, f.fb, NULL);
    if (f.offView) vkDestroyImageView(s_dev, f.offView, NULL);
    if (f.off) vkDestroyImage(s_dev, f.off, NULL);
    if (f.offMem) vkFreeMemory(s_dev, f.offMem, NULL);
    f.fb = 0; f.offView = 0; f.off = 0; f.offMem = 0;
    if (f.farFb) vkDestroyFramebuffer(s_dev, f.farFb, NULL);
    if (f.farView) vkDestroyImageView(s_dev, f.farView, NULL);
    if (f.far) vkDestroyImage(s_dev, f.far, NULL);
    if (f.farMem) vkFreeMemory(s_dev, f.farMem, NULL);
    f.farFb = 0; f.farView = 0; f.far = 0; f.farMem = 0;
    if (f.depthView) vkDestroyImageView(s_dev, f.depthView, NULL);
    if (f.depth) vkDestroyImage(s_dev, f.depth, NULL);
    if (f.depthMem) vkFreeMemory(s_dev, f.depthMem, NULL);
    f.depth = 0; f.depthMem = 0; f.depthView = 0;
}

static bool make_target(VkFormat fmt, uint32_t w, uint32_t h, VkImageUsageFlags usage, VkRenderPass rp, VkImage *img,
                        VkDeviceMemory *mem, VkImageView *view, VkFramebuffer *fb, VkImageView depth = 0) {
    VkImageCreateInfo ii = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = fmt;
    ii.extent = {w, h, 1};
    ii.mipLevels = 1;
    ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = usage;
    CHECK(vkCreateImage(s_dev, &ii, NULL, img));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(s_dev, *img, &req);
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = find_mem(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    CHECK(vkAllocateMemory(s_dev, &ai, NULL, mem));
    CHECK(vkBindImageMemory(s_dev, *img, *mem, 0));
    VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = *img;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = fmt;
    vi.subresourceRange = {(VkImageAspectFlags)(fmt == DEPTH_FMT ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT), 0, 1, 0, 1};
    CHECK(vkCreateImageView(s_dev, &vi, NULL, view));
    if (!rp) return true;
    VkImageView atts[2] = {*view, depth};
    VkFramebufferCreateInfo fi = {VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fi.renderPass = rp;
    fi.attachmentCount = depth ? 2 : 1;
    fi.pAttachments = atts;
    fi.width = w;
    fi.height = h;
    fi.layers = 1;
    CHECK(vkCreateFramebuffer(s_dev, &fi, NULL, fb));
    return true;
}

static int s_pixK, s_pixW, s_pixH, s_curPixK = -1;
void vkr_set_pixel_mode(int k, int w, int h) { s_pixK = k; s_pixW = w; s_pixH = h; }

void vkr_render_size(float scale, int *w, int *h) {
    if (s_pixK > 0) { *w = s_pixW; *h = s_pixH; return; }
    int rw = (int)(s_ext.width * scale + 0.5f), rh = (int)(s_ext.height * scale + 0.5f);
    *w = rw < 16 ? 16 : rw;
    *h = rh < 16 ? 16 : rh;
}

static bool create_offscreen(Frame &f, float scale) {
    int w, h;
    vkr_render_size(scale, &w, &h);
    if (!make_target(VK_FORMAT_R8G8B8A8_UNORM, w, h, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                     s_rp, &f.off, &f.offMem, &f.offView, &f.fb))
        return false;
    f.offW = w;
    f.offH = h;
    f.farW = w;
    f.farH = h;
    VkFramebuffer dummy;
    if (!make_target(DEPTH_FMT, w, h, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, 0, &f.depth, &f.depthMem, &f.depthView,
                     &dummy))
        return false;
    if (!make_target(FAR_FMT, f.farW, f.farH, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, s_rpFar,
                     &f.far, &f.farMem, &f.farView, &f.farFb, f.depthView))
        return false;
    VkDescriptorImageInfo di = {s_samp, f.farView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w2 = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w2.dstSet = f.ds;
    w2.dstBinding = 2;
    w2.descriptorCount = 1;
    w2.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w2.pImageInfo = &di;
    vkUpdateDescriptorSets(s_dev, 1, &w2, 0, NULL);
    return true;
}

static bool rebuild(float scale) {
    vkDeviceWaitIdle(s_dev);
    if (!create_swapchain()) return false;
    for (int i = 0; i < FRAMES; i++) {
        destroy_offscreen(s_fr[i]);
        if (!create_offscreen(s_fr[i], scale)) return false;
    }
    s_curScale = scale;
    g_plat.resized = false;
    return true;
}

static VkShaderModule make_module(const uint32_t *code, size_t bytes) {
    VkShaderModuleCreateInfo ci = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    ci.codeSize = bytes;
    ci.pCode = code;
    VkShaderModule m = 0;
    vkCreateShaderModule(s_dev, &ci, NULL, &m);
    return m;
}

const char *vkr_device_name() { return s_props.deviceName; }

bool vkr_init(bool validate, bool vsync) {
    s_vsync = vsync;
    PFN_vkGetInstanceProcAddr gipa = plat_vk_loader();
    if (!gipa) { fprintf(stderr, "no vkGetInstanceProcAddr\n"); return false; }
#define LOADG(n) n = (PFN_##n)gipa(NULL, #n);
    VK_GLOBAL(LOADG)
#undef LOADG
    VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "Potark";
    app.apiVersion = VK_API_VERSION_1_1;
    const char *exts[] = {"VK_KHR_surface", plat_vk_surface_ext()};
    const char *layers[] = {"VK_LAYER_KHRONOS_validation"};
    VkInstanceCreateInfo ici = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app;
    ici.enabledExtensionCount = 2;
    ici.ppEnabledExtensionNames = exts;
    if (validate) { ici.enabledLayerCount = 1; ici.ppEnabledLayerNames = layers; }
    if (vkCreateInstance(&ici, NULL, &s_inst) != VK_SUCCESS) {
        ici.enabledLayerCount = 0;
        CHECK(vkCreateInstance(&ici, NULL, &s_inst));
    }
#define LOADI(n) n = (PFN_##n)gipa(s_inst, #n);
    VK_INSTANCE(LOADI)
#undef LOADI
    CHECK(plat_vk_create_surface(s_inst, &s_surf));

    VkPhysicalDevice devs[16];
    uint32_t nd = 16;
    CHECK(vkEnumeratePhysicalDevices(s_inst, &nd, devs));
    int best = -1, bestScore = -1;
    uint32_t bestFam = 0;
    for (uint32_t i = 0; i < nd; i++) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(devs[i], &p);
        VkQueueFamilyProperties qf[16];
        uint32_t nq = 16;
        vkGetPhysicalDeviceQueueFamilyProperties(devs[i], &nq, qf);
        for (uint32_t q = 0; q < nq; q++) {
            VkBool32 pres = 0;
            vkGetPhysicalDeviceSurfaceSupportKHR(devs[i], q, s_surf, &pres);
            if ((qf[q].queueFlags & VK_QUEUE_GRAPHICS_BIT) && pres) {
                int score = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 2 : 1;
                if (score > bestScore) { bestScore = score; best = i; bestFam = q; }
                break;
            }
        }
    }
    if (best < 0) { fprintf(stderr, "no suitable GPU\n"); return false; }
    s_phys = devs[best];
    s_qfam = bestFam;
    vkGetPhysicalDeviceProperties(s_phys, &s_props);

    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qci.queueFamilyIndex = s_qfam;
    qci.queueCount = 1;
    qci.pQueuePriorities = &prio;
    const char *dext[] = {"VK_KHR_swapchain"};
    VkDeviceCreateInfo dci = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = 1;
    dci.ppEnabledExtensionNames = dext;
    CHECK(vkCreateDevice(s_phys, &dci, NULL, &s_dev));
#define LOADD(n) n = (PFN_##n)vkGetDeviceProcAddr(s_dev, #n);
    VK_DEVICE(LOADD)
#undef LOADD
    vkGetDeviceQueue(s_dev, s_qfam, 0, &s_queue);

    // surface format: prefer UNORM (the shader does its own gamma)
    VkSurfaceFormatKHR fmts[64];
    uint32_t nf = 64;
    vkGetPhysicalDeviceSurfaceFormatsKHR(s_phys, s_surf, &nf, fmts);
    s_swapFmt = fmts[0].format;
    for (uint32_t i = 0; i < nf; i++)
        if (fmts[i].format == VK_FORMAT_B8G8R8A8_UNORM || fmts[i].format == VK_FORMAT_R8G8B8A8_UNORM) {
            s_swapFmt = fmts[i].format;
            break;
        }
    VkPresentModeKHR pms[16];
    uint32_t np = 16;
    vkGetPhysicalDeviceSurfacePresentModesKHR(s_phys, s_surf, &np, pms);
    s_present = VK_PRESENT_MODE_FIFO_KHR;
    if (!vsync)
        for (uint32_t i = 0; i < np; i++) {
            if (pms[i] == VK_PRESENT_MODE_MAILBOX_KHR) s_present = pms[i];
            if (pms[i] == VK_PRESENT_MODE_IMMEDIATE_KHR && s_present != VK_PRESENT_MODE_MAILBOX_KHR) s_present = pms[i];
        }

    // render passes: the far layer (half resolution, sampled afterwards) and the main offscreen target
    {
        VkAttachmentDescription fa = {};
        fa.format = FAR_FMT;
        fa.samples = VK_SAMPLE_COUNT_1_BIT;
        fa.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        fa.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        fa.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        fa.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        fa.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        fa.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkAttachmentDescription fatt[2] = {fa, fa};
        fatt[1].format = DEPTH_FMT;
        fatt[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        fatt[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        VkAttachmentReference fref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkAttachmentReference dref = {1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
        VkSubpassDescription fsub = {};
        fsub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        fsub.colorAttachmentCount = 1;
        fsub.pColorAttachments = &fref;
        fsub.pDepthStencilAttachment = &dref;
        VkSubpassDependency fd[2] = {};
        fd[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        fd[0].dstSubpass = 0;
        fd[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        fd[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        fd[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        fd[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                              VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
        fd[1].srcSubpass = 0;
        fd[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        fd[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        fd[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        fd[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        fd[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        VkRenderPassCreateInfo fri = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        fri.attachmentCount = 2;
        fri.pAttachments = fatt;
        fri.subpassCount = 1;
        fri.pSubpasses = &fsub;
        fri.dependencyCount = 2;
        fri.pDependencies = fd;
        CHECK(vkCreateRenderPass(s_dev, &fri, NULL, &s_rpFar));
        VkSamplerCreateInfo si = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        si.magFilter = VK_FILTER_NEAREST;
        si.minFilter = VK_FILTER_NEAREST;
        si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        CHECK(vkCreateSampler(s_dev, &si, NULL, &s_samp));
    }
    VkAttachmentDescription att = {};
    att.format = VK_FORMAT_R8G8B8A8_UNORM;
    att.samples = VK_SAMPLE_COUNT_1_BIT;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    att.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub = {};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &ref;
    VkSubpassDependency dep[2] = {};
    dep[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    dep[0].dstSubpass = 0;
    dep[0].srcStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
    dep[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep[0].srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    dep[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    dep[1].srcSubpass = 0;
    dep[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    dep[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep[1].dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
    dep[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    dep[1].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    VkRenderPassCreateInfo rpi = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rpi.attachmentCount = 1;
    rpi.pAttachments = &att;
    rpi.subpassCount = 1;
    rpi.pSubpasses = &sub;
    rpi.dependencyCount = 2;
    rpi.pDependencies = dep;
    CHECK(vkCreateRenderPass(s_dev, &rpi, NULL, &s_rp));

    // descriptors: the scene buffer bound twice, as a uniform buffer (camera and other values every
    // pixel reads alike) and as a storage buffer (grid and objects, which neighbouring pixels index
    // differently: the constant cache would serialise those reads)
    VkDescriptorSetLayoutBinding b[3] = {};
    b[0].binding = 0;
    b[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    b[0].descriptorCount = 1;
    b[0].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    b[1] = b[0];
    b[1].binding = 1;
    b[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    b[2] = b[0];
    b[2].binding = 2;
    b[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    VkDescriptorSetLayoutCreateInfo dli = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dli.bindingCount = 3;
    dli.pBindings = b;
    CHECK(vkCreateDescriptorSetLayout(s_dev, &dli, NULL, &s_dsl));
    VkPipelineLayoutCreateInfo pli = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pli.setLayoutCount = 1;
    pli.pSetLayouts = &s_dsl;
    VkPushConstantRange pcr = {VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 16};
    pli.pushConstantRangeCount = 1;
    pli.pPushConstantRanges = &pcr;
    CHECK(vkCreatePipelineLayout(s_dev, &pli, NULL, &s_layout));
    VkDescriptorPoolSize ps[3] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, FRAMES}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, FRAMES},
                                  {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, FRAMES}};
    VkDescriptorPoolCreateInfo dpi = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpi.maxSets = FRAMES;
    dpi.poolSizeCount = 3;
    dpi.pPoolSizes = ps;
    CHECK(vkCreateDescriptorPool(s_dev, &dpi, NULL, &s_dpool));

    // pipeline
    VkShaderModule vs = make_module(SPV_VERT, sizeof(SPV_VERT)), fs = make_module(SPV_FRAG, sizeof(SPV_FRAG));
    VkPipelineShaderStageCreateInfo st[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                             {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    st[0].module = vs;
    st[0].pName = "main";
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    st[1].module = fs;
    st[1].pName = "main";
    VkPipelineVertexInputStateCreateInfo vin = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = 1;
    vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState cba = {};
    cba.colorWriteMask = 0xF;
    VkPipelineColorBlendStateCreateInfo cb = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1;
    cb.pAttachments = &cba;
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo ds = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    ds.dynamicStateCount = 2;
    ds.pDynamicStates = dyn;
    VkGraphicsPipelineCreateInfo gpi = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gpi.stageCount = 2;
    gpi.pStages = st;
    gpi.pVertexInputState = &vin;
    gpi.pInputAssemblyState = &ia;
    gpi.pViewportState = &vp;
    gpi.pRasterizationState = &rs;
    gpi.pMultisampleState = &ms;
    gpi.pColorBlendState = &cb;
    gpi.pDynamicState = &ds;
    gpi.layout = s_layout;
    gpi.renderPass = s_rp;
    CHECK(vkCreateGraphicsPipelines(s_dev, 0, 1, &gpi, NULL, &s_pipe));
    // visibility raster pipeline: instanced impostors with depth test
    VkShaderModule vvs = make_module(SPV_VIS_VERT, sizeof(SPV_VIS_VERT)), vfs = make_module(SPV_VIS_FRAG, sizeof(SPV_VIS_FRAG));
    VkPipelineShaderStageCreateInfo vst[2] = {st[0], st[1]};
    vst[0].module = vvs;
    vst[1].module = vfs;
    VkPipelineDepthStencilStateCreateInfo dss = {VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    dss.depthTestEnable = VK_TRUE;
    dss.depthWriteEnable = VK_TRUE;
    dss.depthCompareOp = VK_COMPARE_OP_LESS;
    gpi.pStages = vst;
    gpi.pDepthStencilState = &dss;
    gpi.renderPass = s_rpFar;
    CHECK(vkCreateGraphicsPipelines(s_dev, 0, 1, &gpi, NULL, &s_pipeFar));
    vkDestroyShaderModule(s_dev, vvs, NULL);
    vkDestroyShaderModule(s_dev, vfs, NULL);
    vvs = make_module(SPV_VISN_VERT, sizeof(SPV_VISN_VERT));
    vfs = make_module(SPV_VISN_FRAG, sizeof(SPV_VISN_FRAG));
    vst[0].module = vvs;
    vst[1].module = vfs;
    CHECK(vkCreateGraphicsPipelines(s_dev, 0, 1, &gpi, NULL, &s_pipeNear));
    vkDestroyShaderModule(s_dev, vvs, NULL);
    vkDestroyShaderModule(s_dev, vfs, NULL);
    vkDestroyShaderModule(s_dev, vs, NULL);
    vkDestroyShaderModule(s_dev, fs, NULL);

    VkCommandPoolCreateInfo cpi = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    cpi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    cpi.queueFamilyIndex = s_qfam;
    CHECK(vkCreateCommandPool(s_dev, &cpi, NULL, &s_cpool));
    for (int i = 0; i < FRAMES; i++) {
        Frame &f = s_fr[i];
        VkCommandBufferAllocateInfo cai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        cai.commandPool = s_cpool;
        cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cai.commandBufferCount = 1;
        CHECK(vkAllocateCommandBuffers(s_dev, &cai, &f.cmd));
        VkFenceCreateInfo fci = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        CHECK(vkCreateFence(s_dev, &fci, NULL, &f.fence));
        VkSemaphoreCreateInfo sci = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        CHECK(vkCreateSemaphore(s_dev, &sci, NULL, &f.acquired));
        // prefer VRAM the CPU can write directly (resizable BAR / the 256 MB window) so the GPU never
        // reads the scene across PCIe
        VkMemoryPropertyFlags want = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                     VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        if (!make_buffer(s_uboSize, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, want, &f.ubo,
                         &f.uboMem))
            return false;
        CHECK(vkMapMemory(s_dev, f.uboMem, 0, s_uboSize, 0, &f.uboMap));
        VkDescriptorSetAllocateInfo dai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        dai.descriptorPool = s_dpool;
        dai.descriptorSetCount = 1;
        dai.pSetLayouts = &s_dsl;
        CHECK(vkAllocateDescriptorSets(s_dev, &dai, &f.ds));
        VkDescriptorBufferInfo dbi = {f.ubo, 0, s_uboSize};
        VkDescriptorBufferInfo dbiU = {f.ubo, 0, 65536};
        VkWriteDescriptorSet w[2] = {{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}, {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}};
        for (int k = 0; k < 2; k++) {
            w[k].dstSet = f.ds;
            w[k].dstBinding = k;
            w[k].descriptorCount = 1;
            w[k].descriptorType = k == 0 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            w[k].pBufferInfo = k == 0 ? &dbiU : &dbi;
        }
        vkUpdateDescriptorSets(s_dev, 2, w, 0, NULL);
    }
    return true;
}

static void barrier(VkCommandBuffer c, VkImage img, VkImageLayout from, VkImageLayout to, VkAccessFlags sa,
                    VkAccessFlags da, VkPipelineStageFlags ss, VkPipelineStageFlags dst) {
    VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.oldLayout = from;
    b.newLayout = to;
    b.srcAccessMask = sa;
    b.dstAccessMask = da;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(c, ss, dst, 0, 0, NULL, 0, NULL, 1, &b);
}

static void write_bmp(const char *path, const uint8_t *rgba, int w, int h) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    int row = (w * 3 + 3) & ~3;
    uint32_t size = 54 + row * h;
    uint8_t hdr[54] = {'B', 'M'};
    memcpy(hdr + 2, &size, 4);
    uint32_t off = 54, ihs = 40, imgSize = row * h;
    memcpy(hdr + 10, &off, 4);
    memcpy(hdr + 14, &ihs, 4);
    memcpy(hdr + 18, &w, 4);
    memcpy(hdr + 22, &h, 4);
    uint16_t planes = 1, bpp = 24;
    memcpy(hdr + 26, &planes, 2);
    memcpy(hdr + 28, &bpp, 2);
    memcpy(hdr + 34, &imgSize, 4);
    fwrite(hdr, 1, 54, f);
    uint8_t *line = (uint8_t *)calloc(row, 1);
    for (int y = h - 1; y >= 0; y--) {
        for (int x = 0; x < w; x++) {
            const uint8_t *p = rgba + (y * w + x) * 4;
            line[x * 3 + 0] = p[2];
            line[x * 3 + 1] = p[1];
            line[x * 3 + 2] = p[0];
        }
        fwrite(line, 1, row, f);
    }
    free(line);
    fclose(f);
}

bool vkr_frame(const void *ubo, size_t size, float scale, const int draw[5], const char *shotPath) {
    for (int i = 0; i < 5; i++) s_draw[i] = draw[i];
    if (g_plat.width == 0 || g_plat.height == 0) { plat_sleep_ms(10); return false; }
    if (!s_swap || g_plat.resized || scale != s_curScale || s_pixK != s_curPixK) {
        s_curPixK = s_pixK;
        if (!rebuild(scale)) { plat_sleep_ms(10); return false; }
    }
    Frame &f = s_fr[s_frame];
    vkWaitForFences(s_dev, 1, &f.fence, VK_TRUE, UINT64_MAX);
    uint32_t idx;
    VkResult r = vkAcquireNextImageKHR(s_dev, s_swap, UINT64_MAX, f.acquired, 0, &idx);
    if (r == VK_ERROR_OUT_OF_DATE_KHR) { g_plat.resized = true; return false; }
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) return false;
    vkResetFences(s_dev, 1, &f.fence);
    memcpy(f.uboMap, ubo, size < s_uboSize ? size : s_uboSize);

    VkBuffer shotBuf = 0;
    VkDeviceMemory shotMem = 0;
    if (shotPath)
        make_buffer((VkDeviceSize)f.offW * f.offH * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &shotBuf, &shotMem);

    VkCommandBuffer c = f.cmd;
    vkResetCommandBuffer(c, 0);
    VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(c, &bi);
    {
        VkRenderPassBeginInfo fbi = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        fbi.renderPass = s_rpFar;
        fbi.framebuffer = f.farFb;
        fbi.renderArea.extent = {f.farW, f.farH};
        VkClearValue clr[2];
        clr[0].color.uint32[0] = clr[0].color.uint32[1] = clr[0].color.uint32[2] = clr[0].color.uint32[3] = 0xFFFFFFFFu;
        clr[1].depthStencil = {1.0f, 0};
        fbi.clearValueCount = 2;
        fbi.pClearValues = clr;
        vkCmdBeginRenderPass(c, &fbi, VK_SUBPASS_CONTENTS_INLINE);
        VkViewport fv = {0, 0, (float)f.farW, (float)f.farH, 0, 1};
        VkRect2D fs = {{0, 0}, {f.farW, f.farH}};
        vkCmdSetViewport(c, 0, 1, &fv);
        vkCmdSetScissor(c, 0, 1, &fs);
        vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, s_layout, 0, 1, &f.ds, 0, NULL);
        // copies next to the camera first (clipped real geometry), then the rest (impostors with
        // conservative depth, mostly rejected by the early depth test)
        for (int pass = 0; pass < 2; pass++) {
            int i0 = pass == 0 ? 0 : s_draw[4], i1 = pass == 0 ? s_draw[4] : s_draw[0];
            if (i1 <= i0) continue;
            vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, pass == 0 ? s_pipeNear : s_pipeFar);
            for (int kind = 0; kind < 3; kind++) {
                int n = s_draw[1 + kind];
                if (n <= 0) continue;
                int pcv[4] = {kind, n, 0, 0};
                vkCmdPushConstants(c, s_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 16, pcv);
                vkCmdDraw(c, (pass == 0 || kind != 0) ? 36 : 6, (uint32_t)(n * (i1 - i0)), 0, (uint32_t)(n * i0));
            }
        }
        vkCmdEndRenderPass(c);
    }
    VkRenderPassBeginInfo rbi = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    rbi.renderPass = s_rp;
    rbi.framebuffer = f.fb;
    rbi.renderArea.extent = {f.offW, f.offH};
    vkCmdBeginRenderPass(c, &rbi, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport v = {0, 0, (float)f.offW, (float)f.offH, 0, 1};
    VkRect2D sc = {{0, 0}, {f.offW, f.offH}};
    vkCmdSetViewport(c, 0, 1, &v);
    vkCmdSetScissor(c, 0, 1, &sc);
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, s_pipe);
    vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, s_layout, 0, 1, &f.ds, 0, NULL);
    vkCmdDraw(c, 3, 1, 0, 0);
    vkCmdEndRenderPass(c);

    barrier(c, s_img[idx], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
            VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkImageBlit blit = {};
    blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.srcOffsets[1] = {(int32_t)f.offW, (int32_t)f.offH, 1};
    blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.dstOffsets[1] = {(int32_t)s_ext.width, (int32_t)s_ext.height, 1};
    VkFilter filter = VK_FILTER_LINEAR;
    if (s_pixK > 0) {
        // whole-number scale, centred, black bars around it
        VkClearColorValue black = {};
        VkImageSubresourceRange rng = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdClearColorImage(c, s_img[idx], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &rng);
        int k = s_pixK, x0 = ((int)s_ext.width - (int)f.offW * k) / 2, y0 = ((int)s_ext.height - (int)f.offH * k) / 2;
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        blit.dstOffsets[0] = {x0, y0, 0};
        blit.dstOffsets[1] = {x0 + (int32_t)f.offW * k, y0 + (int32_t)f.offH * k, 1};
        filter = VK_FILTER_NEAREST;
    }
    vkCmdBlitImage(c, f.off, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s_img[idx], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                   &blit, filter);
    if (shotBuf) {
        VkBufferImageCopy bc = {};
        bc.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        bc.imageExtent = {f.offW, f.offH, 1};
        vkCmdCopyImageToBuffer(c, f.off, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, shotBuf, 1, &bc);
    }
    barrier(c, s_img[idx], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
            VK_ACCESS_TRANSFER_WRITE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
    vkEndCommandBuffer(c);

    VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.waitSemaphoreCount = 1;
    si.pWaitSemaphores = &f.acquired;
    si.pWaitDstStageMask = &waitStage;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &c;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &s_renderDone[idx];
    if (vkQueueSubmit(s_queue, 1, &si, f.fence) != VK_SUCCESS) return false;
    VkPresentInfoKHR pi = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &s_renderDone[idx];
    pi.swapchainCount = 1;
    pi.pSwapchains = &s_swap;
    pi.pImageIndices = &idx;
    r = vkQueuePresentKHR(s_queue, &pi);
    if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR) g_plat.resized = true;

    if (shotBuf) {
        vkWaitForFences(s_dev, 1, &f.fence, VK_TRUE, UINT64_MAX);
        void *p;
        vkMapMemory(s_dev, shotMem, 0, VK_WHOLE_SIZE, 0, &p);
        write_bmp(shotPath, (const uint8_t *)p, f.offW, f.offH);
        vkUnmapMemory(s_dev, shotMem);
        vkDestroyBuffer(s_dev, shotBuf, NULL);
        vkFreeMemory(s_dev, shotMem, NULL);
    }
    s_frame = (s_frame + 1) % FRAMES;
    return true;
}

void vkr_shutdown() {
    if (!s_dev) return;
    vkDeviceWaitIdle(s_dev);
    for (int i = 0; i < FRAMES; i++) {
        Frame &f = s_fr[i];
        destroy_offscreen(f);
        vkDestroyBuffer(s_dev, f.ubo, NULL);
        vkFreeMemory(s_dev, f.uboMem, NULL);
        vkDestroyFence(s_dev, f.fence, NULL);
        vkDestroySemaphore(s_dev, f.acquired, NULL);
    }
    destroy_swapchain();
    vkDestroyCommandPool(s_dev, s_cpool, NULL);
    vkDestroyPipeline(s_dev, s_pipe, NULL);
    vkDestroyPipeline(s_dev, s_pipeFar, NULL);
    vkDestroyPipeline(s_dev, s_pipeNear, NULL);
    vkDestroySampler(s_dev, s_samp, NULL);
    vkDestroyRenderPass(s_dev, s_rpFar, NULL);
    vkDestroyPipelineLayout(s_dev, s_layout, NULL);
    vkDestroyDescriptorPool(s_dev, s_dpool, NULL);
    vkDestroyDescriptorSetLayout(s_dev, s_dsl, NULL);
    vkDestroyRenderPass(s_dev, s_rp, NULL);
    vkDestroyDevice(s_dev, NULL);
    vkDestroySurfaceKHR(s_inst, s_surf, NULL);
    vkDestroyInstance(s_inst, NULL);
}
