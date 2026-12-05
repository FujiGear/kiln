// SPDX-License-Identifier: MIT
// kiln.render v6's render textures and frame capture (0.2.0-dev.32.14). The core (render_texture_core.h) keeps the records,
// limits and schedule; this file owns their Vulkan images on the overlay's device and records each frame's captures into
// the overlay's own command buffer (vk.cpp draw(), before its render pass): the swapchain image presented goes to
// TRANSFER_SRC, a blit stretches the asked part of it into the texture's image, an optional copy puts the pixels in a
// host-visible buffer, and both images go back (texture: SHADER_READ_ONLY for kiln.ui's image draws; swapchain:
// PRESENT_SRC for the overlay's render pass). The submit waits for the game's semaphores at TRANSFER as well (vk.cpp).
// Nothing of the game is read, called or hooked: only Kiln's present hook and Vulkan on the game's device.
// Drawing: a texture's kiln.ui image record (style.cpp, no pixels of its own) samples it through the overlay's external
// textures (vk_external.h, uncounted: the image record is its budget) once a capture of the picture format in use is in.
// Locks: vk.cpp's g_mu (draw, device going) -> g_rt_mu -> style.cpp's g_img_mu (image records) and the external
// registry's leaf lock. style.cpp's draws let go of g_img_mu before texture_sample takes g_rt_mu. texture_read converts
// the pixels without g_rt_mu (a large or HDR picture takes long, and the present thread takes g_rt_mu every frame): the
// buffer's readers count keeps it alive and keeps new copies out of it meanwhile.
// Credit: the snapshot this serves (a picture of the frame taken while something hides it, shown on a plane in the world)
// follows GreeneyeDS' Town Portals (MIT, town-portals-enshrouded); see docs/kiln/services/render-textures.md.
#include "render_texture_vk.h"

#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "render_texture_core.h"
#include "overlay_color.h"
#include "backends/imgui_impl_vulkan.h"
#include "services/kiln_caps.h"
#include "services/kiln_hooks.h"
#include "ui.h"
#include "vk_external.h"

namespace {

using kui::now_ms;

template <typename T>
T device_fn(PFN_vkGetDeviceProcAddr gdpa, VkDevice device, const char* name) {
    return reinterpret_cast<T>(gdpa(device, name));
}
template <typename T>
T instance_fn(PFN_vkGetInstanceProcAddr gipa, VkInstance instance, const char* name) {
    return reinterpret_cast<T>(gipa(instance, name));
}

// The Vulkan calls render textures make on one device (loaded once from the game device's real vkGetDeviceProcAddr).
struct Fns {
#define KRT_FN(n) PFN_##n n = nullptr;
    KRT_FN(vkCreateImage) KRT_FN(vkDestroyImage) KRT_FN(vkGetImageMemoryRequirements) KRT_FN(vkAllocateMemory)
    KRT_FN(vkFreeMemory) KRT_FN(vkBindImageMemory) KRT_FN(vkCreateBuffer) KRT_FN(vkDestroyBuffer)
    KRT_FN(vkGetBufferMemoryRequirements) KRT_FN(vkBindBufferMemory) KRT_FN(vkMapMemory) KRT_FN(vkUnmapMemory)
    KRT_FN(vkInvalidateMappedMemoryRanges) KRT_FN(vkCmdPipelineBarrier) KRT_FN(vkCmdBlitImage) KRT_FN(vkCmdCopyImageToBuffer)
#undef KRT_FN
    PFN_vkGetPhysicalDeviceFormatProperties format_properties = nullptr;
    VkPhysicalDeviceMemoryProperties memory{};
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    std::unordered_map<uint32_t, VkFormatFeatureFlags> features;  // optimal-tiling features per format
    bool ok = false;

