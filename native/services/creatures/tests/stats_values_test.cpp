// SPDX-License-Identifier: MIT
// kiln.creatures' formula values (stats_values.h, since 0.2.0-dev.32.17): both read from the addresses sigdb resolved,
// and nothing else: a symbol that did not resolve, a read that faults, or a value that is not a finite number above 0
// gives the reason and leaves both at 0 (Kiln.Admin's creature_stats is then off; there is no number of Kiln's to fall
// back to). The values below are a fake image's, chosen unlike the game's so a compiled-in number could not pass.
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <limits>
#include <map>
#include <string>

#include "../stats_values.h"
#include "services/kiln_creatures.h"

// the status carries them where Kiln.Creatures' mirror reads them (CreaturesNative.Status; Kiln.Contract.Tests
// CreatureFormulaValuesTests checks the same offsets)
static_assert(offsetof(KilnCreaturesStatus, health_growth_per_level) == 96);
static_assert(offsetof(KilnCreaturesStatus, attribute_points_per_level) == 100);
static_assert(sizeof(KilnCreaturesStatus) == 104);

namespace {
int failed = 0, passed = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    ok ? ++passed : ++failed;
}

struct Fake {
    std::map<std::string, uintptr_t> symbols{{"creatures/HealthGrowthPerLevel", 0x1000}, {"creatures/AttributePointsPerLevel", 0x2000}};
    std::map<uintptr_t, float> memory{{0x1000, 0.25f}, {0x2000, 7.5f}};
    int reads = 0;

    const char* run(kcr::StatsValues* out) {
        return kcr::read_stats_values(
            [this](const char* name, uintptr_t* at) {
                auto it = symbols.find(name);
                if (it == symbols.end()) return false;
                *at = it->second;
                return true;
            },
            [this](uintptr_t at, float* f) {
                ++reads;
                auto it = memory.find(at);
                if (it == memory.end()) return false;
                *f = it->second;
                return true;
            },
            out);
    }
};

bool zero(const kcr::StatsValues& v) { return v.health_growth_per_level == 0 && v.attribute_points_per_level == 0; }
bool has(const char* why, const char* part) { return why && std::strstr(why, part); }

void both_values_come_from_the_image() {
    Fake f;
    kcr::StatsValues v;
    const char* why = f.run(&v);
    check(!why, "both resolve and read: no reason");
    check(v.health_growth_per_level == 0.25f, "the growth per level is the image's float");
    check(v.attribute_points_per_level == 7.5f, "the attribute points per level are the image's float");
    check(f.reads == 2, "one read per value");
}

void a_missing_symbol_holds_both() {
    for (const char* name : {"creatures/HealthGrowthPerLevel", "creatures/AttributePointsPerLevel"}) {
        Fake f;
        f.symbols.erase(name);
        kcr::StatsValues v{1, 1};
        const char* why = f.run(&v);
        check(has(why, name) && has(why, "did not resolve"), "a symbol that did not resolve is named");
        check(zero(v), "a missing symbol leaves both values 0");
    }
    Fake f;
    f.symbols["creatures/HealthGrowthPerLevel"] = 0;
    kcr::StatsValues v;
    check(has(f.run(&v), "did not resolve") && zero(v), "a symbol at 0 is not resolved");
}

void a_fault_holds_both() {
    Fake f;
    f.memory.erase(0x2000);
    kcr::StatsValues v;
    const char* why = f.run(&v);
    check(has(why, "creatures/AttributePointsPerLevel") && has(why, "not readable"), "a read that faults is named");
    check(zero(v), "a fault leaves both values 0, also the one that read");
}

void a_value_that_is_no_number_above_0_holds_both() {
    const float bad[] = {0.0f, -0.01f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()};
    for (float x : bad) {
        Fake f;
        f.memory[0x1000] = x;
        kcr::StatsValues v;
        const char* why = f.run(&v);
        check(has(why, "creatures/HealthGrowthPerLevel") && has(why, "not a finite number above 0"), "a value that is not a finite number above 0 is refused");
        check(zero(v), "a refused value leaves both values 0");
    }
}
}  // namespace

int main() {
    both_values_come_from_the_image();
    a_missing_symbol_holds_both();
    a_fault_holds_both();
    a_value_that_is_no_number_above_0_holds_both();
    std::printf("stats-values-test: %d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
