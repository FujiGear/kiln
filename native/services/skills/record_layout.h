// SPDX-License-Identifier: MIT
// gate: binder playerState (skill-screen layouts used by the skills binder's reader and writer)
// Skill-screen reads and writes use only their own captures. A missing writer byte never holds shadow hooks or reads.
#pragma once
#include <cstdint>
#include <cstring>
#include "kiln_api.h"

namespace kiln::skills::records {
inline bool constant(const KilnApi* api, const char* name, int64_t* out) {
    return api && api->constant && api->constant(KilnStr{name, std::strlen(name)}, out) == KILN_OK;
}
struct Map {
    int64_t bits = -1, cap = -1, keys = -1, values = -1;  // absolute offsets in G38UiPlayData, not guessed map fields
    const char* why = "the skill-screen map captures are missing";
    bool ok() const { return !why; }
};
inline Map resolve_map(const KilnApi* api) {
    Map m;
    if (!constant(api, "skills/ui.records_bits_at", &m.bits) || !constant(api, "skills/ui.records_cap_at", &m.cap) ||
        !constant(api, "skills/ui.records_keys_at", &m.keys) || !constant(api, "skills/ui.records_values_at", &m.values)) return m;
    int64_t base = -1, cap = -1, values = -1;
    if (!constant(api, "skills/ui.records", &base) || !constant(api, "skills/ui.map_cap", &cap) ||
        !constant(api, "skills/ui.map_values", &values) || base < 0 || cap < 0 || values < 0 ||
        base > (16 << 20) || cap > (16 << 20) || values > (16 << 20) ||
        m.cap != base + cap || m.values != base + values) return m;
    // Captured fields may move independently. Bound pointer arithmetic and reject overlapping u64 fields.
    const int64_t fields[] = {m.bits, m.cap, m.keys, m.values};
    for (int i = 0; i < 4; ++i) {
        if (fields[i] < 0 || fields[i] > (16 << 20)) return m;
        for (int j = 0; j < i; ++j)
            if (fields[i] < fields[j] + int64_t(sizeof(uint64_t)) && fields[j] < fields[i] + int64_t(sizeof(uint64_t))) return m;
    }
    m.why = nullptr;
    return m;
}
struct Writer {
    Map map;
    int64_t size = 0, level = -1, low = -1, unlocked = -1;
    const char* why = "the skill-screen record write captures are missing or invalid";
    bool ok() const { return !why; }
};
inline Writer resolve_writer(const KilnApi* api) {
    Writer w;
    w.map = resolve_map(api);
    if (!w.map.ok()) { w.why = w.map.why; return w; }
    if (!constant(api, "skills/ui.record_size", &w.size) || !constant(api, "skills/ui.rec_level", &w.level) ||
        !constant(api, "skills/ui.rec_low", &w.low) || !constant(api, "skills/ui.rec_unlocked", &w.unlocked)) return w;
    if (w.size <= 0 || w.size > 65536 || w.level < 0 || w.level >= w.size || w.low < 0 || w.low >= w.size ||
        w.unlocked < 0 || w.unlocked >= w.size || w.level == w.low || w.level == w.unlocked || w.low == w.unlocked) return w;
    w.why = nullptr;
    return w;
}
}  // namespace kiln::skills::records
