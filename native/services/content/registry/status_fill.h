// SPDX-License-Identifier: MIT
// kiln.registry status() (kiln_registry.h KilnRegistryStatus): the caller's struct filled up to the size it says it has.
// KilnRegistryStatus is caller-allocated and grows only at its tail: a mod or service built with the v1 struct (40 bytes)
// passes size 40 and must never get a byte written past it; one built with dev.32's (48) also gets report. Pure (the stage
// service's t_status calls it; native/services/content/tests/registry_report_test.cpp has the cases).
#pragma once
#include <cstddef>
#include <cstring>

#include "services/kiln_registry.h"

namespace kc::registry {

struct StatusValues {
    uint32_t phase = 0;
    uint64_t generation = 0;
    uint32_t edits = 0, refused = 0, conflicts = 0, flags = 0;
    uint64_t report = 0;
};

inline KilnResult fill_status(KilnRegistryStatus* out, const StatusValues& v) {
    if (!out || out->size < KILN_REGISTRY_STATUS_SIZE_V1) return KILN_ERR_INVALID_ARGUMENT;
    const bool with_report = out->size >= offsetof(KilnRegistryStatus, report) + sizeof(out->report);
    const size_t n = with_report ? offsetof(KilnRegistryStatus, report) + sizeof(out->report) : KILN_REGISTRY_STATUS_SIZE_V1;
    std::memset(reinterpret_cast<char*>(out) + sizeof(uint32_t), 0, n - sizeof(uint32_t));
    out->size = static_cast<uint32_t>(n);
    out->phase = v.phase;
    out->generation = v.generation;
    out->edits = v.edits, out->refused = v.refused, out->conflicts = v.conflicts;
    out->world = KILN_WORLD_KINDS;
    out->flags = v.flags;
    if (with_report) out->report = v.report;
    return KILN_OK;
}

}  // namespace kc::registry
