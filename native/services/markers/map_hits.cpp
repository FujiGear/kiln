// SPDX-License-Identifier: MIT
// kiln.markers.map v1: the rows on the map at the last client step (map_hits.h).
#include "map_hits.h"

#include <algorithm>
#include <cstring>

namespace kmk {

void MapHits::publish(std::vector<MapHit> rows, uint64_t step) {
    if (rows.size() > KILN_MARKERS_MAP_ROWS_MAX) rows.resize(KILN_MARKERS_MAP_ROWS_MAX);
    auto l = std::make_shared<List>();
    l->rows = std::move(rows);
    std::lock_guard lk(mu_);
    list_ = std::move(l);
    step_ = step;
}

void MapHits::clear() {
    std::lock_guard lk(mu_);
    list_.reset();
}

KilnResult MapHits::copy(KilnMarkerMapRow* rows, uint32_t capacity, uint32_t* count, uint64_t* step) const {
    if (!count || (capacity && (!rows || rows[0].size < sizeof(KilnMarkerMapRow)))) return KILN_ERR_INVALID_ARGUMENT;
    std::shared_ptr<const List> l;
    uint64_t at = 0;
    {
        std::lock_guard lk(mu_);
        l = list_;
        at = step_;
    }
    *count = l ? static_cast<uint32_t>(l->rows.size()) : 0;
    if (step) *step = l ? at : 0;
    if (!l || !capacity) return KILN_OK;
    const uint32_t stride = rows[0].size;
    auto* base = reinterpret_cast<uint8_t*>(rows);
    const uint32_t n = std::min<uint32_t>(capacity, *count);
    for (uint32_t i = 0; i < n; ++i) {
        const MapHit& h = l->rows[i];
        KilnMarkerMapRow r{};
        r.size = stride;
        r.source = h.source;
        r.icon_type = h.icon;
        r.position = KilnVec3{h.x, h.y, h.z};
        std::memcpy(r.owner, h.owner.data(), std::min<size_t>(h.owner.size(), sizeof r.owner - 1));
        std::memcpy(r.key, h.key.data(), std::min<size_t>(h.key.size(), sizeof r.key - 1));
        std::memcpy(base + static_cast<size_t>(i) * stride, &r, sizeof r);  // the caller's tail stays
    }
    return KILN_OK;
}

MapHits& map_hits() {
    static MapHits* h = new MapHits;  // never destroyed: readers may copy while the process ends
    return *h;
}

}  // namespace kmk
