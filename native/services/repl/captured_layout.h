// SPDX-License-Identifier: MIT
// gate: binder event (replication's captured-layout readers; no direct game access)
// Since 0.2.0-dev.32.14: captured offsets, with no historical-layout fallback. Resolved once before use.
#pragma once
#include <cstdint>
#include <limits>

namespace repl {
struct ReadLayout {
    int64_t writer_world = -1, writer_entry = -1, writer_ctx = -1, writer_tick = -1, writer_seq = -1, writer_channel = -1;
    int64_t ctx_state_map = -1, ctx_unchanged = -1;
    int64_t map_bits = -1, map_cap = -1, map_keys = -1, map_values = -1, map_count = -1;
    int64_t record_template = -1;
};
struct IndexLayout { int64_t offsets = -1, whole_set = -1; };
struct FilterLayout { int64_t ctx_pool = -1, registry = -1, tick = -1, record = -1; };
inline ReadLayout g_read_layout;
inline IndexLayout g_index_layout;
inline FilterLayout g_filter_layout;

// Captures are x64 displacements; reject negative or overflowing offsets before publishing any of a layout.
inline bool layout_offset(int64_t v) { return v >= 0 && v <= std::numeric_limits<int32_t>::max(); }

template <class Constant>
bool resolve_read_layout(Constant constant, ReadLayout* out) {
    ReadLayout next;
    struct Field { const char* name; int64_t* value; };
    const Field fields[] = {
        {"repl/writer_args.world", &next.writer_world}, {"repl/writer_args.entry", &next.writer_entry},
        {"repl/writer_args.ctx", &next.writer_ctx}, {"repl/writer_args.tick", &next.writer_tick},
        {"repl/writer_args.seq", &next.writer_seq}, {"repl/writer_args.channel", &next.writer_channel},
        {"repl/ctx.state_map", &next.ctx_state_map}, {"repl/ctx.unchanged", &next.ctx_unchanged},
        {"repl/map.bits", &next.map_bits}, {"repl/map.cap", &next.map_cap}, {"repl/map.keys", &next.map_keys},
        {"repl/map.values", &next.map_values}, {"repl/map.count", &next.map_count},
        {"spawn/record.template", &next.record_template},
    };
    for (const auto& f : fields)
        if (!constant(f.name, f.value) || !layout_offset(*f.value)) return false;
    *out = next;
    return true;
}

template <class Constant>
bool resolve_index_layout(Constant constant, int64_t bytes, int64_t components, IndexLayout* out) {
    IndexLayout next;
    if (!constant("repl/state_index.offsets", &next.offsets) || !constant("repl/state_index.whole_set", &next.whole_set) ||
        !layout_offset(next.offsets) || !layout_offset(next.whole_set)) return false;
    // The fixed caller-owned buffer still has a separate backlog row. Check every captured region fits it.
    if (components <= 0 || components > bytes / int64_t{sizeof(uint16_t)} ||
        next.offsets > bytes - components * int64_t{sizeof(uint16_t)} ||
        next.whole_set > bytes - components / 8) return false;
    *out = next;
    return true;
}

template <class Constant>
bool resolve_filter_layout(Constant constant, FilterLayout* out) {
    FilterLayout next;
    if (!constant("repl/ctx.player_pool", &next.ctx_pool) || !constant("repl/snap_args.registry", &next.registry) ||
        !constant("repl/snap_args.tick", &next.tick) || !constant("repl/snap_args.record", &next.record) ||
        !layout_offset(next.ctx_pool) || !layout_offset(next.registry) || !layout_offset(next.tick) || !layout_offset(next.record)) return false;
    *out = next;
    return true;
}
}  // namespace repl
