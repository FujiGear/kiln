/* SPDX-License-Identifier: MIT
 * kiln.items.received v1 (since 0.2.0-dev.32.11): every item that enters a player's inventories, whoever moved it there,
 * with where it came from. Served by kiln-items.dll; a table of its own (kiln.items does not grow). Capability:
 * items.received (the sigdb feature of the same name). Managed face: Kiln.Items (ItemsReceivedEvent, ReceivedKind,
 * Items.ReceivedEventsAvailable). docs/kiln/services/items.md "Items received"; evidence docs/re/items.md section 25.
 *
 * How it works: the first listener installs a hook on the game's inventory commit (the one every inventory change goes
 * through: a pickup, a container take, crafting, a Kiln give or move). For each transaction that really commits (not one
 * the commit rolls back by itself) it reads the op list: the items that arrive, the way the game's own event step counts
 * them, and the items taken. Per player and item it keeps the net: what arrived minus what left the same player in that
 * transaction, so a split, merge, sort, equip or unequip inside one player's inventories is no row; a piece of gear that
 * arrives with its own item entity (one that did not leave that player) is a row whatever else left. A transaction of
 * another world (a hosting player's prediction or client world) is left alone. Nothing runs inside the game's
 * transaction but reads: the rows are queued and delivered on the tick thread in Pre of the next step.
 *
 *   listen  registers fn for every batch of rows. The first listener installs the hook (once; it is never removed and
 *           costs one atomic load per commit while nobody listens). KILN_ERR_UNAVAILABLE: the feature is off on this build
 *           or was turned off (status says why); KILN_ERR_INVALID_ARGUMENT: fn or out_handle is NULL. At most 64 listeners.
 *   end     ends one listener (KILN_ERR_NOT_FOUND: no such handle). Its fn is not called after end returns, unless end
 *           is called from inside its own fn (then this batch's call is the last).
 *   status  fills KilnItemsReceivedStatus (status->size must be at least sizeof).
 *
 * A player is the holder Kiln finds by walking the slot's inventory up its OwnerRelationship (as the game itself does)
 * to the first entity with an InventorySetup that is not an item entity, when that setup has the IsPlayer flag. A chest,
 * a villager, a tamed animal or a player storage holder (kiln_items_storage.h) is no player. */
