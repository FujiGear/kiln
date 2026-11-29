// SPDX-License-Identifier: MIT
// gate: binder itemState inventoryState (the production Backend's entry points, gate_items_live.cpp)
#pragma once
#include "kiln_api.h"
#include "services/kiln_items.h"

namespace kiln::gate_items_live {
// on_ready: registers itemState and inventoryState with the Gate (table: kiln.items' own table)
void ready(const KilnApi* api, KilnOwner owner, const KilnItemsApi* table);
// the server world closed
void world_closed();
}  // namespace kiln::gate_items_live
