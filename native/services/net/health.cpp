// SPDX-License-Identifier: MIT
// kiln.net's watch over the game's network session (health.h).
#include "health.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace knet::health {

GameLine classify(std::string_view t) {
    // Cheapest first: almost every game line matches none, and each test is one substring search.
    if (t.find("Could not store acknowledge of packet id") != std::string_view::npos)
        return t.find("(out of memory)") != std::string_view::npos ? GameLine::AckFull : GameLine::None;
    if (t.find("packet pool is out of memory") != std::string_view::npos) return GameLine::PoolEmpty;
    if (t.find("Could not prune enough replication states") != std::string_view::npos) return GameLine::PruneFail;
    if (t.find("Congestion detected for machine") != std::string_view::npos) return GameLine::Congestion;
    if (t.find("Timeout for peer") != std::string_view::npos) return GameLine::PeerTimeout;
    if (t.find("Session failed for peer") != std::string_view::npos) return GameLine::SessionFailed;
    if (t.find("Pending packets list is full") != std::string_view::npos) return GameLine::PendingFull;
    return GameLine::None;
}

bool pool_sane(const PoolSample& s) {
    return s.capacity >= 16 && s.capacity <= (1u << 20) && s.stride >= 1500 && s.stride <= 65536 && s.used <= s.capacity &&
           s.peak <= s.capacity && s.used <= s.peak;
}

// ---- ReceiveBudget ----

void ReceiveBudget::close(double now_ms) {
    const double ms = std::max(0.0, now_ms - start_);
    const uint64_t us = static_cast<uint64_t>(ms * 1000.0);
    if (taken_ > max_packets_.load(std::memory_order_relaxed)) max_packets_.store(taken_, std::memory_order_relaxed);
    if (us > max_us_.load(std::memory_order_relaxed)) max_us_.store(us, std::memory_order_relaxed);
    packets_.fetch_add(taken_, std::memory_order_relaxed);
    open_ = false;
}

void ReceiveBudget::begin(double now_ms) {
    // The call before ended on the game's own way out (no packet waited): its last turn took nothing.
    if (open_) {
        if (taken_ > 0) --taken_;
        close(last_);
    }
    start_ = last_ = now_ms;
    taken_ = 0;
    open_ = true;
    calls_.fetch_add(1, std::memory_order_relaxed);
}

bool ReceiveBudget::next(double now_ms) {
    if (!open_) {  // a turn without its call's start (the hook came in mid-call): this call is counted from here
        start_ = now_ms;
        taken_ = 0;
        open_ = true;
        calls_.fetch_add(1, std::memory_order_relaxed);
    }
    last_ = now_ms;
    // taken_ = the packets this call has handled (each turn before this one took one)
    if (taken_ >= kMaxPackets || (taken_ >= kMinPackets && now_ms - start_ >= kMaxMs)) {
        cut_.fetch_add(1, std::memory_order_relaxed);
        close(now_ms);
        return true;
    }
    ++taken_;
    return false;
}

ReceiveBudget::Window ReceiveBudget::take() {
    Window w;
    w.calls = calls_.exchange(0, std::memory_order_relaxed);
    w.packets = packets_.exchange(0, std::memory_order_relaxed);
    w.cut = cut_.exchange(0, std::memory_order_relaxed);
    w.max_packets = max_packets_.exchange(0, std::memory_order_relaxed);
    w.max_ms = static_cast<double>(max_us_.exchange(0, std::memory_order_relaxed)) / 1000.0;
    return w;
}

// ---- Watch ----

namespace {
uint32_t at_least(double pct, uint32_t cap) { return static_cast<uint32_t>(std::ceil(pct * cap)); }
uint64_t secs(uint64_t ms) { return (ms + 500) / 1000; }
}  // namespace

void Watch::pool(const PoolSample& s, uint64_t now_ms) {
    if (!pool_sane(s)) return;
    std::lock_guard lk(mu_);
    const bool full = s.used >= at_least(kFullPct, s.capacity);
    const bool was_full = full_since_ != 0;
    if (full && was_full && last_sample_ && now_ms > last_sample_) win_full_ms_ += now_ms - last_sample_;
    if (full && !was_full) full_since_ = now_ms;
    if (!full) full_since_ = 0;
    const bool under = static_cast<double>(s.used) < kClearPct * s.capacity;
    if (under && !under_since_) under_since_ = now_ms;
    if (!under) under_since_ = 0;
    if (!have_pool_ || s.used > win_max_) win_max_ = s.used;
    if (!win_allocs_set_) {
        win_allocs0_ = s.allocs;
        win_allocs_set_ = true;
    }
    have_pool_ = true;
    last_ = s;
    last_sample_ = now_ms;
    update_locked(now_ms);
}

