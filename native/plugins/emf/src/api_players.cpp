// SPDX-License-Identifier: MIT
// gate: binder hosted (kiln-emf: EMF packages as Gate sub-owners emf:<mod>; their writes through the services' owned members and binders, in-place component writes by diff, write_memory as raw entries; reads through Kiln's services)
// The EmfApi table, v28 on_player (EMF 0.6.3; since 0.2.0-dev.32.17): who joined, left or died on the server world, as
// EMF's own core tells it.
//
// EMF's contract (sdk/include/emf/emf_api.h v28; EMF src/core/player_events.*, player_roster.h; players_model.h keeps
// it): `cb` for each player who joins, leaves or dies on the server world (the host's game or a dedicated server), on
// its thread after its step; false for a null cb; any thread. Joined: in the world, with a known account, ready for
// gameplay (the host's own player at once), 1 s after the world's load everyone there; left: gone (back as another
// entity: left, then joined); died: a joined player's death, with the root source of the last hit on them within 10 s.
//
// On Kiln:
//  - the players are kiln.players' (its last server-world scan): in game, the record's account, ready =
//    KILN_PLAYER_IN_GAMEPLAY (PlayerInput.fromClientIsReadyForGameplay) where kiln.players read it, else ready (EMF's
//    rule for a player without PlayerInput), the name as player_name gives it. The host (the local player on a hosted
//    world: kiln.client's session HOST and local player) is ready at once, EMF's rule, whatever kiln.players' flag says
//    for them: a hosted game always announces its host. That is this adapter's policy alone; the flag in kiln.players
//    stays as the game says. kiln.players says whether this build can read the field (the capability row
//    players.gameplay): where it cannot, no player event comes at all (a "joined" while a game still loads would break
//    the contract) and on_player answers false with the row's reason; while the row is pending, the list is not read.
//  - the world's load: kiln.saves' LOADED event (poll_saves, the server world's Pre: players_world_loaded).
//  - deaths and killers: kiln-emf's own relays of EntityDiedEvent and HitEvent on the server world (api_events.cpp, the
//    ones on_event uses), registered at on_ready when an EMF mod is loaded and gated: while no on_player callback is
//    switched on they leave the game's queues alone. The fields (deadEntityId; targetId, rootSourceId) are the game's
//    reflection's (kiln.types). Without them no "died" comes (joined and left do): said in kiln.log and to each mod at
//    its first on_player, as EMF says it. Unlike EMF, "died" does not need the call before the first world starts: the
//    relays are registered at on_ready.
#include <intrin.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>

#include "emf_internal.h"
#include "players_model.h"
#include "services/kiln_types.h"

