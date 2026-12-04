// SPDX-License-Identifier: MIT
// Host tests of kiln.client's state answer (src/services/client_state.h, called by client.cpp c_state): a read that
// tick::session refused (after a tick fault) says "unknown" (KILN_ERR_UNAVAILABLE) and still fills the record with this
// process's own side, session NONE, no local player and the last good generation and counters, on a game client and on a
// dedicated server; a good read answers as before; the kept values never go back, also with readers on several threads;
// and client.cpp passes tick::session's result and the exe's side to it and drops no session result (checked as source,
// as tick_drain_test does for tick.cpp). Run by test-client-state.sh (asan, tsan) with client.cpp's path.
#include "services/client_state.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace cs = kiln::client_state;
namespace {
int passed = 0, failed = 0;
void check(bool ok, const char* text, const std::string& detail = "") {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", text, detail.empty() ? "" : ": ", detail.c_str());
    ok ? ++passed : ++failed;
}

// The record c_state hands tick::session: size set, the rest zero. tick::session returns KILN_ERR_UNAVAILABLE without
// touching it once the tick faulted (tick.cpp session(): `if (g_faulted.load()) return KILN_ERR_UNAVAILABLE;`).
KilnSessionInfo refused_record() {
    KilnSessionInfo s{};
    s.size = sizeof s;
    return s;
}

// A good read of a game client hosting its world: server world 2 at step 9000, client world 3 at step 12000.
KilnSessionInfo hosting_record(uint32_t generation = 6, uint64_t server_steps = 9000, uint64_t client_steps = 12000) {
    KilnSessionInfo s = refused_record();
    s.state = KILN_SESSION_HOST;
    s.side = KILN_SIDE_CLIENT;
    s.generation = generation;
    s.worlds[KILN_WORLD_SERVER] = 0x1000;
    s.worlds[KILN_WORLD_PREDICTION] = 0x2000;
    s.worlds[KILN_WORLD_CLIENT] = 0x3000;
    s.sessions[KILN_WORLD_SERVER] = 2;
    s.sessions[KILN_WORLD_PREDICTION] = 3;
    s.sessions[KILN_WORLD_CLIENT] = 3;
    s.lifecycle = 1;
    s.steps[KILN_WORLD_SERVER] = server_steps;
    s.steps[KILN_WORLD_PREDICTION] = client_steps;
    s.steps[KILN_WORLD_CLIENT] = client_steps;
    return s;
}

constexpr cs::Facts kClient{KILN_SIDE_CLIENT, 7, true};  // a game client whose local player 7 the client Pre read
constexpr cs::Facts kServer{KILN_SIDE_SERVER, 0, false};

// The caller's record before the call: garbage, size set (state() writes every field).
KilnClientState caller_record() {
    KilnClientState c;
    std::memset(&c, 0xab, sizeof c);
    c.size = sizeof c;
    return c;
}

std::string fields(KilnResult rc, const KilnClientState& c) {
    char b[256];
    std::snprintf(b, sizeof b, "rc %d side %u session %u generation %u local %u flags %u sessions %u/%u steps %llu/%llu",
                  static_cast<int>(rc), c.side, c.session, c.generation, c.local_player, c.flags, c.client_session,
                  c.server_session, static_cast<unsigned long long>(c.client_steps),
                  static_cast<unsigned long long>(c.server_steps));
    return b;
}

// Old code (7e64d38d c_state): KILN_OK and side = the refused record's 0, KILN_SIDE_SERVER, with the build's
// KILN_CLIENT_LOCAL_PLAYER flag. Fails on the result and on the side.
void fault_on_a_game_client() {
    cs::Last last;
    KilnClientState c = caller_record();
    const KilnResult rc = cs::compose(KILN_ERR_UNAVAILABLE, refused_record(), kClient, last, &c);
    const std::string got = fields(rc, c);
    check(rc == KILN_ERR_UNAVAILABLE, "client fault: state() says unknown (KILN_ERR_UNAVAILABLE), not KILN_OK", got);
    check(c.side == KILN_SIDE_CLIENT, "client fault: the side stays the game client's, never KILN_SIDE_SERVER", got);
    check(c.size == sizeof c && c.session == KILN_SESSION_NONE && c.local_player == 0 && c.flags == 0,
          "client fault: the record is still filled: session NONE, no local player, no flags", got);
    check(c.generation == 0 && c.client_session == 0 && c.server_session == 0 && c.client_steps == 0 &&
              c.server_steps == 0,
          "client fault before any good read: the counters are 0 (nothing was known)", got);
}

// Old code: KILN_OK, with every field copied from the refused record (here side CLIENT and session DEDICATED;
// tick::session leaves it empty, side 0, which only matches by chance on a server). Fails on the result and the side.
void fault_on_a_dedicated_server() {
    cs::Last last;
    KilnClientState c = caller_record();
    KilnSessionInfo s = refused_record();
    s.state = KILN_SESSION_DEDICATED;  // what a good read said: a refused read must not pass on anything of its record
    s.side = KILN_SIDE_CLIENT;
    const KilnResult rc = cs::compose(KILN_ERR_UNAVAILABLE, s, kServer, last, &c);
    const std::string got = fields(rc, c);
    check(rc == KILN_ERR_UNAVAILABLE, "server fault: state() says unknown (KILN_ERR_UNAVAILABLE)", got);
    check(c.side == KILN_SIDE_SERVER && c.session == KILN_SESSION_NONE && c.local_player == 0 && c.flags == 0,
          "server fault: the side is the exe's (server), whatever the refused record holds; session NONE", got);
}

// Old code: the good read matches (the same mapping), then the fault answers side 0 and every counter 0 under KILN_OK.
// Fails on the result, the side and the kept counters.
void hosting_then_fault() {
    cs::Last last;
    KilnClientState c = caller_record();
    KilnResult rc = cs::compose(KILN_OK, hosting_record(), kClient, last, &c);
    std::string got = fields(rc, c);
    check(rc == KILN_OK && c.size == sizeof c && c.side == KILN_SIDE_CLIENT && c.session == KILN_SESSION_HOST &&
              c.generation == 6 && c.local_player == 7 && c.flags == (KILN_CLIENT_LOCAL_PLAYER | KILN_CLIENT_LIFECYCLE) &&
              c.client_session == 3 && c.server_session == 2 && c.client_steps == 12000 && c.server_steps == 9000,
          "good read while hosting: the answer c_state always gave", got);

    KilnSessionInfo menu = hosting_record();
    menu.state = KILN_SESSION_NONE;
    rc = cs::compose(KILN_OK, menu, kClient, last, &c);
    check(rc == KILN_OK && c.session == KILN_SESSION_NONE && c.local_player == 0 && (c.flags & KILN_CLIENT_LOCAL_PLAYER),
          "good read in the menu: no local player, the build still knows how to read it", fields(rc, c));

    c = caller_record();
    rc = cs::compose(KILN_ERR_UNAVAILABLE, refused_record(), kClient, last, &c);
    got = fields(rc, c);
    check(rc == KILN_ERR_UNAVAILABLE && c.side == KILN_SIDE_CLIENT, "fault after hosting: unknown, still the client side",
          got);
    check(c.generation == 6 && c.client_session == 3 && c.server_session == 2 && c.client_steps == 12000 &&
              c.server_steps == 9000,
          "fault after hosting: generation and counters keep the good read's (no new world that never started)", got);
    check(c.session == KILN_SESSION_NONE && c.local_player == 0 && c.flags == 0,
          "fault after hosting: no session, local player or flags carried over (Kiln cannot see them now)", got);
}

// Old code keeps nothing: the fault answers 0 counters. Fails on the kept values.
void kept_values_never_go_back() {
    cs::Last last;
    KilnClientState c = caller_record();
    cs::compose(KILN_OK, hosting_record(9, 500, 700), kClient, last, &c);  // a newer read on one thread
    cs::compose(KILN_OK, hosting_record(8, 400, 600), kClient, last, &c);  // an older one finishing later on another
    const KilnResult rc = cs::compose(KILN_ERR_UNAVAILABLE, refused_record(), kClient, last, &c);
    check(rc == KILN_ERR_UNAVAILABLE && c.generation == 9 && c.server_steps == 500 && c.client_steps == 700,
          "an older good read finishing later never lowers what a fault answers", fields(rc, c));
}

// Readers on several threads (state() is any-thread): good reads with rising counters on four threads, refused reads on
// two. Every refused answer has the client side and counters that never fall; at the end the kept values are the highest
// any good read gave. Under tsan: no data race on the kept values. Old code: the refused answers carry side 0.
void readers_on_threads() {
    cs::Last last;
    constexpr int kWriters = 4, kReaders = 2;
    constexpr uint32_t kReads = 20000;
    std::atomic<bool> go{false};
    std::atomic<int> writers_left{kWriters};
    std::atomic<uint64_t> wrong_side{0}, went_back{0}, not_unknown{0}, refused{0};
    std::vector<std::thread> threads;
    for (int w = 0; w < kWriters; ++w)
        threads.emplace_back([&, w] {
            while (!go.load()) std::this_thread::yield();
            for (uint32_t i = 1; i <= kReads; ++i) {
                const uint32_t n = i * kWriters + static_cast<uint32_t>(w);
                KilnClientState c = caller_record();
                cs::compose(KILN_OK, hosting_record(n, n * 2ull, n * 3ull), kClient, last, &c);
            }
            writers_left.fetch_sub(1);
        });
    for (int r = 0; r < kReaders; ++r)
        threads.emplace_back([&] {
            while (!go.load()) std::this_thread::yield();
            KilnClientState before{};
            do {
                KilnClientState c = caller_record();
                const KilnResult rc = cs::compose(KILN_ERR_UNAVAILABLE, refused_record(), kClient, last, &c);
                refused.fetch_add(1);
                if (rc != KILN_ERR_UNAVAILABLE) not_unknown.fetch_add(1);
                if (c.side != KILN_SIDE_CLIENT) wrong_side.fetch_add(1);
                if (c.generation < before.generation || c.client_steps < before.client_steps ||
                    c.server_steps < before.server_steps)
                    went_back.fetch_add(1);
                before = c;
            } while (writers_left.load() > 0);
        });
    go = true;
    for (auto& t : threads) t.join();
    const uint32_t top = kReads * kWriters + (kWriters - 1);
    check(refused.load() > 0 && not_unknown.load() == 0 && wrong_side.load() == 0,
          "threads: every refused answer is unknown with the client side",
          std::to_string(refused.load()) + " refused, " + std::to_string(wrong_side.load()) + " with the wrong side");
    check(went_back.load() == 0, "threads: the counters a refused answer gives never fall on a reader thread");
    KilnClientState c = caller_record();
    cs::compose(KILN_ERR_UNAVAILABLE, refused_record(), kClient, last, &c);
    check(c.generation == top && c.server_steps == top * 2ull && c.client_steps == top * 3ull,
          "threads: the kept values are the highest good read's", fields(KILN_ERR_UNAVAILABLE, c));
}

std::string body_of(const std::string& src, const std::string& head) {
    const size_t fn = src.find(head);
    const size_t end = fn == std::string::npos ? fn : src.find("\n}\n", fn);
    return fn == std::string::npos || end == std::string::npos ? std::string() : src.substr(fn, end - fn);
}

// client.cpp as source (its other members need the game): c_state hands tick::session's result, its record and the exe's
// side to compose and returns what compose says; no call of tick::session in client.cpp drops its result. Old code:
// c_state's `tick::session(&s);` dropped the result, copied `c.side = s.side` and returned KILN_OK, and
// live_client_session dropped it too. Fails on every check.
void client_cpp_wiring(const char* path) {
    std::ifstream in(path);
    std::stringstream ss;
    ss << in.rdbuf();
    const std::string src = ss.str();
    check(!src.empty(), "client.cpp read", path);
    const std::string state = body_of(src, "KilnResult KILN_CALL c_state(KilnClientState* out) {");
    const size_t session = state.find("const KilnResult rc = tick::session(&s);");
    const size_t facts = state.find("const client_state::Facts facts{image().side,");
    const size_t compose = state.find("return client_state::compose(rc, s, facts, g_last_state, out);");
    check(!state.empty() && session != std::string::npos && facts != std::string::npos && compose != std::string::npos &&
              session < compose && facts < compose,
          "c_state passes tick::session's result and the exe's side (image().side) to compose and returns its answer");
    check(!state.empty() && state.find("s.side") == std::string::npos && state.find("return KILN_OK") == std::string::npos,
          "c_state takes no side from the session record and never answers KILN_OK on its own");
    // a statement that starts with the call has nowhere to put its result
    std::istringstream lines(src);
    std::string line, dropped;
    while (std::getline(lines, line))
        if (line.find_first_not_of(" \t") != std::string::npos &&
            line.compare(line.find_first_not_of(" \t"), 14, "tick::session(") == 0)
            dropped += line + "; ";
    check(dropped.empty(), "client.cpp drops no tick::session result", dropped);
    const std::string live = body_of(src, "uint32_t live_client_session() {");
    check(live.find("if (tick::session(&s) != KILN_OK) return 0;") != std::string::npos,
          "live_client_session: a refused read is no live client session");
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: client_state_test <client.cpp>\n");
        return 2;
    }
    fault_on_a_game_client();
    fault_on_a_dedicated_server();
    hosting_then_fault();
    kept_values_never_go_back();
    readers_on_threads();
    client_cpp_wiring(argv[1]);
    std::printf("%d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
