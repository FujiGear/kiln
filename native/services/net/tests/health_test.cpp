// SPDX-License-Identifier: MIT
// host tests of kiln.net's watch over the game's network session (health.cpp; test-net-host.sh; docs/re/network.md "The
// receive livelock"). Numbered: 1 the game's trouble lines are told apart, every other line is none; 2 a pool reading is
// sane only within its bounds; 3 the receive budget changes nothing below its bounds and ends a call at 512 packets, or
// at 25 ms once it took 64, never before a packet; 4 a call that ended on the game's own way out counts its packets
// without the last, empty take; 5 the 2026-12-01 incident replayed: the pool fills, the watchdog warns once, reminds
// each minute, says when it ends, and the section shows it; 6 a stream of "ack not stored" lines alone starts the stall
// (no pool reading on this build); 7 the section's windows: maxima and counts start over at each line, Kiln's frames are
// the window's difference, and the text is one JSON object; 8 nothing seen: no section; 9 threads: frames, lines,
// the budget and the line writer at once (TSan).
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "../health.h"

using namespace knet::health;

namespace {

int g_checks = 0, g_failures = 0;
#define CHECK(cond, ...)                                        \
    do {                                                        \
        ++g_checks;                                             \
        if (!(cond)) {                                          \
            ++g_failures;                                       \
            std::printf("FAIL line %d: %s: ", __LINE__, #cond); \
            std::printf(__VA_ARGS__);                           \
            std::printf("\n");                                  \
        }                                                       \
    } while (0)

bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

// The same structural check the core makes before it writes a section (tick_stats.h section_json_ok).
bool one_object(const std::string& s) {
    if (s.size() < 2 || s.front() != '{' || s.back() != '}') return false;
    int depth = 0;
    bool in_str = false, esc = false;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (static_cast<unsigned char>(c) < 0x20) return false;
        if (in_str) {
            if (esc) esc = false;
            else if (c == '\\') esc = true;
            else if (c == '"') in_str = false;
            continue;
        }
        if (c == '"') in_str = true;
        else if (c == '{' || c == '[') ++depth;
        else if (c == '}' || c == ']') {
            if (--depth < 0) return false;
            if (depth == 0 && i + 1 != s.size()) return false;
        }
    }
    return depth == 0 && !in_str;
}

PoolSample pool(uint32_t used, uint32_t peak, uint64_t allocs = 0) { return PoolSample{used, peak, 2048, 1528, allocs}; }

void t1_classify() {
    CHECK(classify("[online] Could not allocate network packet, because packet pool is out of memory!") == GameLine::PoolEmpty, "pool");
    CHECK(classify("[session] Could not store acknowledge of packet id: 3085032 (out of memory).") == GameLine::AckFull, "ack");
    CHECK(classify("[session] Could not store acknowledge of packet id: 3085032.") == GameLine::None,
          "the line without '(out of memory)' is the one without a machine, not a full list");
    CHECK(classify("Could not prune enough replication states for player 0!") == GameLine::PruneFail, "prune");
    CHECK(classify("[session] Congestion detected for machine 2(2) (rtt 891.71 ms, reference bandwidth 82.114258, not careful mode )") ==
              GameLine::Congestion, "congestion");
    CHECK(classify("[online] Timeout for peer 1(1)") == GameLine::PeerTimeout, "timeout");
    CHECK(classify("[online] Session failed for peer 1(4) with error 1000") == GameLine::SessionFailed, "session failed");
    CHECK(classify("[session] Pending packets list is full. Deleted oldest packet from 1(2)") == GameLine::PendingFull, "pending");
    CHECK(classify("[server] Bad Performance 20,430 us (peak: 1,281,828 us)") == GameLine::None, "other lines");
    CHECK(classify("") == GameLine::None, "empty");
}

void t2_sane() {
    CHECK(pool_sane(pool(12, 40)), "a normal reading");
    CHECK(pool_sane(pool(2048, 2048)), "a full pool");
    CHECK(!pool_sane(pool(2049, 2049)), "more in use than the pool has");
    CHECK(!pool_sane(pool(40, 12)), "in use above the all-time peak (a torn read)");
    PoolSample s = pool(1, 1);
    s.capacity = 8;
    CHECK(!pool_sane(s), "a tiny capacity");
    s = pool(1, 1);
    s.stride = 64;
    CHECK(!pool_sane(s), "a stride below a packet");
}

void t3_budget_bounds() {
    ReceiveBudget b;
    // a normal call: a handful of packets, then the game's own way out
    b.begin(0);
    for (int i = 0; i < 5; ++i) CHECK(!b.next(0.1 * i), "a short call runs on (turn %d)", i);
    // a long burst within the time bound: ends at 512 packets, not before
    b.begin(10);
    int turns = 0;
    while (!b.next(10.0 + turns * 0.001)) ++turns;
    CHECK(turns == static_cast<int>(ReceiveBudget::kMaxPackets), "ended after exactly 512 packets (%d)", turns);
    // slow packets: 25 ms pass, but not before 64 packets were handled
    b.begin(100);
    turns = 0;
    while (!b.next(100.0 + turns * 1.0)) ++turns;
    CHECK(turns == static_cast<int>(ReceiveBudget::kMinPackets), "a slow call ends at 64 packets once 25 ms passed (%d)", turns);
    // fast for 25 ms: ends at the first turn past 25 ms with 64 or more packets
    b.begin(200);
    turns = 0;
    while (!b.next(200.0 + turns * 0.2)) ++turns;
    CHECK(turns == 125, "ends at the first turn at or past 25 ms: 125 packets handled (%d)", turns);
    // the very first turn of a call never ends it, however late
    b.begin(1000);
    CHECK(!b.next(5000), "no call ends before it handled a packet");
    const ReceiveBudget::Window w = b.take();
    CHECK(w.cut == 3, "three calls were ended (%llu)", static_cast<unsigned long long>(w.cut));
    CHECK(w.max_packets == ReceiveBudget::kMaxPackets, "the longest call: 512 packets (%u)", w.max_packets);
    CHECK(w.calls == 5, "five calls (%llu)", static_cast<unsigned long long>(w.calls));
    const ReceiveBudget::Window again = b.take();
    CHECK(again.calls == 0 && again.cut == 0 && again.max_packets == 0, "a take starts the next window");
}

void t4_budget_natural_exit() {
    ReceiveBudget b;
    b.begin(0);
    for (int i = 0; i < 8; ++i) b.next(i);  // 7 packets, then the 8th turn took nothing and the game's loop left
    b.begin(20);                            // the next call closes the one before
    const ReceiveBudget::Window w = b.take();
    CHECK(w.packets == 7, "7 packets handled, the empty take not counted (%llu)", static_cast<unsigned long long>(w.packets));
    CHECK(w.max_packets == 7, "the longest call: 7 (%u)", w.max_packets);
    CHECK(w.calls == 2 && w.cut == 0, "two calls, none ended by the budget");
    // a turn with no call's start (the hook went in mid-call) counts from there
    ReceiveBudget c;
    CHECK(!c.next(0), "a turn without a start runs on");
    CHECK(c.take().calls == 1, "and opens a call");
}

void t5_incident() {
    // 2026-12-01 18:49 (session 01:35): the pool fills over ~65 s once the session stops sending; "ack not stored" lines
    // stream at ~60/s; the server ticks on.
    Watch w;
    uint64_t t = 1000;
    for (int i = 0; i < 60; ++i, t += 1000) w.pool(pool(30, 300, 1000 + i), t);
    CHECK(!w.stalled(), "a quiet pool is no stall");
    CHECK(w.due(t, true).empty(), "nothing to say");
    std::string first = w.section(t);
    CHECK(has(first, "\"pool\":{\"used\":30,\"max\":30,\"peak\":300,\"cap\":2048,\"full_ms\":0,\"allocs\":59}"), "%s", first.c_str());
    CHECK(!has(first, "\"stall\""), "no stall key without one: %s", first.c_str());
    // the stall: the pool climbs, then stays full; the game logs the ack lines
    uint32_t used = 30;
    std::vector<std::string> said;
    for (int i = 0; i < 70; ++i, t += 1000) {
        used = std::min<uint32_t>(2048, used + 32);
        w.pool(pool(used, used > 300 ? used : 300), t);
        for (int k = 0; k < 60; ++k) w.line(GameLine::AckFull, t + static_cast<uint64_t>(k));
        if (used == 2048) w.line(GameLine::PoolEmpty, t);
        for (auto& l : w.due(t, true)) said.push_back(l);
    }
    CHECK(w.stalled(), "the stall is seen");
    CHECK(said.size() == 2, "a warning when it starts and one reminder a minute later (%zu)", said.size());
    if (!said.empty()) {
        CHECK(has(said[0], "looks stuck") && has(said[0], "receive livelock") && has(said[0], "receive budget is on"), "%s", said[0].c_str());
        CHECK(!has(said[0], "packet pool is out of memory"), "Kiln's own line never repeats the game's text: %s", said[0].c_str());
        // the budget frees the loop, not the pool: with the pool full the session's sends find no packet either (the
        // Steam receive thread refills every packet the loop frees), so the line never promises a recovery
        CHECK(has(said[0], "restart the server") && !has(said[0], "backlog drains"), "%s", said[0].c_str());
    }
    if (said.size() > 1) CHECK(has(said[1], "still stuck") && has(said[1], "restart the server"), "%s", said[1].c_str());
    std::string sec = w.section(t);
    CHECK(one_object(sec), "%s", sec.c_str());
    CHECK(has(sec, "\"cap\":2048") && has(sec, "\"max\":2048") && has(sec, "\"peak\":2048"), "the full pool: %s", sec.c_str());
    CHECK(has(sec, "\"ack_full\":4200"), "every ack line of the window: %s", sec.c_str());
    CHECK(has(sec, "\"stall\":{\"active\":true,\"began\":1"), "the stall in the section: %s", sec.c_str());
    // the end: the backlog drains, the ack lines stop
    said.clear();
    for (int i = 0; i < 30; ++i, t += 1000) {
        used = used > 200 ? used - 200 : 20;
        w.pool(pool(used, 2048), t);
        for (auto& l : w.due(t, true)) said.push_back(l);
    }
    CHECK(!w.stalled(), "it ends");
    CHECK(said.size() == 1 && has(said[0], "sends again"), "one line at its end (%zu)", said.size());
    sec = w.section(t);
    CHECK(has(sec, "\"stall\":{\"active\":false,\"began\":0,\"ms\":"), "the window it ended in: %s", sec.c_str());
    sec = w.section(t + 60000);
    CHECK(!has(sec, "\"stall\""), "the next window has none: %s", sec.c_str());
    CHECK(w.due(t + 120000, true).empty(), "nothing more to say");
}

void t6_lines_alone() {
    Watch w;  // no pool reading on this build
    uint64_t t = 5000;
    for (uint32_t i = 0; i < Watch::kAckBurst - 1; ++i) w.line(GameLine::AckFull, t + i * 10);
    CHECK(!w.stalled(), "99 lines in 10 s are not yet a stall");
    w.line(GameLine::AckFull, t + 2000);
    CHECK(w.stalled(), "100 lines in 10 s are");
    auto l = w.due(t + 2000, false);
    CHECK(l.size() == 1 && has(l[0], "no reading of its packet pool") && has(l[0], "restart the server"), "%s", l.empty() ? "" : l[0].c_str());
    // 100 lines spread over more than 10 s are no burst
    Watch slow;
    for (uint32_t i = 0; i < 200; ++i) slow.line(GameLine::AckFull, 1000 + i * 200);
    CHECK(!slow.stalled(), "five lines a second for 40 s are no stall");
    // the lines stop: over after kClearMs
    w.due(t + 2000 + Watch::kClearMs + 1, false);
    CHECK(!w.stalled(), "quiet for 10 s: over");
}

void t7_windows() {
    Watch w;
    KilnTraffic k;
    k.sent = 100, k.bytes = 5000, k.refused = 2, k.dropped = 1, k.queued = 3;
    w.kiln(k);
    w.pool(pool(10, 50, 1000), 1);
    w.pool(pool(400, 400, 1500), 2);
    w.pool(pool(20, 400, 1600), 3);
    w.line(GameLine::PruneFail, 3);
    w.line(GameLine::Congestion, 3);
    w.line(GameLine::PeerTimeout, 3);
    k.sent = 160, k.bytes = 9000, k.refused = 12, k.dropped = 4, k.queued = 0;
    w.kiln(k);
    ReceiveBudget::Window b;
    b.calls = 3600, b.packets = 9000, b.max_packets = 40, b.max_ms = 1.25, b.cut = 0;
    w.budget(b, true);
    std::string s = w.section(4);
    CHECK(one_object(s), "%s", s.c_str());
    CHECK(has(s, "\"pool\":{\"used\":20,\"max\":400,\"peak\":400,\"cap\":2048,\"full_ms\":0,\"allocs\":600}"), "%s", s.c_str());
    CHECK(has(s, "\"game\":{\"pool_empty\":0,\"ack_full\":0,\"prune_fail\":1,\"congestion\":1,\"timeouts\":1,\"session_failed\":0,\"pending_full\":0}"),
          "%s", s.c_str());
    CHECK(has(s, "\"recv\":{\"calls\":3600,\"packets\":9000,\"max_packets\":40,\"max_ms\":1.250,\"cut\":0}"), "%s", s.c_str());
    CHECK(has(s, "\"kiln\":{\"sent\":60,\"bytes\":4000,\"refused\":10,\"dropped\":3,\"queued_max\":3}"), "%s", s.c_str());
    s = w.section(5);
    CHECK(has(s, "\"max\":20") && has(s, "\"allocs\":0") && has(s, "\"prune_fail\":0") && has(s, "\"sent\":0") &&
              has(s, "\"queued_max\":0") && has(s, "\"calls\":0"),
          "the next window starts over: %s", s.c_str());
    // the game's peak may be read a frame behind (a torn read): such a reading is left out, not shown
    w.pool(PoolSample{30, 20, 2048, 1528, 0}, 6);
    s = w.section(7);
    CHECK(has(s, "\"used\":20"), "the torn reading was ignored: %s", s.c_str());
}

void t8_nothing() {
    Watch w;
    CHECK(w.section(1).empty(), "nothing seen: no section");
    CHECK(w.due(1, true).empty(), "nothing to say");
}

void t9_threads() {
    Watch w;
    ReceiveBudget b;
    std::atomic<bool> stop{false};
    std::thread frames([&] {
        uint64_t t = 0;
        while (!stop.load()) {
            w.pool(pool(static_cast<uint32_t>(t % 2048), 2048, t), t);
            KilnTraffic k;
            k.sent = t;
            w.kiln(k);
            ++t;
        }
    });
    std::thread lines([&] {
        uint64_t t = 0;
        while (!stop.load()) {
            w.line((t & 1) ? GameLine::AckFull : GameLine::PoolEmpty, t);
            ++t;
        }
    });
    std::thread session([&] {
        double t = 0;
        while (!stop.load()) {
            b.begin(t);
            for (int i = 0; i < 600 && !b.next(t); ++i) t += 0.01;
        }
    });
    int sections = 0;
    for (int i = 0; i < 2000; ++i) {
        w.budget(b.take(), true);
        const std::string s = w.section(static_cast<uint64_t>(i));
        w.due(static_cast<uint64_t>(i), true);
        if (!s.empty()) {
            ++sections;
            CHECK(one_object(s), "%s", s.c_str());
        }
    }
    stop.store(true);
    frames.join();
    lines.join();
    session.join();
    CHECK(sections > 0, "sections were written");
}

}  // namespace

int main() {
    t1_classify();
    t2_sane();
    t3_budget_bounds();
    t4_budget_natural_exit();
    t5_incident();
    t6_lines_alone();
    t7_windows();
    t8_nothing();
    t9_threads();
    std::printf("health_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
