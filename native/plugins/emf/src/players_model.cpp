// SPDX-License-Identifier: MIT
// EMF API v28 on_player on Kiln, the part without the game (players_model.h).
#include "players_model.h"

#include <algorithm>
#include <cstring>

namespace kemf::players {

namespace {

bool host_first(const Seen* a, const Seen* b) { return a->host != b->host ? a->host : a->entity < b->entity; }

size_t utf8_fit(const std::string& s, size_t max) {
    if (s.size() <= max) return s.size();
    size_t cut = max;
    while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80) --cut;
    return cut;
}

}  // namespace

void Roster::reset(uint64_t armed_at_ms) {
    armed_at_ = armed_at_ms;
    known_.clear();
    hits_.clear();
}

std::vector<Event> Roster::update(const std::vector<Seen>& seen, uint64_t now_ms) {
    std::vector<Event> out;
    if (now_ms < armed_at_) return out;
    std::vector<const Seen*> order;
    for (const auto& s : seen) order.push_back(&s);
    std::sort(order.begin(), order.end(), &host_first);
    // left: a known account whose entity is not there any more (or is another one now), by entity id
    std::vector<uint64_t> gone;
    for (const auto& [account, k] : known_) {
        bool here = false;
        for (const Seen* s : order) here |= s->account == account && s->entity == k.entity;
        if (!here) gone.push_back(account);
    }
    std::sort(gone.begin(), gone.end(), [&](uint64_t a, uint64_t b) { return known_[a].entity < known_[b].entity; });
    for (uint64_t account : gone) {
        const Known k = known_[account];
        known_.erase(account);
        hits_.erase(k.entity);
        out.push_back({EMF_PLAYER_LEFT, k.entity, account, k.host, k.name, 0});
    }
    // joined: ready, account known, not known yet
    for (const Seen* s : order) {
        if (s->account == 0 || !s->ready || known_.count(s->account)) continue;
        known_[s->account] = Known{s->entity, s->host, s->name};
        out.push_back({EMF_PLAYER_JOINED, s->entity, s->account, s->host, s->name, 0});
    }
    // a name that became known later is kept for "left"
    for (const Seen* s : order) {
        auto it = known_.find(s->account);
        if (it != known_.end() && it->second.entity == s->entity && !s->name.empty()) it->second.name = s->name;
    }
    return out;
}

std::vector<Event> Roster::present() const {
    std::vector<Event> out;
    for (const auto& [account, k] : known_) out.push_back({EMF_PLAYER_JOINED, k.entity, account, k.host, k.name, 0});
    std::sort(out.begin(), out.end(), [](const Event& a, const Event& b) { return a.host != b.host ? a.host : a.entity < b.entity; });
    return out;
}

bool Roster::knows(uint32_t entity) const {
    for (const auto& [account, k] : known_)
        if (k.entity == entity) return true;
    return false;
}

void Roster::hit(uint32_t target, uint32_t source, uint64_t now_ms) {
    if (source == 0 || source == target) {
        hits_.erase(target);  // its own (a fall) or no source: the last hitter no longer counts
        return;
    }
    hits_[target] = Hit{source, now_ms};
}

std::optional<Event> Roster::died(uint32_t entity, uint64_t now_ms) {
    for (const auto& [account, k] : known_) {
        if (k.entity != entity) continue;
        uint32_t killer = 0;
        if (auto h = hits_.find(entity); h != hits_.end() && now_ms >= h->second.at && now_ms - h->second.at <= kKillerMs)
            killer = h->second.source;
        hits_.erase(entity);
        return Event{EMF_PLAYER_DIED, entity, account, k.host, k.name, killer};
    }
    return std::nullopt;
}

void to_emf(const Event& ev, EmfPlayerEvent* e) {
    std::memset(e, 0, sizeof *e);
    e->size = sizeof *e;
    e->kind = ev.kind;
    e->account = ev.account;
    e->player = ev.entity;
    e->killer = ev.killer;
    e->host = ev.host ? 1 : 0;
    const size_t n = utf8_fit(ev.name, sizeof e->name - 1);
    std::memcpy(e->name, ev.name.data(), n);
    e->name[n] = 0;
}