void Watch::line(GameLine g, uint64_t now_ms) {
    if (g == GameLine::None) return;
    std::lock_guard lk(mu_);
    ++lines_[static_cast<size_t>(g)];
    ++total_lines_;
    if (g == GameLine::AckFull) {
        acks_.push_back(now_ms);
        if (acks_.size() > kAckBurst) acks_.erase(acks_.begin(), acks_.begin() + static_cast<ptrdiff_t>(acks_.size() - kAckBurst));
        if (stalled_) ++stall_ack_lines_;
    }
    if (g == GameLine::PoolEmpty && stalled_) ++stall_pool_lines_;
    update_locked(now_ms);
}

void Watch::kiln(const KilnTraffic& t) {
    std::lock_guard lk(mu_);
    if (!kiln0_set_) {
        kiln0_ = t;
        kiln0_set_ = true;
    }
    kiln_ = t;
    have_kiln_ = true;
    queued_max_ = std::max(queued_max_, t.queued);
}

void Watch::budget(const ReceiveBudget::Window& w, bool installed) {
    std::lock_guard lk(mu_);
    budget_ = w;
    budget_installed_ = installed;
}

void Watch::update_locked(uint64_t now_ms) {
    // "ack not stored" lines in the last kAckWindowMs (acks_ keeps the newest kAckBurst)
    const bool ack_burst = acks_.size() >= kAckBurst && now_ms >= acks_.front() && now_ms - acks_.front() <= kAckWindowMs;
    const bool pool_full_long = full_since_ != 0 && now_ms >= full_since_ && now_ms - full_since_ >= kFullMs;
    if (!stalled_) {
        if (pool_full_long || ack_burst) {
            stalled_ = true;
            stall_since_ = now_ms;
            stall_ack_lines_ = 0;
            stall_pool_lines_ = 0;
            said_start_ = false;
            ++win_stalls_;
            win_stall_seen_ = true;
            win_stall_mark_ = now_ms;
        }
        return;
    }
    const uint64_t last_ack = acks_.empty() ? 0 : acks_.back();
    const bool acks_quiet = last_ack == 0 || (now_ms >= last_ack && now_ms - last_ack >= kClearMs);
    // Without a pool reading (feature net.packet_pool off) the lines alone decide.
    const bool pool_ok = !have_pool_ || (under_since_ != 0 && now_ms >= under_since_ && now_ms - under_since_ >= kClearMs);
    if (pool_ok && acks_quiet) {
        stalled_ = false;
        if (now_ms > win_stall_mark_) win_stall_ms_ += now_ms - win_stall_mark_;
        said_end_ = !said_start_;  // a stall never said in kiln.log ends without a line
    }
}

bool Watch::stalled() const {
    std::lock_guard lk(mu_);
    return stalled_;
}

std::vector<std::string> Watch::due(uint64_t now_ms, bool budget_on) {
    std::vector<std::string> out;
    std::lock_guard lk(mu_);
    update_locked(now_ms);
    char b[900];
    const uint64_t recent = std::count_if(acks_.begin(), acks_.end(), [&](uint64_t t) { return now_ms >= t && now_ms - t <= kAckWindowMs; });
    if (stalled_ && !said_start_) {
        said_start_ = true;
        said_end_ = false;
        stall_said_ = now_ms;
        char pool[96] = "no reading of its packet pool on this build";
        if (have_pool_)
            std::snprintf(pool, sizeof pool, "its packet pool is %u of %u full%s", last_.used, last_.capacity,
                          full_since_ ? "" : " (no longer full)");
        std::snprintf(b, sizeof b,
                      "net: the game's network session looks stuck (the receive livelock): %s, and %llu of its "
                      "'acknowledge not stored' lines came in the last 10 s. Its session thread takes packets without "
                      "ever sending: players get no world updates and nothing they send is acknowledged "
                      "(docs/re/network.md \"The receive livelock\"). %s",
                      pool, static_cast<unsigned long long>(recent),
                      budget_on ? "Kiln's receive budget is on: it ends the game's receive step after 512 packets or 25 ms, so "
                                  "the session can send between batches; while the pool stays full its sends find no free "
                                  "packet either, so if this does not end within a few minutes, restart the server."
                                : "Kiln's receive budget is not on here: if it does not end by itself, restart the server.");
        out.emplace_back(b);
    } else if (stalled_ && now_ms - stall_said_ >= kRepeatMs) {
        stall_said_ = now_ms;
        std::snprintf(b, sizeof b,
                      "net: the game's network session is still stuck after %llu s: packet pool %u of %u in use, %llu "
                      "'acknowledge not stored' and %llu 'packet pool empty' lines since it began%s",
                      static_cast<unsigned long long>(secs(now_ms - stall_since_)), last_.used, last_.capacity,
                      static_cast<unsigned long long>(stall_ack_lines_), static_cast<unsigned long long>(stall_pool_lines_),
                      budget_on ? "; the receive budget keeps ending the game's receive step, restart the server if it does not end"
                                : "; restart the server");
        out.emplace_back(b);
    } else if (!stalled_ && !said_end_) {
        said_end_ = true;
        std::snprintf(b, sizeof b, "net: the game's network session sends again after %llu s stuck (packet pool %u of %u in use)",
                      static_cast<unsigned long long>(secs(now_ms - stall_since_)), last_.used, last_.capacity);
        out.emplace_back(b);
    }
    return out;
}

