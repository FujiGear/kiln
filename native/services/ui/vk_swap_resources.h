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
    s.pending_fences = 0;
}

// A reset fence is not pending until the submit succeeds. The image list is capped at 16.
template<class Swap> std::vector<VkFence> pending(const Swap& s) {
    std::vector<VkFence> fences;
    for (size_t i = 0; i < s.fences.size(); ++i)
        if ((s.pending_fences & (1u << i)) && s.fences[i]) fences.push_back(s.fences[i]);
    return fences;
}

// False means keep these overlay objects until device teardown; actual swapchain destroy checks image uses separately.
template<class Device, class Swap, class Registry>
bool destroy_resources(Device& d, Swap& s, Registry& external, bool failed, bool device_teardown = false,
                       void (*failed_wait)(VkResult) = nullptr) {
    // Creating an oldSwapchain replacement does NOT certify the old submissions are finished. After failure,
    // keep overlay handles until device teardown; don't retry or reclaim resources here.
    if (s.submitted && failed && !device_teardown) return false;
    if (!s.ready && !s.pass && s.views.empty() && s.commands.empty()) return true;
    if (s.submitted && !failed && !device_teardown) {
        const VkResult result = external.wait_fences(d.device, pending(s), d.fn.vkWaitForFences);
        if (result != VK_SUCCESS) {
            if (failed_wait) failed_wait(result);
            return false;
        }
    } else for (auto f : s.fences) if (f) external.fence_waited(f);
    for (auto f : s.framebuffers) if (f) d.fn.vkDestroyFramebuffer(d.device, f, nullptr);
    for (auto v : s.views) if (v) d.fn.vkDestroyImageView(d.device, v, nullptr);
    for (auto f : s.fences) if (f) d.fn.vkDestroyFence(d.device, f, nullptr);
    for (auto x : s.done) if (x) d.fn.vkDestroySemaphore(d.device, x, nullptr);
    if (!s.commands.empty() && d.pool) d.fn.vkFreeCommandBuffers(d.device, d.pool, static_cast<uint32_t>(s.commands.size()), s.commands.data());
    // The backend still owns its pipeline's render pass, including when swapchain resources are retired.
    if (s.pass && s.pass != d.imgui_pass) d.fn.vkDestroyRenderPass(d.device, s.pass, nullptr);
    clear_resources(s);
    return true;
}
} // namespace kui::vkswap
