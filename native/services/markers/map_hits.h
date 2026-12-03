// SPDX-License-Identifier: MIT
// kiln.markers.map v1 (abi/services/kiln_markers_map.h; GitHub issue 154): the rows kiln.markers put on the game's map at
// the last client step, kept as one immutable list for any thread. surfaces.cpp publishes it at each client Post (the rows
// admitted to the MAP surface, at the positions it wrote) and clears it when the client world stops; markers.cpp's table
// copies it out. Pure: host-tested by tests/map_hits_test.cpp.
#ifndef KILN_MARKERS_MAP_HITS_H
#define KILN_MARKERS_MAP_HITS_H
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "kiln_api.h"
#include "services/kiln_markers.h"
#include "services/kiln_markers_map.h"

namespace kmk {

struct MapHit {
    uint32_t source = KILN_MARKER_LOCAL;
    uint32_t icon = 0;
    double x = 0, y = 0, z = 0;
    std::string owner, key;
};

class MapHits {
public:
    void publish(std::vector<MapHit> rows, uint64_t step);  // at most KILN_MARKERS_MAP_ROWS_MAX are kept
    // The published rows stay and only the step moves when same(rows) says they are the rows this step would publish:
    // a step whose map did not change copies nothing (up to the game list's room of rows at 60 Hz, ge-map-bits). False:
    // nothing published yet, or they differ (then publish).
    template <class Same>
    bool restep_if(Same&& same, uint64_t step) {
        std::lock_guard lk(mu_);
        if (!list_ || !same(static_cast<const std::vector<MapHit>&>(list_->rows))) return false;
        step_ = step;
        return true;
    }
    void clear();
    KilnResult copy(KilnMarkerMapRow* rows, uint32_t capacity, uint32_t* count, uint64_t* step) const;

private:
    struct List {
        std::vector<MapHit> rows;
    };
    mutable std::mutex mu_;
    std::shared_ptr<const List> list_;
    uint64_t step_ = 0;  // the client step the rows are of (mu_)
};

MapHits& map_hits();  // the process's list (never destroyed)

}  // namespace kmk
#endif
