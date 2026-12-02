// SPDX-License-Identifier: MIT
// kiln.items' world declarations, shared with the real kiln.world registration tests (no game).
#pragma once
#include "services/kiln_world.h"

namespace kitems {
inline KilnProgramDesc items_world_program(KilnProgramUpdateFn update, bool socket = false) {
#define ITEMS_NAME(s) KilnStr{s, sizeof(s) - 1}
    static const KilnStr sr[] = {ITEMS_NAME("BalancingRegistry"), ITEMS_NAME("g38_items::ItemRegistry"),
                                 ITEMS_NAME("impact::AttributeRegistry")};
    static const KilnStr sw[] = {ITEMS_NAME("KnowledgeTriggerQueue")};
    static const KilnStr ow[] = {ITEMS_NAME("Fuel"), ITEMS_NAME("Inventory"), ITEMS_NAME("InventoryEmptyState"),
                                 ITEMS_NAME("InventorySetup"), ITEMS_NAME("ItemState"), ITEMS_NAME("OwnerRelationship"),
                                 ITEMS_NAME("SlotSelection")};
    static const KilnStr eo[] = {ITEMS_NAME("InventoryFull"), ITEMS_NAME("PickupEvent")};
    static const KilnStr gem[] = {ITEMS_NAME("WeaponGemSlot")};
    KilnProgramDesc d{};
    d.size = sizeof d;
    d.flags = KILN_PROGRAM_SYSTEM | KILN_PROGRAM_HOST_ONLY;
    d.name = socket ? ITEMS_NAME("kiln_items_socket") : ITEMS_NAME("kiln_items");
    d.update = update;
    d.singletons_read = KilnNames{sr, 3, 0};
    d.singletons_write = KilnNames{sw, 1, 0};
    d.singletons_write_optional = 1;
    if (socket) d.other_read = KilnNames{gem, 1, 0};
    d.other_write = KilnNames{ow, 7, 0};
    d.events_out = KilnNames{eo, 2, 0};
#undef ITEMS_NAME
    return d;
}

// other_read has no optional mask. Keep the original program independent of WeaponGemSlot and reserve a separate
// optional variant with the same inventory writes, so its read and the transaction run under one scheduler contract.
// Exactly one variant processes the queue: the gem-aware one when ACTIVE, otherwise the original. No accessor is
// borrowed from another program (or another update), and refusal of the optional variant cannot disable kiln.items.
struct ItemsWorldPrograms {
    KilnHandle core = 0, socket = 0;

    KilnResult register_with(const KilnWorldApi* w, KilnOwner owner, KilnProgramUpdateFn update) {
        KilnProgramDesc d = items_world_program(update);
        const KilnResult rc = w->register_program(owner, &d, &core);
        if (rc != KILN_OK) return rc;
        d = items_world_program(update, true);
        d.user = this;
        if (w->register_program(owner, &d, &socket) != KILN_OK) socket = 0;
        return KILN_OK;
    }

    KilnHandle for_update(const KilnWorldApi* w, void* user) const {
        KilnWorldProgramInfo info{};
        info.size = sizeof info;
        const bool use_socket = socket && w->program_info(socket, &info) == KILN_OK && info.state == KILN_PROGRAM_ACTIVE;
        if ((user == this) != use_socket) return 0;
        return use_socket ? socket : core;
    }
};
}  // namespace kitems
