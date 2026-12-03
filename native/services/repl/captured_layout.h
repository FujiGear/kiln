// SPDX-License-Identifier: MIT
// gate: binder event (replication's captured-layout readers; no direct game access)
// Since 0.2.0-dev.32.14: captured offsets, with no historical-layout fallback. Resolved once before use.
// Each group holds only what reads it (a lost capture never takes the whole service with it):
//   ReadLayout   the EntityWriter detour's reads and the context's unchanged counter, all captured in repl/EntityWriter:
//                repl.observe (stats, send watches, tracking) and repl.loopback
//   IndexLayout  the StateIndex result buffer, captured in repl/StateIndex: repl.observe, repl.client, repl.loopback
//   MapLayout    the context's state map (the engine hash map): peer_entities, repl.filter, repl.loopback; without it
//                peer_entities refuses alone (g_map_ok)
//   record_template  spawn/record.template: send watches and captures only; without it they refuse alone (g_template_ok)
//   FilterLayout the snapshot arguments and the player pool: repl.filter
#pragma once
#include <cstddef>
#include <cstdint>
#include <limits>

namespace repl {
struct ReadLayout {
    int64_t writer_world = -1, writer_entry = -1, writer_ctx = -1, writer_tick = -1, writer_seq = -1;
    int64_t ctx_unchanged = -1;
};
struct MapLayout { int64_t ctx_state_map = -1, bits = -1, cap = -1, keys = -1, values = -1, count = -1; };
struct IndexLayout { int64_t offsets = -1, whole_set = -1; };
struct FilterLayout { int64_t ctx_pool = -1, registry = -1, tick = -1, record = -1; };
inline ReadLayout g_read_layout;
inline MapLayout g_map_layout;
inline IndexLayout g_index_layout;
inline FilterLayout g_filter_layout;
inline int64_t g_record_template = -1;
// Set once at the service's start, before any hook that reads them goes in.
inline bool g_map_ok = false, g_template_ok = false;

// Captures are x64 displacements; reject negative or overflowing offsets before publishing any of a layout.
inline bool layout_offset(int64_t v) { return v >= 0 && v <= std::numeric_limits<int32_t>::max(); }

struct LayoutField { const char* name; int64_t* value; };
// All of `fields` or none: nothing is written unless every capture resolved and is a valid displacement.
template <class Constant, std::size_t N>
bool resolve_fields(Constant constant, const LayoutField (&fields)[N]) {
    int64_t got[N];
    for (std::size_t i = 0; i < N; ++i)
        if (!constant(fields[i].name, &got[i]) || !layout_offset(got[i])) return false;
    for (std::size_t i = 0; i < N; ++i) *fields[i].value = got[i];
    return true;
}

template <class Constant>
bool resolve_read_layout(Constant constant, ReadLayout* out) {
    ReadLayout next;
    const LayoutField fields[] = {
        {"repl/writer_args.world", &next.writer_world}, {"repl/writer_args.entry", &next.writer_entry},
        {"repl/writer_args.ctx", &next.writer_ctx}, {"repl/writer_args.tick", &next.writer_tick},
        {"repl/writer_args.seq", &next.writer_seq}, {"repl/ctx.unchanged", &next.ctx_unchanged},
    };
    if (!resolve_fields(constant, fields)) return false;
    *out = next;
    return true;
}

template <class Constant>
bool resolve_map_layout(Constant constant, MapLayout* out) {
    MapLayout next;
    const LayoutField fields[] = {
        {"repl/ctx.state_map", &next.ctx_state_map}, {"repl/map.bits", &next.bits}, {"repl/map.cap", &next.cap},
        {"repl/map.keys", &next.keys}, {"repl/map.values", &next.values}, {"repl/map.count", &next.count},
    };
    if (!resolve_fields(constant, fields)) return false;
    *out = next;
    return true;
}

template <class Constant>
bool resolve_record_template(Constant constant, int64_t* out) {
    int64_t next = -1;
    const LayoutField fields[] = {{"spawn/record.template", &next}};
    if (!resolve_fields(constant, fields)) return false;
    *out = next;
    return true;
}

template <class Constant>
bool resolve_index_layout(Constant constant, int64_t bytes, int64_t components, IndexLayout* out) {
    IndexLayout next;
    const LayoutField fields[] = {{"repl/state_index.offsets", &next.offsets}, {"repl/state_index.whole_set", &next.whole_set}};
    if (!resolve_fields(constant, fields)) return false;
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
    const LayoutField fields[] = {
        {"repl/ctx.player_pool", &next.ctx_pool}, {"repl/snap_args.registry", &next.registry},
        {"repl/snap_args.tick", &next.tick}, {"repl/snap_args.record", &next.record},
    };
    if (!resolve_fields(constant, fields)) return false;
    *out = next;
    return true;
}
}  // namespace repl
