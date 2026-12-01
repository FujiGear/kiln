// SPDX-License-Identifier: MIT
// kiln.stations' live crafting-stock overlay (0.2.0-dev.32.3, cstock-live step 1) in kiln-items.dll: basestock.cpp. Its
// Kiln-internal table is kiln.internal.basestock v1 (basestock_internal.h); its logic without game memory is
// basestock_logic.h (host test tests/basestock_test.cpp); evidence docs/re/stations.md section 16.1.
#pragma once
#include <cstdint>

#include "kiln_api.h"

namespace kitems {

// resolve(): the sigdb feature stations.stock_overlay and its layout (after stations_resolve).
void basestock_resolve();
// kiln_plugin_main: publishes kiln.internal.basestock (also where the overlay is off: status() says why).
KilnResult basestock_publish(const KilnApi* api, KilnOwner owner);
// on_ready: the client world's Pre and stop (a client process: a hosting player's own world follows the values too).
void basestock_register();
// The server world's Pre (tick thread): the overlay entries of that world, the hooks on demand, the entity cache.
void basestock_server_pre();
// The server world closed: its entries, cache and marks name nothing any more.
void basestock_server_closed();

}  // namespace kitems
