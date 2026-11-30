// SPDX-License-Identifier: MIT
// The preset registry promises the full signed nanosecond range. Exercise the production encoder, not the model's fake.
#include "../content.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <utility>

int main() {
    int checks = 0;
    auto check = [&](bool ok, const std::string& why) {
        if (!ok) throw std::runtime_error(why);
        ++checks;
    };
    try {
        kc::Field field;
        field.path = "settings.dayTimeDuration";
        field.vt = KILN_CV_TIME;
        field.bytes = 8;
        field.is_signed = true;
        const auto low = std::numeric_limits<int64_t>::min(), high = std::numeric_limits<int64_t>::max();
        const double limit = static_cast<double>(high) / 1e9;
        auto round_trip = [&](KilnContentValue value, int64_t expected) {
            uint8_t bytes[8]{};
            std::string why;
            const bool ok = kc::encode(field, value, bytes, &why);
            check(ok, "time encode refused: " + why);
            int64_t got = 0;
            std::memcpy(&got, bytes, sizeof got);
            check(got == expected, "the encoded signed nanoseconds differ");
        };
        for (const auto& [seconds, ns] : {std::pair{-60.0, int64_t{-60000000000}},
                                        std::pair{2000000000.0, int64_t{2000000000000000000}},
                                        std::pair{0.0, int64_t{0}}, std::pair{1.25, int64_t{1250000000}},
                                        std::pair{-limit, low}, std::pair{limit, high}}) {
            KilnContentValue value{};
            value.type = KILN_CV_TIME;
            value.f = seconds;
            round_trip(value, ns);
        }
        for (int64_t ns : {low, high}) {
            KilnContentValue value{};
            value.type = KILN_CV_TIME;
            value.i = ns;  // exact raw nanoseconds, as a decoded Time with no seconds supplied
            round_trip(value, ns);
        }
        for (double seconds : {std::nextafter(limit, 0.0), std::nextafter(-limit, 0.0)}) {
            KilnContentValue value{};
            value.type = KILN_CV_TIME;
            value.f = seconds;
            round_trip(value, std::llround(seconds * 1e9));
        }
        const double infinity = std::numeric_limits<double>::infinity();
        for (double seconds : {std::nextafter(limit, infinity), std::nextafter(-limit, -infinity), infinity,
                               std::numeric_limits<double>::quiet_NaN()}) {
            KilnContentValue value{};
            value.type = KILN_CV_TIME;
            value.f = seconds;
            int64_t untouched = 123;
            std::string why;
            check(!kc::encode(field, value, reinterpret_cast<uint8_t*>(&untouched), &why), "unrepresentable time accepted");
            check(untouched == 123 && !why.empty(), "a refused time changed the bytes or gave no reason");
        }
        std::printf("registry-time-encoding-test: %d checks passed\n", checks);
        return 0;
    } catch (const std::exception& e) {
        std::printf("registry-time-encoding-test: FAIL %s (%d checks passed)\n", e.what(), checks);
        return 1;
    }
}
