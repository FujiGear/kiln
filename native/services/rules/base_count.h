// SPDX-License-Identifier: MIT
// kiln.rules.base_count (native/core/abi/services/kiln_base_count.h), published by kiln-rules.dll: rules.cpp calls these.
#pragma once
#include "kiln_api.h"

namespace kiln_rules_base_count {
// From kiln_plugin_main: reads the build's names, subscribes to the world and the server Pre, publishes the table.
KilnResult publish(const KilnApi* api, KilnOwner owner);
}  // namespace kiln_rules_base_count
