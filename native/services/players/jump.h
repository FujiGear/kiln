// SPDX-License-Identifier: MIT
// kiln.jump inside kiln-players.dll: initialized beside the other players hooks in kiln_plugin_main.
#pragma once
#include "kiln_api.h"

namespace kiln::jump {
void main(const KilnApi* api, KilnOwner owner);
}  // namespace kiln::jump
