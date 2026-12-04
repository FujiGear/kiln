// SPDX-License-Identifier: MIT
// kiln.settings: the difficulty bounds of Kiln's registry (bounds.h) on the host. A registry edit that raises
// difficulty.enemyDamageFactor.max to 10 makes the game keep a world's Custom 8 at start (lab dev32-regr3b): the game's range
// kiln.settings reports follows it. Since the owner's decision of 2026-11-27 ("no limits for mods, allow them to break things")
// no range refuses a mod's value: only what a setting can store, and a value outside the game's range widens the bound for the mod
// (kiln/state/settings-bounds.json, its layer in the difficulty registry at the next start).
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "../bounds.h"
#include "nlohmann/json.hpp"
#include "services/kiln_registry.h"
#include "services/kiln_settings.h"

static int checks = 0, failed = 0;
#define CHECK(c, what)                                                                       \
    do {                                                                                     \
        ++checks;                                                                            \
        if (!(c)) {                                                                          \
            ++failed;                                                                        \
            std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, std::string(what).c_str());   \
        }                                                                                    \
    } while (0)

namespace {

// a registry.json body as report.cpp writes it (schema/state-registry.schema.json), trimmed to what kiln.settings reads
const char* kReport = R"({
  "format": 1, "phase": "start",
  "fields": [
    {"registry": "balance", "id": "game:balance", "field": "levelCap", "applies": "restart", "base": {"origin": "archive", "value": 25},
     "writers": [], "result": 30, "winner": "other-mod"},
    {"registry": "difficulty", "id": "game:difficulty", "field": "enemyDamageFactor.max", "applies": "restart",
     "base": {"origin": "archive", "value": 2.5}, "writers": [{"kind": "registry", "mod": "hard-mode", "value": 10, "certainty": "certain"}],
     "result": 10.0, "winner": "hard-mode"},
    {"registry": "difficulty", "id": "game:difficulty", "field": "playerHealthFactor.min", "applies": "restart",
     "base": {"origin": "archive", "value": 0.25}, "writers": [], "result": 0.5, "winner": "easy-floor"},
    {"registry": "difficulty", "id": "game:difficulty", "field": "playerHealthFactor.max", "applies": "restart",
     "base": {"origin": "archive", "value": 4}, "writers": [], "result": 2, "winner": "easy-floor"},
    {"registry": "difficulty", "id": "game:difficulty", "field": "dayTimeDuration.max", "applies": "restart",
     "base": {"origin": "archive", "value": 3600}, "writers": [], "result": 7200, "winner": "long-days"},
    {"registry": "difficulty", "id": "game:difficulty", "field": "flameLevelFogRemoval.max", "applies": "restart",
     "base": {"origin": "archive", "value": 20}, "writers": [], "result": 40, "winner": "fog-mod"},
    {"registry": "difficulty", "id": "game:difficulty", "field": "raw:maxValues.threatBonus", "raw": true, "applies": "restart",
     "base": {"origin": "archive", "value": 4}, "writers": [], "result": 99, "winner": "raw-mod"},
    {"registry": "difficulty", "id": "game:difficulty", "field": "enemyHealthFactor.max", "applies": "restart",
     "base": {"origin": "archive", "value": 4}, "writers": [], "result": null, "winner": null},
    {"registry": "difficulty", "id": "game:difficulty", "field": "bossDamageFactor.max", "applies": "restart",
     "base": {"origin": "archive", "value": 2.5}, "writers": [{"kind": "registry", "mod": "lab-mod", "stage": "final",
     "source": "kiln.settings", "op": {"min": 8, "raiseOnly": true}, "value": 8, "certainty": "certain"}],
     "result": 8, "winner": "lab-mod"},
    {"registry": "difficulty", "id": "game:difficulty", "field": "bossHealthFactor.max", "applies": "restart",
     "base": {"origin": "archive", "value": 2}, "writers": [{"kind": "registry", "mod": "hard-mode", "value": 5, "certainty": "certain"},
     {"kind": "registry", "mod": "lab-mod", "stage": "final", "source": "kiln.settings", "value": 9, "certainty": "certain"}],
     "result": 9, "winner": "lab-mod"},
    {"registry": "difficulty", "id": "game:difficulty", "field": "perkCostFactor.min", "applies": "restart",
     "base": {"origin": "archive", "value": 0.25}, "writers": [{"kind": "registry", "mod": "lab-mod", "source": "kiln.settings", "value": 0.1,
     "certainty": "certain"}], "result": 0.1, "winner": "lab-mod"}
  ],
  "conflicts": [], "refused": []
})";

bool in(double lo, double hi, double x) { return x >= lo - 1e-6 && x <= hi + 1e-6; }

}  // namespace

