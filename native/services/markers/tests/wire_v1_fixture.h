// SPDX-License-Identifier: MIT
// Frozen schema-1 consumer layout. Deliberately does NOT call decode_record / check_header, which now understand v2.
#ifndef KILN_MARKERS_TEST_WIRE_V1_FIXTURE_H
#define KILN_MARKERS_TEST_WIRE_V1_FIXTURE_H
#include "wire.h"
namespace legacy_markers {
inline void record(kmk::wire::Reader& r) {
    r.u64(); r.u64(); r.str16(64); r.str16(64); r.u64();
    r.u32(); r.i16(); r.u32(); r.u32(); r.u8(); r.u8(); r.u16();
    r.f64(); r.f64(); r.f64(); r.f32(); r.f32(); r.str16(128);
}
inline bool accepts(const std::vector<uint8_t>& bytes, bool delta) {
    kmk::wire::Reader r(bytes.data(), bytes.size());
    const auto schema = r.u16(), flags = r.u16();
    uint8_t tokens[32]; r.raw(tokens, sizeof tokens); r.u64();
    if (schema != 1 || flags != 0) return false;
    if (!delta) { r.u64(); r.u16(); }
    const auto count = r.u16();
    if (!count || count > 32) return false;
    for (uint16_t i = 0; r.ok() && i < count; ++i) {
        if (!delta) record(r);
        else {
            const auto op = r.u8();
            if (op == 0) record(r);
            else if (op == 1) r.u64();
            else return false;
        }
    }
    return r.ok() && (r.done() || r.only_padding());
}
} // namespace legacy_markers
#endif
