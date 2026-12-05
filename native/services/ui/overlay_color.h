// SPDX-License-Identifier: MIT
#pragma once
#include <vulkan/vulkan.h>

namespace kui::color {
// Fragment specialization constant 0 in shaders/overlay.frag. SDR keeps ImGui's original shader.
inline uint32_t output_mode(VkFormat format, VkColorSpaceKHR space) {
    if (space == VK_COLOR_SPACE_HDR10_ST2084_EXT) return 1;
    if (space == VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT &&
        (format == VK_FORMAT_R16G16B16A16_SFLOAT || format == VK_FORMAT_R32G32B32A32_SFLOAT)) return 2;
    return 0;
}
}  // namespace kui::color
