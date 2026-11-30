// SPDX-License-Identifier: MIT
// gate: binder localUi (the game's own UI kiln.ui.entityscreens selects a screen in on this client: the local player's
// play data (the screen's target, its crafting workshop, the HUD screen) inside the game's player-UI update, beside
// kiln.ui.values and its siblings: the client-owned kind localUi, schema/registry/localUi.json; a request is kept with
// its owner and nothing of it reaches another player; DESIGN 8.1 G15)
// kiln.ui.entityscreens v1 (abi/services/kiln_ui_entity_screens.h, since 0.2.0-dev.32.2; EMBER #14d): a game screen about
// an entity for the local player: an NPC's crafting screen (HudScreenType 27, NpcCrafting) or a crafting station's (25,
// StationBasedCrafting). Evidence: sigdb/symbols/client.d/ui-entity-screens.json (client 26430625, static analysis;
// native/services/ui/tests/ui_entity_screens_sigdb_test.py) and the research answer r14cd part d.
//
// What the game does (client 26430625): its player-UI update (void(iterator), once per iterated entity, rsi = that
// entity's play data) handles the screen events first: OpenHudScreenEvent {player, interaction host, screen} for the
// iterated player stores the host as play.target and calls the HUD screen setter (play, screen); an accepted interaction
// stores its host as play.target and clears play.workshop. Right after those loops (the merge point) the update goes on:
// play.entity = the iterated entity; when play.target is set, play.workshop = the target's ClientCraftingInteraction
// .workshopId (a target without that component leaves play.workshop as it was); then the target is cleared on the
// InGame HUD (and a few others) or when the entity is gone. The UI frame's HUD dispatcher draws 25 and 27 with the
// crafting builder for play.workshop when play.target and play.workshop are set, else it goes back to the InGame HUD.
//
//   mid  ui/EntityScreenMerge   the update's merge point (player_ui+0x5f2, 0x2b8a22): rsi = the play data. For the local
//                               player's play data (play.entity = kiln.client's local player) the request at the head is
//                               asked here: play.workshop = 0 (a stale workshop is never paired with the new target),
//                               play.target = the entity, then the setter(play, screen); the rest of the update reads
//                               the entity's workshop itself. In a later update of that play data, after a UI frame,
//                               the request is looked at: OPENED when screen, target and a workshop are there. The hook
//                               reads rsi and changes no register.
//   call ui/EntityScreenSetter  the game's HUD screen setter (0x1221d00): void(play, HudScreenType), a leaf that writes
//                               only the current and return screen bytes; called under a structured-exception guard.
//   tick kiln.ui's UI tick      after the game's UI frame: installs the hook (first use only schedules it), counts the
//                               bounded waits, and delivers every end once, outside the game's update and drawing.
//
// No game pointer is kept: a request remembers the play data's address only to recognize the same play data in a later
// update (compared, never read), and only within the client session it was asked in.
//
// Fail safe: a server, a client build this was not measured on (the SHA below, the sigdb qualification of
// ui.entity_screens), a feature, symbol or constant that did not resolve (or a constant that is not the measured value),
// or a refused hook leave it off (status says why, the row ui.entity_screens is reported off, request answers
// UNAVAILABLE, requests queued before a refused install end UNAVAILABLE). A fault of the setter or a write turns it off
// for the session: every request ends FAILED, the game's update goes on, Kiln never calls or writes again.
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <deque>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "ui_values_internal.h"

