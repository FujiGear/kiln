// SPDX-License-Identifier: MIT
// kiln.net's outbound side with no game code in it (host tests: tests/outbound_test.cpp):
//  - the gate: once the game's shutdown begins (its "Trigger gameflow shutdown" line), kiln.net sends nothing more, in
//    either role, and drops what waits; from the server world's stop until the next one starts, the server role sends
//    nothing (the GameServer and its sockets are going away);
//  - the retry queue: frames the game refused for now (its bandwidth budget, a full session allocator), in order,
//    bounded in frames and in age, retried on the server thread; a peer refused for longer than the stuck bound (a
//    frozen client) holds back only its own frames.
// Thread rule: any thread; the send callback of flush is called without Outbound's lock held.
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <vector>

namespace knet {

class Outbound {
public:
    // A frame the game still refuses this long after it was queued is its peer's own trouble (a frozen client), not the
    // game's budget for this step: see flush.
    static constexpr uint64_t kStuckMs = 250;
    Outbound(size_t max_frames, uint64_t max_age_ms, uint64_t stuck_ms = kStuckMs)
        : max_frames_(max_frames), max_age_ms_(max_age_ms), stuck_ms_(stuck_ms) {}

    // The game's shutdown began: from now on nothing is sent and every queued frame is dropped. True the first time;
    // *dropped = the frames that were waiting then.
    bool begin_shutdown(size_t* dropped = nullptr);
    bool shutting_down() const { return shutdown_.load(std::memory_order_acquire); }
    // The server world stops (drops what waits; returns how many) / the next one starts.
    size_t server_world_stopped();
    void server_world_started();
    // Whether the server role may send now, and the client role.
    bool server_open() const { return !shutting_down() && !server_down_.load(std::memory_order_acquire); }
    bool client_open() const { return !shutting_down(); }
    bool server_world_down() const { return server_down_.load(std::memory_order_acquire); }

    enum class Queued { Yes, Full, Closed };
    // Puts a frame the game refused for now behind the others (or behind the peer's earlier ones).
    Queued queue(uint32_t peer, const uint8_t* data, size_t len, uint64_t now_ms);
    bool pending_for(uint32_t peer) const;
    size_t pending() const;

    enum class Sent { Ok, Later, Never };  // the game took it / refused it for now / the peer has no socket any more
    using SendFn = std::function<Sent(uint32_t peer, const uint8_t* data, size_t len)>;
    using DropFn = std::function<void(uint32_t peer)>;
    struct Flush {
        size_t sent = 0, dropped = 0, kept = 0;
    };
    // Sends what waits, in order: the first frame refused for now stops the rest (they keep their order), unless it was
    // queued at least the stuck bound ago: then only that peer's later frames wait behind it (untried, in their order)
    // and the other peers' go on, so one frozen client does not hold everyone's frames until they expire; a frame that
    // waited longer than the age bound, or whose peer is gone, is dropped (dropped(peer) once per frame); once the gate
    // is closed nothing more is sent and what waits is dropped.
    Flush flush(uint64_t now_ms, const SendFn& send, const DropFn& dropped);

private:
    struct Pending {
        uint32_t peer;
        std::vector<uint8_t> data;
        uint64_t since;
    };
    size_t drop_all_locked(const DropFn* dropped);

    const size_t max_frames_;
    const uint64_t max_age_ms_, stuck_ms_;
    mutable std::mutex mu_;
    std::deque<Pending> q_;
    std::vector<uint32_t> in_flight_;  // peer of each frame reserved by the current flush, under mu_
    std::atomic<bool> shutdown_{false}, server_down_{false};
};

// Frames kiln.net dropped (the retry queue's: refused by the game for longer than its age bound, a peer with no socket, the
// gate closed; a client frame too big for the socket), for kiln.log: every drop is in a line, but a peer gets at most one line
// per `every_ms` (the drops in between are summed into its next line), so a frozen peer does not flood the log. They used to
// be counted only (EMBER #2). Thread rule: any thread.
class DropLog {
public:
    explicit DropLog(uint64_t every_ms) : every_ms_(every_ms) {}
    struct Line {
        uint32_t peer = 0;
        size_t frames = 0;   // dropped since this peer's last line
        uint64_t total = 0;  // dropped for this peer so far
    };
    void add(uint32_t peer, size_t frames = 1);
    // The lines due now: each peer with drops not yet in a line whose last line is at least every_ms old (or has none).
    std::vector<Line> due(uint64_t now_ms);
    // The peer is gone: its drops not yet in a line (frames 0: none), and it is forgotten.
    Line take(uint32_t peer);

private:
    struct Peer {
        size_t pending = 0;
        uint64_t total = 0, last = 0;
        bool logged = false;
    };
    const uint64_t every_ms_;
    std::mutex mu_;
    std::map<uint32_t, Peer> peers_;
};

}  // namespace knet
