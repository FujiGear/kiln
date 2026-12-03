// SPDX-License-Identifier: MIT
// gate: binder frame (kiln.queries water: the game's in-water test, asked between the server's updates on their own thread; reads only)
// kiln.queries water (services/kiln_queries.h "water", since 0.2.0-dev.32.14): whether a point is under the server's
// water and how far the water reaches above it. The sites are Town Portals 2.0.4's (GreeneyeDS / Greeneye0, MIT;
// src/portal_water.cpp; sigdb/symbols/server.d/queries-water.json): the GameServer's update, which reads the
// WaterSimulationServer resource first (the server's pointer to it is queries/water.server_sim), and the game's
// in-water test on that resource. Town Portals asks the test right after the update, on the update's thread; so does
// this: the update is hooked only to learn the server and its thread (an observer: arguments, result and flow are the
// game's), and a question is answered on the tick thread only when that is the update's thread, between two updates.
// Otherwise the answer is "OtherThread": nothing here reads water while the game may be changing it. Nothing writes
// water (docs/kiln/services/queries.md "Water": what Town Portals' dispenser calls would need and why they are not used).
#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>

#include "kiln_hook.hpp"
#include "internal.h"
#include "seh.h"
#include "water_core.h"

namespace kq {
namespace {

#define KQW_STR(s) KilnStr{s, sizeof(s) - 1}
constexpr char kWaterFeature[] = "queries.water";

using UpdateFn = void (*)(void* server, void* arg);

uintptr_t g_update_at = 0, g_inside = 0;
int64_t g_sim_offset = -1;
const char* g_off_why = nullptr;     // why it is off from the start (boot, on_ready)
kiln::RawHook g_update;
std::atomic<bool> g_on{false};       // latched off: never back on in this process
std::atomic<void*> g_server{nullptr};  // the GameServer whose update ran last; cleared when the server world stops
std::atomic<unsigned long> g_update_thread{0};
thread_local bool t_in_update = false;
WaterBudget g_budget;                // tick thread
std::atomic<bool> g_told_thread{false};

void report(uint32_t state, uint32_t reason, const char* why) {
    if (!g_caps || !g_caps->report) return;
    g_caps->report(g_owner, KQW_STR(kWaterFeature), state, reason, KilnStr{why, std::strlen(why)});
}

void water_off(const char* why) {
    if (!g_on.exchange(false)) return;
    logf(KILN_LOG_ERROR, "queries: %s: %s is off for this process", why, kWaterFeature);
    report(KILN_CAP_UNAVAILABLE, KILN_CAP_REASON_FAULTED, why);
}

// The GameServer's update: noted, then the game's own.
void hk_update(void* server, void* arg) {
    g_update_thread.store(GetCurrentThreadId(), std::memory_order_relaxed);
    g_server.store(server, std::memory_order_release);
    t_in_update = true;
    g_update.original<UpdateFn>()(server, arg);
    t_in_update = false;
}

KilnResult refuse(KilnQueryWaterResult* out, KilnStr reason) {
    out->ok = 0;
    out->reason = reason;
    return KILN_OK;
}

}  // namespace

void water_resolve() {
    g_off_why = nullptr;
    g_on.store(false, std::memory_order_release);
    if (!g_api->feature || !g_api->feature(KQW_STR(kWaterFeature))) {
        g_off_why = "the feature did not resolve on this game build";
    } else if (g_api->symbol(KQW_STR("queries/WaterServerUpdate"), &g_update_at) != KILN_OK || !g_update_at ||
               g_api->symbol(KQW_STR("queries/WaterInside"), &g_inside) != KILN_OK || !g_inside) {
        g_off_why = "a symbol of queries.water is missing";
    } else if (g_api->constant(KQW_STR("queries/water.server_sim"), &g_sim_offset) != KILN_OK || g_sim_offset <= 0 ||
               g_sim_offset > 0xffff) {  // kiln-game-value: not a game value: a bound on sigdb's queries/water.server_sim (a disp32 the update reads), Town Portals 2.0.4's sanity range
        g_off_why = "constant queries/water.server_sim is missing or not an offset into the server";
    }
    if (g_off_why) logf(KILN_LOG_WARN, "queries: %s: water is unavailable", g_off_why);
}

// on_ready: the update's hook (an observer) goes in; until it has run in a world, a question is "WorldNotReady".
void water_ready() {
    if (g_off_why) return;
    if (!g_update.install(g_api, g_owner, g_update_at, reinterpret_cast<void*>(&hk_update), "queries/WaterServerUpdate")) {
        g_off_why = "the server update's hook did not go in";
        logf(KILN_LOG_ERROR, "queries: queries/WaterServerUpdate: %s; water is unavailable", g_update.error() ? g_update.error() : "not hooked");
        report(KILN_CAP_UNAVAILABLE, KILN_CAP_REASON_FAULTED, g_off_why);
        return;
    }
    g_on.store(true, std::memory_order_release);
    logf(KILN_LOG_INFO, "queries: water on (the server's simulation at +0x%llx; read between its updates, on their thread)",
         static_cast<unsigned long long>(g_sim_offset));
}

void water_world_closed() { g_server.store(nullptr, std::memory_order_release); }

KilnResult KILN_CALL t_water(KilnOwner owner, const KilnQueryWaterRequest* req, KilnQueryWaterResult* out) {
    if (!out || out->size < sizeof(KilnQueryWaterResult)) return KILN_ERR_INVALID_ARGUMENT;
    const uint32_t size = out->size;
    std::memset(out, 0, sizeof(KilnQueryWaterResult));
    out->size = size;
    out->reason = KilnStr{"", 0};
    if (!valid_water_request(req) || !water_coord(req->at.y + req->max_rise)) return KILN_ERR_INVALID_ARGUMENT;
    if (!g_api->on_tick_thread()) return KILN_ERR_WRONG_THREAD;
    // inside a world program or the update itself the world is mid-step
    if (in_program() || t_in_update) return out->reason = KQW_STR(kInsideProgram), KILN_ERR_WRONG_THREAD;
    if (!g_on.load(std::memory_order_acquire)) return KILN_ERR_UNAVAILABLE;
    const Clock c = now();
    void* server = g_server.load(std::memory_order_acquire);
    if (!world_ready(c) || !server) return refuse(out, KQW_STR("WorldNotReady"));
    const unsigned long here = GetCurrentThreadId(), there = g_update_thread.load(std::memory_order_relaxed);
    if (here != there) {
        if (!g_told_thread.exchange(true))
            logf(KILN_LOG_WARN, "queries: the game updates its water on thread %lu, the tick thread is %lu: water reads answer OtherThread", there, here);
        return refuse(out, KQW_STR("OtherThread"));
    }
    void* resource = nullptr;
    if (!seh_copy(reinterpret_cast<uintptr_t>(server) + static_cast<uintptr_t>(g_sim_offset), &resource, sizeof resource)) {
        water_off("reading the server's water simulation faulted");
        return KILN_ERR_UNAVAILABLE;
    }
    if (!resource) return refuse(out, KQW_STR("WorldNotReady"));
    if (!g_budget.admit(c.session, c.step, water_probes_max(req->max_rise))) return refuse(out, KQW_STR("BudgetExceeded"));
    if (!frame_charge(owner, 1)) return refuse(out, KQW_STR("FrameBudget"));
    const int64_t x = water_fixed(req->at.x), z = water_fixed(req->at.z);
    unsigned long code = 0;
    const WaterLevel level = water_level(req->max_rise, [&](double rise) -> int {
        const int64_t position[3] = {x, water_fixed(req->at.y + rise), z};
        uint8_t inside = 0;
        return seh_water(g_inside, resource, position, &inside, &code) ? inside != 0 : -1;
    });
    g_budget.charge(level.probes);
    if (level.fault) {
        char why[96];
        std::snprintf(why, sizeof why, "the game's in-water test faulted (0x%08lx)", code);
        water_off(why);
        return KILN_ERR_UNAVAILABLE;
    }
    out->ok = 1;
    out->wet = level.wet;
    out->surface = level.surface;
    out->depth = level.depth;
    out->probes = level.probes;
    return KILN_OK;
}

}  // namespace kq
