// SPDX-License-Identifier: MIT
// Existing native map surfaces, shared by EMF's map queries and marker-type history. No engine layouts here.
#pragma once
#include <algorithm>
#include <vector>

#include "emf_internal.h"
#include "services/kiln_map.h"
#include "services/kiln_markers_map.h"

namespace kemf::map_services {
inline const KilnMapApi* map() {
    if (!g_api || !g_api->service || g_side == KILN_SIDE_SERVER) return nullptr;
    return static_cast<const KilnMapApi*>(g_api->service(kstr(KILN_MAP_SERVICE), 1));
}

// Size to the current snapshot (usually empty or a few rows). If it grows between count and copy,
// retry at the service's storage limit so the result still comes from one complete snapshot.
inline bool game_rows(std::vector<KilnMarkerGameRowDetail>* out) {
    out->clear();
    if (!g_api || !g_api->service || !g_api->world || !g_api->world(KILN_WORLD_CLIENT) || g_side == KILN_SIDE_SERVER) return false;
    const auto* api = static_cast<const KilnMarkersMapApi*>(g_api->service(kstr(KILN_MARKERS_MAP_SERVICE), 1));
    if (!api || api->header.size < offsetof(KilnMarkersMapApi, game_rows_detail) + sizeof(api->game_rows_detail) || !api->game_rows_detail)
        return false;
    uint32_t count = 0;
    if (api->game_rows_detail(nullptr, 0, &count, nullptr) != KILN_OK) return false;
    uint32_t cap = std::min(count, KILN_MARKERS_MAP_ROWS_MAX);
    while (cap) {
        out->resize(cap);
        for (auto& row : *out) row.size = sizeof row;
        if (api->game_rows_detail(out->data(), cap, &count, nullptr) != KILN_OK) { out->clear(); return false; }
        if (count <= cap || cap == KILN_MARKERS_MAP_ROWS_MAX) { out->resize(std::min(cap, count)); break; }
        cap = KILN_MARKERS_MAP_ROWS_MAX;
    }
    return true;
}
}  // namespace kemf::map_services
