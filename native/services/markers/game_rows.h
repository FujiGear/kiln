// SPDX-License-Identifier: MIT
// kiln.markers.map v2 (abi/services/kiln_markers_map.h; lane gel-native-map, guided by Worst Map, GreeneyeDS,
// worst-map-mod-enshrouded, MIT): rules on the game's own rows of the map's normal list, applied after each client step
// before kiln.markers' own rows go in. Pure: the glue (surfaces.cpp) calls it under a fault guard on the game's list; the
// host test (tests/game_rows_test.cpp) on plain memory.
#ifndef KILN_MARKERS_GAME_ROWS_H
#define KILN_MARKERS_GAME_ROWS_H
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

#include "kiln_api.h"
#include "map_list.h"
#include "services/kiln_markers_map.h"

namespace kmk {

struct GameRule {
    uint32_t type = 0;
    uint32_t action = 0;  // KILN_MARKER_GAME_*
    uint32_t value = 0;   // RETYPE: the type; SHOW: the visibility
};

// The rules in force: for each type the newest rule of every owner, sorted by type (binary search).
struct RuleSet {
    std::vector<GameRule> rules;
    bool show = false;    // a SHOW rule is in force (the hidden markers are wanted)
    bool retype = false;  // a RETYPE rule is in force (applying twice would chain: the glue skips an unchanged list)
    const GameRule* find(uint32_t type) const;
};

// Checks one owner's rules (KilnMarkersMapApi.set_game_rules' INVALID_ARGUMENT and NOT_FOUND). known(type): the loaded
// icon catalog has it (null: no catalog loaded, any RETYPE target is taken).
KilnResult check_game_rules(const KilnMarkerGameRule* rules, uint32_t n, bool (*known)(uint32_t, void*), void* user);

// Every owner's rules; set and drop on any thread, the step reads an immutable snapshot.
class GameRules {
public:
    void set(KilnOwner owner, const KilnMarkerGameRule* rules, uint32_t n);  // checked before; n 0 drops
    void drop(KilnOwner owner);
    std::shared_ptr<const RuleSet> get() const;
    void clear();

private:
    struct Owned {
        KilnOwner owner;
        uint64_t order;  // set's order: the newest wins per type
        std::vector<GameRule> rules;
    };
    void publish_locked();
    mutable std::mutex mu_;
    std::vector<Owned> owned_;
    uint64_t next_ = 1;
    std::shared_ptr<const RuleSet> set_ = std::make_shared<RuleSet>();
};

// One game row as the game wrote it and what the rules did (KilnMarkerGameRow).
struct GameRowInfo {
    uint32_t type, shown_type, visibility, flags, loca_id;
    double x, y, z;
};

// The list's entries [0, game) are the game's, [game, total) kiln.markers' own (moved down with the kept rows). Applies
// `rules` to the game's rows: HIDE and a hidden row (visibility Hidden) no SHOW rule keeps are taken out, SHOW's rows
// get its visibility, RETYPE's their new type; the kept rows are compacted in their order. `tag`: the entry's loca id
// offset (markers/entry.tag). info (optional): one GameRowInfo per game row. Returns the new total; *kept the game's
// rows left.
uint64_t apply_game_rules(uint8_t* data, uint64_t game, uint64_t total, const MapLayout& l, uint32_t tag,
                          const RuleSet& rules, uint64_t* kept, std::vector<GameRowInfo>* info);

// The snapshot game_rows() copies out (any thread).
class GameRowsSnapshot {
public:
    void publish(std::vector<GameRowInfo> rows, uint64_t step);
    void clear();
    KilnResult copy(KilnMarkerGameRow* rows, uint32_t capacity, uint32_t* count, uint64_t* step) const;

private:
    struct List {
        std::vector<GameRowInfo> rows;
        uint64_t step = 0;
    };
    mutable std::mutex mu_;
    std::shared_ptr<const List> list_;
};

GameRules& game_rules();           // the process's (never destroyed)
GameRowsSnapshot& game_snapshot();  // the process's (never destroyed)

}  // namespace kmk
#endif