#ifndef KILN_ITEMS_RECEIVED_H
#define KILN_ITEMS_RECEIVED_H
#include "../kiln_api.h"
#ifdef __cplusplus
extern "C" {
#endif

#define KILN_ITEMS_RECEIVED_SERVICE "kiln.items.received"
#define KILN_ITEMS_RECEIVED_VERSION 1u

/* KilnItemsReceived.kind: where the items came from. Append-only stable codes; a reader treats an unknown code as UNKNOWN. */
enum {
    KILN_RECEIVED_UNKNOWN = 0u,   /* moved in, but nothing in the transaction says from where */
    KILN_RECEIVED_INVENTORY = 1u, /* taken out of another inventory (a chest, a corpse, a villager, another player, a
                                     player storage holder): source = that holder */
    KILN_RECEIVED_WORLD = 2u,     /* picked up or gathered: the game made the items and named the entity they came from (a
                                     loose item, a plant): source = that entity, usually gone after the pickup */
    KILN_RECEIVED_CREATED = 3u,   /* made new with no source: crafting output, a reward, a refund, a Kiln give */
};

/* KilnItemsReceived.flags */
enum {
    KILN_RECEIVED_PICKUP = 0x1u,  /* the game sent its own pickup notice for it (PickupEvent, the "+N" popup, item-obtained
                                     knowledge): the transaction had the pickup bit and this player as its operator */
    KILN_RECEIVED_BY_KILN = 0x2u, /* a kiln.items request committed it (owner and ticket say whose when known) */
    KILN_RECEIVED_GEAR = 0x4u,    /* a piece of gear: pide is its item entity, count 1 */
    KILN_RECEIVED_LEVEL = 0x8u,   /* level and rarity were read (gear, items.gear on this build) */
};

typedef struct KilnItemsReceived {
    KilnEntity player;  /* 0: the player who received it */
    uint32_t item;      /* 4: the item id */
    uint32_t count;     /* 8: how many (the net for that player in that transaction) */
    uint32_t kind;      /* 12: KILN_RECEIVED_* */
    uint64_t slot;      /* 16: where it arrived (KILN_SLOT_ID; plain items: the first slot of the arrival) */
    KilnEntity pide;    /* 24: gear: the item entity (the one the commit created for new gear) */
    uint32_t stamp;     /* 28: gear: its stamp (kiln_items.h "item instances"); 0 when off */
    KilnEntity source;  /* 32: see kind; 0 when none */
    uint32_t flags;     /* 36: KILN_RECEIVED_* flags */
    uint16_t level;     /* 40: LEVEL: the gear's level */
    uint8_t rarity;     /* 42: LEVEL: the gear's rarity (0 Common .. 4 Legendary); 0xFF unknown */
    uint8_t reserved0;  /* 43: 0 */
    uint32_t reserved1; /* 44: 0 */
    KilnOwner owner;    /* 48: BY_KILN: the owner of the kiln.items request (0: Kiln's own work, or not known) */
    uint64_t ticket;    /* 56: BY_KILN: its ticket (0: not known) */
    uint64_t step;      /* 64: the sim step the transaction committed in */
} KilnItemsReceived;

/* Tick thread, Pre of the step after the commits: one call per listener with every row since the last call. The rows
 * are valid during the call. Never called inside a game transaction. */
typedef void(KILN_CALL* KilnItemsReceivedFn)(const KilnItemsReceived* rows, uint32_t count, void* user);

typedef struct KilnItemsReceivedStatus {
    uint32_t size;          /* in: sizeof(KilnItemsReceivedStatus) */
    uint8_t available;      /* 1: listen works (the feature is on and was not turned off) */
    uint8_t hooked;         /* 1: the commit hook is installed (a listener came once) */
    uint16_t reserved;      /* 0 */
    uint32_t listeners;     /* listeners now */
    uint32_t reserved2;     /* 0 */
    uint64_t commits;       /* server-world commits the hook read while someone listened */
    uint64_t rows;          /* rows queued */
    uint64_t dropped;       /* rows dropped: more than 4096 waited for delivery */
    uint64_t truncated;     /* transactions with more than 512 ops or 64 rows (the rest was not read) */
    uint64_t faults;        /* reads inside the hook that faulted (the transaction went on untouched) */
    char detail[160];       /* why it is off; NUL-terminated */
} KilnItemsReceivedStatus;

typedef struct KilnItemsReceivedApi {
    KilnServiceHeader header; /* KILN_ITEMS_RECEIVED_VERSION; append-only */
    KilnResult(KILN_CALL* listen)(KilnOwner owner, KilnItemsReceivedFn fn, void* user, uint64_t* out_handle);
    KilnResult(KILN_CALL* end)(uint64_t handle);
    KilnResult(KILN_CALL* status)(KilnItemsReceivedStatus* out);
} KilnItemsReceivedApi;

#ifdef __cplusplus
}
#endif

#ifdef __cplusplus
static_assert(sizeof(KilnItemsReceived) == 72, "KilnItemsReceived is 72 bytes");
static_assert(offsetof(KilnItemsReceived, slot) == 16 && offsetof(KilnItemsReceived, source) == 32 &&
                  offsetof(KilnItemsReceived, level) == 40 && offsetof(KilnItemsReceived, owner) == 48 &&
                  offsetof(KilnItemsReceived, step) == 64,
              "KilnItemsReceived layout");
static_assert(sizeof(KilnItemsReceivedStatus) == 216 && offsetof(KilnItemsReceivedStatus, commits) == 16 &&
                  offsetof(KilnItemsReceivedStatus, detail) == 56,
              "KilnItemsReceivedStatus layout");
static_assert(offsetof(KilnItemsReceivedApi, listen) == 8 && offsetof(KilnItemsReceivedApi, status) == 24 &&
                  sizeof(KilnItemsReceivedApi) == 32,
              "KilnItemsReceivedApi is 32 bytes on x64");
#endif

#endif /* KILN_ITEMS_RECEIVED_H */