namespace kemf {

namespace {

std::optional<std::vector<players::Seen>> read_players(EmfWorld* w);
bool call_watcher(const players::Events::Watcher& x, EmfWorld* w, const EmfPlayerEvent* e);

players::Events& roster() {
    static players::Events e(players::Events::Deps{&read_players, [] { return now_ms(); }, &call_watcher});
    return e;
}

// "died": 0 = not decided yet (before on_ready), 1 = the relays are registered, -1 = off (g_died_why says why)
std::atomic<int> g_died{0};
// the whole of on_player: off where kiln.players cannot say when a player's game is ready (g_off_why)
std::atomic<bool> g_off{false};
std::mutex g_mu;
std::string g_died_why, g_off_why;
std::vector<const Mod*> g_told;  // mods told about the missing "died" once

// The reflected fields the relays read (bytes into the event).
struct Fields {
    uint32_t died_size = 0, dead = 0;
    uint32_t hit_size = 0, target = 0, source = 0;
} F;

std::string died_why() {
    std::lock_guard l(g_mu);
    return g_died_why;
}
std::string off_why() {
    std::lock_guard l(g_mu);
    return g_off_why;
}

bool relays_wanted() { return g_died.load(std::memory_order_acquire) == 1 && roster().live() > 0; }

// One line to each registered mod (once per mod).
void tell_mods(const char* fmt, const std::string& why) {
    std::vector<const Mod*> mods;
    roster().each_watcher([&](const players::Events::Watcher& x) { mods.push_back(static_cast<const Mod*>(x.mod)); });
    std::vector<const Mod*> told;
    for (const Mod* m : mods)
        if (std::find(told.begin(), told.end(), m) == told.end()) {
            told.push_back(m);
            mod_logf(m, KILN_LOG_WARN, fmt, why.c_str());
        }
}

// quiet: no EMF mod is loaded (nothing to tell, nothing paid)
void died_off(const std::string& why, bool quiet = false) {
    {
        std::lock_guard l(g_mu);
        g_died_why = quiet ? std::string() : why;
    }
    g_died.store(-1, std::memory_order_release);
    if (quiet) return;
    logf(KILN_LOG_WARN, "on_player: no \"died\" events (%s); joined and left come", why.c_str());
    tell_mods("on_player: no \"died\" events (%s); joined and left come", why);
    std::lock_guard l(g_mu);
    roster().each_watcher([](const players::Events::Watcher& x) { g_told.push_back(static_cast<const Mod*>(x.mod)); });
}

void switch_off(const std::string& why) {
    if (g_off.exchange(true)) return;
    {
        std::lock_guard l(g_mu);
        g_off_why = why;
    }
    logf(KILN_LOG_WARN, "on_player: %s; EMF mods get no player events", why.c_str());
    tell_mods("on_player: no player events will arrive (%s)", why);
}

// The capability row players.gameplay (kiln.players: whether this build reads the players' readiness): KILN_CAP_*;
// unavailable (also without kiln.players or the row: a Kiln core before 0.2.0-dev.32.17) with *why.
uint32_t gameplay_row(std::string* why) {
    if (!S.players || !S.players->list) return *why = "kiln.players is not available", KILN_CAP_UNAVAILABLE;
    KilnCapRow row{};
    row.size = sizeof row;
    if (!S.caps || S.caps->header.size < offsetof(KilnCapsApi, find) + sizeof(void*) || !S.caps->find ||
        S.caps->find(kstr("players.gameplay"), &row) != KILN_OK)
        return *why = "this Kiln core does not say when a player's game is ready (capability players.gameplay)",
               KILN_CAP_UNAVAILABLE;
    if (row.state == KILN_CAP_UNAVAILABLE) {
        *why = "capability players.gameplay is not available";
        if (row.text.ptr && row.text.len) *why += ": " + std::string(row.text.ptr, row.text.len);
    }
    return row.state;
}

// True when the list can be read now. Pending: false (asked again at the next read); unavailable: false, and on_player
// is switched off with the reason.
bool gameplay_known() {
    std::string why;
    const uint32_t state = gameplay_row(&why);
    if (state == KILN_CAP_UNAVAILABLE) switch_off(why);
    return state == KILN_CAP_AVAILABLE;
}

// The host's entity: the local player on a hosted world (kiln.client: session HOST, the server world runs in this game;
// its ids are the client world's), else 0 (a dedicated server has no host; nor has a hosted game whose local player
// is not known yet: the host is then ready as anyone is, and at once from the read that knows them).
uint32_t hosting_player() {
    if (!S.client || !S.client->state) return 0;
    KilnClientState c{};
    c.size = sizeof c;
    return S.client->state(&c) == KILN_OK && c.session == KILN_SESSION_HOST ? c.local_player : 0;
}

std::optional<std::vector<players::Seen>> read_players(EmfWorld* w) {
    if (!gameplay_known()) return std::nullopt;
    KilnPlayer p[KILN_PLAYERS_MAX_SLOTS];
    uint32_t n = 0;
    const KilnResult rc = S.players->list(KILN_PLAYERS_LIST_IN_GAME, p, KILN_PLAYERS_MAX_SLOTS, &n);
    if (rc != KILN_OK && rc != KILN_ERR_BUFFER_TOO_SMALL) return std::nullopt;
    const EmfApi* t = api_table();
    const uint32_t host = hosting_player();
    std::vector<players::Seen> out;
    for (uint32_t i = 0; i < n && i < KILN_PLAYERS_MAX_SLOTS; ++i) {
        if (p[i].state != KILN_PLAYER_IN_GAME || !p[i].entity) continue;
        players::Seen s;
        s.entity = p[i].entity;
        s.account = p[i].account_id;
        s.host = host != 0 && s.entity == host;
        // ready: the host at once (whatever the flag says for them); anyone else by the flag where it was read
        const bool read = p[i].flags & KILN_PLAYER_HAS_GAMEPLAY;
        s.ready = s.host || !read || (p[i].flags & KILN_PLAYER_IN_GAMEPLAY);
        char name[65] = {};  // a connection's name is 1-64 bytes: read whole (EMF)
        if (t->player_name && t->player_name(w, s.entity, name, sizeof name)) s.name = name;
        out.push_back(std::move(s));
    }
    return out;
}

struct PlayerCall {
    EmfPlayerCallback cb;
    EmfWorld* w;
    const EmfPlayerEvent* e;
    void* user;
};
void player_thunk(void* p) {
    auto* c = static_cast<PlayerCall*>(p);
    c->cb(c->w, c->e, c->user);
}

bool call_watcher(const players::Events::Watcher& x, EmfWorld* w, const EmfPlayerEvent* e) {
    Mod* m = static_cast<Mod*>(x.mod);
    PlayerCall c{x.cb, w, e, x.user};
    ContextScope scope(m, w, true);
    const uint64_t t0 = qpc_ns();
    const bool ok = guarded(m, "an on_player callback", &player_thunk, &c);  // logs the fault under the mod
    account(m, qpc_ns() - t0);
    return ok;
}

bool read_entity(const void* event, uint32_t size, uint32_t at, uint32_t* out) {
    if (!event || static_cast<uint64_t>(at) + 4 > size) return false;
    std::memcpy(out, static_cast<const uint8_t*>(event) + at, 4);
    return true;
}

// The relays' copies, after the server world's step on its thread (events_after_step: a step's deaths before its hits,
// as EMF's relay hands them; the deaths go out at players_after_step, after both).
void on_died_event(EmfWorld*, const void* event, uint32_t size, void*) {
    uint32_t dead = 0;
    if (g_died.load(std::memory_order_acquire) == 1 && read_entity(event, size, F.dead, &dead)) roster().died(dead);
}
void on_hit_event(EmfWorld*, const void* event, uint32_t size, void*) {
    uint32_t target = 0, source = 0;
    if (g_died.load(std::memory_order_acquire) == 1 && read_entity(event, size, F.target, &target) &&
        read_entity(event, size, F.source, &source))
        roster().hit(target, source);
}

// The offset of `field` (a 4-byte entity id) in the game's reflected `type` or one of its bases (they start at 0), and
// the type's size. False when the reflection does not have it.
bool reflected_field(const KilnTypesApi* T, const char* type, const char* field, uint32_t* type_bytes, uint32_t* offset) {
    if (!T || T->header.size < offsetof(KilnTypesApi, type_field) + sizeof(void*) || !T->type_by_name || !T->type_info ||
        !T->type_field)
        return false;
    const KilnType* t = T->type_by_name(kstr(type));
    KilnTypeInfo top{};
    top.size = sizeof top;
    if (!t || T->type_info(t, &top) != KILN_OK || !top.type_size) return false;
    const std::string_view want(field);
    for (int depth = 0; t && depth < 8; ++depth) {
        KilnTypeInfo info{};
        info.size = sizeof info;
        if (T->type_info(t, &info) != KILN_OK || info.kind != KILN_TYPE_STRUCT) return false;
        for (uint32_t i = 0; i < info.field_count; ++i) {
            KilnTypeField f{};
            if (T->type_field(t, i, &f) != KILN_OK || std::string_view(f.name.ptr ? f.name.ptr : "", f.name.len) != want) continue;
            KilnTypeInfo ft{};
            ft.size = sizeof ft;
            if (!f.type || T->type_info(f.type, &ft) != KILN_OK || ft.type_size != 4 || f.offset + 4 > top.type_size)
                return false;
            *type_bytes = top.type_size;
            *offset = static_cast<uint32_t>(f.offset);
            return true;
        }
        t = info.inner;
    }
    return false;
}

bool api_on_player(EmfPlayerCallback cb, void* user) {
    Mod* m = cb ? mod_of_address(reinterpret_cast<const void*>(cb)) : nullptr;
    if (!m) m = caller_mod(_ReturnAddress());
    note_call("on_player");
    if (!cb) return refuse(m, "on_player", "no callback"), false;
    if (!g_off.load(std::memory_order_acquire)) {
        std::string why;
        if (gameplay_row(&why) == KILN_CAP_UNAVAILABLE) switch_off(why);
    }
    if (g_off.load(std::memory_order_acquire)) {
        unsupported(m, "on_player", ("no player events on this game: " + off_why()).c_str());
        return false;
    }
    roster().watch(m, cb, user);
    if (g_died.load(std::memory_order_acquire) < 0) {
        const std::string why = died_why();
        bool first = !why.empty();
        {
            std::lock_guard l(g_mu);
            for (const Mod* x : g_told) first &= x != m;
            if (first) g_told.push_back(m);
        }
        if (first)
            mod_logf(m, KILN_LOG_WARN, "on_player: no \"died\" events (%s); joined and left come", why.c_str());
    }
    return true;
}

}  // namespace

void players_on_ready(bool any_mod_loaded) {
    if (!any_mod_loaded && !roster().count()) return died_off("no EMF mod is loaded", true);
    if (!S.world) return died_off("kiln.world is not available");
    const auto* T = g_api->service ? static_cast<const KilnTypesApi*>(g_api->service(kstr(KILN_TYPES_SERVICE), 1)) : nullptr;
    uint32_t hit_size2 = 0;
    if (!reflected_field(T, "keen::ecs::EntityDiedEvent", "deadEntityId", &F.died_size, &F.dead))
        return died_off("the game's reflection (kiln.types) has no EntityDiedEvent.deadEntityId");
    if (!reflected_field(T, "keen::ecs::HitEvent", "targetId", &F.hit_size, &F.target) ||
        !reflected_field(T, "keen::ecs::HitEvent", "rootSourceId", &hit_size2, &F.source))
        return died_off("the game's reflection (kiln.types) has no HitEvent.targetId / rootSourceId");
    if (!events_add_internal_gated("EntityDiedEvent", F.died_size, &on_died_event, nullptr, &relays_wanted) ||
        !events_add_internal_gated("HitEvent", F.hit_size, &on_hit_event, nullptr, &relays_wanted))
        return died_off("the EntityDiedEvent / HitEvent relays could not be registered");
    g_died.store(1, std::memory_order_release);
}

void players_after_ready() {
    if (g_died.load(std::memory_order_acquire) != 1) return;
    if (events_relay_registered("EntityDiedEvent") && events_relay_registered("HitEvent")) {
        logf(KILN_LOG_INFO, "on_player: the server world's EntityDiedEvent and HitEvent are relayed (%u callback(s) so far)",
             roster().count());
        return;
    }
    died_off("kiln.world did not register the EntityDiedEvent / HitEvent relays, or the event queue layout is not resolved "
             "on this build");
}

void players_world_loaded() { roster().world_loaded(server_session()); }

void players_after_step(EmfWorld* w, uint8_t kind) {
    if (kind != EMF_WORLD_SERVER || g_off.load(std::memory_order_acquire)) return;
    roster().server_step(w, server_session());
}

void fill_players(EmfApi* t) { t->on_player = &api_on_player; }

}  // namespace kemf