std::string Watch::section(uint64_t now_ms) {
    std::lock_guard lk(mu_);
    update_locked(now_ms);
    if (!have_pool_ && total_lines_ == 0 && !have_kiln_ && !budget_installed_) return {};
    std::string s = "{";
    char b[512];
    bool first = true;
    auto key = [&](const char* k) {
        if (!first) s += ',';
        first = false;
        s += '"';
        s += k;
        s += "\":";
    };
    if (have_pool_) {
        key("pool");
        std::snprintf(b, sizeof b, "{\"used\":%u,\"max\":%u,\"peak\":%u,\"cap\":%u,\"full_ms\":%llu,\"allocs\":%llu}", last_.used,
                      win_max_, last_.peak, last_.capacity, static_cast<unsigned long long>(win_full_ms_),
                      static_cast<unsigned long long>(last_.allocs >= win_allocs0_ ? last_.allocs - win_allocs0_ : 0));
        s += b;
    }
    key("game");
    std::snprintf(b, sizeof b,
                  "{\"pool_empty\":%llu,\"ack_full\":%llu,\"prune_fail\":%llu,\"congestion\":%llu,\"timeouts\":%llu,"
                  "\"session_failed\":%llu,\"pending_full\":%llu}",
                  static_cast<unsigned long long>(lines_[static_cast<size_t>(GameLine::PoolEmpty)]),
                  static_cast<unsigned long long>(lines_[static_cast<size_t>(GameLine::AckFull)]),
                  static_cast<unsigned long long>(lines_[static_cast<size_t>(GameLine::PruneFail)]),
                  static_cast<unsigned long long>(lines_[static_cast<size_t>(GameLine::Congestion)]),
                  static_cast<unsigned long long>(lines_[static_cast<size_t>(GameLine::PeerTimeout)]),
                  static_cast<unsigned long long>(lines_[static_cast<size_t>(GameLine::SessionFailed)]),
                  static_cast<unsigned long long>(lines_[static_cast<size_t>(GameLine::PendingFull)]));
    s += b;
    if (budget_installed_) {
        key("recv");
        std::snprintf(b, sizeof b, "{\"calls\":%llu,\"packets\":%llu,\"max_packets\":%u,\"max_ms\":%.3f,\"cut\":%llu}",
                      static_cast<unsigned long long>(budget_.calls), static_cast<unsigned long long>(budget_.packets),
                      budget_.max_packets, std::isfinite(budget_.max_ms) ? budget_.max_ms : 0.0,
                      static_cast<unsigned long long>(budget_.cut));
        s += b;
    }
    if (have_kiln_) {
        key("kiln");
        auto d = [](uint64_t now, uint64_t then) { return static_cast<unsigned long long>(now >= then ? now - then : 0); };
        std::snprintf(b, sizeof b, "{\"sent\":%llu,\"bytes\":%llu,\"refused\":%llu,\"dropped\":%llu,\"queued_max\":%zu}",
                      d(kiln_.sent, kiln0_.sent), d(kiln_.bytes, kiln0_.bytes), d(kiln_.refused, kiln0_.refused),
                      d(kiln_.dropped, kiln0_.dropped), queued_max_);
        s += b;
    }
    if (stalled_ || win_stall_seen_) {
        uint64_t ms = win_stall_ms_;
        if (stalled_ && now_ms > win_stall_mark_) ms += now_ms - win_stall_mark_;
        key("stall");
        std::snprintf(b, sizeof b, "{\"active\":%s,\"began\":%llu,\"ms\":%llu}", stalled_ ? "true" : "false",
                      static_cast<unsigned long long>(win_stalls_), static_cast<unsigned long long>(ms));
        s += b;
    }
    s += '}';
    // the next window
    win_max_ = last_.used;
    win_allocs0_ = last_.allocs;
    win_full_ms_ = 0;
    std::fill(std::begin(lines_), std::end(lines_), 0);
    kiln0_ = kiln_;
    queued_max_ = kiln_.queued;
    budget_ = {};
    win_stalls_ = 0;
    win_stall_ms_ = 0;
    win_stall_mark_ = now_ms;
    win_stall_seen_ = stalled_;
    return s;
}

}  // namespace knet::health
