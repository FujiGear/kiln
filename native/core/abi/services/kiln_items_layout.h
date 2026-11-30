/* SPDX-License-Identifier: MIT
 * kiln.items.layout v1: equipment layouts, one all-or-nothing change of a player's worn gear together with the player's
 * own backpack and PlayerStorage cells (GitHub issue 168, on top of player storage, issue 128). Since 0.2.0-dev.32.1
 * (mod API unchanged: an additive table). Served by kiln-items.dll. Usage: docs/kiln/services/items.md "Equipment
 * layouts". Managed face: Kiln.Items (Items.EquipLayout, GearLayout, GearLayoutResult).
 *
 * What a layout is. Up to 20 gear slots (keen::EquipmentSlot 0-11, 13, 21 and 22: vanity, armour, rings, the shield, the
 * hook and the glider; not the ranged weapon 12 nor the arrow, spell and bait slots 14-16, whose items the game selects
 * where they lie (their equip moves nothing), nor the backpack 23, whose contents move with it; each slot once, so 15 at
 * most), each with what it is expected to hold now (nothing, or one
 * item entity with its kiln.items stamp), what it gets (nothing: an explicit clear, or one item entity from a named
 * cell), and, for a worn item, the cell it goes back to (its return cell). Plus up to 32 cells that must be empty now
 * (explicit empties). Every cell is one of the player's own: a backpack cell (a Generic page of the player's inventory
 * tree, the worn bag's pages included; not an equipment page, not an action bar) or a cell of one of the player's own
 * storages (kiln.items.storage), never one an equipment selection names (an item selected where it lies, or a spent
 * stack's empty cell: refusal NOT_HERE), except the explicit ranged tail's expected slot-12 cell. A return cell must be
 * empty now, or be the source cell of an item the layout
 * equips.
 *
 * One request is ONE inventory transaction inside kiln_items_equip, in the same queue, decision and checks as an
 * equipment set (kiln_items.h "equipment sets"): FIFO with the player's single equips and sets, one PlayerEquippingEvent
 * (kiln.decisions kind 18, the layout's slots as a set's entries: what each slot gets) for the whole layout, the
 * player's session checked again in the Pre it runs in, every expectation checked again inside the program against the
 * state the transaction starts from, every step staged on one transaction, the terminal state compared: either every
 * named slot and cell is as the layout asks, or the transaction is rolled back and the worn gear AND the storages are
 * compared byte for byte with the state before it. The steps are the game's own: a removal is what the game's unequip
 * does (its selection removal, then its slot transfer), only into the declared cell instead of the first free backpack
 * cell; a fill is the game's equip into a slot that is empty at that moment (never a swap); an item that must pass
 * through a cell on the way (an item that returns into the cell its replacement comes from) uses one of the explicit
 * empty cells and leaves it empty. docs/re/items.md section 24 has the evidence.
 *
 * Results (KilnLayoutResultV1): the set's statuses (KILN_SET_*). KILN_SET_INVARIANT_FAILURE with
 * KILN_SET_RESULT_MAY_HAVE_MUTATED is the indeterminate result: the transaction left the inventories neither as asked
 * nor as before, or the game faulted inside it; read the state back before retrying (equipment sets, layouts and single
 * equips are off until the server, or the hosting player's game, restarts). KILN_SET_UNAVAILABLE without that flag:
 * nothing changed (layouts went off, or a storage the layout names cannot be changed now: player storage persistence
 * unavailable, or the storage going away; asked at the call and again inside the program, as a single equip from a
 * storage cell). Every other status changed nothing, except DONE (everything as asked). Saving: the worn gear is in the
 * character, the storages in Kiln.Saves' store paired with a witness of the character's captured inventory
 * (docs/kiln/services/player-storage.md): both are captured at the next save from the same game state; after a rejoin
 * PlayerStorageStatus.Paired says whether the copy matched. */
#ifndef KILN_ITEMS_LAYOUT_H
#define KILN_ITEMS_LAYOUT_H

#include "kiln_items.h"

