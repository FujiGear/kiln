// SPDX-License-Identifier: MIT
// gate: binder itemState inventoryState (kiln.items' old API front-ends: they tell the Gate what they did)
//
// kiln.items' table members keep their behaviour for every caller (both generations) and tell the Gate what the call did
// once kiln.items finished it (coordinator rule 11-28; gate_items.h "front-ends"): each submit wraps the caller's done
// callback in a shim that reports to the Gate, then calls the caller's callback with the same result. The binder's own
// calls (gate_items_live.cpp, under FromGate) are not wrapped: the Gate already owns them.
#pragma once
#include <cstdint>

#include "kiln_api.h"
#include "services/kiln_items.h"

namespace kiln::gate_items_front {

// Set by the binder around its own calls into kiln.items' table (one thread, synchronous submits).
struct FromGate {
    FromGate();
    ~FromGate();
};
bool from_gate();

// The submits as the table calls them: same arguments and answers as the members they wrap.
using SubmitFn = KilnResult (*)(bool take, KilnOwner owner, const KilnItemsRequest* r, KilnItemsDoneFn done, void* user, uint64_t* out);
KilnResult give(bool take, KilnOwner owner, const KilnItemsRequest* r, KilnItemsDoneFn done, void* user, uint64_t* out, SubmitFn submit);
using MoveFn = KilnResult (*)(KilnOwner, const KilnItemsMoveRequest*, KilnItemsMoveDoneFn, void*, uint64_t*);
KilnResult move(KilnOwner owner, const KilnItemsMoveRequest* r, KilnItemsMoveDoneFn done, void* user, uint64_t* out, MoveFn submit);
KilnResult equip(KilnOwner owner, const KilnItemsEquipRequest* r, KilnItemsEquipDoneFn done, void* user, uint64_t* out);
KilnResult give_equip(KilnOwner owner, const KilnItemsGiveEquipRequest* r, KilnItemsEquipDoneFn done, void* user, uint64_t* out);
KilnResult rename(KilnOwner owner, const KilnItemsRenameRequest* r, KilnItemsRenameDoneFn done, void* user, uint64_t* out,
                  KilnItemsRenameResult* refusal);
KilnResult gear_write(KilnOwner owner, const KilnItemsGearRequest* r, KilnItemsGearDoneFn done, void* user, uint64_t* out);
KilnResult gear_upgrade(KilnOwner owner, const KilnItemsUpgradeRequest* r, KilnItemsUpgradeDoneFn done, void* user, uint64_t* out);
using FuelFn = KilnResult (*)(KilnOwner, const KilnItemsFuelRequest*, KilnItemsFuelDoneFn, void*, uint64_t*);
KilnResult fuel(KilnOwner owner, const KilnItemsFuelRequest* r, KilnItemsFuelDoneFn done, void* user, uint64_t* out, FuelFn submit);
// scales are set at once: before / after told under owner (the v8 unowned member: kiln-items' own owner)
KilnResult gear_scale(KilnOwner owner, const KilnItemsGearScale* s);

// a ticket the caller cancelled: its shim goes (its callback never runs); an owner's all
void cancelled(uint64_t ticket);
void cancelled_owner(KilnOwner owner);

}  // namespace kiln::gate_items_front
