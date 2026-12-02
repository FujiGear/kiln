// SPDX-License-Identifier: MIT
// io_stats.h, on the host: the "saves" section of tick-stats.jsonl (saves-io). One JSON object per minute with what the
// writer's jobs, the world writes' waits and the pump cost; nothing for a quiet minute; each window starts empty; a sample
// of another layout or kind is refused; the text stays one valid object whatever the writer reports.
#include "../io_stats.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>

#include "nlohmann/json.hpp"

static int g_fail = 0, g_checks = 0;
#define CHECK(c)                                                          \
    do {                                                                  \
        ++g_checks;                                                       \
        if (!(c)) {                                                       \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);      \
            ++g_fail;                                                     \
        }                                                                 \
    } while (0)

static KilnSavesIoSample sample(uint32_t kind, uint32_t files, uint32_t forced, uint32_t through, double work, double worst,
                                const char* what, double queued = 0, uint32_t flags = 0) {
    KilnSavesIoSample s{};
    s.size = sizeof s;
    s.kind = kind;
    s.flags = flags;
    s.files = files;
    s.forced = forced;
    s.through = through;
    s.queued_ms = queued;
    s.work_ms = work;
    s.worst_ms = worst;
    std::snprintf(s.worst, sizeof s.worst, "%s", what);
    return s;
}

static void quiet_minute() {
    ksaves::IoStats io;
    CHECK(io.section().empty());
}

static void a_minute_of_saves() {
    ksaves::IoStats io;
    // a save on a slow disk: its staging (6 files, one forced, a rename of 3 s), the world write that waited for it, the
    // confirmation, the hosted player's sidecar, the pump
    CHECK(io.job(sample(KILN_SAVES_IO_STAGING, 6, 1, 5, 3200.5, 3010.0, "renaming 0000000002.pending.json", 1000.4)));
    CHECK(io.job(sample(KILN_SAVES_IO_CONFIRMATION, 1, 0, 1, 40.0, 30.0, "renaming 0000000002-1002.json")));
    CHECK(io.job(sample(KILN_SAVES_IO_SIDECAR, 1, 0, 1, 12.0, 9.0, "renaming 1234.json", 0, KILN_SAVES_IO_INLINE)));
    io.world_write(true, 3150.0, false);
    io.world_write(false, 0, false);
    io.pump(2.0);
    io.pump(205.0);
    const std::string s = io.section();
    const auto j = nlohmann::json::parse(s, nullptr, false);
    CHECK(!j.is_discarded() && j.is_object());
    if (j.is_discarded()) return;
    CHECK(j["stagings"]["n"] == 1 && j["stagings"]["files"] == 6 && j["stagings"]["forced"] == 1 && j["stagings"]["through"] == 5);
    CHECK(std::fabs(j["stagings"]["max_ms"].get<double>() - 3200.5) < 0.06);
    CHECK(std::fabs(j["stagings"]["queued_max_ms"].get<double>() - 1000.4) < 0.06);
    CHECK(j["confirmations"]["n"] == 1 && j["confirmations"]["forced"] == 0);
    CHECK(j["sidecars"]["n"] == 1 && j["sidecars"]["inline"] == 1 && j["sidecars"]["failed"] == 0);
    CHECK(j["worst"]["in"] == "stagings" && j["worst"]["op"] == "renaming 0000000002.pending.json");
    CHECK(std::fabs(j["worst"]["ms"].get<double>() - 3010.0) < 0.06);
    CHECK(j["world_writes"]["n"] == 2 && j["world_writes"]["waited"] == 1 && j["world_writes"]["went_ahead"] == 0);
    CHECK(std::fabs(j["world_writes"]["wait_max_ms"].get<double>() - 3150.0) < 0.06);
    CHECK(j["pump"]["n"] == 2 && std::fabs(j["pump"]["max_ms"].get<double>() - 205.0) < 0.06);
    CHECK(std::fabs(j["pump"]["ms"].get<double>() - 207.0) < 0.06);
    CHECK(io.section().empty());  // the next window starts empty
}

static void only_what_happened() {
    ksaves::IoStats io;
    io.pump(1.5);
    const auto j = nlohmann::json::parse(io.section(), nullptr, false);
    CHECK(j.is_object() && j.size() == 1 && j.contains("pump"));
    io.world_write(true, 6000.0, true);  // a world write that went ahead of a writer that did not answer
    const auto k = nlohmann::json::parse(io.section(), nullptr, false);
    CHECK(k.is_object() && k.size() == 1 && k["world_writes"]["went_ahead"] == 1);
}

static void refused_and_cleaned() {
    ksaves::IoStats io;
    auto small = sample(KILN_SAVES_IO_STAGING, 1, 1, 0, 1, 1, "x");
    small.size = 8;
    CHECK(!io.job(small));
    CHECK(!io.job(sample(0, 1, 1, 0, 1, 1, "x")));
    CHECK(!io.job(sample(4, 1, 1, 0, 1, 1, "x")));
    CHECK(io.section().empty());
    // a failed staging, a NaN and a negative time, and an operation name with a quote, a backslash and no terminator
    auto odd = sample(KILN_SAVES_IO_STAGING, 0, 0, 0, std::numeric_limits<double>::quiet_NaN(), 2.0, "", -5,
                      KILN_SAVES_IO_FAILED);
    std::memset(odd.worst, 'a', sizeof odd.worst);
    odd.worst[0] = '"';
    odd.worst[1] = '\\';
    odd.worst[2] = '\n';
    CHECK(io.job(odd));
    io.pump(std::numeric_limits<double>::infinity());
    const std::string s = io.section();
    const auto j = nlohmann::json::parse(s, nullptr, false);
    CHECK(!j.is_discarded() && j.is_object());
    if (j.is_discarded()) {
        std::printf("not JSON: %s\n", s.c_str());
        return;
    }
    CHECK(j["stagings"]["failed"] == 1 && j["stagings"]["ms"] == 0.0 && j["stagings"]["queued_max_ms"] == 0.0);
    CHECK(j["worst"]["op"].get<std::string>().size() == sizeof odd.worst - 1);
    CHECK(j["worst"]["op"].get<std::string>().substr(0, 3) == "???");
    CHECK(j["pump"]["max_ms"] == 0.0);
}

int main() {
    quiet_minute();
    a_minute_of_saves();
    only_what_happened();
    refused_and_cleaned();
    std::printf("io_stats: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
