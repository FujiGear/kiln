// SPDX-License-Identifier: MIT
// Historical fake-world layout, explicitly test-only. Production starts unresolved and reads kiln.types in on_ready.
#pragma once
#include "../transform_layout.h"
inline void transform_fixture() {
    kw::g_transform_source = kw::TransformSource{{0, 8, 16}, 24, 40};
    kw::g_teleport_source = kw::g_transform_source;
}
