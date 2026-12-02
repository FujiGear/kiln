// SPDX-License-Identifier: MIT
// kiln.items.received v1 (kiln_items_received.h, 0.2.0-dev.32.11): every item that enters a player's inventories, read
// at the game's inventory commit. The rule is received_logic.h's; this file reads the game (received.cpp).
#pragma once
#include <cstdint>

#include "kiln_api.h"
#include "services/kiln_items_received.h"

namespace kitems {

// The table items.cpp registers.
extern const KilnItemsReceivedApi kReceivedTable;

// Tick thread, Pre: the step this sim step's commits belong to, then the rows queued in the last one to the listeners.
// After the results of kiln.items' own requests (deliver()), so a mod sees its Move's result before the rows it made.
void received_set_step(uint64_t step);
void received_deliver();
// An owner went away: its listeners end.
void received_cancel_owner(KilnOwner owner);
// The server world closed: rows still queued are dropped.
void received_world_closed();

// kiln.items' own work: while a scope lives on a thread, the commits it makes there are kiln.items' (BY_KILN), with the
// request's owner and ticket when known. kiln.items' programs open one per request (owner 0 for their own work).
class ReceivedTag {
public:
    ReceivedTag(KilnOwner owner, uint64_t ticket);
    ~ReceivedTag();
    ReceivedTag(const ReceivedTag&) = delete;
    ReceivedTag& operator=(const ReceivedTag&) = delete;

private:
    bool active_;
    KilnOwner owner_;
    uint64_t ticket_;
};

// The hook's body around one commit: reads `tx`, calls `original(tx)` exactly once, queues the rows. Tests call it with a
// fake commit; the installed hook calls it with the rest of kiln.hooks' chain.
using CommitFn = void (*)(void* tx);
void received_on_commit(void* tx, CommitFn original);

}  // namespace kitems
