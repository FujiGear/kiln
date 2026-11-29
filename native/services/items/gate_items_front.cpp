// SPDX-License-Identifier: MIT
// gate: binder itemState inventoryState (kiln.items' old API front-ends, gate_items_front.h)
#include "gate_items_front.h"

#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include "equip.h"
#include "gate_items.h"
#include "gear.h"
#include "instances.h"
#include "nlohmann/json.hpp"
#include "rename.h"
#include "scale.h"

namespace kiln::gate_items_front {
namespace {

using json = nlohmann::json;
namespace gi = kiln::gate_items;

thread_local int t_from_gate = 0;

const char* status_name(int32_t s) {
    switch (s) {
        case KILN_ITEMS_DONE: return "done";
        case KILN_ITEMS_PARTIAL: return "partial";
        case KILN_ITEMS_NO_ROOM: return "noRoom";
        case KILN_ITEMS_NOT_ENOUGH: return "notEnough";
        case KILN_ITEMS_NO_INVENTORY: return "noInventory";
        case KILN_ITEMS_UNKNOWN_ITEM: return "unknownItem";
        case KILN_ITEMS_SLOT_CHANGED: return "slotChanged";
        case KILN_ITEMS_REFUSED: return "refused";
        case KILN_ITEMS_UNAVAILABLE: return "unavailable";
        case KILN_ITEMS_DROPPED: return "dropped";
        default: return "?";
    }
}

// the shims in flight, by ticket (a cancel frees its shim: its callback never runs)
struct Live {
    KilnOwner owner = 0;
    void* shim = nullptr;
    void (*free)(void*) = nullptr;
};
// The callback may run on the tick thread before the submit returned to the front-end (a submit from another thread, the
// tick thread's Pre in between): it frees its shim, so the front-end never touches a shim after its submit, and the
// callback leaves its ticket in g_ran for the front-end's track() to find (nothing to track then)
std::mutex g_mu;
std::unordered_map<uint64_t, Live> g_live;
std::unordered_set<uint64_t> g_ran;  // callbacks that ran before their submit's track()
void track(uint64_t ticket, KilnOwner owner, void* shim, void (*f)(void*)) {
    std::lock_guard l(g_mu);
    if (g_ran.erase(ticket)) return;
    g_live[ticket] = Live{owner, shim, f};
}
void untrack(uint64_t ticket) {
    std::lock_guard l(g_mu);
    if (!g_live.erase(ticket)) g_ran.insert(ticket);
}

template <typename Fn>
struct Shim {
    KilnOwner owner = 0;
    Fn done = nullptr;
    void* user = nullptr;
    std::string args;
    uint32_t flags = 0;
};
template <typename S>
void free_shim(void* p) { delete static_cast<S*>(p); }

}  // namespace

FromGate::FromGate() { ++t_from_gate; }
FromGate::~FromGate() { --t_from_gate; }
bool from_gate() { return t_from_gate > 0; }

// ---- give / take ----
namespace {
using GiveShim = Shim<KilnItemsDoneFn>;
void KILN_CALL give_done(const KilnItemsResult* r, void* user) {
    auto* s = static_cast<GiveShim*>(user);
    untrack(r->ticket);
    const bool take = (s->flags & 1u) != 0;
    const bool ok = r->status == KILN_ITEMS_DONE || r->status == KILN_ITEMS_PARTIAL;
    const bool dry = (r->flags & KILN_ITEMS_DRY_RUN) != 0;
    if (!dry) {
        json rc = {{"status", status_name(r->status)}, {take ? "taken" : "given", r->done}, {"requested", r->requested}};
        gi::action_done(s->owner, take ? gi::Act::Take : gi::Act::Give, r->entity, s->args, rc.dump(), ok, r->message,
                        take ? "Items.Take" : "Items.Give");
    }
    if (s->done) s->done(r, s->user);
    delete s;
}
}  // namespace

KilnResult give(bool take, KilnOwner owner, const KilnItemsRequest* r, KilnItemsDoneFn done, void* user, uint64_t* out, SubmitFn submit) {
    if (from_gate() || !gi::started() || !r || r->size < sizeof *r || owner == 0) return submit(take, owner, r, done, user, out);
    auto* s = new GiveShim{owner, done, user, {}, take ? 1u : 0u};
    json a = {{"itemId", r->item}, {"count", r->count}};
    if (r->slot) a["slot"] = r->slot;
    if (r->flags & KILN_ITEMS_LEVEL) a["level"] = r->level;
    if (r->flags & KILN_ITEMS_RARITY) a["rarity"] = r->rarity;
    s->args = a.dump();
    uint64_t t = 0;
    const KilnResult rc = submit(take, owner, r, &give_done, s, &t);
    if (rc != KILN_OK) {
        delete s;
        return rc;
    }
    track(t, owner, s, &free_shim<GiveShim>);
    if (out) *out = t;
    return rc;
}

// ---- move ----
namespace {
using MoveShim = Shim<KilnItemsMoveDoneFn>;
void KILN_CALL move_done(const KilnItemsMoveResult* r, void* user) {
    auto* s = static_cast<MoveShim*>(user);
    untrack(r->ticket);
    if (!(r->flags & KILN_ITEMS_MOVE_DRY_RUN)) {
        const bool ok = r->status == KILN_ITEMS_DONE || r->status == KILN_ITEMS_PARTIAL;
        json rc = {{"status", status_name(r->status)}, {"moved", r->done}};
        gi::action_done(s->owner, gi::Act::Move, r->from, s->args, rc.dump(), ok, r->message, "Items.Move");
    }
    if (s->done) s->done(r, s->user);
    delete s;
}
}  // namespace

KilnResult move(KilnOwner owner, const KilnItemsMoveRequest* r, KilnItemsMoveDoneFn done, void* user, uint64_t* out, MoveFn submit) {
    if (from_gate() || !gi::started() || !r || r->size < sizeof *r || owner == 0) return submit(owner, r, done, user, out);
    auto* s = new MoveShim{owner, done, user, {}, 0};
    s->args = json{{"kind", r->kind}, {"from", r->slot}, {"to", r->to}, {"toSlot", r->to_slot}, {"count", r->count}}.dump();
    uint64_t t = 0;
    const KilnResult rc = submit(owner, r, &move_done, s, &t);
    if (rc != KILN_OK) {
        delete s;
        return rc;
    }
    track(t, owner, s, &free_shim<MoveShim>);
    if (out) *out = t;
    return rc;
}

// ---- equip, give_equip ----
namespace {
using EquipShim = Shim<KilnItemsEquipDoneFn>;
void KILN_CALL equip_done(const KilnItemsEquipResult* r, void* user) {
    auto* s = static_cast<EquipShim*>(user);
    untrack(r->ticket);
    if (!(r->flags & KILN_ITEMS_EQUIP_DRY_RUN)) {
        const bool off = (s->flags & 1u) != 0;
        json rc = {{"status", status_name(r->status)}};
        gi::action_done(s->owner, off ? gi::Act::Unequip : gi::Act::Equip, r->player, s->args, rc.dump(), r->status == KILN_ITEMS_DONE,
                        r->message, (s->flags & 2u) ? "Items.GiveEquip" : off ? "Items.Unequip" : "Items.Equip");
    }
    if (s->done) s->done(r, s->user);
    delete s;
}
}  // namespace

KilnResult equip(KilnOwner owner, const KilnItemsEquipRequest* r, KilnItemsEquipDoneFn done, void* user, uint64_t* out) {
    if (from_gate() || !gi::started() || !r || r->size < sizeof *r || owner == 0) return kitems::equip_submit(owner, r, done, user, out);
    const bool off = (r->flags & KILN_ITEMS_EQUIP_UNEQUIP) != 0;
    auto* s = new EquipShim{owner, done, user, {}, off ? 1u : 0u};
    s->args = off ? json{{"equipmentSlot", r->equipment_slot}}.dump() : json{{"slot", r->slot}, {"equipmentSlot", r->equipment_slot}}.dump();
    uint64_t t = 0;
    const KilnResult rc = kitems::equip_submit(owner, r, &equip_done, s, &t);
    if (out) *out = t;
    if (rc != KILN_OK) {
        delete s;
        return rc;
    }
    track(t, owner, s, &free_shim<EquipShim>);
    return rc;
}

KilnResult give_equip(KilnOwner owner, const KilnItemsGiveEquipRequest* r, KilnItemsEquipDoneFn done, void* user, uint64_t* out) {
    if (from_gate() || !gi::started() || !r || r->size < sizeof *r || owner == 0) return kitems::give_equip_submit(owner, r, done, user, out);
    auto* s = new EquipShim{owner, done, user, {}, 2u};
    s->args = json{{"itemId", r->item}, {"count", r->count}, {"equipmentSlot", r->equipment_slot}}.dump();
    uint64_t t = 0;
    const KilnResult rc = kitems::give_equip_submit(owner, r, &equip_done, s, &t);
    if (out) *out = t;
    if (rc != KILN_OK) {
        delete s;
        return rc;
    }
    track(t, owner, s, &free_shim<EquipShim>);
    return rc;
}

// ---- rename ----
namespace {
using RenameShim = Shim<KilnItemsRenameDoneFn>;
void KILN_CALL rename_done(const KilnItemsRenameResult* r, void* user) {
    auto* s = static_cast<RenameShim*>(user);
    untrack(r->ticket);
    json rc = {{"status", r->status == KILN_ITEMS_RENAME_DONE ? "done" : "refused"}, {"changed", r->changed != 0}};
    gi::action_done(s->owner, gi::Act::Rename, r->entity, s->args, rc.dump(), r->status == KILN_ITEMS_RENAME_DONE, r->message,
                    "Items.RenameContainer");
    if (s->done) s->done(r, s->user);
    delete s;
}
}  // namespace

KilnResult rename(KilnOwner owner, const KilnItemsRenameRequest* r, KilnItemsRenameDoneFn done, void* user, uint64_t* out,
                  KilnItemsRenameResult* refusal) {
    if (from_gate() || !gi::started() || !r || r->size < sizeof *r || owner == 0) return kitems::rename_submit(owner, r, done, user, out, refusal);
    auto* s = new RenameShim{owner, done, user, {}, 0};
    s->args = json{{"text", std::string(r->text, std::min<uint32_t>(r->len, KILN_ITEMS_NAME_CAPACITY))}}.dump(-1, ' ', false, json::error_handler_t::replace);
    uint64_t t = 0;
    const KilnResult rc = kitems::rename_submit(owner, r, &rename_done, s, &t, refusal);
    if (rc != KILN_OK || t == 0) {
        delete s;
        if (out) *out = t;
        return rc;
    }
    track(t, owner, s, &free_shim<RenameShim>);
    if (out) *out = t;
    return rc;
}

// ---- gear writes and upgrades: values, note()d ONCE ----
namespace {
using GearShim = Shim<KilnItemsGearDoneFn>;
void KILN_CALL gear_done(const KilnItemsGearResult* r, void* user) {
    auto* s = static_cast<GearShim*>(user);
    untrack(r->ticket);
    gi::gear_done(s->owner, *r, "Items.GearWrite");
    if (s->done) s->done(r, s->user);
    delete s;
}
using UpgradeShim = Shim<KilnItemsUpgradeDoneFn>;
void KILN_CALL upgrade_done(const KilnItemsUpgradeResult* r, void* user) {
    auto* s = static_cast<UpgradeShim*>(user);
    untrack(r->ticket);
    if (!(r->flags & KILN_ITEMS_UPGRADE_DRY_RUN) && r->status == KILN_ITEMS_GEAR_DONE) gi::gear_done(s->owner, r->gear, "Items.GearUpgrade");
    if (s->done) s->done(r, s->user);
    delete s;
}
}  // namespace

KilnResult gear_write(KilnOwner owner, const KilnItemsGearRequest* r, KilnItemsGearDoneFn done, void* user, uint64_t* out) {
    if (from_gate() || !gi::started() || !r || owner == 0) return kitems::gear_write(owner, r, done, user, out);
    auto* s = new GearShim{owner, done, user, {}, 0};
    uint64_t t = 0;
    const KilnResult rc = kitems::gear_write(owner, r, &gear_done, s, &t);
    if (rc != KILN_OK) {
        delete s;
        return rc;
    }
    track(t, owner, s, &free_shim<GearShim>);
    if (out) *out = t;
    return rc;
}

KilnResult gear_upgrade(KilnOwner owner, const KilnItemsUpgradeRequest* r, KilnItemsUpgradeDoneFn done, void* user, uint64_t* out) {
    if (from_gate() || !gi::started() || !r || owner == 0) return kitems::gear_upgrade(owner, r, done, user, out);
    auto* s = new UpgradeShim{owner, done, user, {}, 0};
    uint64_t t = 0;
    const KilnResult rc = kitems::gear_upgrade(owner, r, &upgrade_done, s, &t);
    if (rc != KILN_OK) {
        delete s;
        return rc;
    }
    track(t, owner, s, &free_shim<UpgradeShim>);
    if (out) *out = t;
    return rc;
}

// ---- fuel: each container's value, note()d ONCE ----
namespace {
using FuelShim = Shim<KilnItemsFuelDoneFn>;
void KILN_CALL fuel_done(const KilnItemsFuelResult* r, void* user) {
    auto* s = static_cast<FuelShim*>(user);
    untrack(r->ticket);
    if (!(r->flags & KILN_ITEMS_FUEL_DRY_RUN) && r->status == KILN_ITEMS_DONE)
        for (uint32_t i = 0; i < r->change_count && i < KILN_ITEMS_MAX_FUEL_CHANGES; ++i) {
            const KilnItemsFuelChange& c = r->changes[i];
            if (const uint32_t stamp = kitems::stamps().peek(c.container)) gi::fuel_done(s->owner, c.container, stamp, c.before, c.after);
        }
    if (s->done) s->done(r, s->user);
    delete s;
}
}  // namespace

KilnResult fuel(KilnOwner owner, const KilnItemsFuelRequest* r, KilnItemsFuelDoneFn done, void* user, uint64_t* out, FuelFn submit) {
    if (from_gate() || !gi::started() || !r || owner == 0) return submit(owner, r, done, user, out);
    auto* s = new FuelShim{owner, done, user, {}, 0};
    uint64_t t = 0;
    const KilnResult rc = submit(owner, r, &fuel_done, s, &t);
    if (rc != KILN_OK) {
        delete s;
        return rc;
    }
    track(t, owner, s, &free_shim<FuelShim>);
    if (out) *out = t;
    return rc;
}

// ---- scales ----
KilnResult gear_scale(KilnOwner owner, const KilnItemsGearScale* s) {
    if (from_gate() || !gi::started() || !s || s->size < sizeof *s) return kitems::scale_set(s);
    KilnItemsGearScale before{};
    before.size = sizeof before;
    const bool had = kitems::scale_read(s->entity, s->stamp, &before) == KILN_OK;
    if (!had) before.power = before.armor = 1;
    const KilnResult rc = kitems::scale_set(s);
    if (rc == KILN_OK) {
        KilnItemsGearScale after{};
        after.size = sizeof after;
        if (kitems::scale_read(s->entity, s->stamp, &after) != KILN_OK) after.power = after.armor = 1;
        after.entity = s->entity, after.stamp = s->stamp;
        gi::scale_done(owner, before, after);
    }
    return rc;
}

void cancelled(uint64_t ticket) {
    Live l{};
    {
        std::lock_guard g(g_mu);
        auto it = g_live.find(ticket);
        if (it == g_live.end()) return;
        l = it->second;
        g_live.erase(it);
    }
    if (l.free) l.free(l.shim);
}
void cancelled_owner(KilnOwner owner) {
    // an owner's revoke: kiln.items drops its callbacks; a shim whose callback might still come is kept (a leak at worst,
    // never a use after free)
    std::lock_guard g(g_mu);
    for (auto it = g_live.begin(); it != g_live.end();) it = it->second.owner == owner ? g_live.erase(it) : std::next(it);
}

}  // namespace kiln::gate_items_front
