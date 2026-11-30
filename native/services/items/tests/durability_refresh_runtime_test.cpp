// SPDX-License-Identifier: MIT
// Production gear glue with host fakes: no game, Windows code or Wine is executed. C++ exceptions model the guards,
// not Windows SEH. In particular, a joined client has no server Pre to discard a durability notification.
#include <cstddef>
void* _aligned_malloc(size_t, size_t);  // unused registration path; removed by section GC
#include "../gear.cpp"

namespace kitems {
Engine E{};
namespace {
int passed = 0, failed = 0;
#define CHECK(x) ((x) ? ++passed : (++failed, std::printf("FAIL line %d: %s\n", __LINE__, #x)))
uintptr_t fake_world = 0;
uint64_t fake_ticket = 0;
KilnApi fake_api{};
KilnWorldApi fake_world_api{};

void reset_runtime() {
    gear_world_closed();
    g_pending.clear();
    g_done.clear();
    g_callbacks.clear();
    g_up_pending.clear();
    g_up_done.clear();
    g_up_callbacks.clear();
    fake_world = 0;
    F.sym = true;
    g_off.store(false);
    g_w = &fake_world_api;
    g_state.store(KILN_ITEMS_PROGRAM_ACTIVE);
}

void no_server_notification_has_no_pre() {
    reset_runtime();
    internal_balance_changed();  // ContentSync on a joined client, or a change before hosting
    // Do not call sweep_pre/idle here: subscribe_tick never runs without a server world.
    fake_world = 1;  // the first server world starts later, without an earlier server STOPPING
    sweep_pre(1);
    CHECK(!g_sweep.due());
    CHECK(!g_sweep.busy(1));
}

void server_notification_and_world_close() {
    reset_runtime();
    fake_world = 1;
    sweep_pre(1);
    internal_balance_changed();
    CHECK(g_sweep.due() && g_sweep.busy(1));
    gear_world_closed();
    CHECK(!g_sweep.due() && !g_sweep.active() && g_sweep.in_flight() == 0);
}

void shared_queue_preserves_public_full_result() {
    reset_runtime();
    const auto request = refresh::request(refresh::Candidate{42, 7, 1001});
    uint64_t ticket = 0;
    CHECK(gear_write(10, &request, nullptr, nullptr, &ticket) == KILN_OK);
    CHECK(ticket != 0 && g_pending.size() == 1 && g_pending.front().r.flags == KILN_ITEMS_GEAR_DURABILITY_REFRESH);
    while (g_pending.size() < kMaxPending) g_pending.push_back(g_pending.front());
    const uint64_t previous = ticket;
    CHECK(gear_write(10, &request, nullptr, nullptr, &ticket) == KILN_ERR_UNAVAILABLE);
    CHECK(ticket == previous && g_pending.size() == kMaxPending);
    SweepEnv env{};
    CHECK(env.room() == 0);
    CHECK(env.submit(refresh::Candidate{43, 8, 1002}, &ticket) == refresh::Admit::Full);
    CHECK(ticket == previous && g_pending.size() == kMaxPending);
}
}  // namespace

void items_log(int, const char*, ...) {}
const KilnApi* items_api() { return &fake_api; }
KilnOwner items_owner() { return 1; }
uintptr_t items_server_world() { return fake_world; }
uint64_t items_next_ticket() { return ++fake_ticket; }
uint64_t current_step() { return 1; }
uint32_t stamp_for(uint32_t, uint32_t) { return 7; }

int run_runtime_tests() {
    no_server_notification_has_no_pre();
    server_notification_and_world_close();
    shared_queue_preserves_public_full_result();
    reset_runtime();
    std::printf("durability_refresh_runtime_test: %d checks passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
}  // namespace kitems

int main() { return kitems::run_runtime_tests(); }
