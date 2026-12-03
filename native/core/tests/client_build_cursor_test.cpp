// SPDX-License-Identifier: MIT
// Host tests of kiln.client.build_cursor (src/services/client_build_cursor.cpp): the layout check of the build's captures,
// the target's argument rules, begin/set/end/status and their refusals, one session for the client, the lazy install at
// the first begin (once, retried only for Again, final otherwise), the producer's write into client_cursor's frame (the
// 32.32 position, the normalised normal, material 0, set 1), the session ends (the mod's reason, the world, the owner, a
// faulting write), a target write in progress, and the producer's thread rules (it allocates nothing; a reader on another
// thread never applies a torn target). Run by test-client-build-cursor.sh (asan, tsan).
#include "services/client_build_cursor.h"

#include <sanitizer/allocator_interface.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <thread>
#include <vector>

namespace bc = kiln::build_cursor;
namespace {
int passed = 0, failed = 0;
void check(bool ok, const char* text, const std::string& detail = "") {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", text, detail.empty() ? "" : ": ", detail.c_str());
    ok ? ++passed : ++failed;
}

std::atomic<int64_t> g_now{1'000'000'000};
int64_t fake_clock() { return g_now.load(std::memory_order_relaxed); }

thread_local bool t_counting = false;
thread_local unsigned t_allocs = 0;
__attribute__((no_sanitize("address", "thread", "undefined"))) void on_malloc(const volatile void*, size_t) {
    if (t_counting) ++t_allocs;
}
__attribute__((no_sanitize("address", "thread", "undefined"))) void on_free(const volatile void*) {}

// The captures of clients 27054636, 27063612 and 27093864 (client 26430625: result 0x350, valid_at 0x378, material_at 0x374).
constexpr uint64_t kResult = 0x390, kValid = 0x28, kNormal = 0x18, kValidAt = 0x3b8, kMaterialAt = 0x3b4;

bc::Layout layout() {
    bc::Layout l{};
    bc::make_layout(kResult, kValid, kNormal, kValidAt, kMaterialAt, &l);
    return l;
}

// client_cursor's frame, as far as the result reaches.
struct Frame {
    alignas(16) uint8_t b[0x400]{};
    uintptr_t base() { return reinterpret_cast<uintptr_t>(b); }
    int64_t pos(int i) { int64_t v; std::memcpy(&v, b + kResult + 8 * i, 8); return v; }
    float normal(int i) { float v; std::memcpy(&v, b + kResult + kNormal + 4 * i, 4); return v; }
    uint8_t material() { return b[kResult + kMaterialAt - kResult]; }
    uint8_t valid() { return b[kResult + kValid]; }
};

std::atomic<bool> g_fault{false};
bool fake_write(void*, uintptr_t dst, const void* src, size_t n) {
    if (g_fault.load()) return false;
    std::memcpy(reinterpret_cast<void*>(dst), src, n);
    return true;
}
const bc::Memory kMem{&fake_write, nullptr};

constexpr KilnOwner kMod = 7, kOther = 9;
constexpr uint32_t kWorld = 3;
bc::Env env(uint32_t live = kWorld) { return {true, true, true, live}; }

bc::Install installs_ok(bc::Layout* l, const char**) {
    *l = layout();
    return bc::Install::Bound;
}
int g_again_calls = 0;
bc::Install installs_again(bc::Layout*, const char** why) {
    ++g_again_calls;
    *why = "threads could not be checked";
    return bc::Install::Again;
}
bc::Install installs_fail(bc::Layout*, const char** why) {
    *why = "the detour could not be written";
    return bc::Install::Failed;
}

void fresh(bc::Installer installer = &installs_ok) {
    bc::reset_for_tests();
    bc::set_clock_for_tests(&fake_clock);
    bc::set_installer(installer);
    bc::session_live(kWorld);
    g_fault.store(false);
}

KilnBuildCursorTarget target(double x, double y, double z, float nx = 0, float ny = 1, float nz = 0) {
    KilnBuildCursorTarget t{};
    t.size = sizeof t;
    t.flags = KILN_BUILD_CURSOR_TARGET_SET;
    t.position[0] = x;
    t.position[1] = y;
    t.position[2] = z;
    t.normal[0] = nx;
    t.normal[1] = ny;
    t.normal[2] = nz;
    return t;
}

KilnBuildCursorStatus status_of(KilnOwner owner, uint64_t session) {
    KilnBuildCursorStatus s{};
    s.size = sizeof s;
    bc::status(owner, session, &s);
    return s;
}

void layouts() {
    bc::Layout l{};
    check(bc::make_layout(kResult, kValid, kNormal, kValidAt, kMaterialAt, &l) == nullptr && l.result == 0x390 &&
              l.normal == 0x18 && l.material == 0x24 && l.valid == 0x28,
          "layout: the newer clients' captures give result 0x390, normal +0x18, material +0x24, set +0x28");
    check(bc::make_layout(0x350, 0x28, 0x18, 0x378, 0x374, &l) == nullptr && l.result == 0x350 && l.material == 0x24,
          "layout: client 26430625's captures (result 0x350)");
    check(bc::make_layout(kResult, kValid, kNormal, kValidAt + 1, kMaterialAt, &l) != nullptr,
          "layout: client_cursor's set byte must be the transform builder's (valid_at = result + valid)");
    check(bc::make_layout(0, kValid, kNormal, kValid, kMaterialAt, &l) != nullptr, "layout: a result at 0 is refused");
    check(bc::make_layout(0x10000, kValid, kNormal, 0x10000 + kValid, 0x10024, &l) != nullptr,
          "layout: a result outside the frame is refused");
    check(bc::make_layout(kResult, kValid, 0x10, kValidAt, kMaterialAt, &l) != nullptr,
          "layout: a normal over the 24-byte position is refused");
    check(bc::make_layout(kResult, kValid, kNormal, kValidAt, kResult + 0x20, &l) != nullptr,
          "layout: a material over the normal is refused");
    check(bc::make_layout(kResult, 0x24, kNormal, kResult + 0x24, kMaterialAt, &l) != nullptr,
          "layout: a set byte on the material is refused");
    check(bc::make_layout(kResult, kValid, kNormal, kValidAt, kResult, &l) != nullptr,
          "layout: a material at the result's start is refused");
}

void targets() {
    int64_t f[3];
    float n[3];
    auto t = target(1.5, -2.25, 1000.0);
    check(bc::target_ok(t, f, n) && f[0] == int64_t{3} << 31 && f[1] == -(int64_t{9} << 30) && f[2] == int64_t{1000} << 32,
          "target: metres become the game's 32.32 fixed point");
    t = target(0, 0, 0, 0, 0.995f, 0);
    check(bc::target_ok(t, f, n) && n[1] == 1.0f, "target: a normal within 1e-2 of unit length is normalised");
    t = target(0, 0, 0, 0, 0.98f, 0);
    check(!bc::target_ok(t, f, n), "target: a normal 2e-2 short of unit length is refused");
    t = target(0, 0, 0, 0, 0, 0);
    check(!bc::target_ok(t, f, n), "target: a zero normal is refused");
    t = target(std::nan(""), 0, 0);
    check(!bc::target_ok(t, f, n), "target: a NaN position is refused");
    t = target(2147483648.0, 0, 0);
    check(!bc::target_ok(t, f, n), "target: a position at 2^31 metres is refused (outside the fixed point)");
    t = target(0, 0, 0, std::numeric_limits<float>::infinity(), 0, 0);
    check(!bc::target_ok(t, f, n), "target: an infinite normal is refused");
    t = target(0, 0, 0);
    t.reserved = 1;
    check(!bc::target_ok(t, f, n), "target: reserved not 0 is refused");
    t = target(0, 0, 0);
    t.flags |= 2;
    check(!bc::target_ok(t, f, n), "target: an unknown flag is refused");
    t = target(std::nan(""), 0, 0, 0, 0, 0);
    t.flags = 0;
    check(bc::target_ok(t, f, n), "target: without SET the fields are not looked at (a clear)");
}

void refusals() {
    fresh();
    uint64_t s = 0;
    check(bc::begin(env(), 0, &s) == KILN_ERR_INVALID_ARGUMENT, "begin: owner 0 is an invalid argument");
    check(bc::begin(env(), kMod, nullptr) == KILN_ERR_INVALID_ARGUMENT, "begin: no out is an invalid argument");
    bc::Env revoked = env();
    revoked.owner_alive = false;
    check(bc::begin(revoked, kMod, &s) == KILN_ERR_REVOKED, "begin: a revoked owner");
    bc::Env server = env();
    server.client_side = false;
    check(bc::begin(server, kMod, &s) == KILN_ERR_UNAVAILABLE, "begin: a dedicated server is unavailable");
    bc::Env idle = env();
    idle.hooks = false;
    check(bc::begin(idle, kMod, &s) == KILN_ERR_UNAVAILABLE, "begin: safe idle is unavailable");
    check(bc::begin(env(0), kMod, &s) == KILN_BUILD_CURSOR_ERR_STALE && bc::stats().installs == 0,
          "begin: no live client world is stale, and nothing is installed for it");
    bc::reset_for_tests();
    const char* why = nullptr;
    check(bc::begin(env(), kMod, &s) == KILN_ERR_UNAVAILABLE && !bc::usable(&why, nullptr) && why &&
              std::strstr(why, "client.build_cursor_query"),
          "begin: unavailable on a build without the query; usable() names the sigdb feature");

    fresh();
    check(bc::begin(env(), kMod, &s) == KILN_OK && s != 0, "begin: the first session");
    uint64_t s2 = 0;
    check(bc::begin(env(), kOther, &s2) == KILN_BUILD_CURSOR_ERR_BUSY && s2 == 0, "begin: a second owner is busy");
    check(bc::begin(env(), kMod, &s2) == KILN_BUILD_CURSOR_ERR_BUSY, "begin: the same owner again is busy too");
    auto t = target(1, 2, 3);
    check(bc::set(env(), kOther, s, &t) == KILN_BUILD_CURSOR_ERR_STALE, "set: another owner's session is stale");
    check(bc::set(env(), kMod, s + 1, &t) == KILN_BUILD_CURSOR_ERR_STALE, "set: another session id is stale");
    auto bad = target(1, 2, 3, 0, 0, 0);
    check(bc::set(env(), kMod, s, &bad) == KILN_ERR_INVALID_ARGUMENT, "set: a bad target is an invalid argument");
    auto shortt = target(1, 2, 3);
    shortt.size = sizeof shortt - 4;
    check(bc::set(env(), kMod, s, &shortt) == KILN_ERR_INVALID_ARGUMENT, "set: a short record is an invalid argument");
    check(bc::set(env(), 0, s, &t) == KILN_ERR_INVALID_ARGUMENT, "set: owner 0 is an invalid argument");
    check(bc::set(revoked, kMod, s, &t) == KILN_ERR_REVOKED, "set: a revoked owner");
    check(bc::set(server, kMod, s, &t) == KILN_ERR_UNAVAILABLE, "set: a dedicated server is unavailable");
    check(bc::set(env(), kMod, s, &t) == KILN_OK && status_of(kMod, s).has_target == 1, "set: the owner's own session");
    check(bc::set(env(), kMod, s, nullptr) == KILN_OK && status_of(kMod, s).has_target == 0, "set: NULL clears the target");
    check(bc::end(kOther, s, KILN_BUILD_CURSOR_END_CLOSED) == KILN_BUILD_CURSOR_ERR_STALE, "end: another owner is stale");
    check(bc::end(0, s, KILN_BUILD_CURSOR_END_CLOSED) == KILN_ERR_INVALID_ARGUMENT, "end: owner 0 is an invalid argument");
    KilnBuildCursorStatus st{};
    st.size = sizeof st - 1;
    check(bc::status(kMod, s, &st) == KILN_ERR_INVALID_ARGUMENT, "status: a short record is an invalid argument");
    check(status_of(kOther, s).state == KILN_BUILD_CURSOR_STATE_UNKNOWN, "status: another owner sees UNKNOWN");
    check(status_of(kMod, s).state == KILN_BUILD_CURSOR_STATE_ACTIVE && status_of(kMod, s).client_session == kWorld,
          "status: active, in the client world it began in");
    check(bc::end(kMod, s, 99) == KILN_OK && status_of(kMod, s).end_reason == KILN_BUILD_CURSOR_END_CLOSED,
          "end: an unknown reason is CLOSED");
    check(bc::end(kMod, s, KILN_BUILD_CURSOR_END_CLOSED) == KILN_BUILD_CURSOR_ERR_STALE, "end: twice is stale");
    check(bc::begin(env(), kOther, &s2) == KILN_OK && s2 > s, "begin: after the end another owner may begin");
    check(status_of(kMod, s).state == KILN_BUILD_CURSOR_STATE_UNKNOWN, "status: an older session is UNKNOWN");
}

void lazy_install() {
    fresh(&installs_again);
    g_again_calls = 0;
    uint64_t s = 0;
    bool installed = true;
    check(bc::usable(nullptr, &installed) && !installed, "install: an installer waits; nothing is hooked at the start");
    check(bc::begin(env(), kMod, &s) == KILN_ERR_UNAVAILABLE && g_again_calls == 1, "install: Again refuses that begin");
    check(bc::begin(env(), kMod, &s) == KILN_ERR_UNAVAILABLE && g_again_calls == 1,
          "install: a begin within the retry time does not try again");
    g_now.fetch_add(bc::kInstallRetryNs);
    check(bc::begin(env(), kMod, &s) == KILN_ERR_UNAVAILABLE && g_again_calls == 2 && !bc::install_failed(),
          "install: the second attempt after the retry time");
    g_now.fetch_add(bc::kInstallRetryNs);
    check(bc::begin(env(), kMod, &s) == KILN_ERR_UNAVAILABLE && g_again_calls == 3 && bc::install_failed(),
          "install: the third Again is final");
    const char* why = nullptr;
    check(!bc::usable(&why, nullptr) && why && std::strstr(why, "threads"), "install: the reason is the last attempt's");
    g_now.fetch_add(bc::kInstallRetryNs);
    check(bc::begin(env(), kMod, &s) == KILN_ERR_UNAVAILABLE && g_again_calls == 3, "install: no attempt after the last");

    fresh(&installs_fail);
    const uint64_t gen = bc::generation();
    check(bc::begin(env(), kMod, &s) == KILN_ERR_UNAVAILABLE && bc::install_failed() && bc::generation() != gen,
          "install: Failed is final at once and the row's generation moves");

    fresh();
    check(bc::begin(env(), kMod, &s) == KILN_OK && bc::stats().installs == 1 && bc::usable(nullptr, &installed) &&
              installed,
          "install: the first begin installs, once");
    bc::end(kMod, s, KILN_BUILD_CURSOR_END_CLOSED);
    check(bc::begin(env(), kMod, &s) == KILN_OK && bc::stats().installs == 1, "install: a later begin installs nothing");
}

void writes() {
    fresh();
    Frame f;
    std::memset(f.b, 0xcc, sizeof f.b);
    uint64_t s = 0;
    bc::begin(env(), kMod, &s);
    bc::apply(f.base(), kMem);
    check(f.valid() == 0xcc && bc::stats().applied == 0, "apply: a session without a target leaves the game's result");
    auto t = target(1024.5, 37.25, -2048.75, 0, 0.995f, 0);
    bc::set(env(), kMod, s, &t);
    bc::apply(f.base(), kMem);
    check(f.pos(0) == int64_t{2049} << 31 && f.pos(1) == int64_t{149} << 30 && f.pos(2) == -(int64_t{8195} << 30),
          "apply: the position goes to +0 as 32.32");
    check(f.normal(0) == 0 && f.normal(1) == 1.0f && f.normal(2) == 0, "apply: the normal, normalised, at +normal");
    check(f.material() == 0 && f.valid() == 1, "apply: material 0 and set 1");
    check(f.b[kResult + 0x25] == 0xcc && f.b[kResult + 0x29] == 0xcc && f.b[kResult - 1] == 0xcc,
          "apply: nothing else of the frame is written");
    check(status_of(kMod, s).applied == 1 && bc::stats().applied == 1, "apply: counted for the session and the process");
    bc::set(env(), kMod, s, nullptr);
    std::memset(f.b, 0xcc, sizeof f.b);
    bc::apply(f.base(), kMem);
    check(f.valid() == 0xcc, "apply: a cleared target leaves the game's result again");
    bc::set(env(), kMod, s, &t);
    bc::end(kMod, s, KILN_BUILD_CURSOR_END_CLOSED);
    bc::apply(f.base(), kMem);
    check(f.valid() == 0xcc, "apply: nothing after the session ended");

    // unbound: nothing (a build where the install never ran)
    bc::reset_for_tests();
    bc::session_live(kWorld);
    std::memset(f.b, 0xcc, sizeof f.b);
    bc::apply(f.base(), kMem);
    check(f.valid() == 0xcc, "apply: unbound does nothing");
}

void ends() {
    fresh();
    uint64_t s = 0;
    auto t = target(1, 2, 3);
    bc::begin(env(), kMod, &s);
    bc::end(kMod, s, KILN_BUILD_CURSOR_END_GAME_MENU);
    check(status_of(kMod, s).end_reason == KILN_BUILD_CURSOR_END_GAME_MENU, "end: the mod's layer's GAME_MENU");
    bc::begin(env(), kMod, &s);
    bc::end(kMod, s, KILN_BUILD_CURSOR_END_DEATH);
    check(status_of(kMod, s).end_reason == KILN_BUILD_CURSOR_END_DEATH, "end: DEATH");
    bc::begin(env(), kMod, &s);
    bc::end(kMod, s, KILN_BUILD_CURSOR_END_WORLD);
    check(status_of(kMod, s).end_reason == KILN_BUILD_CURSOR_END_CLOSED, "end: a mod cannot claim WORLD (CLOSED)");

    bc::begin(env(), kMod, &s);
    bc::set(env(), kMod, s, &t);
    bc::session_ended(kWorld);
    Frame f;
    bc::apply(f.base(), kMem);
    check(status_of(kMod, s).end_reason == KILN_BUILD_CURSOR_END_WORLD && f.valid() == 0,
          "end: the client world's STOPPING ends it (WORLD); nothing applied");
    bc::session_live(kWorld + 1);
    check(bc::begin(env(kWorld + 1), kMod, &s) == KILN_OK, "end: a new world begins anew");
    bc::session_live(kWorld + 2);
    check(status_of(kMod, s).end_reason == KILN_BUILD_CURSOR_END_WORLD,
          "end: another live world ends it even without its STOPPING");

    bc::begin(env(kWorld + 2), kMod, &s);
    bc::owner_gone(kOther);
    check(status_of(kMod, s).state == KILN_BUILD_CURSOR_STATE_ACTIVE, "end: another owner's revocation leaves it");
    bc::owner_gone(kMod);
    check(status_of(kMod, s).end_reason == KILN_BUILD_CURSOR_END_UNLOADED, "end: its owner's revocation (UNLOADED)");

    // a session of the live world is only applied while that world is live
    bc::begin(env(kWorld + 2), kMod, &s);
    bc::set(env(kWorld + 2), kMod, s, &t);
    Frame g;
    bc::session_live(0);
    bc::apply(g.base(), kMem);
    check(g.valid() == 0, "apply: not while no client world is live (a loading screen)");

    // a faulting write ends the session FAULT
    bc::session_live(kWorld + 2);
    bc::end(kMod, s, KILN_BUILD_CURSOR_END_CLOSED);
    bc::begin(env(kWorld + 2), kMod, &s);
    bc::set(env(kWorld + 2), kMod, s, &t);
    g_fault.store(true);
    bc::apply(g.base(), kMem);
    g_fault.store(false);
    bc::apply(g.base(), kMem);
    check(g.valid() == 0 && bc::stats().faults == 1, "apply: a faulting write stops the writes of that session");
    check(status_of(kMod, s).end_reason == KILN_BUILD_CURSOR_END_FAULT, "end: the fault ends it (FAULT) at the next call");
    check(bc::begin(env(kWorld + 2), kMod, &s) == KILN_OK, "end: a faulted session frees the client for a new one");
    bc::set(env(kWorld + 2), kMod, s, &t);
    bc::apply(g.base(), kMem);
    check(g.valid() == 1, "apply: the new session writes again");
}

void held_write() {
    fresh();
    uint64_t s = 0;
    bc::begin(env(), kMod, &s);
    auto t = target(5, 6, 7);
    bc::hold_write_for_tests(true);
    bc::set(env(), kMod, s, &t);
    Frame f;
    bc::apply(f.base(), kMem);
    check(f.valid() == 0 && bc::stats().skipped == 1, "apply: a target write in progress skips the visit (counted)");
    bc::hold_write_for_tests(false);
    bc::apply(f.base(), kMem);
    check(f.valid() == 1 && f.pos(0) == int64_t{5} << 32, "apply: the write done, the next visit applies it");
}

void producer_allocates_nothing() {
    fresh();
    uint64_t s = 0;
    bc::begin(env(), kMod, &s);
    auto t = target(1, 2, 3);
    bc::set(env(), kMod, s, &t);
    Frame f;
    t_allocs = 0;
    t_counting = true;
    for (int i = 0; i < 100; ++i) bc::apply(f.base(), kMem);
    t_counting = false;
    check(t_allocs == 0, "apply: allocates nothing", std::to_string(t_allocs) + " allocations");
}

void no_torn_targets() {
    fresh();
    uint64_t s = 0;
    bc::begin(env(), kMod, &s);
    std::atomic<bool> stop{false};
    std::atomic<int> torn{0};
    std::thread producer([&] {
        Frame f;
        while (!stop.load(std::memory_order_relaxed)) {
            std::memset(f.b, 0, sizeof f.b);
            bc::apply(f.base(), kMem);
            if (!f.valid()) continue;
            // every target the writer sets has x = y = z (metres) and a normal along x or y
            if (f.pos(0) != f.pos(1) || f.pos(1) != f.pos(2) || !(f.normal(0) == 1.0f || f.normal(1) == 1.0f))
                torn.fetch_add(1);
        }
    });
    for (int i = 1; i <= 20000; ++i) {
        auto t = (i & 1) ? target(i, i, i, 1, 0, 0) : target(-i, -i, -i, 0, 1, 0);
        bc::set(env(), kMod, s, &t);
        if (i % 1000 == 0) bc::set(env(), kMod, s, nullptr);
    }
    stop.store(true);
    producer.join();
    check(torn.load() == 0, "apply: a reader on another thread never applies a torn target",
          std::to_string(torn.load()) + " torn");
}

}  // namespace

int main() {
    __sanitizer_install_malloc_and_free_hooks(&on_malloc, &on_free);
    layouts();
    targets();
    refusals();
    lazy_install();
    writes();
    ends();
    held_write();
    producer_allocates_nothing();
    no_torn_targets();
    std::printf("%d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
