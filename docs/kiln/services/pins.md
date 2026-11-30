<!-- SPDX-License-Identifier: MIT -->
# Personal map pins

`kiln.pins` v1, published by `kiln-markers.dll`, reads the **current player's own character map pins**. These are the
pins the game saves with that character, not [session markers](markers.md) drawn by a mod. A client hosting a world
is still a client; a dedicated server cannot read another player's personal pins and answers `KILN_ERR_UNAVAILABLE`.
Sharing pins is a mod's choice, not automatic framework replication.

## Read-only for now

The native contract is [kiln_pins.h](../../../native/core/abi/services/kiln_pins.h). This build implements `status`,
`snapshot`, `subscribe` and `unsubscribe`. There is no managed facade yet. `create` and `remove` always return
`KILN_ERR_UNAVAILABLE`, set an offered ticket output to zero and never schedule a completion callback. Status explains
that writes are **"not in this build yet"**. Declaring those members does not make mutation available.

Status exposes separate read, events, create and remove capability bits. Read becomes available only when the client
executable guards, fixed layout and lifecycle/tick prerequisites pass, a registry is reachable and its list can be
copied safely. Events additionally require owner validation and the core's owner-retiring observer. Both write bits
remain off. Before the first successful client tick, in menus, after a world stops, or after a bad read, snapshot is
unavailable rather than returning stale pins. A later valid sample can recover.

## Snapshots

All API calls may run on any thread; they read Kiln-owned copies, never traverse the game list on the caller's thread.
Set the size of each input/output structure. First call `snapshot` with a null output, capacity zero and a count
pointer. Allocate that many `KilnPin` elements and initialize every element's size, then copy. The count is the total
required; a short buffer returns `KILN_ERR_BUFFER_TOO_SMALL` and writes no elements. Retry if the count changed.

Each record includes a Kiln id, signed 32.32 fixed-point metre coordinates, marker-type id, colour scheme and a counted
name. Divide a coordinate by 4294967296 to express it in metres. The name holds up to 128 bytes and is **not required
to be NUL-terminated**; use its length, not `strlen`. Kiln copies exactly those bytes, including an embedded zero, and
zeros unused output bytes. It never retains the borrowed name view used by the game's UI.

Colours 0 through 7 are White, Red, Green, Blue, Yellow, Purple, Turquoise and Black. Type ids refer to the game's
marker types; this service does not turn them into session-marker keys or arbitrary RGBA values.

## Sampled events and identity

The existing client **Post** samples once per tick, after the game has updated. It resolves the current client world's
`G38UiPlayData` singleton afresh, then reads the published personal registry. An unchanged registry generation avoids
all list-header/node traversal. A changed generation copies and validates the complete list before publishing it or
calling subscribers. The engine pool has 1024 slots; a larger count, a cycle, duplicated/out-of-range slots, inconsistent
links, invalid payload or an unreadable pointer makes the entire snapshot unavailable. Nothing partial is published.
The map does not have to be open.

Subscribe under the mod's live owner. Events carry immutable before/after copies valid for the callback and increasing
process-local sequence numbers. A subscription has no historical replay; use snapshot for the initial state. A
subscription already present at the first sample receives `RESET` then `ADDED` records. Registry/session replacement
likewise starts a new epoch with `RESET`. Loss invalidates the snapshot immediately and queues `RESET` for the next
client Post. Callbacks run on the client tick thread after the walk, outside game code and watcher locks. A faulting
subscription is removed; owner revocation removes that owner's subscriptions without deleting any pins. Unsubscribe
waits for a callback on another thread; self-unsubscribe returns without waiting on itself.

Events are **sampled, not lossless**: an add+remove inside one tick is not reported. An edited pin is reported as
removed + added with a new id. A changed payload in an existing slot cannot be distinguished from removal followed
by pool-slot reuse, even when the node address is the same. Unchanged payload keeps its id; an invisible remove/create
of an identical payload cannot be detected. `CHANGED` remains reserved in the ABI and is never emitted until a native
edit path is qualified.

An id is a nonzero Kiln epoch/serial pair, **not a native pool slot**, and does not survive reload or process restart.
Do not save it for the next session. Pins themselves remain character data owned by the player: unloading the mod
never deletes them. Future successful creation will mean acceptance into the game's data, not an immediate disk or
cloud write; actual durability remains the game's normal character-save cycle.

## Qualified registry publication

On client build 26430625, instructions at RVA `0x3af173` load the registry from client-state `+0x3e80`, and the store at
`0x3af17a` publishes it at `G38UiPlayData+0x4667f0`. The sigdb publication probe captures and checks both offsets.
`pins/Generation` and `pins/ListHeader` are independently guarded qualified getters. Reads/calls and every node copy
use structured-exception guards on Windows. No game executable is launched by the static qualification tests.

Host tests verify the pure walker/diff and service on fake lists/owners. Cross-building proves compilation, not a
real client's save/reload behavior. Real-client behavior remains unverified for this step.
