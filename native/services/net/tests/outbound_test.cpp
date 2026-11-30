// SPDX-License-Identifier: MIT
// host tests of kiln.net's outbound side (outbound.cpp): the gate that closes at the game's shutdown line and from the
// server world's stop to the next start, and the retry queue's order and bounds (test-net-host.sh). Numbered: 1 the
// queue keeps order and stops at the first refusal; 2 age and gone peers drop; 3 the frame bound holds also behind a
// peer's earlier frames; 4 the shutdown line drops what waits and closes both roles for good; 5 the shutdown begins
// while a flush is sending: nothing more goes out; 6 the server world's stop closes the server role until the next
// start; 7 threads: queue, flush and the shutdown line at once; 8 the drops reach kiln.log, at most one line a second per
// peer (EMBER #2: they were only counted); 9 a peer the game has refused for longer than the stuck bound (a frozen
// client) holds back only its own frames, not the other peers' (jace-net); 10 threads: kiln.net's send (behind the peer's
// waiting frames, else straight to the game) racing two flushes keeps each peer's order and the frame bound.
#include <atomic>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

#include "../outbound.h"

using knet::Outbound;

namespace {

int g_checks = 0, g_failures = 0;
#define CHECK(cond, ...)                                                   \
    do {                                                                   \
        ++g_checks;                                                        \
        if (!(cond)) {                                                     \
            ++g_failures;                                                  \
            std::printf("FAIL line %d: %s: ", __LINE__, #cond);            \
            std::printf(__VA_ARGS__);                                      \
            std::printf("\n");                                             \
        }                                                                  \
    } while (0)

struct Wire {
    std::vector<std::pair<uint32_t, uint8_t>> sent;  // peer, first byte
    std::map<uint32_t, int> dropped;
    int refuse_after = 1 << 30;                       // the game refuses from this send on
    std::map<uint32_t, bool> gone;
    std::map<uint32_t, bool> frozen;                  // the game refuses this peer's frames (its budget never frees)
    int calls = 0;
    Outbound::SendFn send() {
        return [this](uint32_t peer, const uint8_t* d, size_t) {
            ++calls;
            if (gone[peer]) return Outbound::Sent::Never;
            if (frozen[peer] || static_cast<int>(sent.size()) >= refuse_after) return Outbound::Sent::Later;
            sent.push_back({peer, d[0]});
            return Outbound::Sent::Ok;
        };
    }
    Outbound::DropFn drop() {
        return [this](uint32_t peer) { ++dropped[peer]; };
    }
};

bool q(Outbound& o, uint32_t peer, uint8_t v, uint64_t now) {
    const uint8_t b[4] = {v, 0, 0, 0};
    return o.queue(peer, b, 4, now) == Outbound::Queued::Yes;
}

void t1_order() {
    Outbound o(100, 2000);
    for (uint8_t i = 0; i < 6; ++i) q(o, 0x81 + (i % 2), i, 0);
    Wire w;
    w.refuse_after = 3;
    auto f = o.flush(10, w.send(), w.drop());
    CHECK(f.sent == 3 && f.kept == 3 && o.pending() == 3, "three sent, the first refusal stops the rest (sent %zu kept %zu)", f.sent, f.kept);
    CHECK(w.calls == 4, "no send tried after the refusal (%d calls)", w.calls);
    w.refuse_after = 1 << 30;
    f = o.flush(20, w.send(), w.drop());
    CHECK(f.sent == 3 && o.pending() == 0, "the rest goes next time");
    bool ordered = w.sent.size() == 6;
    for (size_t i = 0; ordered && i < 6; ++i) ordered = w.sent[i].second == i;
    CHECK(ordered, "in the order queued");
}

void t2_age_and_gone() {
    Outbound o(100, 2000);
    q(o, 0x81, 1, 0);
    q(o, 0x82, 2, 1500);
    Wire w;
    w.refuse_after = 0;
    auto f = o.flush(2001, w.send(), w.drop());
    CHECK(f.dropped == 1 && w.dropped[0x81] == 1 && o.pending() == 1, "older than 2 s: dropped and counted for its peer");
    w.refuse_after = 1 << 30;
    w.gone[0x82] = true;
    f = o.flush(2100, w.send(), w.drop());
    CHECK(f.dropped == 1 && w.dropped[0x82] == 1 && o.pending() == 0, "a peer with no socket: dropped");
}

void t3_bound() {
    Outbound o(8, 2000);
    int yes = 0;
    for (int i = 0; i < 20; ++i) yes += q(o, 0x81, static_cast<uint8_t>(i), 0) ? 1 : 0;
    CHECK(yes == 8 && o.pending() == 8, "at most 8 frames wait, also behind the same peer's earlier ones (%d queued, %zu pending)", yes, o.pending());
    Wire w;
    bool pending = false, accepted = false;
    o.flush(1, [&](uint32_t peer, const uint8_t*, size_t) {
        pending = o.pending_for(peer);
        accepted = q(o, peer, 20, 1);
        return Outbound::Sent::Later;
    }, w.drop());
    CHECK(pending && !accepted && o.pending() == 8,
          "frames being retried still reserve their place and count against the bound");

}

void t4_shutdown() {
    Outbound o(100, 2000);
    for (uint8_t i = 0; i < 5; ++i) q(o, 0x81, i, 0);
    CHECK(o.server_open() && o.client_open(), "open before");
    size_t dropped = 0;
    CHECK(o.begin_shutdown(&dropped), "the first shutdown line");
    CHECK(dropped == 5 && o.pending() == 0, "what waited is dropped (%zu, %zu left)", dropped, o.pending());
    CHECK(!o.begin_shutdown(&dropped) && dropped == 0, "a second line changes nothing");
    CHECK(!o.server_open() && !o.client_open(), "both roles closed");
    CHECK(o.queue(0x81, reinterpret_cast<const uint8_t*>("abcd"), 4, 0) == Outbound::Queued::Closed && o.pending() == 0, "nothing queued after it");
    Wire w;
    o.flush(10, w.send(), w.drop());
    CHECK(w.calls == 0, "nothing sent after it");
    o.server_world_started();
    CHECK(!o.server_open(), "a world start does not reopen after the shutdown");
}

void t5_shutdown_during_flush() {
    Outbound o(100, 2000);
    for (uint8_t i = 0; i < 6; ++i) q(o, 0x81, i, 0);
    Wire w;
    int n = 0;
    auto send = [&](uint32_t peer, const uint8_t* d, size_t len) {
        if (++n == 2) o.begin_shutdown();  // the log thread sees the game's line while this flush sends
        return w.send()(peer, d, len);
    };
    auto f = o.flush(10, send, w.drop());
    CHECK(w.sent.size() == 2, "nothing goes out after the shutdown began (%zu sent)", w.sent.size());
    CHECK(o.pending() == 0 && f.dropped == 4 && w.dropped[0x81] == 4, "the rest is dropped, not kept (%zu pending, %zu dropped)", o.pending(), f.dropped);
}

void t6_world_stop() {
    Outbound o(100, 2000);
    q(o, 0x81, 1, 0);
    CHECK(o.server_world_stopped() == 1 && o.pending() == 0, "the world's stop drops what waits");
    CHECK(!o.server_open() && o.client_open(), "the server role is closed, the client role is not");
    CHECK(o.queue(0x81, reinterpret_cast<const uint8_t*>("abcd"), 4, 0) == Outbound::Queued::Closed, "no server frame queued");
    o.server_world_started();
    CHECK(o.server_open(), "the next world reopens it");
    CHECK(q(o, 0x81, 2, 0), "and frames queue again");
}

void t7_threads() {
    for (int round = 0; round < 200; ++round) {
        Outbound o(64, 2000);
        std::atomic<bool> go{false};
        std::atomic<int> after{0};
        std::atomic<bool> closed{false};
        std::thread producer([&] {
            while (!go.load()) {}
            for (int i = 0; i < 300; ++i) q(o, 0x81 + (i % 3), static_cast<uint8_t>(i), 0);
        });
        std::thread flusher([&] {
            while (!go.load()) {}
            for (int i = 0; i < 300; ++i)
                o.flush(10, [&](uint32_t, const uint8_t*, size_t) {
                    if (closed.load()) after.fetch_add(1);
                    return (i % 4) ? Outbound::Sent::Ok : Outbound::Sent::Later;
                }, [](uint32_t) {});
        });
        std::thread logger([&] {
            while (!go.load()) {}
            for (volatile int s = 0; s < round * 50; s = s + 1) {}
            o.begin_shutdown();
            closed.store(true);
        });
        go.store(true);
        producer.join();
        flusher.join();
        logger.join();
        CHECK(o.pending() == 0, "round %d: nothing waits after the shutdown (%zu)", round, o.pending());
        // a send already under way when the line came may finish; none may start once closed is published and the
        // flush has seen it: allow the one in flight
        CHECK(after.load() <= 1, "round %d: %d send(s) after the shutdown", round, after.load());
    }
}

void t8_drop_log() {
    Outbound o(100, 2000);
    knet::DropLog log(1000);
    for (uint8_t i = 0; i < 3; ++i) q(o, 0x81, i, 0);
    q(o, 0x82, 9, 0);
    Wire w;
    w.refuse_after = 0;  // a frozen client: the game takes nothing
    const auto f = o.flush(2001, w.send(), [&](uint32_t peer) { log.add(peer); });
    CHECK(f.dropped == 4, "every frame older than 2 s dropped (%zu)", f.dropped);
    auto lines = log.due(2001);
    CHECK(lines.size() == 2 && lines[0].peer == 0x81 && lines[0].frames == 3 && lines[1].peer == 0x82 && lines[1].frames == 1,
          "one line per peer with its count (%zu lines)", lines.size());
    log.add(0x81, 5);
    CHECK(log.due(2500).empty(), "a peer's next drops within a second of its line wait");
    log.add(0x81, 2);
    lines = log.due(3001);
    CHECK(lines.size() == 1 && lines[0].frames == 7 && lines[0].total == 10, "then one line sums them (%zu frames, %llu in all)",
          lines.empty() ? 0 : lines[0].frames, lines.empty() ? 0ULL : static_cast<unsigned long long>(lines[0].total));
    CHECK(log.due(9000).empty(), "nothing new, no line");
    log.add(0x82, 4);
    const auto gone = log.take(0x82);
    CHECK(gone.frames == 4 && gone.total == 5 && log.due(9000).empty(), "a peer that goes: its last drops in its line, then forgotten");
    CHECK(log.take(0x99).frames == 0, "a peer with no drops: nothing");
}

void t9_stuck_peer() {
    Outbound o(100, 2000);  // the stuck bound kiln.net runs with (250 ms)
    q(o, 0x81, 0, 0);  // the frozen client's frame
    q(o, 0x82, 1, 10);
    q(o, 0x81, 2, 20);
    q(o, 0x83, 3, 30);
    Wire w;
    w.frozen[0x81] = true;
    auto f = o.flush(100, w.send(), w.drop());
    CHECK(w.calls == 1 && f.sent == 0 && o.pending() == 4, "a fresh refusal still stops the rest (%d calls, %zu sent)", w.calls, f.sent);
    f = o.flush(300, w.send(), w.drop());
    CHECK(f.sent == 2 && w.sent.size() == 2 && w.sent[0] == std::make_pair(0x82u, uint8_t{1}) && w.sent[1] == std::make_pair(0x83u, uint8_t{3}),
          "refused for 300 ms: the other peers' frames go past it (%zu sent)", f.sent);
    CHECK(w.calls == 4 && f.kept == 2 && o.pending() == 2, "its own later frame waits untried behind it (%d calls, %zu kept)", w.calls, f.kept);
    q(o, 0x82, 4, 310);
    f = o.flush(320, w.send(), w.drop());
    CHECK(f.sent == 1 && w.sent.back() == std::make_pair(0x82u, uint8_t{4}) && o.pending() == 2, "a frame queued behind it later goes too");
    // a young frame of another peer refused behind the stuck one: the game's budget for this step, the rest waits
    q(o, 0x82, 5, 390);
    q(o, 0x83, 6, 390);
    w.refuse_after = static_cast<int>(w.sent.size());
    const int calls = w.calls;
    f = o.flush(400, w.send(), w.drop());
    CHECK(f.sent == 0 && w.calls == calls + 2 && o.pending() == 4, "after the stuck peer a fresh refusal stops the rest (%d calls)", w.calls - calls);
    // the client thaws: its frames go in their order, then the others'
    w.frozen[0x81] = false;
    w.refuse_after = 1 << 30;
    f = o.flush(500, w.send(), w.drop());
    const size_t n = w.sent.size();
    CHECK(f.sent == 4 && o.pending() == 0 && n == 7 && w.sent[3] == std::make_pair(0x81u, uint8_t{0}) && w.sent[4] == std::make_pair(0x81u, uint8_t{2}),
          "its frames in order, then the rest (%zu sent)", f.sent);
    // still frozen past the age bound: its frames drop, nobody else's
    w.frozen[0x81] = true;
    q(o, 0x81, 7, 1000);
    q(o, 0x81, 8, 1040);
    q(o, 0x82, 9, 2900);
    f = o.flush(3050, w.send(), w.drop());
    CHECK(f.dropped == 2 && w.dropped[0x81] == 2 && f.sent == 1 && w.sent.back() == std::make_pair(0x82u, uint8_t{9}) && o.pending() == 0,
          "older than 2 s: the frozen peer's frames drop, the other's goes (%zu dropped, %zu sent)", f.dropped, f.sent);
}

// kiln.net's t_send (net.cpp) on one thread per peer: behind the peer's frames that wait (pending_for), else straight to
// the game and queued when it refuses; two threads flush (the tick's Pre and the GameServer's drain). A frame the game
// takes from either path lands in the peer's order, and what waits never passes the bound.
void t10_threads_order() {
    constexpr size_t kMax = 32;
    constexpr uint32_t kPeers = 2, kFrames = 2000;
    for (int round = 0; round < 40; ++round) {
        Outbound o(kMax, 1u << 30);
        std::mutex wire_mu;
        std::map<uint32_t, std::vector<uint32_t>> wire;  // per peer, the sequence numbers in the order the game took them
        std::atomic<uint32_t> calls{0};
        std::atomic<bool> refusing{true}, go{false}, producing{true};
        std::atomic<int> over{0};
        auto game = [&](uint32_t peer, const uint8_t* d, size_t) {
            if (refusing.load() && calls.fetch_add(1) % 3 == 0) return Outbound::Sent::Later;  // the step's budget
            uint32_t seq = 0;
            std::memcpy(&seq, d, sizeof seq);
            std::lock_guard<std::mutex> lk(wire_mu);
            wire[peer].push_back(seq);
            return Outbound::Sent::Ok;
        };
        std::atomic<uint32_t> full[kPeers] = {};
        auto producer = [&](uint32_t peer) {
            while (!go.load()) {}
            for (uint32_t seq = 0; seq < kFrames; ++seq) {
                uint8_t b[4];
                std::memcpy(b, &seq, sizeof b);
                if (!o.pending_for(peer) && game(peer, b, sizeof b) == Outbound::Sent::Ok) continue;
                if (o.queue(peer, b, sizeof b, 0) != Outbound::Queued::Yes) full[peer - 0x81].fetch_add(1);
                if (o.pending() > kMax) over.fetch_add(1);
            }
        };
        auto flusher = [&](uint64_t now) {
            while (!go.load()) {}
            while (producing.load()) o.flush(now, game, [](uint32_t) {});
        };
        std::thread p0(producer, 0x81u), p1(producer, 0x82u);
        std::thread f0(flusher, 0), f1(flusher, 1000);  // 1000: past the stuck bound, only the peer's own frames wait
        go.store(true);
        p0.join();
        p1.join();
        producing.store(false);
        f0.join();
        f1.join();
        refusing.store(false);
        for (int i = 0; i < 4 && o.pending(); ++i) o.flush(0, game, [](uint32_t) {});
        CHECK(o.pending() == 0, "round %d: everything went once the game took it (%zu wait)", round, o.pending());
        CHECK(over.load() == 0, "round %d: the bound held while flushes ran (%d times over)", round, over.load());
        for (uint32_t k = 0; k < kPeers; ++k) {
            const auto& seqs = wire[0x81 + k];
            bool ordered = true;
            for (size_t i = 1; ordered && i < seqs.size(); ++i) ordered = seqs[i - 1] < seqs[i];
            CHECK(ordered, "round %d: peer 0x%x's frames reached the game in order", round, 0x81 + k);
            CHECK(seqs.size() + full[k].load() == kFrames, "round %d: peer 0x%x: %zu sent + %u refused by the bound of %u",
                  round, 0x81 + k, seqs.size(), full[k].load(), kFrames);
        }
    }
}

}  // namespace

int main() {
    t1_order();
    t2_age_and_gone();
    t3_bound();
    t4_shutdown();
    t5_shutdown_during_flush();
    t6_world_stop();
    t7_threads();
    t8_drop_log();
    t9_stuck_peer();
    t10_threads_order();
    std::printf("outbound host: %s %d checks\n", g_failures ? "FAIL" : "PASS", g_checks);
    return g_failures ? 1 : 0;
}
