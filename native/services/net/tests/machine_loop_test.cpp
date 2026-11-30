// SPDX-License-Identifier: MIT
// host tests of Kiln's hold on channel 12 at the game's machine loop (session_io.h take_at_game_read; docs/re/network.md
// "The game's loops read channel 12 too"), over a fake session of 25 sockets shaped like the game's: each socket's received
// list is filled by a "session thread" under the socket's lock while the main thread reads it (test-net-host.sh, ASan/UBSan
// and TSan). The game's loop is modelled on ClientReceive (client 26430625, 0x874ed0): channels 0..24 but 14 and 17, each
// read until empty, a message of a channel without a handler (8-13, 21, 23, 24) freed unread.
// Numbered: 1 a frame queued after Kiln's drain, while the loop works the ECS channels, reaches Kiln and not the game's
// free; 2 the hook leaves every other channel to the game, and a missing socket or a fault reads nothing; 3 order and no
// duplicates over many steps with arrivals at every point; 4 a real session thread (TSan): every frame once, in order.
#include <atomic>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

#include "../session_io.h"

using namespace knet;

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

constexpr uint32_t kChannels = 25, kKiln = 12;
constexpr uintptr_t socket_of(uint32_t ch) { return 0x1000 + ch; }  // 0 = no socket, as the game's SessionRead takes it

// ---- the fake session: 25 sockets, each a locked received list (the game's spin lock at socket+0xa0) ----
struct Session {
    std::mutex mu[kChannels];
    std::deque<std::vector<uint8_t>> inbox[kChannels];
    std::mutex held_mu;
    std::set<uint64_t> held;  // read and not freed
    std::vector<std::vector<uint8_t>> reading;
    uint64_t next = 1;
    bool read_faults = false;

    void queue(uint32_t ch, std::vector<uint8_t> m) {  // the session thread: a message received for this socket
        std::lock_guard<std::mutex> lk(mu[ch]);
        inbox[ch].push_back(std::move(m));
    }
};
Session* g = nullptr;

bool f_read(uintptr_t, uintptr_t socket, ReadRes* out) {
    if (g->read_faults) return false;
    std::memset(out, 0, sizeof(*out));
    if (socket < socket_of(0) || socket >= socket_of(kChannels)) {
        out->status = 0x12;  // no socket
        return true;
    }
    const uint32_t ch = static_cast<uint32_t>(socket - socket_of(0));
    std::vector<uint8_t> m;
    {
        std::lock_guard<std::mutex> lk(g->mu[ch]);
        if (g->inbox[ch].empty()) {
            out->status = 1;  // nothing waiting
            return true;
        }
        m = std::move(g->inbox[ch].front());
        g->inbox[ch].pop_front();
    }
    std::lock_guard<std::mutex> lk(g->held_mu);
    const uint64_t h = g->next++;
    g->reading.resize(h + 1);
    g->reading[h] = std::move(m);
    g->held.insert(h);
    out->handle = h;
    out->data = g->reading[h].data();
    out->size = g->reading[h].size();
    return true;
}
bool f_release(uintptr_t, uint64_t* handle) {
    std::lock_guard<std::mutex> lk(g->held_mu);
    g->held.erase(*handle);
    return true;
}
bool f_alloc(uintptr_t, uintptr_t, const AllocSpec*, AllocRes*) { return false; }
bool f_commit(uintptr_t, uint64_t*) { return false; }
bool f_abort(uintptr_t, uint64_t*) { return false; }
bool f_copy(uint8_t*, const uint8_t*, size_t, size_t) { return false; }
bool f_deliver(FrameSink sink, const uint8_t* data, uint64_t size, void* user) {
    sink(data, size, user);
    return true;
}
const SessionCalls kCalls{&f_read, &f_release, &f_alloc, &f_commit, &f_abort, &f_copy, &f_deliver};

