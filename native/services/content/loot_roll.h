// SPDX-License-Identifier: MIT
// kiln.loot inside kiln-content.dll, initialized from kiln_plugin_main before the game's entry point.
#pragma once
#include "kiln_api.h"

namespace kiln::loot {
void main(const KilnApi* api, KilnOwner owner);
}  // namespace kiln::loot
