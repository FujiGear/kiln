// SPDX-License-Identifier: MIT
// kiln.repl: the game's replication structures (docs/re/network.md, dev.28 replication notes; the dossier's chapter 11,
// §2.2 "Layouts" and §2.6-2.7). The offsets that a game update is most likely to move are captured by sigdb
// (repl/world.objects, repl/obj.stride, repl/obj.client_ctx, repl/obj.pred_ctx, repl/world.slot_mask, repl/world.tick,
// repl/ctx.heap; net/gs.machines; world.storage; spawn/registry.template_map*), so they fail loudly at boot. The ones here
// not yet migrated retain their individual game_values.tsv backlog rows. The captured reader offsets below have no
// historical fallback; a missing capture turns off only what reads it (captured_layout.h), before any game-memory access.
#pragma once
#include <cstddef>
#include <cstdint>
#include "captured_layout.h"

namespace repl {

// ---- send step: one 12-byte item per machine the frame replicates to (Prepare's input) ----
#pragma pack(push, 1)
struct Item12 {
    uint8_t machine;  // machine index (peer & 0x7f)
    uint8_t slot;     // player slot
    uint16_t pad;
    uint32_t max4;    // the session's message size limit on channel 4 / 5 (not a bandwidth budget)
    uint32_t max5;
};
#pragma pack(pop)
static_assert(sizeof(Item12) == 12);
struct ItemList {
    Item12* ptr;
    uint64_t count;
};

// ---- the send callback's batch: one per (machine, channel) ----
struct MsgEntry {          // 32 bytes
    uint8_t type;          // 0 frame, 2 handshake, 4 entity, 5 destroy list
    uint8_t pad[3];
    uint32_t seq;          // what acks name
    uint8_t* data;
    uint64_t size;
    void* trailer;
};
static_assert(sizeof(MsgEntry) == 32 && offsetof(MsgEntry, data) == 8 && offsetof(MsgEntry, size) == 16);
struct Batch {             // 24 bytes
    MsgEntry* msgs;
    uint32_t count;
    uint32_t pad;
    uint8_t machine;       // +0x10
    uint8_t pred;          // +0x11: 0 client channel (4), 1 prediction channel (5)
    uint16_t pad2;
    uint32_t sent;         // +0x14: messages the session accepted (written by the callback)
};
static_assert(sizeof(Batch) == 24 && offsetof(Batch, machine) == 0x10 && offsetof(Batch, sent) == 0x14);
struct CbPair {            // SendCallback's argument
    uintptr_t gs;          // the GameServer
    Batch* batch;
};

struct Slice {
    const uint8_t* ptr;
    uint64_t size;
};

// ---- states (§2.7) ----
struct StateRef {
    uint8_t* state;
    uint8_t temp;
    uint8_t pad[7];
};
// TemplateState's scratch tracker: zero it, set `alloc`, use it for one call, then free every block that is not the
// returned state.
struct Holder {
    void* alloc;
    void* blocks[4];
    uint8_t n;
    uint8_t pad[7];
};
static_assert(sizeof(Holder) == 48);
struct TemplateArgs {
    Holder* holder;
    uintptr_t registry;
    uintptr_t template_info;
    uint8_t pred;
    uint8_t pad[7];
};

// ---- EntityWriter (§2.6) ----
// bool EntityWriter(WriterOut* out, const WriterArgs* args); WriterArgs lives on the queue reader's stack.
inline const int64_t& kWriterWorld = g_read_layout.writer_world;    // World*
inline const int64_t& kWriterEntry = g_read_layout.writer_entry;    // {u32 entity; u8 kind}*
inline const int64_t& kWriterCtx = g_read_layout.writer_ctx;      // the (player, channel) context
constexpr size_t kWriterMaxSize = 0x30;  // u64 channel maximum (0 = none)
inline const int64_t& kWriterTick = g_read_layout.writer_tick;     // u32 server tick
inline const int64_t& kWriterSeq = g_read_layout.writer_seq;      // u32 this message's seq
// (+0x41 u8 the channel, 0 client, 1 prediction: Kiln does not read it)
struct WriterOut {
    uintptr_t record;
    uint8_t* state;
    uint8_t skipped;
};

// ---- a replication context (one per machine and channel; the object's +repl/obj.client_ctx / +repl/obj.pred_ctx) ----
constexpr uintptr_t kCtxHandshakeAcked = 0x1;   // u8: the type-2 handshake was acknowledged
inline const int64_t& kCtxStateMap = g_map_layout.ctx_state_map;       // engine map u32 entity -> PerPlayerState* (g_map_ok)
inline const int64_t& kCtxUnchanged = g_read_layout.ctx_unchanged;    // u64: writer skips because nothing changed
constexpr uintptr_t kCtxNewList = 0x8dba0;      // newly relevant entities, 0x14 bytes each {u32 entity; ...; +0x10 u8 opts}
constexpr uintptr_t kCtxNewCount = 0x92ba0;     // u16 count of that list
constexpr uint32_t kCtxNewEntry = 0x14;
constexpr uint32_t kCtxNewMax = 1000;           // the game's list holds 1024; leave room for the game's own entries

// ---- a replication object (objects + machine * repl/obj.stride) ----
constexpr uintptr_t kObjActive = 0x0;  // u8
constexpr uintptr_t kObjSlot = 0x4;    // u8 player slot

// ---- the GameServer's machine slots (+net/gs.machines, 8 bytes each: u32 peer handle, u8 flags) ----
constexpr uintptr_t kMachineSlotStride = 8;

// ---- the ECS storage (world + world.storage) ----
// u16 mask of live player entities (ids 1..1023, bit (id - 1) mod 16): the server world steps its programs in parallel
// only while it is not 0 (the dossier's chapter 06a §2.4 [static], proposed world/storage.players_mask). The harness
// only logs it (a fake has no player entity).
constexpr uintptr_t kStoragePlayersMask = 0x7ddc0a;

// ---- the component registry R = *(world + world.storage) ----
constexpr uintptr_t kRegDescriptors = 0x08;    // 0x100 bytes per component
constexpr uintptr_t kRegCount = 0x10;          // u64
constexpr uintptr_t kRegSizes = 0xe8;          // u16* per component
constexpr uintptr_t kRegCodecs = 0x118;        // 0x28 bytes per component: pack, unpack, delta, undelta, u8 flag
constexpr uintptr_t kRegReplicated = 0x190;    // 640-bit mask (also world/registry.replicated)
constexpr uintptr_t kRegVersioned = 0x1e0;     // 640-bit mask: a u8 version travels with the component
constexpr uintptr_t kDescStride = 0x100;
constexpr uintptr_t kDescName = 0x00;          // const char*
constexpr uintptr_t kDescNameLen = 0x08;       // u64
constexpr uintptr_t kDescHash = 0x20;          // u32
constexpr uintptr_t kDescUsage = 0xb0;         // u8: & 7 client channel, & 0x38 prediction channel
constexpr uintptr_t kCodecStride = 0x28;
constexpr uint32_t kMaxComponents = 640;

// ---- the engine's open-addressing hash map (g_map_ok) ----
inline const int64_t& kMapBits = g_map_layout.bits;
inline const int64_t& kMapCap = g_map_layout.cap;
inline const int64_t& kMapKeys = g_map_layout.keys;
inline const int64_t& kMapValues = g_map_layout.values;
inline const int64_t& kMapCount = g_map_layout.count;

// The engine's u32 key hash (docs/re/spawn.md; net and spawn read the same maps).
inline uint64_t map_slot(uint32_t key, uint64_t cap) {
    uint32_t x = ((key >> 16) ^ key) * 0x45d9f3bu;
    x = ((x >> 16) ^ x) * 0x45d9f3bu;
    return ((static_cast<uint64_t>(x) >> 16) ^ x) & (cap - 1);
}

// ---- a state blob {u16 size, u16 count, u32 tick, list 1, whole set, data} and its index (StateIndex) ----
constexpr size_t kStateHeader = 8;
constexpr size_t kIndexBytes = 0x7d0;       // the caller's buffer, zeroed before each call
inline const int64_t& kIndexOffsets = g_index_layout.offsets;     // u16 per component index: data at state + 8 + offset
inline const int64_t& kIndexWholeSet = g_index_layout.whole_set;    // 640-bit mask of the entity's whole component set

// ---- entity message header (§2.3) ----
enum : uint32_t { kKindFrame = 0, kKindCreate = 2, kKindUpdate = 3, kKindDestroyList = 4 };
enum : uint8_t { kMsgFrame = 0, kMsgHandshake = 2, kMsgEntity = 4, kMsgList = 5 };

}  // namespace repl
