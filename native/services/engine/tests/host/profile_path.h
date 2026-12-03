// SPDX-License-Identifier: MIT
// Fake cores point at the repository's fixture catalog, never a game install.
#pragma once
#include "kiln_api.h"
#include "profile_image.h"
#include <cstring>
#include <filesystem>
inline KilnResult KILN_CALL kiln_test_profile_path(int32_t kind, char* buffer, size_t capacity, size_t* out_len) {
    if (kind != KILN_PATH_KILN && kind != KILN_PATH_GAME)
        return KILN_ERR_NOT_FOUND;
    auto root = std::filesystem::path(__FILE__).lexically_normal();
    for (int i = 0; i < 6; ++i)
        root = root.parent_path();
    if (kind == KILN_PATH_GAME) {
        if (!kiln_test_image_profile)
            return KILN_ERR_NOT_FOUND;
        root = kiln_test_image_directory(*kiln_test_image_profile);
    }
    const auto path = root.string();
    *out_len = path.size();
    if (capacity < path.size())
        return KILN_ERR_BUFFER_TOO_SMALL;
    std::memcpy(buffer, path.data(), path.size());
    return KILN_OK;
}
