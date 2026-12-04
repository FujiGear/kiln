// SPDX-License-Identifier: MIT
// gate: binder gameplay (kiln.gameplay.protect, from 31.33: the game's player inputs read for event:Gameplay; a refusal is an event:Gameplay write, a zone's denial counts for its owner)
// kiln.gameplay.protect (mod API 0.2.30): host kinds, zone kinds, protected objects, and the player actions that need no
// interaction (item moves, sort, area deposit, storage upgrade, Flame Altar actions), read in Pre from PlayerInput against
// ServerConsumedPlayerInput like the discards and refused by writing the new version into the consumed field. Since
// 0.2.0-dev.32.18 the same checks also judge Kiln.Players' held copy of such an action (held_input / held_decide,
// "held client actions" below), whose verdict Kiln.Players answers to kiln.playerstate.
// Contract: native/core/abi/services/kiln_gameplay_protect.h; logic: protect_core.h, held_layout.h; evidence:
// docs/re/admin-protect.md, docs/re/player-state.md ("How a client's input gets there").
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <initializer_list>
#include <mutex>
#include <string>
#include <vector>

#include "held_layout.h"
#include "internal.h"
#include "protect_core.h"
#include "services/kiln_items.h"
#include "services/kiln_players.h"
#include "services/kiln_spawn.h"
#include "services/kiln_types.h"

