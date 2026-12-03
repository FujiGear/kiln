// SPDX-License-Identifier: MIT
#pragma once
#include "include/kiln_engine_layout.h"
#include <filesystem>
namespace kiln::engine {
// Cheap validate.py witnesses on a read-only exe file: PE identity, section
// extents, .pdata entries, tracker guard, registry extent and vtable first
// slots. Throws a readable reason. No scans/disassembly or execution.
void validate_profile_image(const Profile& profile, const std::filesystem::path& executable);
} // namespace kiln::engine