#ifdef __cplusplus
extern "C" {
#endif

#define KILN_ITEMS_LAYOUT_SERVICE "kiln.items.layout"
#define KILN_ITEMS_LAYOUT_VERSION 1u

#define KILN_LAYOUT_MAX_SLOTS 20u
#define KILN_LAYOUT_MAX_EMPTIES 32u
#define KILN_LAYOUT_MAX_CELLS 64u /* cell changes a result reports */

/* KilnLayoutSlotV1.worn_kind / incoming_kind */
#define KILN_LAYOUT_NOTHING 0u
#define KILN_LAYOUT_ITEM 1u

/* One gear slot. worn_kind NOTHING: the slot must be empty now (worn_* and return_cell 0). worn_kind ITEM: the slot must
 * hold this item entity (worn_entity, worn_item, worn_stamp: the zero-extended kiln.items stamp), which goes to
 * return_cell. incoming_kind NOTHING: the slot is empty afterwards (an explicit clear; with worn_kind NOTHING the entry is
 * an expectation only). incoming_kind ITEM: this item entity, now in source_cell, is worn in the slot afterwards. */
typedef struct KilnLayoutSlotV1 {
    uint32_t size;          /* sizeof(KilnLayoutSlotV1) */
    uint8_t equipment_slot; /* keen::EquipmentSlot 0-11, 13, 21, 22 */
    uint8_t worn_kind, incoming_kind, reserved;
    uint32_t worn_entity, worn_item;
    uint64_t worn_stamp;
    uint64_t return_cell;   /* KilnSlotId */
    uint32_t incoming_entity, incoming_item;
    uint64_t incoming_stamp;
    uint64_t source_cell;   /* KilnSlotId */
} KilnLayoutSlotV1;          /* 56 */

#define KILN_LAYOUT_REQUEST_DRY_RUN 1u /* run the transaction and roll it back, never commit */
#define KILN_LAYOUT_REQUEST_RANGED (1u << 1) /* since dev.32.2: the request's ranged tail is present */
#define KILN_LAYOUT_REQUEST_V1_SIZE 112u /* the original prefix, accepted unchanged */

/* Since 0.2.0-dev.32.2: staff/bow selection (slot 12), separate from the gear slots above. Wands are MainHand (25),
 * not covered. Entity 0 means nothing (its item/stamp/cell fields are 0); otherwise use a kiln.items-stamped identity.
 * expect_cell is the current raw selection. The incoming item is in source_cell or already in final_cell. final_cell
 * must be a linked backpack cell, never PlayerStorage; 0 clears the selection. old_return is optional (0 leaves the old
 * weapon in place). An exchange uses a named empty scratch cell. Deselect first, moves, select last: one transaction. */
typedef struct KilnLayoutRangedV1 {
    uint32_t size, reserved;
    uint32_t expect_entity, expect_item;
    uint64_t expect_stamp, expect_cell;
    uint32_t want_entity, want_item;
    uint64_t want_stamp, source_cell, final_cell, old_return;
} KilnLayoutRangedV1; /* 72 */

/* A request. The scope binds it to one session: this process (process_session), the server world (world_epoch) and the
 * player's life (identity, kiln.decisions' KilnEventEntityKey as Kiln.Items' EquipmentSetScope carries it): any other is
 * refused with KILN_ERR_NOT_FOUND before anything is read. origin_owner: as KilnSetRequestV1 (Kiln's managed bridge,
 * owner 0, names the asking mod; any other caller names 0 or itself). */
typedef struct KilnLayoutRequestV1 {
    uint32_t size;          /* sizeof(KilnLayoutRequestV1) */
    uint32_t player;
    uint32_t flags;         /* KILN_LAYOUT_REQUEST_*; other bits are refused */
    uint32_t slot_count;    /* 1..20, or 0 when ranged is present */
    const KilnLayoutSlotV1* slots;
    const uint64_t* empty_cells; /* empty_count KilnSlotIds that must be empty now */
    uint32_t empty_count;   /* 0..32 */
    uint32_t reserved;
    KilnOwner origin_owner;
    uint64_t world_epoch;
    uint8_t process_session[16];
    KilnEventEntityKey identity;
    /* Read only when size >= 120 AND KILN_LAYOUT_REQUEST_RANGED is set; otherwise this tail is never read. */
    const KilnLayoutRangedV1* ranged;
} KilnLayoutRequestV1;       /* 120; the original 112-byte prefix is unchanged */

/* One cell a committed layout changed (a return, source or explicit empty cell), before and after. */
typedef struct KilnLayoutCellChangeV1 {
    uint64_t cell;
    KilnSetSlotValueV1 before, after; /* inventory_slot is the cell; 0 when empty */
} KilnLayoutCellChangeV1;    /* 72 */

/* set: status, flags, refusal, reason, the failed step and the equipment slots a commit changed, as a set's result
 * (failed_operation is the layout step). cells: the cells a commit changed. */
typedef struct KilnLayoutResultV1 {
    KilnSetResultV1 set;
    uint32_t cell_count, step_count; /* step_count: the steps the plan has (removals, fills, passes through a cell) */
    KilnLayoutCellChangeV1 cells[KILN_LAYOUT_MAX_CELLS];
} KilnLayoutResultV1;

typedef void(KILN_CALL* KilnLayoutDoneV1)(const KilnLayoutResultV1* result, void* user);

/* KilnSetResultV1.refusal codes a layout adds (the set's codes keep their meaning) */
#define KILN_SET_REFUSAL_FILTERED 15u /* an item would land in a storage cell whose filter refuses it */

typedef struct KilnItemsLayoutApiV1 {
    KilnServiceHeader header; /* { sizeof(KilnItemsLayoutApiV1), KILN_ITEMS_LAYOUT_VERSION } */
    /* Whether layouts can run now (available: equipment sets can, the game's selection removal and slot transfer were
     * matched on this build: feature items.give_equip, and player storage when a storage cell is named), and the
     * counters of the equipment sets' queue they share. Any thread. */
    KilnResult(KILN_CALL* status)(KilnSetStatusV1* out);
    /* Checks the request now (tick thread, Pre or Post: KILN_ERR_WRONG_THREAD otherwise) against the player's inventory
     * tree and the storages its cells name, and queues it. KILN_OK with *ticket: `done` runs exactly once, on the tick
     * thread in Pre (or when the world stops), with a result valid during the call; a layout every entry of which holds
     * already ends NO_CHANGE, a stale expectation STALE_SNAPSHOT (refusal STALE), a form Kiln refuses REFUSED (cells of
     * more than 8 storages: refusal SHAPE), a storage that cannot be changed now UNAVAILABLE, all four without a decision
     * or a transaction, in the next Pre. KILN_ERR_INVALID_ARGUMENT: a malformed request (a slot outside
     * 0-11, 13, 21, 22 or named twice, kinds and fields that disagree, a cell named twice in one role, an item both worn and
     * incoming, more than 20 slots or 32 empties, bad flags). KILN_ERR_NOT_FOUND: another process, world or life of the
     * player (the scope), or no such player. KILN_ERR_BUFFER_TOO_SMALL: 256 sets and layouts are waiting.
     * KILN_ERR_UNAVAILABLE: see status. cancel_owner / set_cancel of kiln.items apply to its ticket as to a set's. */
    KilnResult(KILN_CALL* apply)(KilnOwner owner, const KilnLayoutRequestV1* request, KilnLayoutDoneV1 done, void* user,
                                 uint64_t* ticket);
    /* Since dev.32.2, at offset 24: largest supported request size (120 for the ranged tail). Check header.size first.
     * The original status/apply prefix stays 24 bytes; an older table does not support KILN_LAYOUT_REQUEST_RANGED. */
    uint32_t request_size;
    /* Append new rows here. */
} KilnItemsLayoutApiV1;

#ifdef __cplusplus
}

static_assert(sizeof(KilnLayoutSlotV1) == 56, "KilnLayoutSlotV1 is 56 bytes");
static_assert(sizeof(KilnLayoutRangedV1) == 72, "KilnLayoutRangedV1 is 72 bytes");
static_assert(sizeof(KilnLayoutRequestV1) == 120 && offsetof(KilnLayoutRequestV1, ranged) == 112, "KilnLayoutRequestV1 keeps its 112-byte prefix");
static_assert(sizeof(KilnLayoutCellChangeV1) == 72, "KilnLayoutCellChangeV1 is 72 bytes");
static_assert(sizeof(KilnLayoutResultV1) == sizeof(KilnSetResultV1) + 8 + 72 * KILN_LAYOUT_MAX_CELLS, "KilnLayoutResultV1 layout");
static_assert(sizeof(KilnItemsLayoutApiV1) == 32 && offsetof(KilnItemsLayoutApiV1, request_size) == 24, "KilnItemsLayoutApiV1 keeps its 24-byte prefix");
#endif
#endif /* KILN_ITEMS_LAYOUT_H */
