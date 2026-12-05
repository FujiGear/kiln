// SPDX-License-Identifier: MIT
// Overlay-only memory-budget reads; no change to the game's device or enabled extensions.
#pragma once
#include <cstdint>
#include <vulkan/vulkan.h>

namespace kui::vkmem {
inline VkDeviceSize local_size(const VkPhysicalDeviceMemoryProperties& p) {
    VkDeviceSize total = 0;
    for (uint32_t i = 0; i < p.memoryHeapCount; ++i)
        if (p.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) total += p.memoryHeaps[i].size;
    return total;
}
// Check the heap of the memory type the backend actually selected: on discrete GPUs staging/draw buffers normally
// use host memory, not VRAM. Unknown/zero budget data must fail open; the allocator remains authoritative.
inline VkDeviceSize headroom(const VkPhysicalDeviceMemoryProperties& p, const VkPhysicalDeviceMemoryBudgetPropertiesEXT& b,
                             uint32_t memory_type) {
    if (memory_type >= p.memoryTypeCount || memory_type >= VK_MAX_MEMORY_TYPES) return UINT64_MAX;
    const uint32_t heap = p.memoryTypes[memory_type].heapIndex;
    if (heap >= p.memoryHeapCount || heap >= VK_MAX_MEMORY_HEAPS || !b.heapBudget[heap]) return UINT64_MAX;
    return b.heapBudget[heap] > b.heapUsage[heap] ? b.heapBudget[heap] - b.heapUsage[heap] : VkDeviceSize{0};
}
}