    VkFormatFeatureFlags features_of(VkFormat format) {
        auto it = features.find(static_cast<uint32_t>(format));
        if (it != features.end()) return it->second;
        VkFormatProperties p{};
        if (format_properties) format_properties(physical, format, &p);
        features[static_cast<uint32_t>(format)] = p.optimalTilingFeatures;
        return p.optimalTilingFeatures;
    }
    uint32_t memory_type(uint32_t bits, VkMemoryPropertyFlags want) const {
        for (uint32_t i = 0; i < memory.memoryTypeCount; ++i)
            if ((bits & (1u << i)) && (memory.memoryTypes[i].propertyFlags & want) == want) return i;
        return UINT32_MAX;
    }
};

// A texture's GPU side: its image (the swapchain's format) and, once read-back was asked, a mapped buffer.
struct Gpu {
    VkDevice device = VK_NULL_HANDLE;
    Fns* fn = nullptr;
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkColorSpaceKHR colorspace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    uint32_t width = 0, height = 0;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;  // as the last submitted frame left it
    uint64_t recorded = 0;                             // a frame recorded a capture into it, not ended yet
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory buffer_memory = VK_NULL_HANDLE;
    void* mapped = nullptr;
    bool coherent = true;
    VkDeviceSize buffer_bytes = 0;
    uint64_t buffer_write = 0;  // the frame that last copied pixels into the buffer
    uint64_t buffer_before = 0; // the one before it (back when that frame is not submitted)
    uint32_t readers = 0;       // texture_read calls converting the buffer now (g_rt_mu released): never freed or written
    uint64_t ext = 0;           // its overlay external texture (0: not registered)
    uint64_t last = 0;          // the last overlay frame that wrote it (destroyed once that frame is done)
    uint64_t bytes = 0;
};

std::mutex g_rt_mu;
std::condition_variable g_readers_done;  // a texture_read let go of its buffer (with g_rt_mu)
krtex::Core g_core;
krtex::Backend g_backend;
std::unordered_map<VkDevice, Fns*> g_fns;
std::vector<Gpu*> g_retired;
std::unordered_set<KilnOwner> g_gone_owners;  // retired owners: they cannot make textures again
std::atomic<uint64_t> g_bytes{0};
std::atomic<bool> g_has_retired{false}, g_cap_dirty{true};
const KilnApi* g_api = nullptr;
KilnOwner g_owner = 0;
const KilnCapsApi* g_caps = nullptr;
std::mutex g_cap_mu;
constexpr char kRow[] = "ui.render_texture";

void sync_demand_locked() {
    kui::g_texture_due_ms.store(g_core.next_due(), std::memory_order_relaxed);
    g_has_retired.store(!g_retired.empty(), std::memory_order_relaxed);
}
// The overlay's drawing state for creations and refusals (cheap; any thread).
void refresh_overlay_locked() {
    char why[160] = "";
    const uint32_t state = kui::vk::overlay_vk_state(&why);
    if (state != g_backend.overlay || std::strcmp(why, g_backend.overlay_why) != 0) g_cap_dirty.store(true, std::memory_order_relaxed);
    g_backend.overlay = state;
    std::snprintf(g_backend.overlay_why, sizeof g_backend.overlay_why, "%s", why);
}

void destroy(Gpu* g) {
    if (!g) return;
    if (g->fn && g->device) {
        if (g->mapped) g->fn->vkUnmapMemory(g->device, g->buffer_memory);
        if (g->buffer) g->fn->vkDestroyBuffer(g->device, g->buffer, nullptr);
        if (g->buffer_memory) g->fn->vkFreeMemory(g->device, g->buffer_memory, nullptr);
        if (g->image) g->fn->vkDestroyImage(g->device, g->image, nullptr);
        if (g->memory) g->fn->vkFreeMemory(g->device, g->memory, nullptr);
    }
    g_bytes.fetch_sub(g->bytes, std::memory_order_relaxed);
    delete g;
}
// Stops drawing it now; its Vulkan objects go once the frames that used it completed (collect_locked).
void retire_locked(Gpu* g) {
    if (!g) return;
    if (g->ext) kui::vk::release_external(g->ext);
    g_retired.push_back(g);
}
void retired_locked(const std::vector<krtex::Retired>& ended) {
    for (const auto& r : ended) {
        retire_locked(static_cast<Gpu*>(r.gpu));
        if (r.image) kui::image_free(r.image);
    }
}
void collect_locked() {
    std::erase_if(g_retired, [](Gpu* g) {
        if (g->readers || !kui::vk::use_done(g->last) || (g->ext && !kui::vk::external_gone(g->ext))) return false;
        destroy(g);
        return true;
    });
}

Fns* fns_locked(const kui::rtex::Frame& f) {
    auto it = g_fns.find(f.device);
    if (it != g_fns.end()) return it->second->ok ? it->second : nullptr;
    auto* fn = new Fns;
    g_fns[f.device] = fn;
    if (!f.gdpa || !f.gipa || !f.instance || !f.physical) return nullptr;
#define KRT_FN(n) fn->n = device_fn<PFN_##n>(f.gdpa, f.device, #n);
    KRT_FN(vkCreateImage) KRT_FN(vkDestroyImage) KRT_FN(vkGetImageMemoryRequirements) KRT_FN(vkAllocateMemory)
    KRT_FN(vkFreeMemory) KRT_FN(vkBindImageMemory) KRT_FN(vkCreateBuffer) KRT_FN(vkDestroyBuffer)
    KRT_FN(vkGetBufferMemoryRequirements) KRT_FN(vkBindBufferMemory) KRT_FN(vkMapMemory) KRT_FN(vkUnmapMemory)
    KRT_FN(vkInvalidateMappedMemoryRanges) KRT_FN(vkCmdPipelineBarrier) KRT_FN(vkCmdBlitImage) KRT_FN(vkCmdCopyImageToBuffer)
#undef KRT_FN
    fn->format_properties =
        instance_fn<PFN_vkGetPhysicalDeviceFormatProperties>(f.gipa, f.instance, "vkGetPhysicalDeviceFormatProperties");
    const auto memory_properties =
        instance_fn<PFN_vkGetPhysicalDeviceMemoryProperties>(f.gipa, f.instance, "vkGetPhysicalDeviceMemoryProperties");
    fn->physical = f.physical;
    if (memory_properties) memory_properties(f.physical, &fn->memory);
    bool ok = fn->format_properties && memory_properties && fn->memory.memoryTypeCount;
#define KRT_FN(n) ok = ok && fn->n != nullptr;
    KRT_FN(vkCreateImage) KRT_FN(vkDestroyImage) KRT_FN(vkGetImageMemoryRequirements) KRT_FN(vkAllocateMemory)
    KRT_FN(vkFreeMemory) KRT_FN(vkBindImageMemory) KRT_FN(vkCreateBuffer) KRT_FN(vkDestroyBuffer)
    KRT_FN(vkGetBufferMemoryRequirements) KRT_FN(vkBindBufferMemory) KRT_FN(vkMapMemory) KRT_FN(vkUnmapMemory)
    KRT_FN(vkInvalidateMappedMemoryRanges) KRT_FN(vkCmdPipelineBarrier) KRT_FN(vkCmdBlitImage) KRT_FN(vkCmdCopyImageToBuffer)
#undef KRT_FN
    fn->ok = ok;
    if (!ok) kui::logf(KILN_LOG_WARN, "render textures: a Vulkan function they need is missing on the game's device: no captures");
    return ok ? fn : nullptr;
}

Gpu* make_gpu(Fns* fn, VkDevice device, uint32_t w, uint32_t h, VkFormat format, VkColorSpaceKHR colorspace) {
    auto* g = new Gpu;
    g->device = device, g->fn = fn, g->format = format, g->colorspace = colorspace, g->width = w, g->height = h;
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = format;
    ci.extent = {w, h, 1};
    ci.mipLevels = 1;
    ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkMemoryRequirements req{};
    uint32_t type = UINT32_MAX;
    if (fn->vkCreateImage(device, &ci, nullptr, &g->image) != VK_SUCCESS) g->image = VK_NULL_HANDLE;
    if (g->image) {
        fn->vkGetImageMemoryRequirements(device, g->image, &req);
        type = fn->memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (type == UINT32_MAX) type = fn->memory_type(req.memoryTypeBits, 0);
    }
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = type;
    if (!g->image || type == UINT32_MAX || fn->vkAllocateMemory(device, &ai, nullptr, &g->memory) != VK_SUCCESS ||
        fn->vkBindImageMemory(device, g->image, g->memory, 0) != VK_SUCCESS) {
        destroy(g);
        return nullptr;
    }
    g->bytes = req.size;
    g_bytes.fetch_add(g->bytes, std::memory_order_relaxed);
    return g;
}

bool make_buffer(Gpu* g) {
    Fns* fn = g->fn;
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = VkDeviceSize{g->width} * g->height * krtex::bytes_per_pixel(g->format);
    bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (!bi.size || fn->vkCreateBuffer(g->device, &bi, nullptr, &g->buffer) != VK_SUCCESS) {
        g->buffer = VK_NULL_HANDLE;
        return false;
    }
    VkMemoryRequirements req{};
    fn->vkGetBufferMemoryRequirements(g->device, g->buffer, &req);
    constexpr VkMemoryPropertyFlags visible = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, coherent = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                    cached = VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    uint32_t type = fn->memory_type(req.memoryTypeBits, visible | coherent | cached);
    if (type == UINT32_MAX) type = fn->memory_type(req.memoryTypeBits, visible | coherent);
    if (type == UINT32_MAX) type = fn->memory_type(req.memoryTypeBits, visible);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = type;
    if (type == UINT32_MAX || fn->vkAllocateMemory(g->device, &ai, nullptr, &g->buffer_memory) != VK_SUCCESS) {
        g->buffer_memory = VK_NULL_HANDLE;
        return false;
    }
    if (fn->vkBindBufferMemory(g->device, g->buffer, g->buffer_memory, 0) != VK_SUCCESS ||
        fn->vkMapMemory(g->device, g->buffer_memory, 0, VK_WHOLE_SIZE, 0, &g->mapped) != VK_SUCCESS) {
        g->mapped = nullptr;
        return false;
    }
    g->coherent = (fn->memory.memoryTypes[type].propertyFlags & coherent) != 0;
    g->buffer_bytes = bi.size;
    g->bytes += req.size;
    g_bytes.fetch_add(req.size, std::memory_order_relaxed);
    return true;
}

// The overlay samples it as a kiln.ui image: alpha forced to 1 (a swapchain's alpha is whatever the game left there).
uint64_t register_locked(Gpu* g) {
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = g->image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = g->format;
    vi.components = {VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_ONE};
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    return kui::vk::register_external_image(g->image, vi, g->format, VkExtent2D{g->width, g->height},
                                            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, g->device, false);
}

void image_barrier(Fns* fn, VkCommandBuffer cb, VkImage image, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags src_stage,
                   VkAccessFlags src_access, VkPipelineStageFlags dst_stage, VkAccessFlags dst_access) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = src_access;
    b.dstAccessMask = dst_access;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    fn->vkCmdPipelineBarrier(cb, src_stage, dst_stage, 0, 0, nullptr, 0, nullptr, 1, &b);
}

