// SPDX-License-Identifier: MIT
// Host tests of kiln.preview's glue (character_preview_test.cpp, character_preview_backend_test.cpp): kui::vk's bridge
// (vk_external.h's declarations) over the REAL registry with a fake overlay device, an overlay state the test sets, and
// one overlay present as vk.cpp makes it (collect, prepare, a frame that samples, its submit with a fence). No GPU.
#pragma once
#include <cstdio>
#include <set>
#include "../vk_external.h"

namespace fakevk {
inline kui::vkext::Registry registry;
inline uint32_t overlay = 0;  // overlay_vk_state
inline char overlay_why[160] = "";
inline void (*listener)() = nullptr;
inline std::set<uint64_t> signalled;  // fences whose work completed
inline uint64_t next_fence = 0xFE000;

inline VkResult VKAPI_CALL fence_status(VkDevice, VkFence f) {
    return signalled.count(reinterpret_cast<uint64_t>(f)) ? VK_SUCCESS : VK_NOT_READY;
}

struct Ops final : kui::vkext::Ops {
    VkDevice dev = reinterpret_cast<VkDevice>(uintptr_t{0xDE});
    uint64_t next = 0x500;
    std::set<uint64_t> views, sets;
    std::vector<VkImageViewCreateInfo> made;
    VkDevice device() const override { return dev; }
    bool create_view(const VkImageViewCreateInfo& info, VkImageView* out) override {
        made.push_back(info);
        *out = reinterpret_cast<VkImageView>(++next);
        views.insert(next);
        return true;
    }
    void destroy_view(VkImageView v) override { views.erase(reinterpret_cast<uint64_t>(v)); }
    uint64_t add_texture(VkImageView, VkImageLayout) override { sets.insert(++next); return next; }
    void remove_texture(uint64_t set) override { sets.erase(set); }
};
inline Ops ops;

// One overlay present: what vk.cpp's draw does around the managed callbacks (`draw` runs inside the frame). complete:
// the GPU finished it at once (its fence signalled); else it stays in flight until signal(fence).
template <class Draw> uint64_t present(Draw draw, bool complete = true) {
    registry.collect(ops);
    registry.prepare(ops);
    registry.begin_frame(ops.dev);
    draw();
    const uint64_t fence = ++next_fence;
    const bool sampled = registry.sampled();
    if (sampled) registry.submitted(ops.dev, reinterpret_cast<VkFence>(fence), &fence_status);
    registry.end_frame(false);
    if (complete) signalled.insert(fence);
    return sampled ? fence : 0;
}
inline uint64_t present() { return present([] {}); }
}  // namespace fakevk

namespace kui::vk {
inline ExternalTexture add_external(kui::vkext::Desc d) { return fakevk::registry.add(d); }
ExternalTexture register_external_image(VkImage image, VkImageView view, VkFormat format, VkExtent2D extent, VkImageLayout expected,
                                        VkDevice device) {
    kui::vkext::Desc d;
    d.device = device; d.image = image; d.view = view; d.format = format; d.extent = extent; d.layout = expected;
    return add_external(d);
}
ExternalTexture register_external_image(VkImage image, const VkImageViewCreateInfo& view, VkFormat format, VkExtent2D extent,
                                        VkImageLayout expected, VkDevice device, bool counted) {
    kui::vkext::Desc d;
    d.device = device; d.image = image; d.view_info = view; d.format = format; d.extent = extent; d.layout = expected;
    d.counted = counted;
    return add_external(d);
}
void release_external(ExternalTexture id) { fakevk::registry.release(id); }
uint64_t last_use(ExternalTexture id) { return fakevk::registry.last_use(id); }
bool use_done(uint64_t marker) { return fakevk::registry.done(marker); }
bool external_idle(ExternalTexture id) { return fakevk::registry.idle(id); }
bool external_gone(ExternalTexture id) { return fakevk::registry.gone(id); }
vkext::State external_state(ExternalTexture id, char (*why)[112]) { return fakevk::registry.state(id, why); }
bool external_sample(ExternalTexture id, uint64_t* tex_id) { return fakevk::registry.sample(id, tex_id); }
uint64_t external_generation() { return fakevk::registry.generation(); }
uint32_t overlay_vk_state(char (*why)[160]) {
    if (why) std::snprintf(*why, sizeof *why, "%s", fakevk::overlay_why);
    return fakevk::overlay;
}
VkDevice overlay_device() { return fakevk::overlay == 1 ? fakevk::ops.dev : VK_NULL_HANDLE; }
void set_overlay_listener(void (*fn)()) { fakevk::listener = fn; }
}  // namespace kui::vk
