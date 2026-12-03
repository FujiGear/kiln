// SPDX-License-Identifier: MIT
// Test-only historical layouts. Production never falls back to these numbers.
#pragma once
#include <cstring>
#include <string_view>
#include "../captured_layout.h"

inline bool repl_layout_constant(std::string_view name, int64_t* out) {
    struct Value { const char* name; int64_t value; };
    const Value values[] = {
        {"repl/writer_args.world",8}, {"repl/writer_args.entry",0x18}, {"repl/writer_args.ctx",0x20},
        {"repl/writer_args.tick",0x38}, {"repl/writer_args.seq",0x3c}, {"repl/writer_args.channel",0x41},
        {"repl/ctx.state_map",0x858}, {"repl/ctx.unchanged",0x8db78},
        {"repl/map.bits",8}, {"repl/map.cap",0x10}, {"repl/map.keys",0x28}, {"repl/map.values",0x40}, {"repl/map.count",0x54},
        {"spawn/record.template",0x28}, {"repl/state_index.offsets",0x280}, {"repl/state_index.whole_set",0x780},
        {"repl/ctx.player_pool",0x8da20}, {"repl/snap_args.registry",0x10}, {"repl/snap_args.tick",0x20}, {"repl/snap_args.record",0x28},
    };
    for (const auto& v : values) if (name == v.name) { *out = v.value; return true; }
    return false;
}
