// SPDX-License-Identifier: MIT
// kiln.items.client (since 0.2.0-dev.32.13; client_items.cpp, ABI native/core/abi/services/kiln_items_client.h): the
// client world's inventories read, and the local player's moves sent through the game client's UI dispatcher.
#pragma once
#include "kiln_api.h"

namespace kitems {

// Resolve (after kiln.items' own symbols: its reads), the client world's events (on_ready), the table (plugin main).
void client_items_resolve();
void client_items_register();
KilnResult client_items_publish(const KilnApi* api, KilnOwner owner);

}  // namespace kitems