void report_capability() {
    std::lock_guard cap(g_cap_mu);
    if (!g_caps || !g_caps->report) return;
    krtex::Backend b;
    {
        std::lock_guard lk(g_rt_mu);
        refresh_overlay_locked();
        b = g_backend;
    }
    const krtex::CapRow row = krtex::capability_row(b);
    g_caps->report(g_owner, KilnStr{kRow, sizeof kRow - 1}, row.state, row.reason, KilnStr{row.text, std::strlen(row.text)});
}
void on_overlay_changed() {
    g_cap_dirty.store(false, std::memory_order_relaxed);
    report_capability();
}

void KILN_CALL owner_retiring(KilnOwner owner, void*) {
    std::lock_guard lk(g_rt_mu);
    g_gone_owners.insert(owner);
    std::vector<krtex::Retired> ended;
    g_core.end_owner(owner, KILN_RENDER_TEXTURE_OWNER, true, ended);
    retired_locked(ended);
    sync_demand_locked();
}
void KILN_CALL world_event(const KilnWorldEvent* e, void*) {
    if (!e || e->kind != KILN_WORLD_CLIENT) return;
    std::lock_guard lk(g_rt_mu);
    std::vector<krtex::Retired> ended;
    g_core.world(e->session, e->event == KILN_WORLD_STARTED, ended);
    retired_locked(ended);
    sync_demand_locked();
}

