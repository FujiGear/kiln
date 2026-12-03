// SPDX-License-Identifier: MIT
// kiln.render v6's render textures (render_texture.cpp, 0.2.0-dev.32.14): the overlay frame's calls (vk.cpp).
#pragma once
#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif
#include <vulkan/vulkan.h>
#include "render_texture.h"

namespace kui::rtex {

// The overlay's frame as vk.cpp records it (the present thread, g_mu held).
struct Frame {
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    PFN_vkGetInstanceProcAddr gipa = nullptr;  // the real ones
    PFN_vkGetDeviceProcAddr gdpa = nullptr;
    VkCommandBuffer commands = VK_NULL_HANDLE;  // begun, before the overlay's render pass
    VkImage image = VK_NULL_HANDLE;             // the swapchain image presented, in PRESENT_SRC_KHR
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkColorSpaceKHR colorspace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    VkExtent2D extent{};
    VkImageUsageFlags usage = 0;
    uint64_t serial = 0;  // the overlay frame's serial (vk_external.h begin_frame)
    uint64_t presents = 0;
    bool covered = false;  // a pre-overlay subscriber (kiln.screen) drew over the picture this frame
};

// Each overlay frame on the present thread (g_mu held), before the external textures are prepared (f.commands not set
// yet): what the picture allows (capability, refusals), textures of another device end, dropped ones register again.
void frame_begin(const Frame& f);
// Records this frame's due captures into f.commands, before the overlay's render pass; true when it recorded any (the
// submit then waits for the game's semaphores at TRANSFER too, and the swapchain image is back in PRESENT_SRC_KHR).
bool record(const Frame& f);
// The overlay frame `serial` was submitted (or not: nothing recorded in it ran).
void frame_end(uint64_t serial, bool submitted);
// The device goes away (vk.cpp hk_destroy_device, idle, g_mu held): every texture on it ends, its images are destroyed.
void device_gone(VkDevice device);

}  // namespace kui::rtex
