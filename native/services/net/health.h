// SPDX-License-Identifier: MIT
// kiln.net's watch over the game's own network session (server role, dedicated server), with no game code in it (host
// tests: tests/health_test.cpp; docs/re/network.md "The receive livelock"):
//  - the packet pool: the online layer's fixed pool of 1500-byte packets (2048 on d6037fd6), shared by the Steam
//    receive thread and the session's sends, sampled once per server frame;
//  - the game's own trouble lines (an empty pool, a full ack list, a replication heap that cannot be pruned, congestion,
//    timeouts), counted from the game log;
//  - the session thread's receive step, when kiln.net's receive budget hooks it: calls, packets, and the calls the budget
//    ended (ReceiveBudget);
//  - Kiln's own frames to peers (sent, refused, dropped);
//  - the stall watchdog: a pool that stays full, or a stream of "ack not stored" lines, is the receive livelock (the
//    session thread takes packets without ever sending): kiln.log gets a warning when it starts, every minute while it
//    lasts, and a line when it ends;
//  - the "net" section of the server world's tick-stats.jsonl line (kiln.internal.tickstats), one window a minute.
// Thread rule: pool() and the budget on the game's threads, line() on Kiln's log thread, section()/due() on the tick
// thread; everything is under one mutex (none of it runs per packet but the budget, which has its own atomics).
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace knet::health {

// The game's own trouble lines (server d6037fd6 / f0d824be log strings).
enum class GameLine : uint8_t {
    None,
    PoolEmpty,      // "[online] Could not allocate network packet, because packet pool is out of memory!"
    AckFull,        // "[session] Could not store acknowledge of packet id: %u (out of memory)."
    PruneFail,      // "Could not prune enough replication states for player %u!"
    Congestion,     // "[session] Congestion detected for machine %k (...)"
    PeerTimeout,    // "[online] Timeout for peer %k"
    SessionFailed,  // "[online] Session failed for peer %k with error %i"
    PendingFull,    // "[session] Pending packets list is full. ..."
};
GameLine classify(std::string_view text);

// One reading of the packet pool (game.h read_packet_pool).
struct PoolSample {
    uint32_t used = 0, peak = 0, capacity = 0, stride = 0;
    uint64_t allocs = 0;
};
// A capacity of 16 to 1M elements of 1500 to 64K bytes, used <= capacity, peak <= capacity. The game's peak is its
// all-time high, so it may be below a later `used` only by a torn read: that is not sane either.
bool pool_sane(const PoolSample& s);

// The receive budget (kiln.net's mid hooks on net/SessionReceiveEntry and net/SessionReceiveNext): a call of the session
// thread's receive step ends after kMaxPackets packets, or after kMaxMs once it took kMinPackets, so the session sends
// again (its acks, the world, its kicks). Below either bound it changes nothing: the game's own loop runs on.
class ReceiveBudget {
public:
    static constexpr uint32_t kMaxPackets = 512;
    static constexpr uint32_t kMinPackets = 64;
    static constexpr double kMaxMs = 25.0;
    // A call begins (the session thread, before its loop).
    void begin(double now_ms);
    // The loop is about to take its next packet: true = end the call here (the caller jumps to the loop's exit).
    bool next(double now_ms);
    struct Window {
        uint64_t calls = 0, packets = 0, cut = 0;
        uint32_t max_packets = 0;
        double max_ms = 0;
    };
    // The window since the last take (any thread; the counters are atomics, the maxima best effort).
    Window take();

private:
    // the call in progress: the session thread's alone
    double start_ = 0, last_ = 0;
    uint32_t taken_ = 0;
    bool open_ = false;
    void close(double now_ms);
    std::atomic<uint64_t> calls_{0}, packets_{0}, cut_{0};
    std::atomic<uint32_t> max_packets_{0};
    std::atomic<uint64_t> max_us_{0};
};

// Kiln's own frames, cumulative (kiln.net's Counters); the section shows each window's difference.
struct KilnTraffic {
    uint64_t sent = 0, bytes = 0, refused = 0, dropped = 0;
    size_t queued = 0;  // frames waiting in the retry queue now
};

class Watch {
public:
    // The stall is suspected when the pool stays at or above kFullPct of its capacity for kFullMs, or when kAckBurst
    // "ack not stored" lines come within kAckWindowMs; it is over when the pool stays under kClearPct for kClearMs with
    // no such line in kAckWindowMs.
    static constexpr double kFullPct = 0.98, kClearPct = 0.75;
    static constexpr uint64_t kFullMs = 3000, kClearMs = 10000, kAckWindowMs = 10000, kRepeatMs = 60000;
    static constexpr uint32_t kAckBurst = 100;

    void pool(const PoolSample& s, uint64_t now_ms);
    void line(GameLine g, uint64_t now_ms);
    void kiln(const KilnTraffic& t);
    // The budget's window joins the next section (kiln.net calls it before section()).
    void budget(const ReceiveBudget::Window& w, bool installed);

    // What kiln.log gets now (the stall's start, a reminder each kRepeatMs while it lasts, its end); empty: nothing.
    // `budget_on`: the receive budget is installed (the warning says what happens next).
    std::vector<std::string> due(uint64_t now_ms, bool budget_on);
    bool stalled() const;

    // The "net" object of the server world's tick-stats.jsonl line for the window since the last call, which starts the
    // next window. Empty when nothing was ever seen (no pool reading, no line, no traffic).
    std::string section(uint64_t now_ms);

private:
    void update_locked(uint64_t now_ms);
    mutable std::mutex mu_;
    // pool
    bool have_pool_ = false;
    PoolSample last_{};
    uint32_t win_max_ = 0;
    uint64_t win_allocs0_ = 0;
    bool win_allocs_set_ = false;
    uint64_t full_since_ = 0;      // 0: not full now
    uint64_t win_full_ms_ = 0;     // time at kFullPct or more in this window
    uint64_t last_sample_ = 0;
    uint64_t under_since_ = 0;     // 0: not under kClearPct now
    // game lines
    uint64_t lines_[8] = {};       // this window, by GameLine
    uint64_t total_lines_ = 0;
    std::vector<uint64_t> acks_;   // times of recent AckFull lines (at most kAckBurst kept)
    // budget
    ReceiveBudget::Window budget_{};
    bool budget_installed_ = false;
    // Kiln's frames
    bool have_kiln_ = false;
    KilnTraffic kiln_{}, kiln0_{};
    bool kiln0_set_ = false;
    size_t queued_max_ = 0;
    // the stall
    bool stalled_ = false;
    uint64_t stall_since_ = 0, stall_said_ = 0, stall_ack_lines_ = 0, stall_pool_lines_ = 0;
    uint64_t win_stalls_ = 0, win_stall_ms_ = 0, win_stall_mark_ = 0;
    bool win_stall_seen_ = false;  // the stall was on at some time in this window
    bool said_start_ = false, said_end_ = true;
};

}  // namespace knet::health