int main() {
    const auto b = kset::registry_bounds(kReport);
    // ---- what the report gives
    CHECK(b.count("enemydamagefactor") && b.at("enemydamagefactor").max == 10.0 && !b.at("enemydamagefactor").min,
          "the raised enemyDamageFactor.max 10, by setting name in lower case");
    CHECK(b.count("enemydamagefactor") && b.at("enemydamagefactor").max_by == "hard-mode", "who set it (registry.json's winner)");
    CHECK(b.count("playerhealthfactor") && b.at("playerhealthfactor").min == 0.5 && b.at("playerhealthfactor").max == 2.0,
          "both bounds of playerHealthFactor");
    CHECK(b.count("daytimeduration") && b.at("daytimeduration").max == 7200.0, "a duration bound in seconds, as the registry has it");
    CHECK(!b.count("threatbonus"), "a raw path's row is not a Kiln bound");
    CHECK(!b.count("enemyhealthfactor"), "a row without a numeric result gives nothing");
    CHECK(!b.count("levelcap"), "another registry's rows are not settings");
    CHECK(kset::registry_bounds("not json").empty() && kset::registry_bounds("{\"fields\": 3}").empty() && kset::registry_bounds("").empty(),
          "text that is not a report gives nothing");

    // ---- review of OWNER-CALLS: a widened bound a later writer overrode is named at the start (later wins), not silent
    {
        const char* later = R"({"format": 1, "fields": [
          {"registry": "difficulty", "id": "game:difficulty", "field": "enemyDamageFactor.max", "base": {"origin": "archive", "value": 2.5},
           "writers": [{"kind": "registry", "mod": "lab-mod", "stage": "final", "source": "kiln.settings", "value": 8, "certainty": "certain"},
                       {"kind": "registry", "mod": "hard-cap", "stage": "final", "value": 3, "certainty": "certain"}], "result": 3, "winner": "hard-cap"},
          {"registry": "difficulty", "id": "game:difficulty", "field": "bossHealthFactor.max", "base": {"origin": "archive", "value": 2},
           "writers": [{"kind": "registry", "mod": "lab-mod", "source": "kiln.settings", "value": 9, "certainty": "certain"},
                       {"kind": "registry", "mod": "raiser", "value": 12, "certainty": "certain"}], "result": 12, "winner": "raiser"},
          {"registry": "difficulty", "id": "game:difficulty", "field": "threatBonus.max", "base": {"origin": "archive", "value": 4},
           "writers": [{"kind": "registry", "mod": "lab-mod", "source": "kiln.settings", "value": 6, "certainty": "certain"},
                       {"kind": "registry", "mod": "same", "value": 6, "certainty": "certain"}], "result": 6, "winner": "same"},
          {"registry": "difficulty", "id": "game:difficulty", "field": "perkCostFactor.min", "base": {"origin": "archive", "value": 0.25},
           "writers": [{"kind": "registry", "mod": "lab-mod", "source": "kiln.settings", "value": 0.1, "certainty": "certain"},
                       {"kind": "registry", "mod": "floor", "value": 0.2, "certainty": "certain"}], "result": 0.2, "winner": "floor"}]})";
        const auto lines = kset::overridden_widenings(later);
        CHECK(lines.size() == 2 && lines[0] == "enemyDamageFactor.max: lab-mod's 8, then hard-cap's 3" && lines[1] == "perkCostFactor.min: lab-mod's 0.1, then floor's 0.2",
              "a later writer that no longer keeps the mod's value is named (one that raised it further or kept it is not): " +
                  (lines.empty() ? std::string("(none)") : lines[0]));
        CHECK(kset::overridden_widenings(kReport).empty(), "a layer that decided (bossDamageFactor, bossHealthFactor, perkCostFactor) is none");
        CHECK(kset::overridden_widenings("not json").empty(), "no report, nothing");
    }

    // ---- the ranges kiln.settings accepts
    double lo = 0, hi = 0;
    const kset::RegistryBound* dmg = b.count("enemydamagefactor") ? &b.at("enemydamagefactor") : nullptr;
    kset::effective_range(KILN_SETTING_FLOAT, 0.25, 5, dmg, &lo, &hi);
    CHECK(lo == 0.25 && hi == 10.0 && in(lo, hi, 8), "enemyDamageFactor: the table's 0.25 with the registry's 10: 8 is accepted");
    const kset::RegistryBound* ph = b.count("playerhealthfactor") ? &b.at("playerhealthfactor") : nullptr;
    kset::effective_range(KILN_SETTING_FLOAT, 0.25, 4, ph, &lo, &hi);
    CHECK(lo == 0.5 && hi == 2.0 && !in(lo, hi, 3) && !in(lo, hi, 0.25), "playerHealthFactor narrowed by the registry: 3 and 0.25 are outside it");
    const kset::RegistryBound* day = b.count("daytimeduration") ? &b.at("daytimeduration") : nullptr;
    kset::effective_range(KILN_SETTING_DURATION, 120e9, 3600e9, day, &lo, &hi);
    CHECK(lo == 120e9 && hi == 7200e9, "dayTimeDuration: the registry's 7200 s is 7200e9 ns");
    const kset::RegistryBound* fog = b.count("flamelevelfogremoval") ? &b.at("flamelevelfogremoval") : nullptr;
    kset::effective_range(KILN_SETTING_INT, 0, 20, fog, &lo, &hi);
    CHECK(lo == 0 && hi == 40, "flameLevelFogRemoval: the registry's 40");
    kset::effective_range(KILN_SETTING_FLOAT, 0.25, 4, nullptr, &lo, &hi);
    CHECK(lo == 0.25 && hi == 4, "no registry bound: the table's range, as before");
    kset::RegistryBound cross;
    cross.max = 0.1;
    kset::effective_range(KILN_SETTING_FLOAT, 0.25, 4, &cross, &lo, &hi);
    CHECK(lo == 0.1 && hi == 0.1, "a registry max below the table's min: the registry's bound decides");
    kset::RegistryBound up;
    up.min = 6;
    kset::effective_range(KILN_SETTING_FLOAT, 0.25, 4, &up, &lo, &hi);
    CHECK(lo == 6 && hi == 6, "a registry min above the table's max: the registry's bound decides");

    // ---- the game's own range (owner 2026-11-27): without kiln.settings' layers for mods' values
    CHECK(b.at("enemydamagefactor").game_max == 10.0, "another mod's raised bound is part of the game's range");
    CHECK(b.count("bossdamagefactor") && b.at("bossdamagefactor").max == 8.0 && b.at("bossdamagefactor").game_max == 2.5,
          "Kiln's layer for a mod's value: the game keeps 8, its own range ends at the base 2.5");
    CHECK(b.count("bosshealthfactor") && b.at("bosshealthfactor").max == 9.0 && b.at("bosshealthfactor").game_max == 5.0,
          "Kiln's layer over another mod's 5: the game's range is that mod's 5");
    CHECK(b.count("perkcostfactor") && b.at("perkcostfactor").min == 0.1 && b.at("perkcostfactor").game_min == 0.25, "a lowered min the same way");
    {
        const kset::RegistryBound& boss = b.at("bossdamagefactor");
        kset::effective_range(KILN_SETTING_FLOAT, 0.2, 5, &boss, &lo, &hi, true);
        CHECK(lo == 0.2 && hi == 2.5, "effective_range(game): the game's range 0.2 to 2.5 (readme 5)");
        kset::effective_range(KILN_SETTING_FLOAT, 0.2, 5, &boss, &lo, &hi, false);
        CHECK(lo == 0.2 && hi == 8, "effective_range: what the game keeps at this start, 8");
    }

    // ---- what a setting can store: no range (a mod may break things), only its kind and storage
    {
        auto F = [](double x) { KilnSettingValue v{}; v.kind = KILN_SETTING_FLOAT; v.number = x; return v; };
        auto I = [](int64_t x) { KilnSettingValue v{}; v.kind = 0; v.integer = x; v.number = static_cast<double>(x); return v; };
        KilnSettingValue out{};
        std::string why;
        CHECK(kset::storable("enemyDamageFactor", KILN_SETTING_FLOAT, 4, false, F(8), &out, &why) && out.number == 8,
              "enemyDamageFactor 8 (above the game's 2.5 and the readme's 5) is stored: " + why);
        CHECK(kset::storable("enemyDamageFactor", KILN_SETTING_FLOAT, 4, false, F(-3), &out, &why) && out.number == -3, "a negative factor too");
        CHECK(kset::storable("enemyDamageFactor", KILN_SETTING_FLOAT, 4, false, F(1e30), &out, &why) &&
                  out.number == 1e30 && out.integer == INT64_MAX, "1e30 stays a float; its auxiliary integer saturates");
        CHECK(kset::storable("enemyDamageFactor", KILN_SETTING_FLOAT, 4, false, F(-1e30), &out, &why) &&
                  out.number == -1e30 && out.integer == INT64_MIN, "a large negative float also stays unchanged");
        CHECK(kset::float_integer(3.75) == 3 && kset::float_integer(-3.75) == -3, "representable floats truncate toward zero");
        CHECK(kset::float_integer(9223372036854775808.0) == INT64_MAX &&
                  kset::float_integer(-9223372036854775808.0) == INT64_MIN, "int64 limits are checked before the cast");
        CHECK(kset::float_integer(std::nextafter(9223372036854775808.0, 0.0)) == INT64_MAX - 1023,
              "the largest representable double below 2^63 is still converted exactly");
        CHECK(kset::float_integer(NAN) == 0 && kset::float_integer(INFINITY) == 0, "non-finite auxiliary integers are zero");
        CHECK(kset::storable("enemyDamageFactor", KILN_SETTING_FLOAT, 4, false, I(7), &out, &why) && out.number == 7, "a whole number for a factor");
        CHECK(!kset::storable("enemyDamageFactor", KILN_SETTING_FLOAT, 4, false, F(NAN), &out, &why) && why.find("JSON") != std::string::npos,
              "NaN is refused, saying which format cannot hold it: " + why);
        CHECK(!kset::storable("enemyDamageFactor", KILN_SETTING_FLOAT, 4, false, F(INFINITY), &out, &why), "infinity is refused");
        CHECK(!kset::storable("enemyDamageFactor", KILN_SETTING_FLOAT, 4, false, F(1e39), &out, &why) && why.find("float32") != std::string::npos,
              "beyond a float32: " + why);
        CHECK(kset::storable("dayTimeDuration", KILN_SETTING_DURATION, 8, true, I(1), &out, &why) && out.integer == 1, "a 1 ns day (any duration)");
        CHECK(kset::storable("dayTimeDuration", KILN_SETTING_DURATION, 8, true, I(int64_t{30} * 86400 * 1000000000), &out, &why), "a 30-day day");
        CHECK(!kset::storable("dayTimeDuration", KILN_SETTING_DURATION, 8, true, F(1.5), &out, &why), "a duration needs whole nanoseconds");
        // SET-NOLIMITS: a whole number given as a double (SET's Admin.changeSettings, a native caller) is taken up to the game's 64-bit
        // count and refused past it as such (it was refused as "needs a whole number" above 9e15, as Kiln.Settings did before its review)
        CHECK(kset::storable("dayTimeDuration", KILN_SETTING_DURATION, 8, true, F(3.6e12), &out, &why) && out.integer == 3600000000000 &&
                  out.kind == KILN_SETTING_DURATION,
              "a 1 h day given as a double: " + why);
        CHECK(kset::storable("dayTimeDuration", KILN_SETTING_DURATION, 8, true, F(9e18), &out, &why) && out.integer == 9000000000000000000,
              "a 285-year day as a double: the 64-bit count holds it (no range for a mod): " + why);
        CHECK(kset::storable("dayTimeDuration", KILN_SETTING_DURATION, 8, true, F(-9223372036854775808.0), &out, &why) && out.integer == INT64_MIN,
              "-2^63 ns is the count's own lowest: " + why);
        CHECK(!kset::storable("dayTimeDuration", KILN_SETTING_DURATION, 8, true, F(9223372036854775808.0), &out, &why) &&
                  why.find("64-bit nanosecond count") != std::string::npos,
              "2^63 ns is past the count: " + why);
        CHECK(!kset::storable("dayTimeDuration", KILN_SETTING_DURATION, 8, true, F(-1e300), &out, &why) &&
                  why.find("64-bit nanosecond count") != std::string::npos,
              "-1e300 ns is past the count: " + why);
        CHECK(!kset::storable("dayTimeDuration", KILN_SETTING_DURATION, 8, true, F(NAN), &out, &why) && why.find("finite") != std::string::npos,
              "a NaN day is no number: " + why);
        CHECK(!kset::storable("flameLevelFogRemoval", KILN_SETTING_INT, 1, false, F(1e19), &out, &why) &&
                  why.find("64-bit whole number") != std::string::npos,
              "1e19 is past a 64-bit whole number: " + why);
        CHECK(!kset::storable("flameLevelFogRemoval", KILN_SETTING_INT, 1, false, F(300), &out, &why) && why.find("8-bit") != std::string::npos,
              "300.0 is whole, then does not fit the byte: " + why);
        CHECK(kset::storable("flameLevelFogRemoval", KILN_SETTING_INT, 1, false, F(12), &out, &why) && out.integer == 12, "12.0 is 12");
        CHECK(kset::storable("flameLevelFogRemoval", KILN_SETTING_INT, 1, false, I(200), &out, &why), "200 fits the byte (readme's 20)");
        CHECK(!kset::storable("flameLevelFogRemoval", KILN_SETTING_INT, 1, false, I(300), &out, &why) && why.find("8-bit") != std::string::npos,
              "300 does not fit the game's byte: " + why);
        CHECK(!kset::storable("flameLevelFogRemoval", KILN_SETTING_INT, 1, false, I(-1), &out, &why), "-1 does not fit an unsigned byte");
        CHECK(!kset::storable("enableDurability", KILN_SETTING_BOOL, 1, false, I(2), &out, &why), "a switch is on or off");
        CHECK(kset::storable("weatherFrequency", KILN_SETTING_ENUM, 4, true, I(99), &out, &why) && out.integer == 99, "an enum's option: the caller's check");
        KilnSettingValue bad{};
        bad.kind = 9;
        CHECK(!kset::storable("x", KILN_SETTING_FLOAT, 4, false, bad, &out, &why), "an unknown value kind");

        // ---- outside the game's range, and the bound Kiln widens for it
        CHECK(kset::outside(KILN_SETTING_FLOAT, 0.25, 2.5, F(8)) && !kset::outside(KILN_SETTING_FLOAT, 0.25, 2.5, F(2.5000001f)),
              "8 is outside 0.25..2.5; the float32 of 2.5 is not");
        const auto up = kset::widening("enemyDamageFactor", KILN_SETTING_FLOAT, 0.25, 2.5, F(8));
        CHECK(up && up->field == "enemyDamageFactor.max" && up->raise && up->value == 8, "8: enemyDamageFactor.max raised to at least 8");
        const auto down = kset::widening("enemyDamageFactor", KILN_SETTING_FLOAT, 0.25, 2.5, F(0.1));
        CHECK(down && down->field == "enemyDamageFactor.min" && !down->raise && std::fabs(down->value - 0.1) < 1e-12, "0.1: .min lowered to 0.1");
        CHECK(!kset::widening("enemyDamageFactor", KILN_SETTING_FLOAT, 0.25, 2.5, F(1)), "a value inside the range widens nothing");
        const auto day = kset::widening("dayTimeDuration", KILN_SETTING_DURATION, 120e9, 3600e9, I(int64_t{7200} * 1000000000));
        CHECK(day && day->field == "dayTimeDuration.max" && day->value == 7200, "a 2 h day: dayTimeDuration.max 7200 s (the registry's seconds)");

        // ---- kiln/state/settings-bounds.json
        kset::Store st;
        CHECK(kset::note(st, "lab-mod", "enemyDamageFactor", up) && st["lab-mod"]["enemyDamageFactor.max"] == 8, "the widening is noted");
        CHECK(!kset::note(st, "lab-mod", "enemyDamageFactor", up), "the same value again changes nothing (no write)");
        const auto nine = kset::widening("enemyDamageFactor", KILN_SETTING_FLOAT, 0.25, 2.5, F(9));
        CHECK(kset::note(st, "lab-mod", "enemyDamageFactor", nine) && st["lab-mod"]["enemyDamageFactor.max"] == 9, "the mod's latest value decides");
        CHECK(kset::note(st, "lab-mod", "enemyDamageFactor", down) && !st["lab-mod"].count("enemyDamageFactor.max") &&
                  st["lab-mod"].count("enemyDamageFactor.min"),
              "a value below the range: the raised max goes, the min is lowered");
        CHECK(kset::note(st, "other", "dayTimeDuration", day), "another mod's own widening");
        const kset::Store back = kset::parse_store(kset::store_json(st));
        CHECK(back == st, "the file round-trips: " + kset::store_json(st));
        CHECK(kset::note(st, "lab-mod", "enemyDamageFactor", std::nullopt) && !st.count("lab-mod") && st.count("other"),
              "back inside the range: the mod's widening goes, and the mod with it when it has none left");
        CHECK(!kset::note(st, "nobody", "enemyDamageFactor", std::nullopt), "nothing to drop: no change");
        CHECK(kset::parse_store("not json").empty() && kset::parse_store("{\"format\": 2, \"mods\": {\"a\": {\"x.max\": 1}}}").empty(),
              "text that is not a format-1 store gives nothing");
        const kset::Store odd = kset::parse_store(R"({"format": 1, "mods": {"a": {"x.max": 1, "y.top": 2, "z.min": "3", "w..max": 4}, "b": {}}})");
        CHECK(odd.size() == 1 && odd.at("a").size() == 1 && odd.at("a").at("x.max") == 1, "rows that are not a bound and a value are left out");

        // ---- review of OWNER-CALLS: a file that is not a store is kept aside, never taken for an empty one (kiln.settings wrote
        // over it at the next set, and every mod's widened bounds were gone without a word)
        CHECK(!kset::read_store("not json") && !kset::read_store("") && !kset::read_store(R"({"format": 2, "mods": {"a": {"x.max": 1}}})") &&
                  !kset::read_store(R"({"format": 1, "mods": []})") && !kset::read_store(R"({"format": 1})"),
              "text that is not a format-1 store: nothing, not an empty store");
        // a hand-edited format of the wrong type threw nlohmann's type_error out of value() (on the game's tick)
        CHECK(!kset::read_store(R"({"format": "1", "mods": {}})") && !kset::read_store(R"({"format": 1.5, "mods": {}})") &&
                  kset::parse_store(R"({"format": "1", "mods": {"a": {"x.max": 1}}})").empty(),
              "a format that is not the number 1: nothing, and no exception");
        CHECK(kset::read_store(R"({"format": 1, "mods": {}})") && kset::read_store(R"({"format": 1, "mods": {}})")->empty(), "an empty store is a store");
        {
            kset::Store whole;
            kset::note(whole, "lab-mod", "enemyDamageFactor", nine);
            const auto again = kset::read_store(kset::store_json(whole));
            CHECK(again && *again == whole, "a store kiln.settings wrote reads back");
        }

        // ---- review of OWNER-CALLS: a Reset to the world's own value gives a mod no widening of its own (that value can be
        // outside the range only through another mod's: removing that mod must still remove it)
        {
            kset::Store rs;
            const auto eight = kset::widening("enemyDamageFactor", KILN_SETTING_FLOAT, 0.25, 2.5, F(8));
            kset::note(rs, "setter", "enemyDamageFactor", eight);
            CHECK(!kset::note_reset(rs, "resetter", "enemyDamageFactor", eight) && !rs.count("resetter"),
                  "another mod's Reset to the world's 8 (kept through setter's widening): no widening for it");
            CHECK(!kset::note_reset(rs, "setter", "enemyDamageFactor", eight) && rs["setter"]["enemyDamageFactor.max"] == 8,
                  "the setter's own Reset to its kept 8: its widening stays");
            kset::note(rs, "other", "enemyDamageFactor", nine);
            CHECK(kset::note_reset(rs, "other", "enemyDamageFactor", eight) && rs["other"]["enemyDamageFactor.max"] == 8,
                  "a mod that had widened it follows its Reset");
            CHECK(kset::note_reset(rs, "setter", "enemyDamageFactor", std::nullopt) && !rs.count("setter"),
                  "a Reset back inside the range drops the mod's widening");
        }

        // ---- review of OWNER-CALLS: the layout check at start takes every value Kiln let a mod set and the game kept (a 0 or
        // negative duration a mod set, with its lowered min, turned kiln.settings off at the next start: "does not look like
        // GameSettings")
        {
            auto D = [](double ns) { KilnSettingValue v{}; v.kind = KILN_SETTING_DURATION; v.integer = static_cast<int64_t>(ns); v.number = ns; return v; };
            CHECK(kset::plausible_number(KILN_SETTING_DURATION, 120e9, 3600e9, 3600e9, D(1800e9)), "a 30 min day");
            CHECK(!kset::plausible_number(KILN_SETTING_DURATION, 120e9, 3600e9, 3600e9, D(0)),
                  "a 0 day the game would not keep: not a settings block");
            CHECK(kset::plausible_number(KILN_SETTING_DURATION, 0, 3600e9, 3600e9, D(0)), "a 0 day the game keeps (a mod lowered its min)");
            CHECK(kset::plausible_number(KILN_SETTING_DURATION, -5e9, 3600e9, 3600e9, D(-5e9)), "a negative day the game keeps");
            CHECK(!kset::plausible_number(KILN_SETTING_DURATION, -5e9, 3600e9, 3600e9, D(-6e9)), "below what the game keeps");
            CHECK(kset::plausible_number(KILN_SETTING_FLOAT, 0.25, 8, 2.5, F(8)) && kset::plausible_number(KILN_SETTING_FLOAT, -3, 2.5, 2.5, F(-3)),
                  "a factor the game keeps through a widened bound, above or below its range");
            CHECK(!kset::plausible_number(KILN_SETTING_FLOAT, 0.25, 2.5, 2.5, F(NAN)), "NaN is never a setting");
            // how far the registry's bound field reaches is not what a world can hold (it reaches a float32's limit once the owner's
            // wider bounds are in); what the game keeps at this start is (a 5000 the game would take back to 2.5 is no settings block)
            CHECK(!kset::plausible_number(KILN_SETTING_FLOAT, 0.25, 2.5, 2.5, F(5000)) && kset::plausible_number(KILN_SETTING_FLOAT, 0.25, 6000, 2.5, F(5000)) &&
                      kset::plausible_number(KILN_SETTING_FLOAT, 0.25, 3e38, 2.5, F(3e38)) && kset::plausible_number(KILN_SETTING_FLOAT, 0.25, 2.5, 2.5, F(900)),
                  "a factor: up to 1000, or up to what the game keeps at this start");
        }

        // ---- how far a bound field reaches (kiln.registry's schema_json)
        const std::string schema = R"({"registrySchema": 1, "registries": {"difficulty": {"version": "0.1.0", "fields": {
            "enemyDamageFactor.max": {"applies": "restart", "min": 0, "max": 10000}, "dayTimeDuration.max": {"min": 0, "max": 604800}}}}})";
        double flo = 0, fhi = 0;
        CHECK(kset::schema_range(schema, "difficulty", "enemyDamageFactor.max", &flo, &fhi) && flo == 0 && fhi == 10000, "enemyDamageFactor.max 0..10000");
        CHECK(!kset::schema_range(schema, "difficulty", "nope.max", &flo, &fhi) && !kset::schema_range("x", "difficulty", "a", &flo, &fhi),
              "no such field, no schema");
    }

    // ---- the report's whole text (lab dev32-revr3b: kiln.registry's size query answers BUFFER_TOO_SMALL with the length, and
    // kiln.settings took that for an error: "the registry's report is not readable (5)", the table's ranges stood)
    {
        const std::string report = kReport;
        size_t calls = 0;
        auto registry = [&](char* buf, size_t cap, size_t* len) -> KilnResult {  // kiln.registry's copy_out contract
            ++calls;
            *len = report.size();
            if (!buf || cap == 0) return KILN_ERR_BUFFER_TOO_SMALL;
            const size_t n = report.size() < cap - 1 ? report.size() : cap - 1;
            std::memcpy(buf, report.data(), n);
            buf[n] = 0;
            return n == report.size() ? KILN_OK : KILN_ERR_BUFFER_TOO_SMALL;
        };
        std::string text;
        KilnResult rc = KILN_OK;
        CHECK(kset::read_all(registry, &text, &rc) && text == report && calls == 2, "a size query that answers BUFFER_TOO_SMALL, then the text: rc " + std::to_string(rc));
        std::string grow = "{}";
        auto growing = [&](char* buf, size_t cap, size_t* len) -> KilnResult {  // the text grows between the calls, then stays
            if (grow.size() < 6) grow.insert(1, " ");
            *len = grow.size();
            if (!buf || cap <= grow.size()) return KILN_ERR_BUFFER_TOO_SMALL;
            std::memcpy(buf, grow.data(), grow.size() + 1);
            return KILN_OK;
        };
        CHECK(kset::read_all(growing, &text, &rc) && text == grow, "a text that grew meanwhile: read again: rc " + std::to_string(rc));
        auto refusing = [](char*, size_t, size_t*) -> KilnResult { return KILN_ERR_UNAVAILABLE; };
        CHECK(!kset::read_all(refusing, &text, &rc) && rc == KILN_ERR_UNAVAILABLE, "the member's error is kept");
    }

    // ---- SET-NOLIMITS (owner 2026-11-27: "Yes, no limits" for SET mods too): kiln-set runs each SET Lua mod under an owner of its
    // own, "kiln-set/<folder>". Its widened bounds are kept in the store's "set" section by folder, and at the next start kiln-set
    // submits them as that mod's layer (Kiln.Host submits only the Kiln mods' "mods", and reads nothing else)
    {
        auto F = [](double x) { KilnSettingValue v{}; v.kind = KILN_SETTING_FLOAT; v.number = x; return v; };
        auto D = [](double ns) { KilnSettingValue v{}; v.kind = KILN_SETTING_DURATION; v.integer = static_cast<int64_t>(ns); v.number = ns; return v; };
        CHECK(kset::store_key("mod:Hello") == "hello" && kset::store_key("kiln-set/MyHeal") == "kiln-set/myheal",
              "a Kiln mod's key is its manifest id, a SET mod's kiln-set's owner id for it, both in lower case");
        CHECK(kset::store_key("plugin:kiln-set").empty() && kset::store_key("native:x").empty() && kset::store_key("emf:").empty() &&
                  kset::store_key("set:").empty() && kset::store_key("mod:").empty() && kset::store_key("kiln-set/").empty() &&
                  kset::store_key("").empty() && kset::store_key("shroudtopia:x").empty(),
              "any other owner has no key: no layer");
        kset::Store st;
        const auto eight = kset::widening("enemyDamageFactor", KILN_SETTING_FLOAT, 0.25, 2.5, F(8));
        const auto shortDay = kset::widening("dayTimeDuration", KILN_SETTING_DURATION, 120e9, 3600e9, D(60e9));
        const auto boss = kset::widening("bossDamageFactor", KILN_SETTING_FLOAT, 0.2, 2.5, F(9));
        kset::note(st, "hello", "enemyDamageFactor", eight);
        kset::note(st, kset::store_key("kiln-set/MyHeal"), "enemyDamageFactor", eight);
        kset::note(st, "kiln-set/myheal", "dayTimeDuration", shortDay);
        kset::note(st, "kiln-set/gone", "bossDamageFactor", boss);
        const std::string text = kset::store_json(st);
        const nlohmann::json doc = nlohmann::json::parse(text, nullptr, false);
        CHECK(doc.is_object() && doc["mods"].is_object() && doc["mods"].size() == 1 && doc["mods"].contains("hello") && doc["set"].is_object() &&
                  doc["set"].size() == 2 && doc["set"]["myheal"]["enemyDamageFactor.max"] == 8 && doc["set"]["myheal"]["dayTimeDuration.min"] == 60 &&
                  doc["set"]["gone"]["bossDamageFactor.max"] == 9,
              "a SET mod's widenings are in \"set\" by folder, a Kiln mod's in \"mods\": " + text);
        CHECK(text.find("kiln-set/") == std::string::npos, "no owner id in the file: " + text);
        const auto back = kset::read_store(text);
        CHECK(back && *back == st, "the file with both sections round-trips");
        CHECK(kset::read_store(R"({"format": 1, "mods": {}})") && kset::read_store(R"({"format": 1, "mods": {}})")->empty() &&
                  kset::store_json(kset::Store{}).find("\"set\"") == std::string::npos,
              "no SET mod: no \"set\" section, as before");
        const auto folded = kset::read_store(R"({"format": 1, "mods": {}, "set": {"MyHeal": {"enemyDamageFactor.max": 8, "x.top": 1}}})");
        CHECK(folded && folded->count("kiln-set/myheal") && folded->at("kiln-set/myheal").size() == 1, "a folder named with capitals reads in lower case");
        const auto oddSet = kset::read_store(R"({"format": 1, "mods": {"a": {"x.max": 1}}, "set": [1]})");
        CHECK(oddSet && oddSet->size() == 1 && oddSet->count("a"), "a \"set\" that is not an object is left out, the store stands");
        const auto lookalike = kset::read_store(R"({"format": 1, "mods": {"kiln-set/x": {"x.max": 1}}})");
        CHECK(lookalike && lookalike->empty(), "a \"mods\" row named like a SET mod's key is no SET mod's (nor a Kiln mod's)");

        std::vector<std::string> absent;
        const auto layers = kset::set_layers(st, {"Other", "MyHeal"}, &absent);
        CHECK(layers.size() == 1 && layers[0].folder == "MyHeal" && layers[0].mod == "kiln-set.myheal",
              "one layer: the installed SET mod with widened bounds (folders compared without case)");
        CHECK(absent == std::vector<std::string>{"gone"}, "the SET mod that is not installed is named for the log");
        if (layers.size() == 1) {
            const nlohmann::json ir = nlohmann::json::parse(layers[0].ir, nullptr, false);
            CHECK(ir.is_object() && ir["ir"] == 1 && ir["mod"] == "kiln-set.myheal" && ir["stage"] == "final" && ir["source"] == kset::kLayerSource &&
                      ir["edits"].is_array() && ir["edits"].size() == 2,
                  "a final batch of the mod's, source kiln.settings (as Kiln.Host's for a Kiln mod): " + layers[0].ir);
            if (ir.is_object() && ir["edits"].is_array() && ir["edits"].size() == 2) {
                const nlohmann::json& e0 = ir["edits"][0];
                const nlohmann::json& e1 = ir["edits"][1];
                CHECK(e0["registry"] == "difficulty" && e0["select"]["id"] == "game:difficulty" && e0["field"] == "dayTimeDuration.min" &&
                          e0["op"]["max"] == 60 && e0["op"]["lowerOnly"] == true,
                      "a lowered min: {\"max\": 60, \"lowerOnly\": true} (the registry's seconds)");
                CHECK(e1["field"] == "enemyDamageFactor.max" && e1["op"]["min"] == 8 && e1["op"]["raiseOnly"] == true,
                      "a raised max: {\"min\": 8, \"raiseOnly\": true} (a bound another mod set higher stays)");
            }
            CHECK(layers[0].fields.find("enemyDamageFactor.max >= 8") != std::string::npos &&
                      layers[0].fields.find("dayTimeDuration.min <= 60") != std::string::npos,
                  "the fields for kiln.log: " + layers[0].fields);
        }
        CHECK(kset::set_layers(st, {}, nullptr).empty(), "no SET mod installed: no layer");
        CHECK(kset::set_layers(st, {"hello"}, nullptr).empty(), "a Kiln mod's widening is never a SET mod's layer (Kiln.Host submits it)");
        CHECK(kset::set_layers(st, {"MyHeal", "myheal"}, nullptr).size() == 1, "one layer per SET mod");

        // the layer's mod id is a Kiln mod id (kiln_registry.h "Mods"; content/registry/ir.cpp mod_id_ok), one per folder
        auto modId = [](const std::string& id) {
            if (id.empty() || id.size() > 64) return false;
            for (char c : id)
                if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')) return false;
            return true;
        };
        CHECK(kset::set_layer_mod("MyHeal") == "kiln-set.myheal" && kset::set_layer_mod("better-stamina_2.0") == "kiln-set.better-stamina_2.0",
              "a folder that makes a mod id: kiln-set.<folder>");
        const std::string spaced = kset::set_layer_mod("My Heal"), plus = kset::set_layer_mod("My+Heal"), under = kset::set_layer_mod("My_Heal");
        const std::string unicode = kset::set_layer_mod(reinterpret_cast<const char*>(u8"Мод 日本語"));
        const std::string longest = kset::set_layer_mod(std::string(200, 'a')), longer = kset::set_layer_mod(std::string(201, 'a'));
        CHECK(modId(spaced) && modId(plus) && modId(under) && modId(unicode) && modId(longest) && modId(longer),
              "every folder gets a mod id: " + spaced + " " + plus + " " + unicode + " " + longest);
        CHECK(spaced != plus && spaced != under && plus != under && longest != longer && unicode.rfind("kiln-set.", 0) == 0,
              "two folders never share one: " + spaced + " " + plus + " " + under);
        CHECK(kset::set_layer_mod("My Heal") == kset::set_layer_mod("my heal"), "the same folder in another case is the same mod");
    }

    // ---- G5b (owner 11-28: EMF mods get no limits either, as Kiln and SET mods): kiln-emf runs each EMF package under its
    // Gate sub-owner "emf:<package>" and kiln-set each SET mod under "set:<folder>" (the Gate's bind_foreign). An EMF package's
    // widenings are kept by package in the store's "emf" section, and kiln-emf submits them at the next start as the package's
    // layer kiln-emf.<package>, so a value it set without EMF_WS_PERSIST and a Settings.Save() kept is not clamped when the
    // world loads; a SET mod's under the old key "kiln-set/<folder>", so a store an older Kiln wrote still reads
    {
        auto F = [](double x) { KilnSettingValue v{}; v.kind = KILN_SETTING_FLOAT; v.number = x; return v; };
        CHECK(kset::store_key("emf:big_stacks") == "emf:big_stacks" && kset::store_key("emf:Big_Stacks") == "emf:big_stacks",
              "an EMF package's key: emf:<package>, lower case (it was \"\": no layer, the beta 2 limit)");
        CHECK(kset::store_key("set:MyHeal") == "kiln-set/myheal" && kset::store_key("kiln-set/MyHeal") == "kiln-set/myheal",
              "a SET mod's new owner set:<folder> keeps the store's key kiln-set/<folder> (an older kiln-set's owner too)");
        kset::Store st;
        kset::note(st, kset::store_key("emf:big_stacks"), "enemyDamageFactor", kset::widening("enemyDamageFactor", KILN_SETTING_FLOAT, 0.25, 2.5, F(8)));
        kset::note(st, kset::store_key("emf:gone"), "bossDamageFactor", kset::widening("bossDamageFactor", KILN_SETTING_FLOAT, 0.2, 2.5, F(9)));
        kset::note(st, kset::store_key("set:MyHeal"), "enemyDamageFactor", kset::widening("enemyDamageFactor", KILN_SETTING_FLOAT, 0.25, 2.5, F(6)));
        kset::note(st, "hello", "enemyDamageFactor", kset::widening("enemyDamageFactor", KILN_SETTING_FLOAT, 0.25, 2.5, F(4)));
        const std::string text = kset::store_json(st);
        const nlohmann::json doc = nlohmann::json::parse(text, nullptr, false);
        CHECK(doc.is_object() && doc["emf"].is_object() && doc["emf"].size() == 2 && doc["emf"]["big_stacks"]["enemyDamageFactor.max"] == 8 &&
                  doc["set"]["myheal"]["enemyDamageFactor.max"] == 6 && doc["mods"].size() == 1 && doc["mods"]["hello"]["enemyDamageFactor.max"] == 4,
              "an EMF package's widenings are in \"emf\" by package, beside \"set\" and \"mods\": " + text);
        CHECK(text.find("emf:") == std::string::npos, "no owner id in the file: " + text);
        const auto back = kset::read_store(text);
        CHECK(back && *back == st, "the file with three sections round-trips");
        const auto old = kset::read_store(R"({"format": 1, "mods": {"hello": {"x.max": 1}}, "set": {"myheal": {"y.max": 2}}})");
        CHECK(old && old->size() == 2 && old->count("kiln-set/myheal") && old->count("hello"), "a store an older Kiln wrote reads as before");
        const auto lookalike = kset::read_store(R"({"format": 1, "mods": {"emf:x": {"x.max": 1}}, "emf": [1]})");
        CHECK(lookalike && lookalike->empty(), "a \"mods\" row named like an EMF key is no one's; an \"emf\" that is no object is left out");
        CHECK(kset::store_json(kset::Store{}).find("\"emf\"") == std::string::npos, "no EMF package: no \"emf\" section");

        std::vector<std::string> absent;
        const auto layers = kset::emf_layers(st, {"herald", "big_stacks"}, &absent);
        CHECK(layers.size() == 1 && layers[0].folder == "big_stacks" && layers[0].mod == "kiln-emf.big_stacks",
              "one layer: the installed EMF package with widened bounds, mod kiln-emf.<package>");
        CHECK(absent == std::vector<std::string>{"gone"}, "the EMF package that is not installed is named for the log (no layer)");
        if (layers.size() == 1) {
            const nlohmann::json ir = nlohmann::json::parse(layers[0].ir, nullptr, false);
            CHECK(ir.is_object() && ir["mod"] == "kiln-emf.big_stacks" && ir["stage"] == "final" && ir["source"] == kset::kLayerSource &&
                      ir["edits"].size() == 1 && ir["edits"][0]["field"] == "enemyDamageFactor.max" && ir["edits"][0]["op"]["min"] == 8 &&
                      ir["edits"][0]["op"]["raiseOnly"] == true,
                  "its batch raises enemyDamageFactor.max to at least 8: " + layers[0].ir);
        }
        CHECK(kset::emf_layers(st, {"MyHeal", "hello"}, nullptr).empty() && kset::set_layers(st, {"big_stacks"}, nullptr).empty(),
              "an EMF package's widening is never a SET mod's layer, nor a Kiln mod's or a SET mod's an EMF layer");
        CHECK(kset::emf_layer_mod("big_stacks") == "kiln-emf.big_stacks", "the layer's mod id: kiln-emf.<package>");

        // review of G9: a mod's value the Gate removes (its owner went: revert at once or at a world's load) takes the mod's
        // widened bound of that setting with it; the Gate names the removed mod (its Gate mod id), never an owner
        CHECK(kset::store_key_of_mod("emf:big_stacks") == "emf:big_stacks" && kset::store_key_of_mod("set:MyHeal") == "kiln-set/myheal" &&
                  kset::store_key_of_mod("kiln-set/MyHeal") == "kiln-set/myheal" && kset::store_key_of_mod("hello") == "hello" &&
                  kset::store_key_of_mod("Hello") == "hello",
              "the store's key of a Gate mod id: emf:<pkg>, set:<folder> as kiln-set/<folder>, a Kiln mod's manifest id");
        CHECK(kset::store_key_of_mod("").empty() && kset::store_key_of_mod("kiln.settings").empty() &&
                  kset::store_key_of_mod("shroudtopia:x").empty() && kset::store_key_of_mod("emf:").empty(),
              "Kiln's own services and other loaders' packages have no key");
        CHECK(kset::note_removed(st, "emf:big_stacks", "enemyDamageFactor") && !st.count("emf:big_stacks"),
              "the removed EMF package's widening of the setting goes");
        CHECK(!kset::note_removed(st, "emf:big_stacks", "enemyDamageFactor") && !kset::note_removed(st, "hello", "bossDamageFactor"),
              "nothing to drop: no change");
        CHECK(st.count("hello") && st.count("kiln-set/myheal") && st.count("emf:gone"), "another mod's widening of the same setting stays");
        CHECK(kset::note_removed(st, "set:MyHeal", "enemyDamageFactor") && kset::note_removed(st, "hello", "enemyDamageFactor") && st.size() == 1,
              "a SET mod's and a Kiln mod's go by their Gate mod id too");
    }

    // ---- 0.2.0-dev.32.17: the registry's bounds never waited for on the tick (player report: 15.8 s at load on a slow drive)
    {
        using kset::BoundsStep;
        const uint32_t start = KILN_REGISTRY_PHASE_START, prep = KILN_REGISTRY_STATUS_PREPARING;
        CHECK(kset::registry_bounds_step(false, 0, 0, false) == BoundsStep::Skip, "no status: the readme's ranges stand for good");
        CHECK(kset::registry_bounds_step(true, KILN_REGISTRY_PHASE_FINAL, 0, false) == BoundsStep::Wait, "before START: a later step");
        CHECK(kset::registry_bounds_step(true, start, prep, false) == BoundsStep::Read,
              "values not prepared and not asked for yet: read (the tick's refused read is what asks Kiln's worker)");
        CHECK(kset::registry_bounds_step(true, start, prep, true) == BoundsStep::Wait,
              "asked and still being prepared: wait, without a read (status only, each step)");
        CHECK(kset::registry_bounds_step(true, KILN_REGISTRY_PHASE_WORLDLOAD, 0, true) == BoundsStep::Read,
              "the preparation done (flag clear): read again");
        CHECK(kset::wait_for_prepared(true, true, prep, false) && kset::wait_for_prepared(true, true, prep, true) &&
                  !kset::wait_for_prepared(false, true, prep, false) && !kset::wait_for_prepared(true, false, prep, false),
              "a refused read waits while status says the values are being prepared");
        CHECK(kset::wait_for_prepared(true, true, 0, false) && kset::wait_for_prepared(true, true, 0, true),
              "a mapped field remains pending after a failed preparation, even when PREPARING cleared");
        // one start, step by step, as apply_registry_bounds walks it: a deferred base, prepared on the worker meanwhile
        struct Step {
            uint32_t flags;      // status flags at the step
            bool refused;        // a resolved read refused (UNAVAILABLE) at this step
            uint32_t flags_now;  // status flags right after the reads
        };
        auto walk = [&](const std::vector<Step>& steps, int* reads) {
            bool asked = false, applied = false;
            *reads = 0;
            for (const Step& st : steps) {
                if (applied) break;
                const BoundsStep what = kset::registry_bounds_step(true, start, st.flags, asked);
                if (what != BoundsStep::Read) continue;
                ++*reads;
                if (kset::wait_for_prepared(st.refused, true, st.flags_now, asked)) {
                    asked = true;
                    continue;
                }
                applied = true;
            }
            return applied;
        };
        int reads = 0;
        CHECK(walk({{prep, true, prep}, {prep, false, 0}, {prep, false, 0}, {0, false, 0}}, &reads) && reads == 2,
              "refused while preparing, no reads while it lasts, the registry's bounds applied once ready (2 reads)");
        CHECK(!walk({{prep, true, prep}, {0, true, 0}}, &reads) && reads == 2,
              "a preparation that failed keeps mapped fields pending");
        CHECK(walk({{prep, true, prep}, {0, true, 0}, {prep, false, 0}, {0, false, 0}}, &reads) && reads == 3,
              "mapped fields are applied after preparation recovers, without losing the later bounds");
        CHECK(walk({{0, false, 0}}, &reads) && reads == 1, "values already prepared: applied at the first read");
        CHECK(walk({{prep, true, 0}, {0, false, 0}}, &reads) && reads == 2,
              "the preparation ended between the refused read and the status: one more read takes the values");
        CHECK(walk({{0, false, 0}}, &reads) && reads == 1,
              "unmapped fields do not count as a deferred read and never wait forever");
    }

    std::printf("settings-bounds-test: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