namespace kg {
namespace {
using namespace kg::protect;

InputLayout g_l;
bool g_transfer = false, g_ops = false, g_altar = false, g_kinds = false;
std::string g_reason;
const KilnPlayersApi* g_players = nullptr;
const KilnSpawnApi* g_spawn = nullptr;

// The game's area deposit (a Quick Stack Station: AreaDeposit S 0x1b2a70 calls the quick stack once per chest) moves a
// player's items into chests without any input action of its own. kiln.items hooks that quick stack; a native handler
// there (registered only while an object or a zone denies Transfer) refuses a deposit into a protected container.
const KilnItemsApi* g_items = nullptr;
bool g_items_looked = false, g_items_refused = false;
uint64_t g_items_handle = 0;
std::atomic<uint64_t> g_items_step{0};            // the step the handler compares overrides with
std::atomic<uint64_t> g_override_step[17] = {};   // a TRANSFER handler allowed this player's refused action in this step
std::atomic<uint64_t> g_items_refusals{0}, g_items_logged{0};

struct Hashes {
    uint32_t player_input, scpi, inventory, inventory_setup, owner, base_id, npc_common, npc_setup, npc_dialog, animal,
        wildlife, factory, crafting, attachment, comfort, teleport_zone, teleport_conn, spawn_point, toggle, path_grid,
        offer, offer_runtime;
};
Hashes C;

struct Counters {
    uint64_t transfers = 0, transfers_canceled = 0, ops = 0, ops_canceled = 0, altar = 0, altar_canceled = 0;
    std::atomic<uint64_t> object_denied{0};
};
Counters N;

// ---- objects: master copy (tick thread) and the snapshot the building hook reads ----
std::vector<Object> g_objs;
uint32_t g_next_object = 1;
std::atomic<const ObjectSet*> g_set{nullptr};
std::vector<const ObjectSet*> g_retired;  // tick thread; freed in Post (no worker reads one between steps)
std::mutex g_set_mu;                      // status (any thread) reads the current set under it; Post frees under it
std::vector<PlayerBits> g_last_players;
bool g_dirty = true;

void publish() {
    auto* s = new ObjectSet;
    for (auto& o : g_objs) {
        o.allowed_mask = mask_for(o, g_last_players);
        if (!o.active) continue;
        s->objects.push_back(o);
        s->deny_union |= o.deny;
    }
    if (const ObjectSet* old = g_set.exchange(s, std::memory_order_acq_rel)) g_retired.push_back(old);
    g_dirty = false;
}

void refresh_players() {
    std::vector<PlayerBits> now;
    if (g_players) {
        KilnPlayer buf[64];
        uint32_t n = 0;
        const KilnResult rc = g_players->list(0, buf, 64, &n);
        if (rc == KILN_OK || rc == KILN_ERR_BUFFER_TOO_SMALL)
            for (uint32_t i = 0; i < std::min<uint32_t>(n, 64); ++i) now.push_back({buf[i].entity, buf[i].steam_id, buf[i].is_admin != 0});
    }
    bool same = now.size() == g_last_players.size();
    for (size_t i = 0; same && i < now.size(); ++i)
        same = now[i].entity == g_last_players[i].entity && now[i].steam == g_last_players[i].steam && now[i].admin == g_last_players[i].admin;
    if (!same) {
        g_last_players = std::move(now);
        g_dirty = true;
    }
}

bool entity_template(KilnEntity e, uint8_t* guid, bool* exists) {
    *exists = false;
    if (!g_spawn) return false;
    KilnEntitySnapshot snap{};
    snap.size = sizeof snap;
    if (g_spawn->entity_info(e, &snap) != KILN_OK) return false;
    *exists = true;
    if (!snap.has_template) return false;
    std::memcpy(guid, &snap.template_guid, 16);
    return true;
}

KilnEntity parent_of(KilnEntity e) {
    if (!g_spawn) return 0;
    KilnEntitySnapshot snap{};
    snap.size = sizeof snap;
    return g_spawn->entity_info(e, &snap) == KILN_OK ? snap.parent : 0;
}

// Every 25 steps: a protected entity that is gone (or whose id now holds another template) makes its object inactive.
void check_alive() {
    if (!g_spawn) return;
    bool changed = false;
    for (auto& o : g_objs) {
        if (!o.active) continue;
        uint8_t guid[16];
        bool exists = false;
        const bool tpl = entity_template(o.entity, guid, &exists);
        if (!exists || (o.have_template && tpl && std::memcmp(guid, o.template_guid, 16) != 0)) {
            o.active = false;
            changed = true;
            KG_I("protected object %u '%s' (entity %u) is inactive: the entity %s", o.id, o.name.c_str(), o.entity,
                 exists ? "now holds another template" : "is gone");
        }
    }
    if (changed) g_dirty = true;
}

void note_override(KilnEntity player) {
    if (player >= 1 && player <= 16) g_override_step[player].store(g_step, std::memory_order_relaxed);
}

// kiln.items' transfer handler: the game's quick stack or move all, inside the game's call on its worker thread. Only
// what no input action covers reaches this point unjudged (a player's own quick stack and move all are the transfer
// action's flags, judged in Pre); a kiln.items move by a mod (BY_MOD) is the mod's business, and a call with no player
// on either side (a station's own inventory) has nobody to judge. Objects first, then zones (as a container: the
// handler cannot read components).
void KILN_CALL on_items_transfer(const KilnItemsTransferEvent* e, const KilnItemsTransferHost* host, void*) {
    if (!e || !host || !host->cancel) return;
    const KilnEntity p = e->player;
    const bool overridden = p >= 1 && p <= 16 &&
                            g_override_step[p].load(std::memory_order_relaxed) == g_items_step.load(std::memory_order_relaxed);
    const auto object = [](uint32_t player, uint32_t side) { return object_check(player, side, KILN_GAMEPLAY_DENY_TRANSFER) != 0; };
    const auto zone = [](uint32_t player, uint32_t side) {
        KilnVec3 pos{};
        const uint32_t z = entity_position(side, &pos)
                               ? zone_check(player, pos.x, pos.y, pos.z, KILN_GAMEPLAY_DENY_TRANSFER, KILN_GAMEPLAY_KIND_CONTAINER)
                               : 0;
        if (z) gate_zone_denied(z);  // the Gate counts the zone's denial for its owner (a zone's answer refuses here)
        return z != 0;
    };
    if (area_deposit_refused(e->from, e->to, p, (e->flags & KILN_TRANSFER_BY_MOD) != 0, overridden, object, zone)) {
        host->cancel(e->ctx);
        g_items_refusals.fetch_add(1, std::memory_order_relaxed);
    }
}

// Pre: the handler is in while something denies Transfer, and out otherwise.
void items_handler_pre(bool want) {
    g_items_step.store(g_step, std::memory_order_relaxed);
    if (const uint64_t n = g_items_refusals.load(std::memory_order_relaxed); n != g_items_logged.load(std::memory_order_relaxed)) {
        KG_I("protect: %llu quick stack(s) or move all(s) into or out of a protected container refused so far (area deposit)",
             static_cast<unsigned long long>(n));
        g_items_logged.store(n, std::memory_order_relaxed);
    }
    if (want == (g_items_handle != 0) || g_items_refused) return;
    if (!g_items_looked) {
        g_items_looked = true;
        const auto* it = static_cast<const KilnItemsApi*>(g_api->service(KilnStr{KILN_ITEMS_SERVICE, sizeof(KILN_ITEMS_SERVICE) - 1}, 3));
        if (it && it->header.size >= offsetof(KilnItemsApi, transfer_end) + sizeof(void*) && it->transfer_listen && it->transfer_end)
            g_items = it;
    }
    if (!g_items) {
        g_items_refused = true;
        KG_W("protect: kiln.items (v3) is not here: the game's area deposit into a protected container is not refused");
        return;
    }
    if (want) {
        const KilnResult rc = g_items->transfer_listen(g_owner, &on_items_transfer, nullptr, &g_items_handle);
        if (rc != KILN_OK) {
            g_items_handle = 0;
            g_items_refused = true;
            KG_W("protect: kiln.items refused the transfer handler (%d; items.transfer off?): the game's area deposit into a "
                 "protected container is not refused", rc);
        } else {
            KG_I("protect: kiln.items' quick stack / move all handler is in (an object or a zone denies Transfer)");
        }
    } else {
        g_items->transfer_end(g_items_handle);  // outside the step: no handler call is running
        g_items_handle = 0;
        KG_I("protect: kiln.items' quick stack / move all handler is out (nothing denies Transfer)");
    }
}

// ---- reading the world (tick thread) ----
bool has(KilnEntity e, uint32_t hash) { return component(e, hash, nullptr) != nullptr; }

KindFacts facts(KilnEntity e) {
    KindFacts f;
    f.player = has(e, C.player_input);
    f.altar = has(e, C.base_id);
    f.npc = has(e, C.npc_common) || has(e, C.npc_setup) || has(e, C.npc_dialog);
    f.creature = has(e, C.animal) || has(e, C.wildlife);
    f.station = has(e, C.factory) || has(e, C.crafting);
    f.attachment = has(e, C.attachment);
    uint32_t n = 0;
    if (const auto* cp = static_cast<const uint8_t*>(component(e, C.comfort, &n)); cp && n >= 8) {
        f.comfort = true;
        f.comfort_category = cp[4];  // ComfortProvider.category (reflection: +4)
    }
    f.portal = has(e, C.teleport_zone) || has(e, C.teleport_conn);
    f.spawn_point = has(e, C.spawn_point);
    f.toggle = has(e, C.toggle);
    f.path_grid = has(e, C.path_grid);
    if (const auto* is = static_cast<const uint8_t*>(component(e, C.inventory_setup, &n)); is && n >= 81) {
        f.inventory = true;
        f.inventory_flags = is[80];  // InventorySetup.inventoryFlags (reflection: +80)
    }
    f.offer = has(e, C.offer) || has(e, C.offer_runtime);
    return f;
}

// The owner of an 8-slot inventory entity: the game's own OwnerRelationship chain (S 0x941a60 walks it to the top),
// stopped at the first entity that has an InventorySetup. An inventory with no OwnerRelationship is its own owner, as
// for the game (an owner of 0 would match no protected object).
KilnEntity owner_of(KilnEntity inv) {
    KilnEntity e = inv;
    for (int hop = 0; hop < 8 && e; ++hop) {
        if (hop > 0 && has(e, C.inventory_setup)) return e;
        uint32_t n = 0;
        const auto* o = static_cast<const uint8_t*>(component(e, C.owner, &n));
        if (!o || n < 4) return e;  // the top of the chain: the game's walk (S 0x941a60) ends here too, at hop 0 as well
        KilnEntity next = 0;
        std::memcpy(&next, o, 4);
        if (!next || next == e) return e;
        e = next;
    }
    return e;
}

bool links_of(KilnEntity owner, uint32_t (&links)[16]) {
    std::memset(links, 0, sizeof links);
    uint32_t n = 0;
    const auto* is = static_cast<const uint8_t*>(component(owner, C.inventory_setup, &n));
    if (!is || n < 64) return false;
    std::memcpy(links, is, 64);  // InventorySetup.linksEntities: StaticArray<EntityId, 16> at +0
    return true;
}

uint32_t slot_of(KilnEntity owner, SlotId s) {
    if (!owner || s.none()) return kNoSlot;
    uint32_t links[16];
    return links_of(owner, links) ? slot_number(links, s) : kNoSlot;
}

void stack_at(SlotId s, uint32_t* item, uint32_t* count) {
    *item = *count = 0;
    if (s.none() || s.index > 7) return;
    uint32_t n = 0;
    const auto* inv = static_cast<const uint8_t*>(component(s.entity, C.inventory, &n));
    if (!inv || n < (s.index + 1u) * 12u) return;  // 8 x ItemStack {item, count, item entity}
    std::memcpy(item, inv + s.index * 12, 4);
    std::memcpy(count, inv + s.index * 12 + 4, 4);
}

const ObjectSet* objects() { return g_set.load(std::memory_order_acquire); }

void fill(KilnGameplayEvent* ev, uint32_t kind) {
    std::memset(ev, 0, sizeof *ev);
    ev->size = sizeof *ev;
    ev->kind = kind;
    ev->flags = KILN_GAMEPLAY_F_CANCELABLE;
    ev->step = g_step;
    ev->phase = KILN_GAMEPLAY_PHASE_PRE;
}

// Objects first, then zones (the order of every cancelable event with a host).
void deny_checks(KilnGameplayEvent* ev, KilnEntity player, KilnEntity host, uint32_t action, uint32_t slot, uint32_t kind) {
    if (const uint32_t o = object_check(player, host, action, slot)) {
        ev->object = o;
        ev->flags |= KILN_GAMEPLAY_F_DENIED | KILN_GAMEPLAY_F_CANCELED;
        return;
    }
    const uint32_t z = zone_check(player, ev->position.x, ev->position.y, ev->position.z, action, kind);
    if (z) {
        ev->zone = z;
        ev->flags |= KILN_GAMEPLAY_F_DENIED | KILN_GAMEPLAY_F_CANCELED;
        gate_zone_denied(z);
    }
}

bool wanted(uint32_t kind, uint32_t deny) {
    const ObjectSet* s = objects();
    return has_subscribers(kind) || zones_any(deny) || (s && (s->deny_union & deny));
}

// One item move (version v of the transfer action in `pi`, PlayerInput's bytes or a held copy at their offsets): true
// when it is refused. Logs and counts; the caller marks it consumed (the Pre scan) or answers it (held_decide).
bool transfer_judge(KilnEntity player, const uint8_t* pi, uint32_t v) {
    const Transfer t = read_transfer(pi, g_l, v);
    // the game's own order: the flags first (quick stack, to the action bar / backpack run whatever the type is)
    const TransferPath path = transfer_path(t.type, t.flags);
    if (path == TransferPath::None) return false;  // the game moves nothing
    const KilnEntity slot_from = owner_of(t.from.entity), slot_to = owner_of(t.to.entity);
    Side sides[4];
    const uint32_t nsides = transfer_sides(path, t.source, slot_from, t.target, slot_to, sides);
    // Objects, then zones, side by side (sources first); the first refusal wins.
    auto deny_sides = [&](KilnGameplayEvent* ev) {
        for (uint32_t i = 0; i < nsides && !(ev->flags & KILN_GAMEPLAY_F_DENIED); ++i) {
            const KilnEntity c = sides[i].entity;
            KilnGameplayEvent probe = *ev;
            entity_position(c, &probe.position);
            deny_checks(&probe, player, c, KILN_GAMEPLAY_DENY_TRANSFER, slot_of(c, sides[i].source ? t.from : t.to),
                        g_kinds ? classify(facts(c)) : 0);
            ev->flags = probe.flags;
            ev->zone = probe.zone;
            ev->object = probe.object;
        }
    };
    if (path == TransferPath::Destroy) {
        // A Destroy of the player's own stack is a discard (ItemTossEvent, discard_pre). A Destroy of another
        // inventory's stack takes its items out for good: refused like a move out of it (objects, then zones), with no
        // event of its own; the refusal also keeps its DISCARD event from being posted (discard_pre, held_decide).
        if (!nsides) return false;
        KilnGameplayEvent ev;
        fill(&ev, KILN_GAMEPLAY_TRANSFER);
        deny_sides(&ev);
        if (!(ev.flags & KILN_GAMEPLAY_F_DENIED)) return false;
        if (ev.object) N.object_denied.fetch_add(1, std::memory_order_relaxed);
        ++N.transfers_canceled;
        ++S.canceled;
        KG_I("destroying a stack of %u by player %u refused%s%s", sides[0].entity, player, ev.object ? " (object)" : "",
             ev.zone ? " (zone)" : "");
        return true;
    }
    KilnGameplayEvent ev;
    fill(&ev, KILN_GAMEPLAY_TRANSFER);
    ev.actor = player;
    const KilnEntity from = t.source ? t.source : slot_from;  // as the event reports them
    const KilnEntity to = t.target ? t.target : slot_to;
    ev.target = from;
    ev.extra = to;
    uint32_t item = 0, count = 0;
    stack_at(t.from, &item, &count);
    ev.id = item;
    ev.op = transfer_how(t.type);
    ev.amount = transfer_count(static_cast<uint8_t>(ev.op), t.amount, count);
    ev.id2 = slot_of(from, t.from);
    const uint32_t to_slot = slot_of(to, t.to);
    ev.result = to_slot == kNoSlot ? -1 : static_cast<int32_t>(to_slot);
    const KilnEntity side = from != player ? from : to;
    entity_position(side, &ev.position);
    ev.host_kind = g_kinds ? classify(facts(side)) : 0;
    ++N.transfers;
    deny_sides(&ev);  // nothing for a move between the player's own inventories (it is still posted)
    const bool denied = (ev.flags & KILN_GAMEPLAY_F_DENIED) != 0;
    if (ev.object) N.object_denied.fetch_add(1, std::memory_order_relaxed);
    if (dispatch(&ev)) {
        ++N.transfers_canceled;
        ++S.canceled;
        KG_I("item move by player %u refused: item %08x x%u from %u (slot %d) to %u (slot %d), flags 0x%02x%s%s", player,
             ev.id, ev.amount, from, static_cast<int>(ev.id2), to, ev.result, t.flags, ev.object ? " (object)" : "",
             ev.zone ? " (zone)" : "");
        return true;
    }
    if (denied) note_override(player);  // a handler allowed what an object or zone refused: kiln.items' check lets it run too
    return false;
}

// ---- the judged versions: the Pre scan and held_decide never judge one version twice ----
// A version the Pre scan judged can still be taken up by kiln.playerstate's hold point right after it (the hold point
// holds what is not consumed) and come back to held_decide in the next Pre; a version held_decide judged can still be
// pending in a later Pre if the game's program leaves it. Each gets the first verdict and no second event. Players 1..16
// (the Pre scan's), the server world's thread.
struct Judged {
    uint32_t version = 0;
    uint64_t step = 0;
    bool set = false, held = false, cancel = false;
};
Judged g_judged[17][kHeldCount];

Judged* judged(KilnEntity e, uint32_t input) { return e >= 1 && e <= 16 && input < kHeldCount ? &g_judged[e][input] : nullptr; }

// Pre: a player who left takes its verdicts along (a player on the entity id later starts with none).
void judged_forget_gone() {
    for (KilnEntity e = 1; e <= 16; ++e) {
        bool any = false;
        for (const Judged& j : g_judged[e]) any |= j.set;
        if (any && !component(e, C.player_input, nullptr))
            for (Judged& j : g_judged[e]) j = Judged{};
    }
}

}  // namespace

void judge_record(KilnEntity e, uint32_t input, uint32_t version, bool cancel, bool held) {
    Judged* j = judged(e, input);
    if (!j) return;
    if (j->set && j->version == version && j->held == held && j->step == g_step) cancel |= j->cancel;  // two passes of one Pre
    *j = Judged{version, g_step, true, held, cancel};
}

// The Pre scan: true when held_decide judged this version already (skip it; a canceled one is consumed again).
bool scan_skip_held(KilnEntity e, uint32_t input, uint32_t version, bool* cancel) {
    const Judged* j = judged(e, input);
    if (!j || !j->set || !j->held || j->version != version) return false;
    *cancel = j->cancel;
    return true;
}

namespace {

// The scan's part for one pending version: skip what held_decide judged, else judge it and mark a refusal consumed.
template <class Judge>
void scan_one(KilnEntity player, uint32_t input, uint8_t* sc, int64_t consumed, uint32_t v, Judge judge) {
    bool cancel = false;
    if (scan_skip_held(player, input, v, &cancel)) {
        if (cancel) consume(sc, consumed, v);
        return;
    }
    cancel = judge();
    if (cancel) consume(sc, consumed, v);
    judge_record(player, input, v, cancel, false);
}

void transfer_pre(KilnEntity player, uint8_t* pi, uint32_t npi, uint8_t* sc, uint32_t nsc) {
    uint32_t v = 0;
    if (!pending(pi, npi, sc, nsc, g_l.tr_version, g_l.tr_consumed, transfer_end(g_l), &v)) return;
    scan_one(player, kHeldTransfer, sc, g_l.tr_consumed, v, [&] { return transfer_judge(player, pi, v); });
}

// One container action: true when it is refused (the caller marks it consumed or answers it).
bool op_judge(KilnEntity player, KilnEntity container, uint32_t op, uint32_t amount) {
    KilnGameplayEvent ev;
    fill(&ev, KILN_GAMEPLAY_CONTAINER_OP);
    ev.actor = player;
    ev.target = container;
    ev.op = op;
    ev.amount = amount;
    entity_position(container, &ev.position);
    ev.host_kind = g_kinds ? classify(facts(container)) : 0;
    ++N.ops;
    if (container != player) deny_checks(&ev, player, container, KILN_GAMEPLAY_DENY_TRANSFER, kNoSlot, ev.host_kind);
    if (ev.object) N.object_denied.fetch_add(1, std::memory_order_relaxed);
    if (!dispatch(&ev)) return false;
    ++N.ops_canceled;
    ++S.canceled;
    KG_I("container action %u by player %u on %u refused%s%s", op, player, container, ev.object ? " (object)" : "",
         ev.zone ? " (zone)" : "");
    return true;
}

// The last byte each container action's fields need (the Pre scan's bound; held_decide checks a held copy covers them).
int64_t sort_end() { return g_l.sort_target + 4; }
int64_t deposit_end() { return std::max(g_l.dep_target + 4, g_l.dep_enable + 1); }
int64_t upgrade_end() { return g_l.up_storage + 4; }
int64_t altar_end() { return std::max(g_l.alt_base + 4, g_l.alt_type + 1); }

bool sort_judge(KilnEntity player, const uint8_t* pi) {
    return op_judge(player, rd<uint32_t>(pi, g_l.sort_target), KILN_GAMEPLAY_CONTAINER_SORT, 0);
}
bool deposit_judge(KilnEntity player, const uint8_t* pi) {
    return op_judge(player, rd<uint32_t>(pi, g_l.dep_target), KILN_GAMEPLAY_CONTAINER_AREA_DEPOSIT, pi[g_l.dep_enable] ? 1u : 0u);
}
bool upgrade_judge(KilnEntity player, const uint8_t* pi) {
    return op_judge(player, rd<uint32_t>(pi, g_l.up_storage), KILN_GAMEPLAY_CONTAINER_UPGRADE, 0);
}

void ops_pre(KilnEntity player, uint8_t* pi, uint32_t npi, uint8_t* sc, uint32_t nsc) {
    uint32_t v = 0;
    if (pending(pi, npi, sc, nsc, g_l.sort_version, g_l.sort_consumed, sort_end(), &v))
        scan_one(player, kHeldSort, sc, g_l.sort_consumed, v, [&] { return sort_judge(player, pi); });
    if (pending(pi, npi, sc, nsc, g_l.dep_version, g_l.dep_consumed, deposit_end(), &v))
        scan_one(player, kHeldDeposit, sc, g_l.dep_consumed, v, [&] { return deposit_judge(player, pi); });
    if (pending(pi, npi, sc, nsc, g_l.up_version, g_l.up_consumed, upgrade_end(), &v))
        scan_one(player, kHeldUpgrade, sc, g_l.up_consumed, v, [&] { return upgrade_judge(player, pi); });
}

// One Flame Altar action: true when it is refused.
bool altar_judge(KilnEntity player, const uint8_t* pi) {
    KilnGameplayEvent ev;
    fill(&ev, KILN_GAMEPLAY_ALTAR);
    ev.actor = player;
    ev.target = rd<uint32_t>(pi, g_l.alt_base);
    ev.op = pi[g_l.alt_type];
    entity_position(ev.target, &ev.position);
    ev.host_kind = KILN_GAMEPLAY_KIND_ALTAR;
    ++N.altar;
    deny_checks(&ev, player, ev.target, KILN_GAMEPLAY_DENY_ALTAR, kNoSlot, ev.host_kind);
    if (ev.object) N.object_denied.fetch_add(1, std::memory_order_relaxed);
    if (!dispatch(&ev)) return false;
    ++N.altar_canceled;
    ++S.canceled;
    KG_I("Flame Altar action %u by player %u on %u refused%s%s", ev.op, player, ev.target, ev.object ? " (object)" : "",
         ev.zone ? " (zone)" : "");
    return true;
}

void altar_pre(KilnEntity player, uint8_t* pi, uint32_t npi, uint8_t* sc, uint32_t nsc) {
    uint32_t v = 0;
    if (!pending(pi, npi, sc, nsc, g_l.alt_version, g_l.alt_consumed, altar_end(), &v)) return;
    scan_one(player, kHeldAltar, sc, g_l.alt_consumed, v, [&] { return altar_judge(player, pi); });
}

// ---- the table ----
bool tick_ok() { return !g_api->on_tick_thread || g_api->on_tick_thread() || g_step == 0; }

Object* find(uint32_t id) {
    for (auto& o : g_objs)
        if (o.id == id) return &o;
    return nullptr;
}

KilnResult check_new(KilnOwner owner, Object& o) {
    if (!F.components) return KILN_ERR_UNAVAILABLE;
    bool exists = false;
    o.have_template = entity_template(o.entity, o.template_guid, &exists);
    if (g_spawn && !exists) return KILN_ERR_NOT_FOUND;
    if ((o.deny & KILN_GAMEPLAY_DENY_BREAK) && (!build_request(owner) || !build_installed())) {
        KG_W("object protection refused: %s", build_reason().c_str());
        return KILN_ERR_UNAVAILABLE;
    }
    o.active = true;
    return KILN_OK;
}

KilnResult KILN_CALL t_zone_kinds(uint32_t zone, uint32_t kinds) {
    if (!tick_ok()) return KILN_ERR_WRONG_THREAD;
    return zone_set_kinds(zone, kinds);
}

KilnResult KILN_CALL t_object_add(KilnOwner owner, const KilnGameplayObject* in, uint32_t* out) {
    if (!tick_ok()) return KILN_ERR_WRONG_THREAD;
    Object o;
    if (copy_in(in, &o) != CopyOk) return KILN_ERR_INVALID_ARGUMENT;
    if (g_objs.size() >= KILN_GAMEPLAY_PROTECT_MAX_OBJECTS) return KILN_ERR_BUFFER_TOO_SMALL;
    if (const KilnResult rc = check_new(owner, o); rc != KILN_OK) return rc;
    o.id = g_next_object++;
    o.owner = owner;
    g_objs.push_back(std::move(o));
    refresh_players();
    publish();
    const Object& b = g_objs.back();
    if (out) *out = b.id;
    KG_I("protected object %u '%s' added: entity %u, deny 0x%x, %zu owner(s)%s, %zu slot(s)", b.id, b.name.c_str(), b.entity,
         b.deny, b.allowed.size(), (b.flags & KILN_GAMEPLAY_OBJECT_ALLOW_ADMINS) ? " + admins" : "", b.slots.size());
    return KILN_OK;
}

KilnResult KILN_CALL t_object_update(uint32_t id, const KilnGameplayObject* in) {
    if (!tick_ok()) return KILN_ERR_WRONG_THREAD;
    Object* cur = find(id);
    if (!cur) return KILN_ERR_NOT_FOUND;
    Object o = *cur;
    if (copy_in(in, &o) != CopyOk) return KILN_ERR_INVALID_ARGUMENT;
    if (const KilnResult rc = check_new(o.owner, o); rc != KILN_OK) return rc;
    *cur = std::move(o);
    publish();
    return KILN_OK;
}

KilnResult KILN_CALL t_object_remove(uint32_t id) {
    if (!tick_ok()) return KILN_ERR_WRONG_THREAD;
    auto it = std::find_if(g_objs.begin(), g_objs.end(), [&](const Object& o) { return o.id == id; });
    if (it == g_objs.end()) return KILN_ERR_NOT_FOUND;
    KG_I("protected object %u '%s' removed", it->id, it->name.c_str());
    g_objs.erase(it);
    publish();
    return KILN_OK;
}

bool KILN_CALL t_object_denies(KilnEntity player, KilnEntity entity, uint32_t action, uint32_t slot, uint32_t* out) {
    const uint32_t o = object_check(player, entity, action, slot);
    if (out) *out = o;
    return o != 0;
}

uint32_t KILN_CALL t_object_active(uint32_t id) {
    const Object* o = find(id);
    return o && o->active ? 1u : 0u;
}

uint32_t KILN_CALL t_kind_of(KilnEntity e) { return kind_of(e); }

// since 0.2.0-dev.32.17: an interaction's refusal as apply_zone (intercept.cpp) decides it, asked before the action
bool KILN_CALL t_host_denies(KilnEntity player, KilnEntity host, uint32_t action, uint32_t* out_object, uint32_t* out_zone) {
    if (out_object) *out_object = 0;
    if (out_zone) *out_zone = 0;
    if (!tick_ok() || !host || !action || (action & (action - 1))) return false;
    if (const uint32_t o = object_check_host(player, host, action)) {
        if (out_object) *out_object = o;
        return true;
    }
    KilnVec3 p{};
    if (!zones_any(action) || !entity_position(host, &p)) return false;
    const uint32_t kind = kind_of(host);
    const uint32_t z = zone_check(player, p.x, p.y, p.z, action, kind ? kind : KILN_GAMEPLAY_KIND_ALL);
    if (out_zone) *out_zone = z;
    return z != 0;
}

uint32_t KILN_CALL t_denies_any(uint32_t actions) {
    uint32_t out = 0;
    if (!tick_ok()) return 0;
    for (uint32_t a = actions & KILN_GAMEPLAY_DENY_ALL3; a; a &= a - 1) {
        const uint32_t bit = a & (0u - a);
        if (zones_any(bit) || objects_any(bit)) out |= bit;
    }
    return out;
}

// ---- held client actions (since 0.2.0-dev.32.18; kiln_gameplay_protect.h "Held client actions") ----
// kiln.playerstate holds a new version of a client action at the start of the step's DeliverEvents, before any program,
// and keeps its bytes; Kiln.Players, the one reader of what it holds, lists it in the next Pre and asks held_decide for
// the actions held_input names while they are wanted. held_decide reads the copy at the action's place in PlayerInput
// (kiln.types, held_layout.h) with the sigdb offsets of the Pre scan and runs the scan's own checks on it: objects, then
// zones, then subscribers; for a transfer both sides, and a Destroy's protection before its DISCARD event. Kiln.Players
// answers kiln.playerstate's client_action_decide with the verdict: the game runs the action one step late, or never.
const char* const kHeldNames[kHeldCount] = {"inventoryTransferAction", "sortInventoryAction", "areaDepositPermissionAction",
                                            "upgradeStorageAction", "flameAltarAction", "itemAction"};

struct HeldLayout {
    bool looked = false;
    uint32_t state = KILN_GAMEPLAY_HELD_OFF;
    HeldField field;
    std::string reason;
};
HeldLayout g_held[kHeldCount];
std::string g_held_reason;  // what held_input reports for the status (set at the first look)

const KilnTypesApi* types_api() {
    const auto* t = static_cast<const KilnTypesApi*>(g_api->service(KilnStr{KILN_TYPES_SERVICE, sizeof(KILN_TYPES_SERVICE) - 1}, 1));
    return t && t->header.size >= offsetof(KilnTypesApi, type_field) + sizeof t->type_field ? t : nullptr;
}

// One input's place in PlayerInput, once: which checks read it on this build (their sigdb features), and that the
// kiln.types field holds every byte they read, its versionData where sigdb found the version.
std::mutex g_held_mu;  // status may ask from any thread; what a look found never changes after it
void held_look(uint32_t i) {
    std::lock_guard lock(g_held_mu);
    HeldLayout& h = g_held[i];
    if (h.looked) return;
    h.looked = true;
    std::vector<ByteRange> reads;
    std::vector<int64_t> versions;
    const char* off = "";
    auto add = [&](int64_t version, std::initializer_list<ByteRange> r) {
        versions.push_back(version);
        reads.insert(reads.end(), r);
    };
    switch (i) {
    case kHeldTransfer:
        if (g_transfer)
            add(g_l.tr_version, {{std::min({g_l.tr_source, g_l.tr_target, g_l.tr_from_slot, g_l.tr_to_slot, g_l.tr_type,
                                            g_l.tr_flags, g_l.tr_amount}),
                                  transfer_end(g_l)}});
        if (discard_on()) add(L.pi_tr_version, {discard_reads(true)});
        off = "item moves and discards are off on this build (sigdb gameplay.transfer, gameplay.discard)";
        break;
    case kHeldSort:
        if (g_ops) add(g_l.sort_version, {{g_l.sort_target, sort_end()}});
        off = "container actions are off on this build (sigdb gameplay.container_ops)";
        break;
    case kHeldDeposit:
        if (g_ops) add(g_l.dep_version, {{std::min(g_l.dep_target, g_l.dep_enable), deposit_end()}});
        off = "container actions are off on this build (sigdb gameplay.container_ops)";
        break;
    case kHeldUpgrade:
        if (g_ops) add(g_l.up_version, {{g_l.up_storage, upgrade_end()}});
        off = "container actions are off on this build (sigdb gameplay.container_ops)";
        break;
    case kHeldAltar:
        if (g_altar) add(g_l.alt_version, {{std::min(g_l.alt_base, g_l.alt_type), altar_end()}});
        off = "Flame Altar actions are off on this build (sigdb gameplay.altar_actions)";
        break;
    case kHeldItem:
        if (discard_on()) add(L.pi_item_version, {discard_reads(false)});
        off = "discards are off on this build (sigdb gameplay.discard)";
        break;
    default: return;
    }
    if (versions.empty()) {
        h.reason = off;
        return;
    }
    char buf[160];
    std::string why;
    h.state = KILN_GAMEPLAY_HELD_UNREADABLE;
    if (!held_field(types_api(), C.player_input, kHeldNames[i], &h.field, &why)) {
        h.reason = why;
    } else if (std::any_of(versions.begin(), versions.end(), [&](int64_t v) { return v != h.field.version; })) {
        std::snprintf(buf, sizeof buf, "%s: kiln.types puts its version at PlayerInput +0x%llx, sigdb at +0x%llx", kHeldNames[i],
                      static_cast<unsigned long long>(h.field.version), static_cast<unsigned long long>(versions[0]));
        h.reason = buf;
    } else if (std::any_of(reads.begin(), reads.end(), [&](const ByteRange& r) { return !held_covers(h.field, r.from, r.to - r.from); })) {
        std::snprintf(buf, sizeof buf, "%s: a field sigdb found lies outside its %u bytes at PlayerInput +0x%llx (kiln.types)",
                      kHeldNames[i], h.field.bytes, static_cast<unsigned long long>(h.field.base));
        h.reason = buf;
    } else {
        h.state = KILN_GAMEPLAY_HELD_READY;
    }
    if (h.state != KILN_GAMEPLAY_HELD_READY) {
        KG_W("protect: held %s cannot be judged: %s", kHeldNames[i], h.reason.c_str());
        if (!g_held_reason.empty()) g_held_reason += "; ";
        g_held_reason += "held " + std::string(kHeldNames[i]) + ": " + h.reason;
    }
}

// Something judges input i now (the Pre scan's own conditions).
bool held_wanted(uint32_t i) {
    switch (i) {
    case kHeldTransfer:
        return (g_transfer && wanted(KILN_GAMEPLAY_TRANSFER, KILN_GAMEPLAY_DENY_TRANSFER)) || discard_wanted();
    case kHeldSort:
    case kHeldDeposit:
    case kHeldUpgrade: return g_ops && wanted(KILN_GAMEPLAY_CONTAINER_OP, KILN_GAMEPLAY_DENY_TRANSFER);
    case kHeldAltar: return g_altar && wanted(KILN_GAMEPLAY_ALTAR, KILN_GAMEPLAY_DENY_ALTAR);
    case kHeldItem: return discard_wanted();
    default: return false;
    }
}

KilnResult KILN_CALL t_held_input(uint32_t index, KilnGameplayHeldInput* out) {
    if (!out || out->size < sizeof *out) return KILN_ERR_INVALID_ARGUMENT;
    if (index >= kHeldCount) return KILN_ERR_NOT_FOUND;
    held_look(index);
    const HeldLayout& h = g_held[index];
    const uint32_t size = out->size;
    std::memset(out, 0, sizeof *out);
    out->size = size;
    out->index = index;
    out->state = h.state;
    out->wanted = h.state == KILN_GAMEPLAY_HELD_READY && g_step && tick_ok() && held_wanted(index) ? 1u : 0u;
    out->bytes = h.field.bytes;
    std::snprintf(out->action, sizeof out->action, "%s", kHeldNames[index]);
    std::snprintf(out->reason, sizeof out->reason, "%s", h.reason.c_str());
    return KILN_OK;
}

// One held action. Nothing is written to the game here: Kiln.Players answers kiln.playerstate with *out_cancel.
KilnResult KILN_CALL t_held_decide(KilnEntity player, uint32_t index, uint32_t version, const void* payload, uint32_t bytes,
                                   uint32_t* out_cancel) {
    if (!out_cancel || !payload) return KILN_ERR_INVALID_ARGUMENT;
    *out_cancel = 0;
    if (index >= kHeldCount) return KILN_ERR_NOT_FOUND;
    if (!g_step || !tick_ok()) return KILN_ERR_WRONG_THREAD;
    if (!world()) return KILN_ERR_UNAVAILABLE;
    held_look(index);
    const HeldLayout& h = g_held[index];
    if (h.state != KILN_GAMEPLAY_HELD_READY) return KILN_ERR_UNAVAILABLE;
    if (bytes < h.field.bytes) return KILN_ERR_INVALID_ARGUMENT;
    // the copy at its PlayerInput offsets, so that the scan's readers (sigdb offsets) read it as they read PlayerInput
    std::vector<uint8_t> image(static_cast<size_t>(h.field.base) + h.field.bytes);
    std::memcpy(image.data() + h.field.base, payload, h.field.bytes);
    const uint8_t* pi = image.data();
    if (rd<uint32_t>(pi, h.field.version) != version) return KILN_ERR_INVALID_ARGUMENT;
    // the Pre scan judged this version in the last Pre (it was pending then; the hold point took it up right after)
    if (const Judged* j = judged(player, index); j && j->set && !j->held && j->version == version && j->step + 1 >= g_step) {
        *out_cancel = j->cancel ? 1u : 0u;
        return KILN_OK;
    }
    bool cancel = false;
    switch (index) {
    case kHeldTransfer:
        if (g_transfer && wanted(KILN_GAMEPLAY_TRANSFER, KILN_GAMEPLAY_DENY_TRANSFER)) cancel = transfer_judge(player, pi, version);
        if (!cancel) cancel = discard_held(player, true, pi);  // a Destroy's protection first, then its DISCARD
        break;
    case kHeldSort:
    case kHeldDeposit:
    case kHeldUpgrade:
        if (g_ops && wanted(KILN_GAMEPLAY_CONTAINER_OP, KILN_GAMEPLAY_DENY_TRANSFER))
            cancel = index == kHeldSort ? sort_judge(player, pi) : index == kHeldDeposit ? deposit_judge(player, pi) : upgrade_judge(player, pi);
        break;
    case kHeldAltar:
        if (g_altar && wanted(KILN_GAMEPLAY_ALTAR, KILN_GAMEPLAY_DENY_ALTAR)) cancel = altar_judge(player, pi);
        break;
    case kHeldItem: cancel = discard_held(player, false, pi); break;
    default: break;
    }
    judge_record(player, index, version, cancel, true);
    *out_cancel = cancel ? 1u : 0u;
    return KILN_OK;
}

KilnResult KILN_CALL t_status(KilnGameplayProtectStatus* out) {
    if (!out || out->size < offsetof(KilnGameplayProtectStatus, reason)) return KILN_ERR_INVALID_ARGUMENT;
    KilnGameplayProtectStatus s{};
    s.size = sizeof s;
    s.transfer = g_transfer;
    s.container_ops = g_ops;
    s.altar_actions = g_altar;
    s.kinds = g_kinds;
    s.objects = F.components;
    s.objects_client = 0;
    s.ranked_zones = 1;  // zones.cpp honours KILN_GAMEPLAY_ZONE_SMALLEST_WINS (since 0.2.0-dev.32.16)
    s.held_inputs = 1;   // held_input / held_decide (since 0.2.0-dev.32.18): 0 when a judged input cannot be read
    for (uint32_t i = 0; i < kHeldCount; ++i) {
        held_look(i);
        if (g_held[i].state == KILN_GAMEPLAY_HELD_UNREADABLE) s.held_inputs = 0;
    }
    {
        std::lock_guard lock(g_set_mu);
        if (const ObjectSet* set = objects()) s.object_active = static_cast<uint32_t>(set->objects.size());
    }
    s.object_count = static_cast<uint32_t>(g_objs.size());
    s.transfers_seen = N.transfers, s.transfers_canceled = N.transfers_canceled;
    s.ops_seen = N.ops, s.ops_canceled = N.ops_canceled;
    s.altar_seen = N.altar, s.altar_canceled = N.altar_canceled;
    s.object_denied = N.object_denied.load(std::memory_order_relaxed);
    std::snprintf(s.reason, sizeof s.reason, "%s%s%s", g_reason.c_str(), !g_reason.empty() && !g_held_reason.empty() ? "; " : "",
                  g_held_reason.c_str());
    const uint32_t want = out->size;
    std::memcpy(out, &s, want < sizeof s ? want : sizeof s);
    out->size = want < sizeof s ? want : static_cast<uint32_t>(sizeof s);
    return KILN_OK;
}

const KilnGameplayProtectApi kTable = {
    {sizeof(KilnGameplayProtectApi), KILN_GAMEPLAY_PROTECT_VERSION},
    &t_zone_kinds, &t_object_add, &t_object_update, &t_object_remove, &t_object_denies, &t_object_active, &t_kind_of, &t_status,
    &t_host_denies, &t_denies_any, &t_held_input, &t_held_decide,
};

bool cst(const char* name, int64_t* out) { return g_api->constant(KilnStr{name, std::strlen(name)}, out) == KILN_OK; }
bool feat(const char* name) { return g_api->feature(KilnStr{name, std::strlen(name)}); }

}  // namespace

// ---- kiln.gameplay's side (internal.h) ----

uint32_t object_check(KilnEntity player, KilnEntity entity, uint32_t action, uint32_t slot) {
    const ObjectSet* s = objects();
    return s ? s->check(player, entity, action, slot) : 0;
}

uint32_t object_check_host(KilnEntity player, KilnEntity host, uint32_t action) {
    if (const uint32_t o = object_check(player, host, action)) return o;
    // an offer on a sub-entity (a bed's lie point, a station's part): the protected object is its parent
    if (!objects_any(action) || !host || (host >= 1 && host <= 1023)) return 0;
    const KilnEntity p = parent_of(host);
    return p && p != host ? object_check(player, p, action) : 0;
}

bool objects_any(uint32_t action_mask) {
    const ObjectSet* s = objects();
    return s && (s->deny_union & action_mask);
}

uint32_t kind_of(KilnEntity e) {
    if (!g_kinds || !e) return KILN_GAMEPLAY_KIND_NONE;
    uint32_t k = classify(facts(e));
    if (k == KILN_GAMEPLAY_KIND_NONE || k == KILN_GAMEPLAY_KIND_OTHER) {
        // an offer on a sub-entity (a bed's lie point): the parent's kind when it has one
        const KilnEntity p = parent_of(e);
        if (p && p != e) {
            const uint32_t pk = classify(facts(p));
            if (pk != KILN_GAMEPLAY_KIND_NONE && pk != KILN_GAMEPLAY_KIND_OTHER) k = pk;
        }
    }
    return k;
}

void protect_resolve() {
    C.player_input = ecs_hash("PlayerInput");
    C.scpi = ecs_hash("ServerConsumedPlayerInput");
    C.inventory = ecs_hash("Inventory");
    C.inventory_setup = ecs_hash("InventorySetup");
    C.owner = ecs_hash("OwnerRelationship");
    C.base_id = ecs_hash("BaseIdComponent");
    C.npc_common = ecs_hash("NpcCommon");
    C.npc_setup = ecs_hash("NpcSetup");
    C.npc_dialog = ecs_hash("NpcDialog");
    C.animal = ecs_hash("Animal");
    C.wildlife = ecs_hash("Wildlife");
    C.factory = ecs_hash("FactoryStation");
    C.crafting = ecs_hash("Crafting");
    C.attachment = ecs_hash("InteractionAttachment");
    C.comfort = ecs_hash("ComfortProvider");
    C.teleport_zone = ecs_hash("TeleportZone");
    C.teleport_conn = ecs_hash("TeleportZoneConnection");
    C.spawn_point = ecs_hash("PlayerSpawnPoint");
    C.toggle = ecs_hash("InteractionToggle");
    C.path_grid = ecs_hash("PathGridInteraction");
    C.offer = ecs_hash("InteractionOffer");
    C.offer_runtime = ecs_hash("InteractionOfferRuntime");
    auto& l = g_l;
    if (feat("gameplay.transfer") && cst("gameplay/pi.transfer.version", &l.tr_version) &&
        cst("gameplay/scpi.transfer", &l.tr_consumed) && cst("gameplay/pi.transfer.source", &l.tr_source) &&
        cst("gameplay/pi.transfer.target", &l.tr_target) && cst("gameplay/pi.transfer.slot", &l.tr_from_slot) &&
        cst("gameplay/pi.transfer.to_slot", &l.tr_to_slot) && cst("gameplay/pi.transfer.type", &l.tr_type) &&
        cst("gameplay/pi.transfer.amount", &l.tr_amount) && cst("gameplay/pi.transfer.flags", &l.tr_flags))
        g_transfer = F.components && l.transfer();
    if (feat("gameplay.container_ops") && cst("gameplay/pi.sort.version", &l.sort_version) &&
        cst("gameplay/scpi.sort", &l.sort_consumed) && cst("gameplay/pi.sort.target", &l.sort_target) &&
        cst("gameplay/pi.deposit.version", &l.dep_version) && cst("gameplay/scpi.deposit", &l.dep_consumed) &&
        cst("gameplay/pi.deposit.target", &l.dep_target) && cst("gameplay/pi.deposit.enable", &l.dep_enable) &&
        cst("gameplay/pi.upgrade.version", &l.up_version) && cst("gameplay/scpi.upgrade", &l.up_consumed) &&
        cst("gameplay/pi.upgrade.storage", &l.up_storage))
        g_ops = F.components && l.container_ops();
    if (feat("gameplay.altar_actions") && cst("gameplay/pi.altar.version", &l.alt_version) &&
        cst("gameplay/scpi.altar", &l.alt_consumed) && cst("gameplay/pi.altar.base", &l.alt_base) &&
        cst("gameplay/pi.altar.type", &l.alt_type))
        g_altar = F.components && l.altar();
    g_kinds = F.components && feat("gameplay.kinds");
    std::string why;
    auto add = [&why](bool on, const char* what) {
        if (on) return;
        if (!why.empty()) why += "; ";
        why += what;
    };
    add(g_transfer, "item moves: sigdb gameplay.transfer did not resolve");
    add(g_ops, "sort / area deposit / upgrade: sigdb gameplay.container_ops did not resolve");
    add(g_altar, "Flame Altar actions: sigdb gameplay.altar_actions did not resolve");
    add(g_kinds, "host kinds: sigdb gameplay.kinds or the component reads are off");
    add(F.components, "protected objects: the component reads are off");
    g_reason = why;
    KG_I("protect: item moves %s, container actions %s, altar actions %s, kinds %s%s%s", g_transfer ? "on" : "off",
         g_ops ? "on" : "off", g_altar ? "on" : "off", g_kinds ? "on" : "off", why.empty() ? "" : "; ", why.c_str());
    g_set.store(new ObjectSet, std::memory_order_release);
}

void protect_set_services(const void* players, const void* spawn) {
    g_players = static_cast<const KilnPlayersApi*>(players);
    g_spawn = static_cast<const KilnSpawnApi*>(spawn);
    if (g_spawn && g_spawn->header.size < offsetof(KilnSpawnApi, entity_info) + sizeof(void*)) g_spawn = nullptr;
}

void protect_refresh() {
    if (!g_objs.empty()) {
        if (g_step % 25 == 3) check_alive();
        refresh_players();
        if (g_dirty) publish();
    }
    items_handler_pre(objects_any(KILN_GAMEPLAY_DENY_TRANSFER) || zones_any(KILN_GAMEPLAY_DENY_TRANSFER));
}

void protect_pre() {
    judged_forget_gone();
    const bool tr = g_transfer && wanted(KILN_GAMEPLAY_TRANSFER, KILN_GAMEPLAY_DENY_TRANSFER);
    const bool ops = g_ops && wanted(KILN_GAMEPLAY_CONTAINER_OP, KILN_GAMEPLAY_DENY_TRANSFER);
    const bool alt = g_altar && wanted(KILN_GAMEPLAY_ALTAR, KILN_GAMEPLAY_DENY_ALTAR);
    if (!tr && !ops && !alt) return;
    for (KilnEntity e = 1; e <= 16; ++e) {
        uint32_t npi = 0, nsc = 0;
        auto* pi = static_cast<uint8_t*>(component(e, C.player_input, &npi));
        if (!pi) continue;
        auto* sc = static_cast<uint8_t*>(component(e, C.scpi, &nsc));
        if (!sc) continue;
        if (tr) transfer_pre(e, pi, npi, sc, nsc);
        if (ops) ops_pre(e, pi, npi, sc, nsc);
        if (alt) altar_pre(e, pi, npi, sc, nsc);
    }
}

void protect_post() {
    if (g_retired.empty()) return;
    std::lock_guard lock(g_set_mu);
    for (const ObjectSet* s : g_retired) delete s;
    g_retired.clear();
}

void protect_world_reset() {
    for (auto& row : g_judged)
        for (auto& j : row) j = Judged{};
    bool any = false;
    for (auto& o : g_objs) {
        any |= o.active;
        o.active = false;
    }
    if (any) {
        KG_I("the server world went away: %zu protected object(s) are inactive", g_objs.size());
        publish();
    }
}

KilnResult protect_register(KilnOwner owner) {
    return g_api->register_service(owner, KilnStr{KILN_GAMEPLAY_PROTECT_SERVICE, sizeof(KILN_GAMEPLAY_PROTECT_SERVICE) - 1}, &kTable);
}

}  // namespace kg