// What Kiln got (its inbox) and what the game did.
struct Kiln {
    std::vector<uint32_t> frames;  // the frame numbers, in arrival order
};
void kiln_sink(const uint8_t* data, uint64_t size, void* user) {
    uint32_t n = 0;
    if (size >= 4) std::memcpy(&n, data, 4);
    static_cast<Kiln*>(user)->frames.push_back(n);
}
std::vector<uint8_t> frame(uint32_t n) {
    std::vector<uint8_t> m(8, 0);
    std::memcpy(m.data(), &n, 4);
    return m;
}

struct Game {
    uint64_t handled[kChannels] = {}, freed_unread[kChannels] = {};
    std::function<void(uint32_t ch)> while_handling;  // runs while the game works a message (arrivals then)
};
bool has_handler(uint32_t ch) {  // ClientReceive's machine loop: 0 1 2 3 4 5 6 15 16 18 19 20 22
    return ch <= 6 || ch == 15 || ch == 16 || ch == 18 || ch == 19 || ch == 20 || ch == 22;
}

// Kiln's drain before the loop (hk_client_receive / hk_after_sync).
void kiln_drain(Kiln& k) { drain_messages(kCalls, 1, socket_of(kKiln), &kiln_sink, &k); }

// The game's machine loop; `hooked`: Kiln's mid hook sits on its read call (net/ClientMachineRead, net/ServerMachineRead).
void game_loop(Game& game, Kiln& k, bool hooked) {
    for (uint32_t ch = 0; ch < kChannels; ++ch) {
        if (ch == 14 || ch == 17) continue;
        uintptr_t socket = socket_of(ch);
        if (hooked) socket = take_at_game_read(kCalls, 1, socket, ch == kKiln, &kiln_sink, &k, nullptr);
        for (;;) {
            ReadRes r{};
            f_read(1, socket, &r);
            if (r.status != 0) break;
            if (has_handler(ch)) {
                ++game.handled[ch];
                if (game.while_handling) game.while_handling(ch);
            } else {
                ++game.freed_unread[ch];
            }
            f_release(1, &r.handle);
        }
    }
}

void t1_a_frame_queued_after_the_drain_reaches_kiln(bool hooked, bool expect_kiln) {
    Session s;
    g = &s;
    Kiln k;
    Game game;
    s.queue(kKiln, frame(1));   // the Welcome: there before Kiln's drain
    for (int i = 0; i < 4; ++i) s.queue(4, frame(100 + i));  // the world's ECS data, the loop's slow part while loading
    int queued_late = 0;
    game.while_handling = [&](uint32_t ch) {
        if (ch == 4 && queued_late < 2) s.queue(kKiln, frame(2 + queued_late++));  // the frames of the same server step
    };
    kiln_drain(k);
    game_loop(game, k, hooked);
    kiln_drain(k);  // the next step's drain
    if (expect_kiln) {
        CHECK((k.frames == std::vector<uint32_t>{1, 2, 3}), "Kiln got the Welcome and both late frames, in order (%zu)", k.frames.size());
        CHECK(game.freed_unread[kKiln] == 0, "the game freed %llu of Kiln's frames", static_cast<unsigned long long>(game.freed_unread[kKiln]));
    } else {
        // what the shipped kiln.net did: the late frames went into the game's free
        CHECK((k.frames == std::vector<uint32_t>{1}) && game.freed_unread[kKiln] == 2, "without the hook the game frees them");
    }
    CHECK(game.handled[4] == 4, "the game's own channel is the game's");
    CHECK(s.held.empty(), "every read freed (%zu held)", s.held.size());
}

