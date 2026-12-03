// SPDX-License-Identifier: MIT
#include <cassert>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <string>
#include "../captured_layout.h"

int main() {
    std::map<std::string, int64_t> values{
        {"repl/writer_args.world",8}, {"repl/writer_args.entry",0x18}, {"repl/writer_args.ctx",0x20},
        {"repl/writer_args.tick",0x38}, {"repl/writer_args.seq",0x3c}, {"repl/writer_args.channel",0x41},
        {"repl/ctx.state_map",0x858}, {"repl/ctx.unchanged",0x8db78},
        {"repl/map.bits",8}, {"repl/map.cap",0x10}, {"repl/map.keys",0x28}, {"repl/map.values",0x40}, {"repl/map.count",0x54},
        {"spawn/record.template",0x28}, {"repl/state_index.offsets",0x280}, {"repl/state_index.whole_set",0x780},
        {"repl/ctx.player_pool",0x8da20}, {"repl/snap_args.registry",0x10}, {"repl/snap_args.tick",0x20}, {"repl/snap_args.record",0x28},
    };
    auto constant = [&](const char* n, int64_t* v) {
        const auto it = values.find(n);
        if (it == values.end()) return false;
        *v = it->second;
        return true;
    };
    int checks = 0;
    repl::ReadLayout r;
    repl::IndexLayout i;
    repl::FilterLayout f;
    assert(repl::resolve_read_layout(constant, &r)); ++checks;
    assert(repl::resolve_index_layout(constant, 0x7d0, 640, &i)); ++checks;
    assert(repl::resolve_filter_layout(constant, &f)); ++checks;
    for (const auto& [name, value] : std::map(values)) {
        auto check_held = [&] {
            repl::ReadLayout next = r;
            repl::IndexLayout ni = i;
            repl::FilterLayout nf = f;
            const bool read = repl::resolve_read_layout(constant, &next);
            const bool index = repl::resolve_index_layout(constant, 0x7d0, 640, &ni);
            const bool filter = repl::resolve_filter_layout(constant, &nf);
            assert(!(read && index && filter));
            if (!read) assert(std::memcmp(&next, &r, sizeof r) == 0);
            if (!index) assert(std::memcmp(&ni, &i, sizeof i) == 0);
            if (!filter) assert(std::memcmp(&nf, &f, sizeof f) == 0);
            ++checks;
        };
        values.erase(name); check_held();
        for (int64_t bad : {int64_t{-1}, std::numeric_limits<int64_t>::max()}) {
            values[name] = bad; check_held();
        }
        values[name] = value;
    }
    // Dynamic index fields must fit the unchanged caller-owned scratch, without overflow.
    values["repl/state_index.offsets"] = 0x7d0 - 640 * 2 + 1;
    assert(!repl::resolve_index_layout(constant, 0x7d0, 640, &i)); ++checks;
    values["repl/state_index.offsets"] = 0x280;
    values["repl/state_index.whole_set"] = 0x7d0 - 80 + 1;
    assert(!repl::resolve_index_layout(constant, 0x7d0, 640, &i)); ++checks;
    std::printf("repl captured layout: %d checks passed\n", checks);
}
