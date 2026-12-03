// SPDX-License-Identifier: MIT
// captured_layout.h's groups: each resolves all of its captures or none, and a lost or invalid capture fails exactly its
// own group (the map's captures never take the writer's readers, so repl.observe, with them; spawn/record.template only
// the send watches). The values are the test-only historical layouts.
#include <cassert>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <string>
#include "../captured_layout.h"

namespace {
enum Group { kRead, kMap, kTemplate, kIndex, kFilter, kGroups };
const std::map<std::string, Group> kOwner{
    {"repl/writer_args.world", kRead}, {"repl/writer_args.entry", kRead}, {"repl/writer_args.ctx", kRead},
    {"repl/writer_args.tick", kRead}, {"repl/writer_args.seq", kRead}, {"repl/ctx.unchanged", kRead},
    {"repl/ctx.state_map", kMap}, {"repl/map.bits", kMap}, {"repl/map.cap", kMap}, {"repl/map.keys", kMap},
    {"repl/map.values", kMap}, {"repl/map.count", kMap},
    {"spawn/record.template", kTemplate},
    {"repl/state_index.offsets", kIndex}, {"repl/state_index.whole_set", kIndex},
    {"repl/ctx.player_pool", kFilter}, {"repl/snap_args.registry", kFilter}, {"repl/snap_args.tick", kFilter},
    {"repl/snap_args.record", kFilter},
};
const std::map<std::string, int64_t> kHistorical{
    {"repl/writer_args.world", 8}, {"repl/writer_args.entry", 0x18}, {"repl/writer_args.ctx", 0x20},
    {"repl/writer_args.tick", 0x38}, {"repl/writer_args.seq", 0x3c}, {"repl/ctx.unchanged", 0x8db78},
    {"repl/ctx.state_map", 0x858}, {"repl/map.bits", 8}, {"repl/map.cap", 0x10}, {"repl/map.keys", 0x28},
    {"repl/map.values", 0x40}, {"repl/map.count", 0x54},
    {"spawn/record.template", 0x28},
    {"repl/state_index.offsets", 0x280}, {"repl/state_index.whole_set", 0x780},
    {"repl/ctx.player_pool", 0x8da20}, {"repl/snap_args.registry", 0x10}, {"repl/snap_args.tick", 0x20},
    {"repl/snap_args.record", 0x28},
};

struct All {
    repl::ReadLayout read;
    repl::MapLayout map;
    int64_t tmpl = -1;
    repl::IndexLayout index;
    repl::FilterLayout filter;
};

// Resolves every group from `values` into a copy of `prev`; ok[g] says which resolved. A failed group's output must be
// untouched (nothing half-published).
template <class Values>
All resolve(const Values& values, const All& prev, bool ok[kGroups]) {
    auto constant = [&](const char* n, int64_t* v) {
        const auto it = values.find(n);
        if (it == values.end()) return false;
        *v = it->second;
        return true;
    };
    All next = prev;
    ok[kRead] = repl::resolve_read_layout(constant, &next.read);
    ok[kMap] = repl::resolve_map_layout(constant, &next.map);
    ok[kTemplate] = repl::resolve_record_template(constant, &next.tmpl);
    ok[kIndex] = repl::resolve_index_layout(constant, 0x7d0, 640, &next.index);
    ok[kFilter] = repl::resolve_filter_layout(constant, &next.filter);
    if (!ok[kRead]) assert(std::memcmp(&next.read, &prev.read, sizeof prev.read) == 0);
    if (!ok[kMap]) assert(std::memcmp(&next.map, &prev.map, sizeof prev.map) == 0);
    if (!ok[kTemplate]) assert(next.tmpl == prev.tmpl);
    if (!ok[kIndex]) assert(std::memcmp(&next.index, &prev.index, sizeof prev.index) == 0);
    if (!ok[kFilter]) assert(std::memcmp(&next.filter, &prev.filter, sizeof prev.filter) == 0);
    return next;
}
}  // namespace

int main() {
    int checks = 0;
    assert(kOwner.size() == kHistorical.size());
    std::map<std::string, int64_t> values = kHistorical;
    bool ok[kGroups];
    const All base = resolve(values, All{}, ok);
    for (bool g : ok) assert(g);
    ++checks;
    assert(base.read.writer_world == 8 && base.read.writer_entry == 0x18 && base.read.writer_ctx == 0x20 &&
           base.read.writer_tick == 0x38 && base.read.writer_seq == 0x3c && base.read.ctx_unchanged == 0x8db78);
    assert(base.map.ctx_state_map == 0x858 && base.map.bits == 8 && base.map.cap == 0x10 && base.map.keys == 0x28 &&
           base.map.values == 0x40 && base.map.count == 0x54);
    assert(base.tmpl == 0x28 && base.index.offsets == 0x280 && base.index.whole_set == 0x780);
    assert(base.filter.ctx_pool == 0x8da20 && base.filter.registry == 0x10 && base.filter.tick == 0x20 && base.filter.record == 0x28);
    ++checks;
    // Lost, negative and overflowing captures: exactly the owning group fails, every other group still resolves.
    for (const auto& [name, value] : kHistorical) {
        const Group owner = kOwner.at(name);
        auto check = [&] {
            resolve(values, base, ok);
            for (int g = 0; g < kGroups; ++g) assert(ok[g] == (g != owner));
            ++checks;
        };
        values.erase(name);
        check();
        for (int64_t bad : {int64_t{-1}, std::numeric_limits<int64_t>::max(), int64_t{std::numeric_limits<int32_t>::max()} + 1}) {
            values[name] = bad;
            check();
        }
        values[name] = value;
    }
    // Dynamic index fields must fit the unchanged caller-owned scratch, without overflow.
    repl::IndexLayout i;
    auto constant = [&](const char* n, int64_t* v) {
        const auto it = values.find(n);
        if (it == values.end()) return false;
        *v = it->second;
        return true;
    };
    values["repl/state_index.offsets"] = 0x7d0 - 640 * 2 + 1;
    assert(!repl::resolve_index_layout(constant, 0x7d0, 640, &i)); ++checks;
    values["repl/state_index.offsets"] = 0x280;
    values["repl/state_index.whole_set"] = 0x7d0 - 80 + 1;
    assert(!repl::resolve_index_layout(constant, 0x7d0, 640, &i)); ++checks;
    values["repl/state_index.whole_set"] = 0x780;
    assert(repl::resolve_index_layout(constant, 0x7d0, 640, &i) && i.offsets == 0x280 && i.whole_set == 0x780); ++checks;
    std::printf("repl captured layout: %d checks passed\n", checks);
}
