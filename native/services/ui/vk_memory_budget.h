// SPDX-License-Identifier: MIT
// Overlay-only memory-budget reads; no change to the game's device or enabled extensions.
#pragma once
#include <algorithm>
#include <vulkan/vulkan.h>

namespace kui::vkmem {
inline VkDeviceSize local_size(const VkPhysicalDeviceMemoryProperties& p) {
    VkDeviceSize total = 0;
    for (uint32_t i = 0; i < p.memoryHeapCount; ++i)
        if (p.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) total += p.memoryHeaps[i].size;
    return total;
}
// Refuse only if no local heap has room. Usage can exceed a shrinking budget: subtract without wrapping.
inline VkDeviceSize headroom(const VkPhysicalDeviceMemoryProperties& p, const VkPhysicalDeviceMemoryBudgetPropertiesEXT& b) {
    VkDeviceSize available = 0;
    for (uint32_t i = 0; i < p.memoryHeapCount; ++i)
        if (p.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
            available = std::max(available, b.heapBudget[i] > b.heapUsage[i] ? b.heapBudget[i] - b.heapUsage[i] : VkDeviceSize{0});
    return available;
}
}
