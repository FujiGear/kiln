// SPDX-License-Identifier: MIT
// gate: binder frame (kiln.world: the Gate's frame back-end and frame kind; component reads, tracked writes, CAS, programs and wraps are its engine side: gate_frame.h)
// The tracked writer's slots in one world (since 0.2.0-dev.32.11, lane world-writes-slots): its registration into the
// world laid it out by that world's type indices (layout.h, engine_slots); at its first update there every OTHER
// accessor the engine put in the iterator is checked against that layout before any write (writes.cpp, verify). An
// accessor names its component by the engine type index it holds (docs/re/world.md: planOtherAccessors appends
// typeinfo + 0xB2 per type), so a slot whose accessor holds another index, a name with no slot, or a component whose
// index changed since the layout refuses the writer with a reason that names the group, the component, its engine index
// and the slot. Header-only and engine-free but for its two readers, so the host tests check it over fakes.
#pragma once
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "layout.h"

namespace kw {

struct SlotWant {
    std::string name;   // as the writer lists it
    uint32_t hash = 0;  // the world's component-map key (write_hash)
};
struct WriterSlots {
    std::map<uint32_t, int32_t> slots;  // component hash -> iterator slot of its other_write accessor
    int32_t spawn_slot = -1;            // the other_read accessor of the generation component (-1: none)
    int32_t registry_slot = -1;         // the optional singleton (-1: not listed)
};
// held(accessor, &index): the engine type index an accessor holds (a guarded read in the game). now(hash, &index): that
// component's index in the world's component map now.
using HeldIndexFn = std::function<bool(uint64_t accessor, uint16_t* index)>;
using MapIndexFn = std::function<bool(uint32_t hash, uint16_t* index)>;

inline std::string slot_text(const char* format, ...) {
    char buffer[400];
    va_list args;
    va_start(args, format);
    const int n = std::vsnprintf(buffer, sizeof buffer, format, args);
    va_end(args);
    return n <= 0 ? std::string() : std::string(buffer, static_cast<size_t>(n) < sizeof buffer ? static_cast<size_t>(n) : sizeof buffer - 1);
}

// `iter`: the update's iterator, `qwords` of it filled by IterBegin. `writes`: the components the writer must have in
// other_write; `spawn` (null: none) its other_read; `registry` (empty: none) its optional singleton.
inline bool check_writer_slots(const WorldSlots& map, const std::vector<SlotWant>& writes, const SlotWant* spawn,
                               const std::string& registry, const uint64_t* iter, uint32_t qwords, const HeldIndexFn& held,
                               const MapIndexFn& now, WriterSlots& out, std::string& why) {
    out = WriterSlots{};
    const uint32_t limit = std::min(qwords, map.iter_qwords);
    // Every OTHER accessor of the layout first: one that is not what the layout says means the layout is not the engine's.
    for (const SlotEntry& e : map.entries) {
        if (e.list != L_OREAD && e.list != L_OWRITE) continue;
        const char* group = kListName[e.list];
        uint16_t index = 0, holds = 0;
        if (!now(e.key, &index)) {
            why = slot_text("%s: the world's component map has no '%s' now (engine index #%u when the program was laid out; missing)",
                            group, e.name.c_str(), e.index);
            return false;
        }
        if (index != e.index) {
            why = slot_text("%s: '%s' is engine index #%u now, #%u when the program was laid out (mismatched)", group,
                            e.name.c_str(), index, e.index);
            return false;
        }
        if (e.slot < 1 || static_cast<uint32_t>(e.slot) >= limit || !iter[e.slot]) {
            why = slot_text("%s: '%s' (engine index #%u) has no accessor at iterator slot %d of %u (missing)", group,
                            e.name.c_str(), e.index, e.slot, limit);
            return false;
        }
        if (!held(iter[e.slot], &holds)) {
            why = slot_text("%s: the accessor at iterator slot %d for '%s' (engine index #%u) cannot be read", group, e.slot,
                            e.name.c_str(), e.index);
            return false;
        }
        if (holds != e.index) {
            why = slot_text("%s: the accessor at iterator slot %d holds engine index #%u, but '%s' is #%u (mismatched)", group,
                            e.slot, holds, e.name.c_str(), e.index);
            return false;
        }
    }
    // Then what the writer needs: each name once in its group.
    auto find = [&](int list, const std::string& name, int32_t* slot) {
        int count = 0;
        for (const SlotEntry& e : map.entries)
            if (e.list == list && e.name == name) *slot = e.slot, ++count;
        if (count == 1) return true;
        why = count == 0 ? slot_text("%s: '%s' has no slot in this world's layout (missing)", kListName[list], name.c_str())
                         : slot_text("%s: '%s' has %d slots in this world's layout (ambiguous)", kListName[list], name.c_str(), count);
        return false;
    };
    for (const SlotWant& w : writes) {
        int32_t slot = -1;
        if (!find(L_OWRITE, w.name, &slot)) return false;
        out.slots[w.hash] = slot;
    }
    if (spawn && !find(L_OREAD, spawn->name, &out.spawn_slot)) return false;
    if (!registry.empty())
        for (const SlotEntry& e : map.entries)
            if ((e.list == L_SREAD || e.list == L_SWRITE) && e.name == registry) out.registry_slot = e.slot;  // null in the iterator: no formulas
    return true;
}

}  // namespace kw
