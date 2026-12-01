// SPDX-License-Identifier: MIT
// Byte-only codec for a creature's AI target components (keen::ecs::DynamicAggro and keen::ecs::SelectedTargets). No game
// calls, Gate calls or I/O. Where each field lies is the running build's (Layout, read from the game's own reflection by
// ai_target_layout.h), never an offset compiled in: server 27054986 shrank AggroTarget 0x1b0 -> 0x1a8 and with it
// DynamicAggro 0xb20 -> 0xaf0 (path queries 0xa20 -> 0x9f0, next target change 0xb10 -> 0xae0, allowTargetSwitches
// 0xb18 -> 0xae8), while server 26430253 and client 26430625 keep the former layout.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

namespace kw::aitarget {

// The fields the binder reads and writes, as this build lays them out (byte offsets, sizes, element counts). A default
// Layout is unknown: every operation below refuses it without touching a byte.
struct Layout {
    // keen::ecs::DynamicAggro: targets (StaticArray<AggroTarget, target_count>, AggroTarget.entityId), pathQueries
    // (StaticArray<AggroTargetPathQuery, target_count>, AggroTargetPathQuery.nextCheckTime), nextAllowedTargetChangeTime
    // (the switch timer, keen::Time) and allowTargetSwitches (bool, a dependency the binder never writes)
    size_t aggro_size = 0, targets = 0, target_count = 0, target_stride = 0, target_entity = 0;
    size_t queries = 0, query_stride = 0, query_next = 0, switch_timer = 0, allow_switches = 0;
    // keen::ecs::SelectedTargets: targets (StaticArray<TargetInfo, info_count>); the binder uses the first TargetInfo's
    // targetEntityId (EntityId), changeCounter (uint16) and flags (Bitmask8)
    size_t selected_size = 0, infos = 0, info_count = 0, info_stride = 0, info_entity = 0, info_counter = 0, info_flags = 0;
    bool operator==(const Layout&) const = default;
};

// The first relation of the layout the codec relies on that does not hold (what the former static_asserts said), or
// nullptr when every read and write below lies inside its component and its element, and none overlaps another.
inline const char* invalid(const Layout& l) {
    constexpr size_t kMax = size_t{1} << 20;  // a component larger than 1 MiB is not a creature's AI state
    const auto inside = [](size_t at, size_t n, size_t size) { return at <= size && n <= size - at; };
    const auto apart = [](size_t a, size_t an, size_t b, size_t bn) { return a + an <= b || b + bn <= a; };
    if (!l.aggro_size || !l.selected_size) return "unknown (no DynamicAggro or SelectedTargets size)";
    if (l.aggro_size > kMax || l.selected_size > kMax) return "a component is larger than 1 MiB";
    if (!l.target_count || l.target_count > 64) return "DynamicAggro.targets holds no slot, or more than 64";
    if (!l.target_stride || l.target_stride > kMax || !l.query_stride || l.query_stride > kMax)
        return "an AggroTarget or AggroTargetPathQuery has no size";
    if (!inside(l.target_entity, 4, l.target_stride)) return "AggroTarget.entityId lies outside its slot";
    if (!inside(l.query_next, 8, l.query_stride)) return "AggroTargetPathQuery.nextCheckTime lies outside its query";
    const size_t targets_n = l.target_count * l.target_stride, queries_n = l.target_count * l.query_stride;
    if (!inside(l.targets, targets_n, l.aggro_size)) return "DynamicAggro.targets lies outside the component";
    if (!inside(l.queries, queries_n, l.aggro_size)) return "DynamicAggro.pathQueries lies outside the component";
    if (!inside(l.switch_timer, 8, l.aggro_size)) return "DynamicAggro.nextAllowedTargetChangeTime lies outside the component";
    if (!inside(l.allow_switches, 1, l.aggro_size)) return "DynamicAggro.allowTargetSwitches lies outside the component";
    if (!apart(l.targets, targets_n, l.queries, queries_n) || !apart(l.targets, targets_n, l.switch_timer, 8) ||
        !apart(l.targets, targets_n, l.allow_switches, 1) || !apart(l.queries, queries_n, l.switch_timer, 8) ||
        !apart(l.queries, queries_n, l.allow_switches, 1) || !apart(l.switch_timer, 8, l.allow_switches, 1))
        return "DynamicAggro's slots, path queries, switch timer and switch flag overlap";
    if (!l.info_count || l.info_count > 256 || !l.info_stride || l.info_stride > kMax)
        return "SelectedTargets.targets holds no TargetInfo";
    if (!inside(l.infos, l.info_count * l.info_stride, l.selected_size)) return "SelectedTargets.targets lies outside the component";
    if (!inside(l.info_entity, 4, l.info_stride) || !inside(l.info_counter, 2, l.info_stride) ||
        !inside(l.info_flags, 1, l.info_stride))
        return "TargetInfo.targetEntityId, changeCounter or flags lies outside it";
    if (!apart(l.info_entity, 4, l.info_counter, 2) || !apart(l.info_entity, 4, l.info_flags, 1) ||
        !apart(l.info_counter, 2, l.info_flags, 1))
        return "TargetInfo.targetEntityId, changeCounter and flags overlap";
    return nullptr;
}
inline bool valid(const Layout& l) { return invalid(l) == nullptr; }

// Every call requires a valid layout and the complete, exact component size, even when a field is near the start.
// Invalid reads return 0 / -1; invalid mutations return false without changing any byte. memcpy permits unaligned
// component buffers.
inline bool selected_ok(const Layout& l, const uint8_t* sel, size_t n) { return sel && valid(l) && n == l.selected_size; }
inline bool aggro_ok(const Layout& l, const uint8_t* aggro, size_t n) { return aggro && valid(l) && n == l.aggro_size; }
// the first TargetInfo's fields (the selection)
inline size_t info_entity(const Layout& l) { return l.infos + l.info_entity; }
inline size_t info_counter(const Layout& l) { return l.infos + l.info_counter; }
inline size_t info_flags(const Layout& l) { return l.infos + l.info_flags; }
// a slot's AggroTarget, its entityId and its path query's nextCheckTime
inline size_t slot_start(const Layout& l, size_t slot) { return l.targets + slot * l.target_stride; }
inline size_t slot_entity(const Layout& l, size_t slot) { return slot_start(l, slot) + l.target_entity; }
inline size_t slot_next_check(const Layout& l, size_t slot) { return l.queries + slot * l.query_stride + l.query_next; }

inline uint32_t selected(const Layout& l, const uint8_t* sel, size_t n) {
    if (!selected_ok(l, sel, n)) return 0;
    uint32_t target;
    std::memcpy(&target, sel + info_entity(l), sizeof target);
    return target;
}

inline bool select(const Layout& l, uint8_t* sel, size_t n, uint32_t target) {
    if (!selected_ok(l, sel, n)) return false;
    uint16_t counter;
    std::memcpy(&counter, sel + info_counter(l), sizeof counter);
    counter = static_cast<uint16_t>(counter + 1);
    std::memcpy(sel + info_entity(l), &target, sizeof target);
    std::memcpy(sel + info_counter(l), &counter, sizeof counter);
    sel[info_flags(l)] = 0;
    return true;
}

inline bool forget_slot(const Layout& l, uint8_t* aggro, size_t n, int slot) {
    if (!aggro_ok(l, aggro, n) || slot < 0 || static_cast<size_t>(slot) >= l.target_count) return false;
    const auto i = static_cast<size_t>(slot);
    std::memset(aggro + slot_start(l, i), 0, l.target_stride);
    std::memset(aggro + slot_next_check(l, i), 0, sizeof(int64_t));
    return true;
}

inline int slot_of(const Layout& l, const uint8_t* aggro, size_t n, uint32_t entity) {
    if (!aggro_ok(l, aggro, n)) return -1;
    for (size_t i = 0; i < l.target_count; ++i) {
        uint32_t id;
        std::memcpy(&id, aggro + slot_entity(l, i), sizeof id);
        if (id == entity) return static_cast<int>(i);
    }
    return -1;
}

inline bool prefer_arm(const Layout& l, uint8_t* aggro, size_t n) {
    if (!aggro_ok(l, aggro, n)) return false;
    const int64_t timer = std::numeric_limits<int64_t>::max();
    std::memcpy(aggro + l.switch_timer, &timer, sizeof timer);
    return true;
}

inline bool prefer_disarm(const Layout& l, uint8_t* aggro, size_t n) {
    if (!aggro_ok(l, aggro, n)) return false;
    const int64_t timer = 0;
    std::memcpy(aggro + l.switch_timer, &timer, sizeof timer);
    return true;
}

inline int64_t switch_timer(const Layout& l, const uint8_t* aggro, size_t n) {
    if (!aggro_ok(l, aggro, n)) return 0;
    int64_t timer;
    std::memcpy(&timer, aggro + l.switch_timer, sizeof timer);
    return timer;
}

}  // namespace kw::aitarget