bool Events::watch(void* mod, EmfPlayerCallback cb, void* user) {
    if (!cb) return false;
    std::lock_guard l(m_);
    Watcher w;
    w.mod = mod;
    w.cb = cb;
    w.user = user;
    watchers_.push_back(w);
    return true;
}

uint32_t Events::live() const {
    std::lock_guard l(m_);
    uint32_t n = 0;
    for (const auto& w : watchers_) n += w.on;
    return n;
}

uint32_t Events::count() const {
    std::lock_guard l(m_);
    return static_cast<uint32_t>(watchers_.size());
}

void Events::world_loaded(uint32_t session) {
    arm_pending_ = true;
    arm_session_ = session;
}

void Events::hit(uint32_t target, uint32_t source) {
    if (!target || !live()) return;
    if (std::find(players_.begin(), players_.end(), target) == players_.end() && !roster_.knows(target)) return;
    roster_.hit(target, source, d_.now_ms ? d_.now_ms() : 0);
}

void Events::died(uint32_t entity) {
    if (live() && roster_.knows(entity)) deaths_.push_back(entity);
}

void Events::server_step(EmfWorld* w, uint32_t session) {
    if (!live()) return;
    const uint64_t now = d_.now_ms ? d_.now_ms() : 0;
    if (session != session_) {  // another world: nobody is known until its load
        session_ = session;
        roster_.reset(UINT64_MAX);
        armed_ = false;
        players_.clear();
        deaths_.clear();
    }
    if (arm_pending_ && arm_session_ != session) arm_pending_ = false;  // an earlier world's load
    if (arm_pending_) {  // kArmDelayMs from this first step after the load
        arm_pending_ = false;
        arm_at_ = now + kArmDelayMs;
        roster_.reset(arm_at_);
        armed_ = true;
        read_once_ = false;
        deaths_.clear();
    }
    introduce(w);
    std::vector<Event> events;
    for (uint32_t entity : deaths_)  // the relay handed this step's hits too
        if (auto e = roster_.died(entity, now)) events.push_back(std::move(*e));
    deaths_.clear();
    if (armed_ && now >= arm_at_ && (!read_once_ || now - last_read_ >= kReadMs || now < last_read_) && d_.read) {
        if (auto seen = d_.read(w)) {
            last_read_ = now;
            read_once_ = true;
            players_.clear();
            for (const auto& p : *seen) players_.push_back(p.entity);
            auto changes = roster_.update(*seen, now);
            events.insert(events.end(), changes.begin(), changes.end());
        }
    }
    if (!events.empty()) deliver(w, events);
}

void Events::introduce(EmfWorld* w) {
    std::vector<Watcher> late;
    {
        std::lock_guard l(m_);
        for (auto& x : watchers_)
            if (x.intro) {
                x.intro = false;
                if (x.on) late.push_back(x);
            }
    }
    if (late.empty() || !armed_ || !read_once_) return;  // nobody announced yet: the arming's joins reach them
    const auto present = roster_.present();
    for (const auto& x : late)
        for (const auto& ev : present)
            if (!call(w, x, ev)) break;
}

bool Events::call(EmfWorld* w, const Watcher& x, const Event& ev) {
    EmfPlayerEvent e;
    to_emf(ev, &e);
    if (d_.call && d_.call(x, w, &e)) return true;
    std::lock_guard l(m_);
    for (auto& y : watchers_)
        if (y.cb == x.cb && y.user == x.user && y.mod == x.mod) y.on = false;
    return false;
}

void Events::deliver(EmfWorld* w, const std::vector<Event>& events) {
    std::vector<Watcher> list;
    {
        std::lock_guard l(m_);
        for (const auto& x : watchers_)
            if (!x.intro) list.push_back(x);  // one added since this step's introduction is introduced at its next step
    }
    for (const auto& ev : events)
        for (auto& x : list)
            if (x.on && !call(w, x, ev)) x.on = false;
}

void Events::reset() {
    std::lock_guard l(m_);
    watchers_.clear();
    roster_.reset(UINT64_MAX);
    session_ = 0;
    arm_pending_ = armed_ = read_once_ = false;
    arm_session_ = 0;
    arm_at_ = last_read_ = 0;
    players_.clear();
    deaths_.clear();
}

}  // namespace kemf::players
