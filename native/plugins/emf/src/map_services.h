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

// The service copies a single snapshot at the caller's stride. A fixed service-sized buffer avoids a count/copy race.
inline bool game_rows(std::vector<KilnMarkerGameRowDetail>* out) {
    out->clear();
    if (!g_api || !g_api->service || !g_api->world || !g_api->world(KILN_WORLD_CLIENT) || g_side == KILN_SIDE_SERVER) return false;
    const auto* api = static_cast<const KilnMarkersMapApi*>(g_api->service(kstr(KILN_MARKERS_MAP_SERVICE), 1));
    if (!api || api->header.size < offsetof(KilnMarkersMapApi, game_rows_detail) + sizeof(api->game_rows_detail) || !api->game_rows_detail)
        return false;
    out->resize(KILN_MARKERS_MAP_ROWS_MAX);
    for (auto& row : *out) row.size = sizeof row;
    uint32_t count = 0;
    if (api->game_rows_detail(out->data(), static_cast<uint32_t>(out->size()), &count, nullptr) != KILN_OK) {
        out->clear();
        return false;
    }
    out->resize(std::min<size_t>(out->size(), count));
    return true;
}
}  // namespace kemf::map_services
