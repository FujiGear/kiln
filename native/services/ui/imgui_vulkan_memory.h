// SPDX-License-Identifier: MIT
// Private ImGui Vulkan preflight hook. No Vulkan types here: kiln_imconfig.h is read before Vulkan's headers.
#pragma once
#include <cstdint>

namespace kui::vkmem {
inline bool (*check_budget)(uint64_t bytes) = nullptr;
inline bool allow(uint64_t bytes) { return !check_budget || check_budget(bytes); }
template<class Result> inline void stop_on_error(Result result) {
    if (static_cast<int32_t>(result) < 0) throw result;
}
}

// Used only in the Vulkan backend, where check_vk_result and VkResult are already defined. Kiln's result callback
// turns drawing off and throws the result to its draw boundary, before a partial resource can be used.
#define IMGUI_IMPL_VULKAN_MEMORY_CHECK(bytes) \
    do { if (!::kui::vkmem::allow(bytes)) check_vk_result(VK_ERROR_OUT_OF_DEVICE_MEMORY); } while (0)
