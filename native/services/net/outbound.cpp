// SPDX-License-Identifier: MIT
// kiln.net's outbound side (outbound.h).
#include "outbound.h"

#include <algorithm>

namespace knet {

bool Outbound::begin_shutdown(size_t* dropped) {
    std::lock_guard<std::mutex> lk(mu_);
    const bool first = !shutdown_.exchange(true, std::memory_order_acq_rel);
    const size_t n = drop_all_locked(nullptr);
    if (dropped) *dropped = n;
    return first;
}

size_t Outbound::server_world_stopped() {
    std::lock_guard<std::mutex> lk(mu_);
    server_down_.store(true, std::memory_order_release);
    return drop_all_locked(nullptr);
}

void Outbound::server_world_started() {
    std::lock_guard<std::mutex> lk(mu_);
    server_down_.store(false, std::memory_order_release);  // the shutdown, once begun, still holds (server_open)
}

Outbound::Queued Outbound::queue(uint32_t peer, const uint8_t* data, size_t len, uint64_t now_ms) {
    std::lock_guard<std::mutex> lk(mu_);
    if (!server_open()) return Queued::Closed;
    if (q_.size() + in_flight_.size() >= max_frames_) return Queued::Full;  // also behind the peer's earlier frames: the bound holds
    q_.push_back(Pending{peer, std::vector<uint8_t>(data, data + len), now_ms});
    return Queued::Yes;
}

bool Outbound::pending_for(uint32_t peer) const {
    std::lock_guard<std::mutex> lk(mu_);
    for (const auto& p : q_)
        if (p.peer == peer) return true;
    return std::find(in_flight_.begin(), in_flight_.end(), peer) != in_flight_.end();
}

size_t Outbound::pending() const {
    std::lock_guard<std::mutex> lk(mu_);
    return q_.size() + in_flight_.size();
}

size_t Outbound::drop_all_locked(const DropFn* dropped) {
    const size_t n = q_.size();
    if (dropped)
        for (const auto& p : q_) (*dropped)(p.peer);
    q_.clear();
    return n;
}

Outbound::Flush Outbound::flush(uint64_t now_ms, const SendFn& send, const DropFn& dropped) {
    Flush f;
    std::deque<Pending> work;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (q_.empty() || !in_flight_.empty()) return f;
        in_flight_.reserve(q_.size());
        for (const auto& p : q_) in_flight_.push_back(p.peer);
        work.swap(q_);
    }
    std::deque<Pending> keep;
    bool blocked = false;
    std::vector<uint32_t> stuck;  // peers refused since the stuck bound or longer: only their own frames wait
    for (auto& p : work) {
        if (!server_open()) {  // the shutdown began (or the world stopped) while this flush ran: nothing more goes out
            ++f.dropped;
            dropped(p.peer);
            continue;
        }
        if (!blocked && std::find(stuck.begin(), stuck.end(), p.peer) == stuck.end()) {
            const Sent s = send(p.peer, p.data.data(), p.data.size());
            if (s == Sent::Ok) {
                ++f.sent;
                continue;
            }
            if (s == Sent::Never) {
                ++f.dropped;
                dropped(p.peer);
                continue;
            }
            // keep order: a fresh refusal (the game's budget for this step) holds everything after it; one refused
            // since the stuck bound holds only its peer's later frames (a frozen client), the others' go on
            if (now_ms - p.since >= stuck_ms_) stuck.push_back(p.peer);
            else blocked = true;
        }
        if (now_ms - p.since > max_age_ms_) {
            ++f.dropped;
            dropped(p.peer);
            continue;
        }
        keep.push_back(std::move(p));
    }
    std::vector<uint32_t> closed;  // dropped(peer) is called without the lock: callers may take their own
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!server_open()) {  // closed after the loop: what was kept goes too
            for (const auto& p : keep) closed.push_back(p.peer);
            keep.clear();
        }
        f.kept = keep.size();
        in_flight_.clear();
        // New frames stay behind the retried frames that still wait.
        for (auto it = keep.rbegin(); it != keep.rend(); ++it) q_.push_front(std::move(*it));
    }
    f.dropped += closed.size();
    for (uint32_t peer : closed) dropped(peer);
    return f;
}

void DropLog::add(uint32_t peer, size_t frames) {
    if (!frames) return;
    std::lock_guard<std::mutex> lk(mu_);
    Peer& p = peers_[peer];
    p.pending += frames;
    p.total += frames;
}

std::vector<DropLog::Line> DropLog::due(uint64_t now_ms) {
    std::vector<Line> out;
    std::lock_guard<std::mutex> lk(mu_);
    for (auto& [peer, p] : peers_) {
        if (!p.pending || (p.logged && now_ms - p.last < every_ms_)) continue;
        out.push_back(Line{peer, p.pending, p.total});
        p.pending = 0;
        p.last = now_ms;
        p.logged = true;
    }
    return out;
}

DropLog::Line DropLog::take(uint32_t peer) {
    std::lock_guard<std::mutex> lk(mu_);
    Line l{peer, 0, 0};
    const auto it = peers_.find(peer);
    if (it == peers_.end()) return l;
    l.frames = it->second.pending;
    l.total = it->second.total;
    peers_.erase(it);
    return l;
}

}  // namespace knet
