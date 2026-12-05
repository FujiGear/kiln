// SPDX-License-Identifier: MIT
// Private ImGui Vulkan preflight hook. No Vulkan types here: kiln_imconfig.h is read before Vulkan's headers.
#pragma once
#include <cstdint>

namespace kui::vkmem {
inline bool (*check_budget)(uint64_t bytes, uint32_t memory_type) = nullptr;
inline bool allow(uint64_t bytes, uint32_t memory_type) { return !check_budget || check_budget(bytes, memory_type); }
template<class Result> inline void stop_on_error(Result result) {
    if (static_cast<int32_t>(result) < 0) throw result;
}
}

// Used only in the Vulkan backend, where check_vk_result and VkResult are already defined. Kiln's result callback
// turns drawing off and throws the result to its draw boundary, before a partial resource can be used.
#define IMGUI_IMPL_VULKAN_MEMORY_CHECK(bytes, memory_type) \
    do { if (!::kui::vkmem::allow(bytes, memory_type)) check_vk_result(VK_ERROR_OUT_OF_DEVICE_MEMORY); } while (0)