// The client world now (0: none), from kiln-core's session record.
uint32_t client_session() {
    if (!g_api || g_api->size < offsetof(KilnApi, session) + sizeof(g_api->session) || !g_api->session) return 0;
    KilnSessionInfo s{};
    s.size = sizeof s;
    if (g_api->session(&s) != KILN_OK || !s.worlds[KILN_WORLD_CLIENT]) return 0;
    return s.sessions[KILN_WORLD_CLIENT];
}

}  // namespace

namespace kui {
std::atomic<uint64_t> g_texture_due_ms{UINT64_MAX};
}

namespace kui::rtex {

bool due() {
    std::lock_guard lk(g_rt_mu);
    return g_core.any_due(now_ms());
}

void frame_begin(const Frame& f) {
    std::lock_guard lk(g_rt_mu);
    Fns* fn = fns_locked(f);
    // what this frame's picture allows (the capability follows a change)
    const bool readable = (f.usage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
    constexpr VkFormatFeatureFlags need = VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
    const bool blittable = fn && (fn->features_of(f.format) & need) == need && krtex::bytes_per_pixel(f.format);
    if (!g_backend.swapchain || g_backend.readable != readable || g_backend.blittable != blittable ||
        g_backend.format != static_cast<uint32_t>(f.format))
        g_cap_dirty.store(true, std::memory_order_relaxed);
    g_backend.swapchain = true;
    g_backend.readable = readable;
    g_backend.blittable = blittable;
    g_backend.format = static_cast<uint32_t>(f.format);
    g_backend.colorspace = static_cast<uint32_t>(f.colorspace);
    if (!g_core.size() && g_retired.empty()) return;
    g_core.picture(g_backend.format, g_backend.colorspace);
    std::vector<krtex::Retired> ended;
    // textures of a device the game no longer draws with end; dropped textures (a new swapchain) register again
    g_core.end_gpu([&](void* g) { return static_cast<Gpu*>(g)->device != f.device; }, "the game draws with another Vulkan device now", ended);
    g_core.each_live([&](krtex::Texture& t) {
        auto* g = static_cast<Gpu*>(t.gpu);
        if (!g || g->layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) return;  // no capture of it ran yet
        const auto st = g->ext ? kui::vk::external_state(g->ext) : kui::vkext::State::unknown;
        if (st == kui::vkext::State::dropped || st == kui::vkext::State::unknown) {
            if (g->ext) kui::vk::release_external(g->ext);
            g->ext = register_locked(g);
        }
    });
    retired_locked(ended);
    collect_locked();
    sync_demand_locked();
}

bool record(const Frame& f) {
    std::lock_guard lk(g_rt_mu);
    const uint64_t now = now_ms();
    Fns* fn = fns_locked(f);
    std::vector<krtex::Retired> ended;
    const VkFormatFeatureFlags features = fn ? fn->features_of(f.format) : 0;
    const std::vector<krtex::Job> jobs = g_core.plan(now);
    bool swap_ready = false, any = false;
    const VkFilter filter = (features & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    for (const krtex::Job& job : jobs) {
        krtex::Texture* t = g_core.find(job.handle);
        if (!t) continue;
        char why[128];
        const uint32_t refusal = krtex::backend_refusal(g_backend, why);
        if (refusal != KILN_RENDER_TEXTURE_OK || !fn) {
            g_core.job_failed(job.handle, refusal ? refusal : KILN_RENDER_TEXTURE_FORMAT,
                              refusal ? why : "the Vulkan functions captures need are missing on the game's device", ended);
            continue;
        }
        int32_t src[4];
        if (!krtex::source_rect(job.x0, job.y0, job.x1, job.y1, f.extent.width, f.extent.height, src)) {
            g_core.job_failed(job.handle, KILN_RENDER_TEXTURE_FORMAT, "the part of the picture asked for is empty at this size", ended);
            continue;
        }
        auto* g = static_cast<Gpu*>(t->gpu);
        if (g && (g->format != f.format || g->colorspace != f.colorspace)) {  // a new picture format: a new image
            retire_locked(g);
            t->gpu = g = nullptr;
        }
        if (!g) {
            g = make_gpu(fn, f.device, job.width, job.height, f.format, f.colorspace);
            if (!g) {
                g_core.job_failed(job.handle, KILN_RENDER_TEXTURE_GPU_MEMORY, "the texture's GPU image or its memory could not be made", ended);
                continue;
            }
            t->gpu = g;
        }
        if (job.pixels && g->readers) continue;  // a texture_read converts its buffer now: the next frame copies
        if (job.pixels && !g->mapped && !make_buffer(g)) {
            g_core.job_failed(job.handle, KILN_RENDER_TEXTURE_GPU_MEMORY, "the texture's read-back buffer could not be made", ended);
            continue;
        }
        VkCommandBuffer cb = f.commands;
        if (!swap_ready) {
            // the game's frame (whatever wrote it, earlier on this queue or behind the present's semaphores, whose wait
            // covers TRANSFER: vk.cpp) -> blit source
            image_barrier(fn, cb, f.image, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                          VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                          VK_ACCESS_TRANSFER_READ_BIT);
            swap_ready = true;
        }
        // earlier frames sampled or wrote it (same queue, earlier submissions) -> this blit writes it
        image_barrier(fn, cb, g->image, g->layout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                      VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                      VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        VkImageBlit blit{};
        blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        blit.srcOffsets[0] = {src[0], src[1], 0};
        blit.srcOffsets[1] = {src[2], src[3], 1};
        blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        blit.dstOffsets[1] = {static_cast<int32_t>(g->width), static_cast<int32_t>(g->height), 1};
        fn->vkCmdBlitImage(cb, f.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, filter);
        if (job.pixels) {
            image_barrier(fn, cb, g->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                          VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
            VkBufferImageCopy copy{};
            copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            copy.imageExtent = {g->width, g->height, 1};
            fn->vkCmdCopyImageToBuffer(cb, g->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g->buffer, 1, &copy);
            VkBufferMemoryBarrier bb{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
            bb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            bb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
            bb.srcQueueFamilyIndex = bb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            bb.buffer = g->buffer;
            bb.size = VK_WHOLE_SIZE;
            fn->vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, nullptr, 1, &bb, 0, nullptr);
            image_barrier(fn, cb, g->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                          VK_PIPELINE_STAGE_TRANSFER_BIT, 0, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
            g->buffer_before = g->buffer_write;
            g->buffer_write = f.serial;
        } else {
            image_barrier(fn, cb, g->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                          VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                          VK_ACCESS_SHADER_READ_BIT);
        }
        g->recorded = g->last = f.serial;
        if (!g->ext) g->ext = register_locked(g);
        g_core.recorded(job.handle, f.serial, f.presents, now, g_backend.format, g_backend.colorspace, f.covered, job.pixels);
        any = true;
    }
    if (swap_ready)  // back for the overlay's render pass (initial layout PRESENT_SRC) and the present
        image_barrier(fn, f.commands, f.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                      VK_PIPELINE_STAGE_TRANSFER_BIT, 0, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                      VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    retired_locked(ended);
    sync_demand_locked();
    return any;
}

void frame_end(uint64_t serial, bool submitted) {
    std::lock_guard lk(g_rt_mu);
    g_core.each_live([&](krtex::Texture& t) {
        auto* g = static_cast<Gpu*>(t.gpu);
        if (!g || g->recorded != serial) return;
        g->recorded = 0;
        if (submitted) g->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        else if (g->buffer_write == serial) g->buffer_write = g->buffer_before;  // the copy never ran: the older pixels stay
    });
    g_core.frame_end(serial, submitted, now_ms());
    sync_demand_locked();
}

void device_gone(VkDevice device) {
    std::unique_lock lk(g_rt_mu);
    std::vector<krtex::Retired> ended;
    g_core.end_gpu([&](void* g) { return static_cast<Gpu*>(g)->device == device; }, "the game's Vulkan device went away", ended);
    retired_locked(ended);
    // a texture_read converting one of its buffers finishes first (bounded: one picture's conversion)
    g_readers_done.wait(lk, [&] {
        return std::none_of(g_retired.begin(), g_retired.end(), [&](const Gpu* g) { return g->device == device && g->readers; });
    });
    // the device is idle: what was made on it goes now
    std::erase_if(g_retired, [&](Gpu* g) {
        if (g->device != device) return false;
        destroy(g);
        return true;
    });
    if (auto it = g_fns.find(device); it != g_fns.end()) {
        delete it->second;
        g_fns.erase(it);
    }
    sync_demand_locked();
}

void after_present() {
    if (g_has_retired.load(std::memory_order_relaxed)) {
        std::lock_guard lk(g_rt_mu);
        collect_locked();
        sync_demand_locked();
    }
    if (g_cap_dirty.exchange(false, std::memory_order_acq_rel)) report_capability();
}

bool texture_sample(KilnHandle image, uint64_t* tex_id) {
    std::lock_guard lk(g_rt_mu);
    krtex::Texture* t = g_core.by_image(image);
    if (!t || t->state != KILN_RENDER_TEXTURE_READY || !t->gpu) return false;
    auto* g = static_cast<Gpu*>(t->gpu);
    if (!g->ext || !kui::vk::external_sample(g->ext, tex_id)) return false;
    if (tex_id) ImGui_ImplVulkan_KilnSetTextureOutputMode(reinterpret_cast<VkDescriptorSet>(*tex_id),
                                                      kui::color::output_mode(g->format, g->colorspace));
    return true;
}

void ready(const KilnApi* api, KilnOwner owner) {
    if (!api || !api->service) return;
    const auto* caps = static_cast<const KilnCapsApi*>(api->service(KilnStr{KILN_CAPS_SERVICE, sizeof(KILN_CAPS_SERVICE) - 1}, 1));
    {
        std::lock_guard lk(g_rt_mu);
        g_api = api;
        g_owner = owner;
        g_backend.client = !(api->size >= offsetof(KilnApi, side) + sizeof(api->side) && api->side) || api->side() == KILN_SIDE_CLIENT;
    }
    {
        std::lock_guard cap(g_cap_mu);
        g_caps = caps && caps->header.size >= offsetof(KilnCapsApi, report) + sizeof(caps->report) ? caps : nullptr;
    }
    const auto* hooks = static_cast<const KilnHooksApi*>(api->service(KilnStr{KILN_HOOKS_SERVICE, sizeof(KILN_HOOKS_SERVICE) - 1}, 2));
    KilnHandle h = 0;
    if (hooks && hooks->header.size >= offsetof(KilnHooksApi, subscribe_owner_retiring) + sizeof(hooks->subscribe_owner_retiring) &&
        hooks->subscribe_owner_retiring)
        hooks->subscribe_owner_retiring(owner, &owner_retiring, nullptr, &h);
    if (api->size >= offsetof(KilnApi, subscribe_world) + sizeof(api->subscribe_world) && api->subscribe_world)
        api->subscribe_world(owner, &world_event, nullptr, &h);
    // the swapchains the game makes from now on can be read (kiln.screen asks the same; the surface decides: vk.cpp)
    kui::vk_add_swapchain_usage(VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    kui::vk::set_overlay_listener(&on_overlay_changed);
    report_capability();
}

KilnResult KILN_CALL create(KilnOwner owner, uint32_t width, uint32_t height, KilnHandle* out) {
    if (out) *out = 0;
    if (!out) return KILN_ERR_INVALID_ARGUMENT;
    if (width < 1 || height < 1 || width > krtex::kMaxSide || height > krtex::kMaxSide) return KILN_ERR_INVALID_ARGUMENT;
    const uint32_t session = client_session();
    std::lock_guard lk(g_rt_mu);
    if (g_gone_owners.count(owner)) return KILN_ERR_REVOKED;
    refresh_overlay_locked();
    const KilnHandle handle = kui::next_handle();
    const KilnResult rc = g_core.create(handle, owner, width, height, session, g_backend,
                                        [&](uint32_t w, uint32_t h) { return kui::image_create_texture(owner, w, h); });
    if (rc == KILN_OK) *out = handle;
    sync_demand_locked();
    return rc;
}
KilnResult KILN_CALL capture(KilnHandle texture, const KilnRenderCapture* request) {
    std::lock_guard lk(g_rt_mu);
    refresh_overlay_locked();
    const KilnResult rc = g_core.capture(texture, request, now_ms(), g_backend);
    sync_demand_locked();
    return rc;
}
KilnResult KILN_CALL info(KilnHandle texture, KilnRenderTextureInfo* out) {
    std::lock_guard lk(g_rt_mu);
    return g_core.info(texture, out, [](const krtex::Texture& t) {
        const auto* g = static_cast<const Gpu*>(t.gpu);
        return g && g->mapped && g->buffer_write == t.pixels_serial && kui::vk::use_done(t.pixels_serial);
    });
}
KilnResult KILN_CALL image(KilnHandle texture, KilnHandle* out) {
    if (!out) return KILN_ERR_INVALID_ARGUMENT;
    *out = 0;
    std::lock_guard lk(g_rt_mu);
    const krtex::Texture* t = g_core.find(texture);
    if (!t) return KILN_ERR_NOT_FOUND;
    *out = t->live() ? t->image : 0;
    return KILN_OK;
}
KilnResult KILN_CALL read(KilnHandle texture, uint8_t* rgba, size_t capacity, size_t* bytes) {
    if (bytes) *bytes = 0;
    std::unique_lock lk(g_rt_mu);
    const krtex::Texture* t = g_core.find(texture);
    if (!t) return KILN_ERR_NOT_FOUND;
    auto* g = static_cast<Gpu*>(t->gpu);
    if (!t->live() || !t->pixels_serial || !g || !g->mapped || g->buffer_write != t->pixels_serial ||
        !kui::vk::use_done(t->pixels_serial) || g->format != t->format)
        return KILN_ERR_UNAVAILABLE;
    const size_t need = size_t{t->width} * t->height * 4;
    if (bytes) *bytes = need;
    if (!rgba || capacity < need) return KILN_ERR_BUFFER_TOO_SMALL;
    // the conversion runs without g_rt_mu: the overlay's frame (present thread) never waits for it. readers keeps the
    // buffer alive (collect_locked, device_gone) and keeps new copies out of it (record) until it is done.
    ++g->readers;
    const Gpu snap = *g;
    lk.unlock();
    if (!snap.coherent) {
        VkMappedMemoryRange range{VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE};
        range.memory = snap.buffer_memory;
        range.size = VK_WHOLE_SIZE;
        snap.fn->vkInvalidateMappedMemoryRanges(snap.device, 1, &range);
    }
    const size_t pitch = size_t{snap.width} * krtex::bytes_per_pixel(snap.format);
    const bool ok = krtex::to_rgba8(snap.format, snap.colorspace, static_cast<const uint8_t*>(snap.mapped), pitch, snap.width,
                                    snap.height, rgba);
    lk.lock();
    if (--g->readers == 0) g_readers_done.notify_all();
    return ok ? KILN_OK : KILN_ERR_UNAVAILABLE;
}
KilnResult KILN_CALL release(KilnHandle texture) {
    std::lock_guard lk(g_rt_mu);
    std::vector<krtex::Retired> ended;
    const KilnResult rc = g_core.release(texture, ended);
    retired_locked(ended);
    sync_demand_locked();
    return rc;
}
KilnResult KILN_CALL clear(KilnOwner owner) {
    std::lock_guard lk(g_rt_mu);
    std::vector<krtex::Retired> ended;
    g_core.end_owner(owner, KILN_RENDER_TEXTURE_RELEASED, true, ended);
    retired_locked(ended);
    sync_demand_locked();
    return KILN_OK;
}
KilnResult KILN_CALL status(KilnRenderTextureStatus* out) {
    std::lock_guard lk(g_rt_mu);
    refresh_overlay_locked();
    return g_core.status(out, g_backend, g_bytes.load(std::memory_order_relaxed));
}

}  // namespace kui::rtex
