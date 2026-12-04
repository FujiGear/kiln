// SPDX-License-Identifier: MIT
// EMF API v28 on_player on Kiln, the part without the game (host tests: tests/players_test.cpp).
//
// EMF's contract (sdk/include/emf/emf_api.h v28; EMF src/core/player_roster.h and player_events.*, MIT), kept here:
//  - joined: a player in game on the server world with a known account (not 0) whose game is ready for gameplay (the
//    host's own player at once); once per arrival. Nothing before the roster is armed: 1 s after the first server step
//    that follows the world's load; then everyone there joins, the host first, then by entity id.
//  - left: that account's entity is no longer there (with the last name seen); back as another entity: left, then
//    joined. A new server session forgets everyone without a "left" and waits for its own load.
//  - died: a joined player's death, delivered after the step it happened in; the killer is the root source of the last
//    hit on them within 10 s (not themselves), else 0.
//  - The list is read at most every 250 ms, and only while a callback is switched on. A callback added later is told
//    about the players already there (as joined, to it alone) at its first step. A callback that faults is switched off.
// On Kiln the list comes from kiln.players (its last server-world scan: account, KILN_PLAYER_IN_GAMEPLAY), the load from
// kiln.saves' LOADED event, deaths and hits from kiln-emf's own event relay (api_players.cpp). Two things differ from
// EMF's core, neither in timing: a read that has no answer (kiln.players not decided yet) changes nothing instead of
// reading as "nobody there", and a load noted in one server session never arms the roster of a later one.
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "emf/emf_api.h"

namespace kemf::players {

// EMF's documented timings (milliseconds; EMF's policy, not game values)
constexpr uint64_t kArmDelayMs = 1000;   // after the world's load: the mods' world data first
constexpr uint64_t kReadMs = 250;        // the player list is read at most this often
constexpr uint64_t kKillerMs = 10000;    // a hit this old or newer names the killer

struct Seen {
    uint32_t entity = 0;
    uint64_t account = 0;  // 0: not known yet
    bool ready = false;    // ready for gameplay
    bool host = false;     // the host's own player
    std::string name;      // the chat name, "" where not known
};

struct Event {
    uint32_t kind = 0;  // EMF_PLAYER_JOINED / LEFT / DIED
    uint32_t entity = 0;
    uint64_t account = 0;
    bool host = false;
    std::string name;
    uint32_t killer = 0;  // died only
};

class Roster {
public:
    void reset(uint64_t armed_at_ms);  // forgets everyone; nothing changes before armed_at_ms
    std::vector<Event> update(const std::vector<Seen>& seen, uint64_t now_ms);
    std::vector<Event> present() const;  // everyone joined now, as joined events (host first, then by entity id)
    bool knows(uint32_t entity) const;
    void hit(uint32_t target, uint32_t source, uint64_t now_ms);  // the caller passes players' hits only
    std::optional<Event> died(uint32_t entity, uint64_t now_ms);

private:
    struct Known {
        uint32_t entity = 0;
        bool host = false;
        std::string name;
    };
    struct Hit {
        uint32_t source = 0;
        uint64_t at = 0;
    };
    uint64_t armed_at_ = UINT64_MAX;
    std::map<uint64_t, Known> known_;  // by account
    std::map<uint32_t, Hit> hits_;     // by target entity
};

// EmfPlayerEvent from an Event (the name cut between characters to 63 bytes).
void to_emf(const Event& e, EmfPlayerEvent* out);

class Events {
public:
    struct Watcher {
        void* mod = nullptr;  // kemf::Mod*, opaque here
        EmfPlayerCallback cb = nullptr;
        void* user = nullptr;
        bool on = true;
        bool intro = true;  // not told about the players already there yet
    };
    struct Deps {
        // the players now; nullopt: no answer this time (asked again at the next read)
        std::function<std::optional<std::vector<Seen>>(EmfWorld*)> read;
        std::function<uint64_t()> now_ms;
        // calls a callback; false when it faulted (it is switched off then)
        std::function<bool(const Watcher&, EmfWorld*, const EmfPlayerEvent*)> call;
    };
    explicit Events(Deps d) : d_(std::move(d)) {}

    bool watch(void* mod, EmfPlayerCallback cb, void* user);  // any thread; false for a null cb
    uint32_t live() const;                                     // callbacks switched on
    uint32_t count() const;
    template <class F>
    void each_watcher(F&& f) const {
        std::lock_guard l(m_);
        for (const auto& w : watchers_) f(w);
    }
    // the server world's thread:
    void world_loaded(uint32_t session);         // its save loaded: everyone joins kArmDelayMs after the next step
    void hit(uint32_t target, uint32_t source);  // a HitEvent (its root source); only players' (the last read's) count
    void died(uint32_t entity);                  // an EntityDiedEvent: a joined player's goes out after this step
    void server_step(EmfWorld* w, uint32_t session);
    void reset();                                // tests: forget the watchers too

private:
    void deliver(EmfWorld* w, const std::vector<Event>& events);
    void introduce(EmfWorld* w);
    bool call(EmfWorld* w, const Watcher& x, const Event& ev);

    Deps d_;
    mutable std::mutex m_;  // watchers_
    std::vector<Watcher> watchers_;
    // the server world's thread
    Roster roster_;
    uint32_t session_ = 0;
    bool arm_pending_ = false;
    uint32_t arm_session_ = 0;      // the session whose load is pending
    std::vector<uint32_t> players_;  // the entities of the last read (ready or not): whose hits count
    uint64_t arm_at_ = 0;
    bool armed_ = false;
    uint64_t last_read_ = 0;
    bool read_once_ = false;
    std::vector<uint32_t> deaths_;  // this step's deaths (their killers once the step's hits are in)
};

}  // namespace kemf::players