namespace kiln::uivalues {
namespace entscreens {

constexpr const char* kRow = "ui.entity_screens";
// The client build the open path (the merge point, the setter, the play data's fields, the dispatcher's needs) was
// measured on: client 26430625. Matching signatures alone do not qualify another build, whatever the pattern policy.
constexpr const char* kMeasuredClient = "5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77";
constexpr const char* kMergeLabel = "ui.entity_screens/PlayerUiMerge";
// keen::HudScreenType values (client 26430625; ui_entity_screens_sigdb_test.py decodes 25 and 27 from the HUD
// dispatcher's switch and 51 from PlayStateUi's check): no HUD screen yet, NoUi (PlayStateUi draws nothing), the two
// crafting screens.
constexpr uint8_t kHudNone = 0, kHudNoUi = 51, kHudStationCrafting = 25, kHudNpcCrafting = 27;
// The play data's fields, as sigdb captures them; another value refuses (a wrong but readable field cannot be told
// apart at run time).
struct Measured {
    const char* name;
    int64_t value;
};
constexpr Measured kFields[] = {{"ui/entity_screens.target", 0x2c50},
                                {"ui/entity_screens.workshop", 0x2e48},
                                {"ui/entity_screens.hud", 0x1cd8},
                                {"ui/entity_screens.entity", 0x18}};

struct Layout {
    int64_t target = 0, workshop = 0, hud = 0, entity = 0;
    uintptr_t merge = 0, setter = 0;
};
Layout g_layout;  // written before the hook is published (ensure, then install_on_tick)

struct Request {
    uint64_t id = 0;
    KilnOwner owner = 0;
    KilnUiEntityScreenDoneFn done = nullptr;
    void* user = nullptr;
    uint32_t target = 0, kind = 0;
    uint8_t hud = 0;           // the game's screen for kind
    uint64_t session = 0;      // kiln.client's client session when it was requested
    bool asked = false;        // the game was asked (the head only)
    uintptr_t play = 0;        // the play data it was asked in: an identity, never read outside that play's update
    uint32_t frames = 0;       // UI frames since it became the head, or since it was asked
    uint32_t wait_why = KILN_UI_ENTITY_SCREEN_WHY_NO_UPDATE;  // why it was not asked yet (the last reason seen)
};
struct Ended {
    KilnOwner owner = 0;
    KilnUiEntityScreenDoneFn done = nullptr;
    void* user = nullptr;
    KilnUiEntityScreenResult result{};
};
struct State {
    std::mutex mu;  // everything below; never held while game code or a done callback runs
    std::deque<Request> queue;  // the head (front) is asked or next to ask; the others wait in order
    std::vector<Ended> ended;   // delivered at the next UI tick
    uint64_t next_id = 0;
    int ready = 0;  // 0: not decided (or only "not yet"), 1: on, -1: off for the session (reason)
    std::string reason;
};
State* g = new State;  // never destroyed: the game's update may run while the process ends

std::mutex g_install_mu;           // the hook goes in once
bool g_tick = false;               // subscribed to kiln.ui's UI tick (g_install_mu)
bool g_install_requested = false;  // first use schedules the install for the next post-frame UI tick (g_install_mu)
std::atomic<bool> g_on{false};     // the hook is in and asks (published with ready under g->mu)
thread_local bool t_in_merge = false;  // the merge point's handler runs on this thread

uint8_t hud_of(uint32_t kind) {
    return kind == KILN_UI_ENTITY_SCREEN_NPC_CRAFTING       ? kHudNpcCrafting
           : kind == KILN_UI_ENTITY_SCREEN_STATION_CRAFTING ? kHudStationCrafting
                                                            : 0;
}

const char* why_text(uint32_t why) {
    switch (why) {
        case KILN_UI_ENTITY_SCREEN_WHY_NOT_IN_WORLD: return "no local player in a game world: open it while playing";
        case KILN_UI_ENTITY_SCREEN_WHY_WORLD_CHANGED: return "the game's world changed before the screen showed";
        case KILN_UI_ENTITY_SCREEN_WHY_HUD_HIDDEN:
            return "the game showed no HUD to open the screen in (loading, or its UI hidden) for the whole wait";
        case KILN_UI_ENTITY_SCREEN_WHY_NO_UPDATE:
            return "the local player's HUD did not update during the wait (the game loading or not running its world)";
        case KILN_UI_ENTITY_SCREEN_WHY_TARGET_GONE:
            return "the entity is not in this client's world (gone, or never there): the game cleared the screen's target";
        case KILN_UI_ENTITY_SCREEN_WHY_NO_WORKSHOP:
            return "the entity has no crafting workshop the game can show (not a crafting NPC or station): the game went "
                   "back to its HUD";
        case KILN_UI_ENTITY_SCREEN_WHY_REPLACED:
            return "another screen or entity took the HUD before the screen showed (the player closed it, or another "
                   "interaction)";
        case KILN_UI_ENTITY_SCREEN_WHY_NOT_SEEN:
            return "the game was asked, but no later HUD update came during the wait to see the screen";
        default: return "";
    }
}

void copy_reason(char (&out)[KILN_UI_ENTITY_SCREENS_REASON], std::string_view why) {
    size_t n = std::min(why.size(), sizeof out - 1);
    while (n > 0 && n < why.size() && (static_cast<unsigned char>(why[n]) & 0xC0) == 0x80) --n;  // a whole character
    if (n) std::memcpy(out, why.data(), n);
    out[n] = 0;
}

// The end of `q`, delivered at the next UI tick (lock held).
void end_locked(const Request& q, uint32_t status, uint32_t why, std::string_view text) {
    Ended e;
    e.owner = q.owner;
    e.done = q.done;
    e.user = q.user;
    e.result.size = sizeof e.result;
    e.result.status = status;
    e.result.id = q.id;
    e.result.target = q.target;
    e.result.screen = q.kind;
    e.result.why = status == KILN_UI_ENTITY_SCREEN_NOT_OPENED ? why : KILN_UI_ENTITY_SCREEN_WHY_NONE;
    copy_reason(e.result.reason, status == KILN_UI_ENTITY_SCREEN_NOT_OPENED ? std::string_view(why_text(why)) : text);
    g->ended.push_back(e);
}
void not_opened_locked(const Request& q, uint32_t why) { end_locked(q, KILN_UI_ENTITY_SCREEN_NOT_OPENED, why, ""); }

// Off for the session (lock not held): every request ends with `status` and `why`; kiln.log and the row say so once.
void off(uint32_t status, const std::string& why) {
    bool first = false;
    {
        std::lock_guard lk(g->mu);
        // "off" and the permanent refusal together: a status() on another thread never sees ready 1 with the hook off
        // and schedules the install again
        g_on.store(false, std::memory_order_release);
        first = g->ready >= 0;
        g->ready = -1;
        g->reason = why;
        for (const Request& q : g->queue) end_locked(q, status, KILN_UI_ENTITY_SCREEN_WHY_NONE, why);
        g->queue.clear();
    }
    if (!first) return;
    logf(KILN_LOG_ERROR, "ui.entity_screens: the game's screens about an entity are off for this session: %s", why.c_str());
    if (env().row_off) env().row_off(kRow, why.c_str());
}

// Not available, for good (lock not held): the reason, once in kiln.log, and the row off when asked.
bool refuse(const std::string& why, bool row) {
    {
        std::lock_guard lk(g->mu);
        if (g->ready < 0) return false;
        g->ready = -1;
        g->reason = why;
    }
    logf(KILN_LOG_WARN, "ui.entity_screens: the game's screens about an entity are not available to mods: %s",
         why.c_str());
    if (row && env().row_off) env().row_off(kRow, why.c_str());
    return false;
}

// What the game shows now for the asked request `h` (NONE: its screen, its target and a workshop).
uint32_t look(const Request& h, uint8_t hud, uint32_t target, uint32_t workshop) {
    if (target == h.target && hud == h.hud && workshop != 0) return KILN_UI_ENTITY_SCREEN_WHY_NONE;
    if (target == 0) return KILN_UI_ENTITY_SCREEN_WHY_TARGET_GONE;  // the game's update cleared it: the entity is gone
    if (target != h.target) return KILN_UI_ENTITY_SCREEN_WHY_REPLACED;
    if (workshop == 0) return KILN_UI_ENTITY_SCREEN_WHY_NO_WORKSHOP;  // its update found no crafting interaction
    return KILN_UI_ENTITY_SCREEN_WHY_REPLACED;  // the screen was closed or replaced before the look
}

// ---- the game's player-UI update (the client's main thread) ----

void merge(uintptr_t play) {
    {
        std::lock_guard lk(g->mu);
        if (g->queue.empty()) return;
    }
    ClientNow c{};
    if (!env().client || !env().client(&c) || !c.local_player) return;
    const Layout& l = g_layout;
    uint32_t entity = 0, target = 0, workshop = 0;
    uint8_t hud = 0;
    // play.entity is the update's own entity (written later in this update, so the last update's here; 0 before its
    // first): only the local player's play data is asked
    if (!game_read(play + l.entity, &entity) || entity != c.local_player) return;
    if (!game_read(play + l.hud, &hud) || !game_read(play + l.target, &target) ||
        !game_read(play + l.workshop, &workshop))
        return;
    uint64_t id = 0;
    uint32_t want = 0;
    uint8_t screen = 0;
    {
        std::lock_guard lk(g->mu);
        if (g->ready < 0 || g->queue.empty()) return;
        Request& h = g->queue.front();
        if (h.session != c.session) {
            not_opened_locked(h, KILN_UI_ENTITY_SCREEN_WHY_WORLD_CHANGED);
            g->queue.pop_front();
            return;
        }
        if (h.asked) {
            if (h.play != play || h.frames == 0) return;  // another play data, or no UI frame since it was asked
            const uint32_t why = look(h, hud, target, workshop);
            if (why == KILN_UI_ENTITY_SCREEN_WHY_NONE)
                end_locked(h, KILN_UI_ENTITY_SCREEN_OPENED, why, "");
            else
                not_opened_locked(h, why);
            g->queue.pop_front();
            return;
        }
        if (hud == kHudNone || hud == kHudNoUi) {  // no HUD to open it in: it waits (bounded)
            h.wait_why = KILN_UI_ENTITY_SCREEN_WHY_HUD_HIDDEN;
            return;
        }
        id = h.id;
        want = h.target;
        screen = h.hud;
    }
    // The game's own interaction path: the old workshop cleared before the target is bound (a target without a crafting
    // interaction must not pair with the last station's workshop), then the screen selected. The rest of this update reads
    // the new target's workshop. Outside the state lock: game code runs.
    const uint32_t zero = 0;
    if (!env().write || !env().write(play + l.workshop, &zero, sizeof zero) ||
        !env().write(play + l.target, &want, sizeof want)) {
        off(KILN_UI_ENTITY_SCREEN_FAILED, "writing the game's player-UI data faulted inside Kiln's call");
        return;
    }
    if (!env().call_screen_setter || !env().call_screen_setter(l.setter, play, screen)) {
        off(KILN_UI_ENTITY_SCREEN_FAILED, "the game's HUD screen setter faulted inside Kiln's call");
        return;
    }
    std::lock_guard lk(g->mu);
    if (g->queue.empty() || g->queue.front().id != id || g->queue.front().asked) return;  // cancelled or revoked meanwhile
    Request& h = g->queue.front();
    h.asked = true;
    h.play = play;
    h.frames = 0;
}

void KILN_CALL on_merge(KilnRegisters* r, void*) {
    if (t_in_merge) return;  // a nested update on this thread (inside Kiln's call): the outer one asks
    struct InMerge {
        bool before = t_in_merge;
        InMerge() { t_in_merge = true; }
        ~InMerge() { t_in_merge = before; }
    } in_merge;
    if (!g_on.load(std::memory_order_acquire)) return;
    try {
        merge(r->rsi);
    } catch (...) {
        // The production guards catch SEH; a C++ exception from a guard wrapper is contained the same way, the flag
        // restored, before the game's update goes on.
        off(KILN_UI_ENTITY_SCREEN_FAILED, "Kiln's call of the game's HUD screen setter faulted (an exception)");
    }
}

void install_on_tick();

// kiln.ui's UI tick, after the game's UI frame: the install, the bounded waits, every end once outside the game's code.
void on_tick(uint64_t, void*) {
    install_on_tick();
    std::vector<Ended> out;
    {
        std::lock_guard lk(g->mu);
        if (g->ready >= 0 && !g->queue.empty()) {
            Request& h = g->queue.front();
            ClientNow c{};
            // client_session counts world starts, not stops: returning to the menu keeps that counter but loses the
            // local player. A request made in a world must end WORLD_CHANGED on either edge, not wait for a timeout.
            if (env().client && env().client(&c) && (!c.local_player || c.session != h.session)) {
                not_opened_locked(h, KILN_UI_ENTITY_SCREEN_WHY_WORLD_CHANGED);
                g->queue.pop_front();
            } else if (++h.frames >= KILN_UI_ENTITY_SCREENS_FRAMES) {
                not_opened_locked(h, h.asked ? KILN_UI_ENTITY_SCREEN_WHY_NOT_SEEN : h.wait_why);
                g->queue.pop_front();
            }
        }
        if (g->ended.empty()) return;
        out.swap(g->ended);
    }
    for (const Ended& e : out) {
        if (env().owner_alive && !env().owner_alive(e.owner)) continue;  // revoked since: no call
        if (env().call_entity_screen_done && env().call_entity_screen_done(e.done, &e.result, e.user)) continue;
        const std::string mod = env().owner_name ? env().owner_name(e.owner) : std::string("?");
        logf(KILN_LOG_WARN, "ui.entity_screens: the done callback of %s faulted (request %llu, status %u)", mod.c_str(),
             static_cast<unsigned long long>(e.result.id), e.result.status);
    }
}

// ---- the hook, once, on a post-frame UI tick ----

// True when requests can queue (the hook in or scheduled); else *why says why not. Any thread: no patching here.
bool ensure(std::string* why) {
    if (g_on.load(std::memory_order_acquire)) return true;
    std::lock_guard ik(g_install_mu);
    {
        std::lock_guard lk(g->mu);
        if (g->ready < 0) return *why = g->reason, false;
        if (g->ready > 0 && g_on.load(std::memory_order_acquire)) return true;
    }
    if (g_install_requested) return true;
    if (!env().client_side || !env().client_side())
        return *why = "a dedicated server has no game UI", refuse(*why, false);
    if (!env().image_is || !env().image_is(kMeasuredClient))
        return *why = "the game's screens about an entity are measured on client build 26430625 only; this game is "
                      "another build",
               refuse(*why, true);
    // kiln.caps' row (the client gate may hold it): not a verdict for the session
    if (!env().row_available || !env().row_available(kRow))
        return *why = "kiln.caps shows ui.entity_screens unavailable (its sigdb feature, or the client gate holds it)",
               false;
    if (!env().feature_open || !env().feature_open(kRow))
        return *why = "the sigdb feature ui.entity_screens did not resolve on this game build", refuse(*why, true);
    Layout l;
    for (const auto& [name, out] : {std::pair<const char*, uintptr_t*>{"ui/EntityScreenMerge", &l.merge},
                                    {"ui/EntityScreenSetter", &l.setter}})
        if (!sig_symbol(name, out)) return *why = std::string(name) + " did not resolve", refuse(*why, true);
    int64_t* fields[] = {&l.target, &l.workshop, &l.hud, &l.entity};
    for (size_t i = 0; i < std::size(kFields); ++i) {
        if (!sig_constant(kFields[i].name, fields[i]))
            return *why = std::string(kFields[i].name) + " did not resolve", refuse(*why, true);
        if (*fields[i] != kFields[i].value) {
            char text[160];
            std::snprintf(text, sizeof text, "%s is %#llx, not the measured %#llx", kFields[i].name,
                          static_cast<unsigned long long>(*fields[i]), static_cast<unsigned long long>(kFields[i].value));
            return *why = text, refuse(*why, true);
        }
    }
    // kiln.ui publishes kiln.ui after the core started: not there yet is no verdict
    if (!g_tick) {
        if (!env().subscribe_ui_tick || !env().subscribe_ui_tick(&on_tick, nullptr))
            return *why = "kiln.ui's UI tick is not there (yet): the game's UI integration is off or not started", false;
        g_tick = true;
    }
    g_layout = l;  // everything the handler reads, before the hook can call it
    g_install_requested = true;
    return true;
}

void install_on_tick() {
    std::lock_guard ik(g_install_mu);
    if (!g_install_requested) return;
    g_install_requested = false;
    {
        std::lock_guard lk(g->mu);
        if (g->ready < 0) return;
    }
    // A first hook goes in on a tick or load thread (kiln_hooks.h): the game's player-UI update runs on this (the main)
    // thread, in the client world's step, never while this post-frame tick runs.
    try {
        if (!env().hook_mid || env().hook_mid(g_layout.merge, kMergeLabel, &on_merge) != KILN_OK) {
            off(KILN_UI_ENTITY_SCREEN_UNAVAILABLE,
                "kiln.hooks refused the hook inside the game's player-UI update (kiln.log says why)");
            return;
        }
    } catch (...) {
        off(KILN_UI_ENTITY_SCREEN_UNAVAILABLE, "installing the hook in the game's player-UI update threw an exception");
        return;
    }
    {
        std::lock_guard lk(g->mu);
        if (g->ready < 0) return;
        g->ready = 1;
        g->reason.clear();
        g_on.store(true, std::memory_order_release);
    }
    logf(KILN_LOG_INFO, "ui.entity_screens: kiln-core hooks the game's player-UI update (opens an NPC's or a station's "
                        "crafting screen for the local player on a mod's request, one at a time)");
}

// ---- the table ----

KilnResult KILN_CALL status(KilnUiEntityScreenStatus* out) {
    if (!out || out->size < sizeof(KilnUiEntityScreenStatus)) return KILN_ERR_INVALID_ARGUMENT;
    try {
        std::string why;
        const bool on = ensure(&why);
        std::lock_guard lk(g->mu);
        out->available = on && g->ready >= 0 ? 1 : 0;  // a scheduled install takes requests too
        out->screens = out->available ? (1u << KILN_UI_ENTITY_SCREEN_NPC_CRAFTING) |
                                            (1u << KILN_UI_ENTITY_SCREEN_STATION_CRAFTING)
                                      : 0;
        out->pending = static_cast<uint32_t>(g->queue.size());
        copy_reason(out->reason, out->available ? std::string_view() : std::string_view(why.empty() ? g->reason : why));
        return KILN_OK;
    } catch (...) {
        return KILN_ERR_INTERNAL;
    }
}

KilnResult KILN_CALL request(KilnOwner owner, KilnEntity target, uint32_t screen, KilnUiEntityScreenDoneFn done,
                             void* user, uint64_t* id) {
    if (!id) return KILN_ERR_INVALID_ARGUMENT;
    *id = 0;
    if (!owner || !target || !screen || !done) return KILN_ERR_INVALID_ARGUMENT;
    try {
        if (!env().client_side || !env().client_side()) return KILN_ERR_UNAVAILABLE;
        if (!env().owner_alive || !env().owner_alive(owner)) return KILN_ERR_REVOKED;
        std::string why;
        if (!ensure(&why)) return KILN_ERR_UNAVAILABLE;
        const uint8_t hud = hud_of(screen);
        if (!hud) return KILN_ERR_UNAVAILABLE;  // a kind this build does not open (status().screens)
        ClientNow c{};
        const bool in_world = env().client && env().client(&c) && c.local_player != 0;
        std::lock_guard lk(g->mu);
        if (g->ready < 0) return KILN_ERR_UNAVAILABLE;  // off meanwhile; a scheduled install still takes requests
        if (g->queue.size() >= KILN_UI_ENTITY_SCREENS_WAITING) return KILN_ERR_BUFFER_TOO_SMALL;
        // under the lock: an owner retired after this check has its request removed by entity_screens_owner_retired
        if (!env().owner_alive(owner)) return KILN_ERR_REVOKED;
        Request q;
        q.id = ++g->next_id;
        q.owner = owner;
        q.done = done;
        q.user = user;
        q.target = target;
        q.kind = screen;
        q.hud = hud;
        q.session = c.session;
        if (in_world)
            g->queue.push_back(q);
        else
            not_opened_locked(q, KILN_UI_ENTITY_SCREEN_WHY_NOT_IN_WORLD);  // ends at the next UI tick, never asked
        *id = q.id;
        return KILN_OK;
    } catch (...) {
        return KILN_ERR_INTERNAL;
    }
}

KilnResult KILN_CALL cancel(KilnOwner owner, uint64_t id) {
    if (!owner || !id) return KILN_ERR_INVALID_ARGUMENT;
    try {
        std::lock_guard lk(g->mu);
        for (auto it = g->queue.begin(); it != g->queue.end(); ++it) {
            if (it->id != id) continue;
            if (it->owner != owner) return KILN_ERR_NOT_FOUND;
            // an asked request is not taken back: the game's screen stays as the game has it
            end_locked(*it, KILN_UI_ENTITY_SCREEN_CANCELLED, KILN_UI_ENTITY_SCREEN_WHY_NONE, "the mod cancelled the request");
            g->queue.erase(it);
            return KILN_OK;
        }
        return KILN_ERR_NOT_FOUND;
    } catch (...) {
        return KILN_ERR_INTERNAL;
    }
}

const KilnUiEntityScreensApi g_api = {{sizeof(KilnUiEntityScreensApi), KILN_UI_ENTITY_SCREENS_VERSION}, &status,
                                      &request, &cancel};

}  // namespace entscreens

const KilnUiEntityScreensApi* entity_screens_table() { return &entscreens::g_api; }

void entity_screens_boot() {
    if (!env().client_side || !env().client_side()) return;
    if (env().image_is && env().image_is(entscreens::kMeasuredClient)) return;
    entscreens::refuse(
        "the game's screens about an entity are measured on client build 26430625 only; this game is another build", true);
}

void entity_screens_owner_retired(KilnOwner owner) {
    std::lock_guard lk(entscreens::g->mu);
    auto& s = *entscreens::g;
    std::erase_if(s.queue, [owner](const entscreens::Request& q) { return q.owner == owner; });
    std::erase_if(s.ended, [owner](const entscreens::Ended& e) { return e.owner == owner; });
}

void entity_screens_reset_for_tests() {
    std::lock_guard ik(entscreens::g_install_mu);
    delete entscreens::g;
    entscreens::g = new entscreens::State;
    entscreens::g_tick = false;
    entscreens::g_install_requested = false;
    entscreens::g_on.store(false);
    entscreens::g_layout = entscreens::Layout{};
    entscreens::t_in_merge = false;
}

}  // namespace kiln::uivalues