void t2_other_channels_and_faults() {
    Session s;
    g = &s;
    Kiln k;
    s.queue(4, frame(7));
    int taken = 99;
    CHECK(take_at_game_read(kCalls, 1, socket_of(4), false, &kiln_sink, &k, &taken) == socket_of(4) && taken == 0,
          "another channel keeps its socket and nothing is read");
    CHECK(s.inbox[4].size() == 1 && k.frames.empty(), "its message stays for the game");
    CHECK(take_at_game_read(kCalls, 1, 0, true, &kiln_sink, &k, &taken) == 0 && taken == 0, "no socket: nothing read");
    s.queue(kKiln, frame(8));
    s.queue(kKiln, frame(9));
    CHECK(take_at_game_read(kCalls, 1, socket_of(kKiln), true, &kiln_sink, &k, &taken) == 0 && taken == 2,
          "Kiln's channel: both taken, the game's read gets no socket");
    CHECK((k.frames == std::vector<uint32_t>{8, 9}) && s.held.empty(), "in order, freed");
    s.queue(kKiln, frame(10));
    s.read_faults = true;
    CHECK(take_at_game_read(kCalls, 1, socket_of(kKiln), true, &kiln_sink, &k, &taken) == 0 && taken == -1,
          "a faulting read: reported, and the game still gets no socket");
    s.read_faults = false;
    CHECK(s.inbox[kKiln].size() == 1, "the frame waits for the next drain");
}

void t3_order_and_no_duplicates() {
    Session s;
    g = &s;
    Kiln k;
    Game game;
    uint32_t next = 0;
    uint32_t step = 0;
    game.while_handling = [&](uint32_t ch) {
        if ((ch + step) % 3 == 0) s.queue(kKiln, frame(next++));
    };
    for (step = 0; step < 3000; ++step) {
        for (uint32_t i = 0; i < step % 5; ++i) s.queue(kKiln, frame(next++));  // before Kiln's drain
        for (uint32_t ch : {2u, 3u, 4u, 5u, 6u, 15u, 19u})
            if ((step + ch) % 4 == 0) s.queue(ch, frame(0xFFFF));
        kiln_drain(k);
        if (step % 2) s.queue(kKiln, frame(next++));  // between the drain and the loop
        game_loop(game, k, true);
        if (step % 7 == 0) s.queue(kKiln, frame(next++));  // after the loop
    }
    kiln_drain(k);
    bool ordered = k.frames.size() == next;
    for (uint32_t i = 0; ordered && i < next; ++i) ordered = k.frames[i] == i;
    CHECK(ordered, "every frame once, in order (%zu of %u)", k.frames.size(), next);
    CHECK(game.freed_unread[kKiln] == 0, "the game freed none of Kiln's frames");
    CHECK(s.held.empty(), "nothing held");
}

void t4_session_thread() {
    Session s;
    g = &s;
    Kiln k;
    Game game;
    constexpr uint32_t kFrames = 20000;
    std::atomic<bool> done{false};
    std::thread session([&] {
        for (uint32_t i = 0; i < kFrames; ++i) {
            s.queue(kKiln, frame(i));
            if (i % 3 == 0) s.queue(4, frame(0xFFFF));
            if (i % 64 == 0) std::this_thread::yield();
        }
        done.store(true, std::memory_order_release);
    });
    while (!done.load(std::memory_order_acquire)) {
        kiln_drain(k);
        game_loop(game, k, true);
    }
    session.join();
    for (int i = 0; i < 64; ++i) kiln_drain(k);  // the last steps
    bool ordered = k.frames.size() == kFrames;
    for (uint32_t i = 0; ordered && i < kFrames; ++i) ordered = k.frames[i] == i;
    CHECK(ordered, "session thread: every frame once, in order (%zu of %u)", k.frames.size(), kFrames);
    CHECK(game.freed_unread[kKiln] == 0, "session thread: the game freed %llu of Kiln's frames",
          static_cast<unsigned long long>(game.freed_unread[kKiln]));
    CHECK(s.held.empty(), "session thread: nothing held");
}

}  // namespace

int main() {
    t1_a_frame_queued_after_the_drain_reaches_kiln(false, false);  // the shipped behaviour, as the game's code has it
    t1_a_frame_queued_after_the_drain_reaches_kiln(true, true);
    t2_other_channels_and_faults();
    t3_order_and_no_duplicates();
    t4_session_thread();
    std::printf("machine loop host: %s %d checks\n", g_failures ? "FAIL" : "PASS", g_checks);
    return g_failures ? 1 : 0;
}
