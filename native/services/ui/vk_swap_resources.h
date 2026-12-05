// SPDX-License-Identifier: MIT
// Private swap-resource teardown, shared with the fake-driver host test. Callers hold vk.cpp's g_mu.
#pragma once
#include <vector>
#include <vulkan/vulkan.h>

namespace kui::vkswap {
template<class Swap> void clear_resources(Swap& s) {
    s.framebuffers.clear();
    s.views.clear();
    s.fences.clear();
    s.done.clear();
    s.commands.clear();
    s.images.clear();
    s.pass = VK_NULL_HANDLE;
    s.ready = false;
    s.submitted = false;
}

// False means the caller must retain ownership until the game's device teardown, without querying or waiting.
template<class Device, class Swap, class Registry>
bool destroy_resources(Device& d, Swap& s, Registry& external, bool failed, bool device_teardown = false,
                       void (*failed_wait)(VkResult) = nullptr) {
    // Creating an oldSwapchain replacement does NOT certify the old submissions are finished. After failure we
    // cannot wait, so even a swapchain destroy retains its overlay handles until valid game device teardown.
    if (s.submitted && failed && !device_teardown) return false;
    if (!s.ready && !s.pass && s.views.empty() && s.commands.empty()) return true;
    std::vector<VkFence> fences;
    for (auto f : s.fences)
        if (f) fences.push_back(f);
    if (s.submitted && !failed && !device_teardown) {
        const VkResult result = external.wait_fences(d.device, fences, d.fn.vkWaitForFences);
        if (result != VK_SUCCESS) {
            if (failed_wait) failed_wait(result);
            return false;
        }
    } else for (auto f : fences) external.fence_waited(f);
    for (auto f : s.framebuffers) if (f) d.fn.vkDestroyFramebuffer(d.device, f, nullptr);
    for (auto v : s.views) if (v) d.fn.vkDestroyImageView(d.device, v, nullptr);
    for (auto f : fences) d.fn.vkDestroyFence(d.device, f, nullptr);
    for (auto x : s.done) if (x) d.fn.vkDestroySemaphore(d.device, x, nullptr);
    if (!s.commands.empty() && d.pool) d.fn.vkFreeCommandBuffers(d.device, d.pool, static_cast<uint32_t>(s.commands.size()), s.commands.data());
    // The backend still owns its pipeline's render pass, including when swapchain resources are retired.
    if (s.pass && s.pass != d.imgui_pass) d.fn.vkDestroyRenderPass(d.device, s.pass, nullptr);
    clear_resources(s);
    return true;
}
} // namespace kui::vkswap
