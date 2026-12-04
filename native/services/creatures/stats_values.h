// SPDX-License-Identifier: MIT
// kiln.creatures' formula values (since 0.2.0-dev.32.17; for Kiln.Admin's creature_stats): the two numbers of the game's
// creature formulas that are in its code, not its data. Both are f32 values in the exe's read-only data; sigdb
// creatures.stats (sigdb/symbols/server.d/creature-stats.json) captures their addresses on each build from the
// instructions that load them, and this reads them there. Nothing is compiled in: a value that does not resolve, cannot
// be read, or is not a finite number above 0 leaves both at 0 with the reason (kiln_creatures.h KilnCreaturesStatus).
// No Windows header: tests/stats_values_test.cpp runs it on Linux with a fake symbol table and memory.
#pragma once

#include <cmath>
#include <cstdint>

namespace kcr {

struct StatsValues {
    float health_growth_per_level = 0;     // MaxHealth: (1 + level x this)^4
    float attribute_points_per_level = 0;  // an attack's damage: playerHealthPerAP x level x this
};

// sym(const char* name, uintptr_t* address) -> bool: the sigdb symbol. read(uintptr_t address, float* out) -> bool: a
// fault-safe read of 4 bytes. nullptr with *out filled when both values read; else the reason, and *out stays zero.
template <class Sym, class Read>
const char* read_stats_values(Sym&& sym, Read&& read, StatsValues* out) {
    *out = StatsValues{};
    StatsValues v;
    struct Value {
        const char* symbol;
        float* into;
        const char* missing;
        const char* unreadable;
        const char* refused;
    };
    const Value values[] = {
        {"creatures/HealthGrowthPerLevel", &v.health_growth_per_level,
         "creatures/HealthGrowthPerLevel (MaxHealth's growth per level) did not resolve",
         "creatures/HealthGrowthPerLevel (MaxHealth's growth per level) is not readable",
         "creatures/HealthGrowthPerLevel (MaxHealth's growth per level) is not a finite number above 0"},
        {"creatures/AttributePointsPerLevel", &v.attribute_points_per_level,
         "creatures/AttributePointsPerLevel (an attack's attribute points per level) did not resolve",
         "creatures/AttributePointsPerLevel (an attack's attribute points per level) is not readable",
         "creatures/AttributePointsPerLevel (an attack's attribute points per level) is not a finite number above 0"},
    };
    for (const Value& x : values) {
        uintptr_t at = 0;
        if (!sym(x.symbol, &at) || !at) return x.missing;
        float f = 0;
        if (!read(at, &f)) return x.unreadable;
        if (!std::isfinite(f) || !(f > 0)) return x.refused;
        *x.into = f;
    }
    *out = v;
    return nullptr;
}

}  // namespace kcr
