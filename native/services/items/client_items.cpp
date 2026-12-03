// SPDX-License-Identifier: MIT
// gate: binder inventoryState (kiln.items.client: the client world's inventories read; the local player's own transfer requests handed to the game client's UI dispatcher, which the server checks and performs)
// kiln.items.client (since 0.2.0-dev.32.13): a game client's own view of inventories, and the local player's item moves
// sent the way the game's inventory and chest windows send them, so a joined player's mods work on any server. ABI:
// native/core/abi/services/kiln_items_client.h; pure part: client_items_logic.h (host test tests/client_items_test.cpp);
// symbols: sigdb client.d/client-item-moves.json (tools/sigport/tests/test_client_item_moves.py).
//
// Credit: GreeneyeDS's MIT mods Quick Deposit (enshrouded-quick-deposit src/client.cpp) and Find (find-enshrouded
// src/find.cpp) found the path: the per-frame UI command loop, the client behind the application, the UI dispatcher and
// its transfer command. Kiln reads every value of it per build (sigdb, kiln.types by name) instead of compiling them in.
//
// Reads run on the client world's thread through kiln.items' own readers (engine.h read_inventory / scan_inventories,
// names.cpp) on the client world: nothing is written. Moves: the first submit checks the path against the build's
// reflection and hooks the UI loop's entry; from then on, at the start of each run of the loop (the game's main thread),
// at most one queued move is built into the game's UI command and handed to UiDispatch, exactly where the game's own
// windows' commands go. The game makes the TransferItemToInventoryEvent and sends it in the local player's input; the
// server checks and runs it. Kiln writes no inventory and no input here.
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <unordered_set>
#include <vector>

#include "../world/transform_layout.h"
#include "client_items.h"
#include "client_items_logic.h"
#include "engine.h"
#include "kiln_game_enum.hpp"
#include "kiln_hook.hpp"
#include "names.h"
#include "services/kiln_caps.h"
#include "services/kiln_client.h"
#include "services/kiln_hooks.h"
#include "services/kiln_items_client.h"
#include "xfer.h"

namespace kitems {
namespace {

namespace cm = client_moves;
#define CILOGI(...) items_log(KILN_LOG_INFO, __VA_ARGS__)
#define CILOGW(...) items_log(KILN_LOG_WARN, __VA_ARGS__)

constexpr const char* kMoves = "items.client_moves";  // the sigdb feature (client-item-moves.json)
constexpr const char* kReads = "items.client_reads";  // this service's row for the reads
constexpr const char* kEvent = "keen::ecs::TransferItemToInventoryEvent";
constexpr const char* kActions = "keen::InventoryActionType";
constexpr const char* kFlags = "keen::ecs::TransferItemToInventoryFlag";
// KILN_ITEMS_CLIENT_AMOUNT_* and _FLAG_* name the game's values; kiln.types gives their numbers on each build
constexpr const char* kActionNames[5] = {"One", "Half", "All", "CustomAmount", "Destroy"};
constexpr const char* kFlagNames[6] = {nullptr, "RefillStacks", "MoveAllStacks", "ToActionbar", "ToBackpack", "Gifting"};

// What the transfer case writes where (sigdb captures), and the event field each must be (kiln.types, by name).
struct EventField {
    const char* capture;
    const char* field;
    uint32_t width;  // the case's store (pinned by the sigdb pattern): the field's size must be it
};
constexpr EventField kEventFields[] = {
    {"clientitems/event.player", "playerEntityId", 4}, {"clientitems/event.target", "targetInventoryId", 4},
    {"clientitems/event.target_slot", "targetSlotId", 8}, {"clientitems/event.source", "sourceInventoryId", 4},
    {"clientitems/event.source_slot", "sourceSlotId", 8}, {"clientitems/event.type", "type", 1},
    {"clientitems/event.flags", "flags", 1}, {"clientitems/event.amount", "amount", 2},
};
constexpr int kEventFieldCount = sizeof kEventFields / sizeof kEventFields[0];

using DispatchFn = void (*)(void* client, uint8_t* cmd);

const KilnApi* g_api = nullptr;
KilnOwner g_owner = 0;
std::atomic<const KilnClientApi*> g_client{nullptr};
std::atomic<bool> g_reads{false};
std::atomic<int> g_moves{0};  // 0 off (not resolved), 1 resolved (checked at the first submit), 2 checked and hooked
std::atomic<bool> g_off{false};  // latched off until the game restarts: a failed check or a fault
std::atomic<uint32_t> g_pending{0};  // queued + in flight: the UI loop reads it without the lock
std::atomic<uint64_t> g_sent{0};

std::mutex g_mu;  // the queue, the detail, the retired owners, the first-submit checks
cm::Queue g_queue;
std::unordered_set<KilnOwner> g_retired;
char g_detail[160] = "not resolved yet";

// Set by resolve (before any submit) and ensure_checked (under g_mu, before g_moves = 2): read after that.
cm::CommandLayout g_cmd;
cm::GameValues g_values;
int64_t g_client_host = 0, g_host_client = 0, g_client_world = 0, g_event_size = 0;
int64_t g_event_at[kEventFieldCount] = {};
uint8_t g_command = 0;
uintptr_t g_loop = 0;
DispatchFn g_dispatch = nullptr;
kiln::RawHook g_hook;

KilnStr str(const char* s) { return KilnStr{s, std::strlen(s)}; }
uint64_t now_ms() { return GetTickCount64(); }
bool cst(const char* n, int64_t* out) { return g_api->constant(str(n), out) == KILN_OK; }
bool sym(const char* n, uintptr_t* out) { return g_api->symbol(str(n), out) == KILN_OK && *out; }

void set_detail_locked(const char* why) { std::snprintf(g_detail, sizeof g_detail, "%s", why); }

void report(const char* row, uint32_t state, uint32_t reason, const char* why) {
    const auto* caps = static_cast<const KilnCapsApi*>(g_api ? g_api->service(str(KILN_CAPS_SERVICE), KILN_CAPS_VERSION) : nullptr);
    if (caps && caps->report) caps->report(g_owner, str(row), state, reason, str(why));
}

// Moves off until the game restarts, with the row saying why. Takes g_mu unless the caller holds it.
void latch_off(uint32_t reason, const char* why, bool locked) {
    g_off = true;
    CILOGW("client moves are off: %s", why);
    report(kMoves, KILN_CAP_UNAVAILABLE, reason, why);
    if (locked) {
        set_detail_locked(why);
        g_queue.drop(KILN_ITEMS_CLIENT_MOVE_DROPPED);
        g_pending = g_queue.queued();
        return;
    }
    std::lock_guard lock(g_mu);
    set_detail_locked(why);
    g_queue.drop(KILN_ITEMS_CLIENT_MOVE_DROPPED);
    g_pending = g_queue.queued();
}

const KilnClientApi* client_api() {
    const KilnClientApi* c = g_client.load(std::memory_order_acquire);
    if (!c && g_api) {
        c = static_cast<const KilnClientApi*>(g_api->service(str(KILN_CLIENT_SERVICE), KILN_CLIENT_VERSION));
        g_client.store(c, std::memory_order_release);
    }
    return c;
}

bool client_state(KilnClientState* cs) {
    *cs = KilnClientState{};
    cs->size = sizeof *cs;
    const KilnClientApi* c = client_api();
    return c && c->state && c->state(cs) == KILN_OK;
}

// ---- guarded game reads and the one game call (no C++ objects with destructors inside __try) ----
bool copy_guarded(void* dst, uintptr_t src, size_t n) {
    __try {
        std::memcpy(dst, reinterpret_cast<const void*>(src), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The exe's mapped size (its PE header), 0 when unreadable.
uint64_t image_size(uintptr_t base) {
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS64 nt{};
    if (!base || !copy_guarded(&dos, base, sizeof dos) || dos.e_magic != IMAGE_DOS_SIGNATURE) return 0;
    if (!copy_guarded(&nt, base + static_cast<uintptr_t>(dos.e_lfanew), sizeof nt) || nt.Signature != IMAGE_NT_SIGNATURE) return 0;
    return nt.OptionalHeader.SizeOfImage;
}

// The command id of UiDispatch's transfer case: its address looked up in the dispatcher's two tables (image-relative).
uint32_t find_command(uintptr_t transfer_case, int64_t last, int64_t index_at, int64_t cases_at, char* why, size_t cap) {
    const auto base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const uint64_t size = image_size(base);
    // command ids are a byte (the dispatcher's movzx): at most 256 of them
    if (!size || last < 0 || last > 0xFF || index_at <= 0 || cases_at <= 0 ||  // kiln-game-value: not a game value: a byte's range
        static_cast<uint64_t>(index_at) + static_cast<uint64_t>(last) + 1 > size || transfer_case <= base ||
        transfer_case - base >= size) {
        std::snprintf(why, cap, "UiDispatch's tables are not inside the game's image");
        return 0;
    }
    const uint32_t count = static_cast<uint32_t>(last) + 1;
    std::vector<uint8_t> index(count);
    if (!copy_guarded(index.data(), base + static_cast<uintptr_t>(index_at), count)) {
        std::snprintf(why, cap, "UiDispatch's index table could not be read");
        return 0;
    }
    const uint32_t case_count = static_cast<uint32_t>(*std::max_element(index.begin(), index.end())) + 1;
    std::vector<uint32_t> cases(case_count);
    if (static_cast<uint64_t>(cases_at) + 4ull * case_count > size ||
        !copy_guarded(cases.data(), base + static_cast<uintptr_t>(cases_at), 4ull * case_count)) {
        std::snprintf(why, cap, "UiDispatch's case table could not be read");
        return 0;
    }
    const uint32_t id = cm::command_of(index.data(), count, cases.data(), case_count, static_cast<uint32_t>(transfer_case - base));
    if (!id) std::snprintf(why, cap, "no command id of UiDispatch leads to its transfer case");
    return id;
}

// [[app + app.client_host] + host.client] = the game client; [client + client.world] = its world. -1: a fault.
int client_of(uintptr_t app, uintptr_t* client, uintptr_t* world) {
    __try {
        *client = *world = 0;
        const uintptr_t host = *reinterpret_cast<const uintptr_t*>(app + static_cast<uintptr_t>(g_client_host));
        if (!host) return 0;
        *client = *reinterpret_cast<const uintptr_t*>(host + static_cast<uintptr_t>(g_host_client));
        if (!*client) return 0;
        *world = *reinterpret_cast<const uintptr_t*>(*client + static_cast<uintptr_t>(g_client_world));
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

bool dispatch(uintptr_t client, uint8_t* cmd) {
    __try {
        g_dispatch(reinterpret_cast<void*>(client), cmd);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

struct TransformRead {
    uintptr_t world;
    KilnEntity entity;
    uint8_t bytes[kw::kTransformMinSize];
    bool found;
};
bool read_transform(TransformRead* r) {
    __try {
        PtrSize ps{};
        E.get_component(&ps, r->world, kw::kCurrentTransformHash, r->entity);
        r->found = ps.ptr && ps.size >= kw::kTransformMinSize;
        if (r->found) std::memcpy(r->bytes, ps.ptr, kw::kTransformMinSize);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// ---- the moves ----

// The first submit: the event's layout and the values against the build's reflection, then the UI loop's hook. Under
// g_mu. KILN_OK once checked and hooked; KILN_ERR_UNAVAILABLE otherwise (kiln.types not loaded yet is not latched).
void hk_loop(void* app);
KilnResult ensure_checked() {
    if (g_off.load()) return KILN_ERR_UNAVAILABLE;
    const int moves = g_moves.load(std::memory_order_acquire);
    if (moves == 2) return KILN_OK;
    if (moves != 1) return KILN_ERR_UNAVAILABLE;
    const KilnTypesApi* t = kiln::game_enum::types(g_api);
    if (!t) {
        set_detail_locked("kiln.types is not loaded: the event's layout cannot be checked yet");
        return KILN_ERR_UNAVAILABLE;
    }
    char why[160] = "";
    if (kiln::game_enum::type_size(t, kEvent) != static_cast<uint64_t>(g_event_size))
        std::snprintf(why, sizeof why, "the event the transfer case allocates is not %s's size", kEvent);
    for (int i = 0; i < kEventFieldCount && !why[0]; ++i) {
        uint64_t at = 0;
        uint32_t size = 0;
        if (!kiln::game_enum::field(t, kEvent, kEventFields[i].field, &at, &size) ||
            at != static_cast<uint64_t>(g_event_at[i]) || size != kEventFields[i].width)
            std::snprintf(why, sizeof why, "the transfer case writes %s where the build's reflection does not have it",
                          kEventFields[i].field);
    }
    for (int i = 0; i < 4 && !why[0]; ++i) {  // One, Half, All, CustomAmount: the moves need every one
        const int64_t v = kiln::game_enum::value(t, kActions, kActionNames[i]);
        if (v < 0 || v > 0xFF)  // kiln-game-value: not a game value: the event's type is one byte (checked above)
            std::snprintf(why, sizeof why, "%s has no %s on this build", kActions, kActionNames[i]);
        else
            g_values.amount[i] = static_cast<int>(v);
    }
    if (why[0]) {
        latch_off(KILN_CAP_REASON_SYMBOL_MISSING, why, true);
        return KILN_ERR_UNAVAILABLE;
    }
    {  // Destroy, and each flag: one this build does not name refuses only the moves that ask for it
        const int64_t v = kiln::game_enum::value(t, kActions, kActionNames[KILN_ITEMS_CLIENT_AMOUNT_DESTROY]);
        g_values.amount[KILN_ITEMS_CLIENT_AMOUNT_DESTROY] = v >= 0 && v <= 0xFF ? static_cast<int>(v) : -1;  // kiln-game-value: not a game value: one byte
    }
    for (int i = 1; i < 6; ++i) {
        const int64_t v = kiln::game_enum::value(t, kFlags, kFlagNames[i]);
        g_values.flag[i] = v >= 0 && v < 8 ? static_cast<int>(v) : -1;  // kiln-game-value: not a game value: a bit of the event's one-byte flags
    }
    if (!g_hook.install(g_api, g_owner, g_loop, reinterpret_cast<void*>(&hk_loop), "clientitems/UiCommandLoop")) {
        std::snprintf(why, sizeof why, "hooking the UI command loop failed: %s", g_hook.error() ? g_hook.error() : "unknown");
        latch_off(KILN_CAP_REASON_FAULTED, why, true);
        return KILN_ERR_UNAVAILABLE;
    }
    set_detail_locked("");
    g_moves.store(2, std::memory_order_release);
    CILOGI("client moves: the UI command loop is hooked (transfer command 0x%02x)", g_command);
    return KILN_OK;
}

// At the start of a run of the UI command loop (the main thread): at most one queued move goes to the game.
void pump(uintptr_t app) {
    if (g_off.load() || g_moves.load(std::memory_order_acquire) != 2) return;
    if (!g_api->on_world_thread(KILN_WORLD_CLIENT)) return;
    KilnClientState cs;
    if (!client_state(&cs)) return;
    const uintptr_t world = g_api->world(KILN_WORLD_CLIENT);
    const uint64_t now = now_ms();
    cm::Entry e;
    {
        std::lock_guard lock(g_mu);
        const bool took = g_queue.take(now, cs.client_steps, &e);
        g_pending = g_queue.queued();
        if (!took) return;
    }
    uint32_t state = KILN_ITEMS_CLIENT_MOVE_DROPPED;
    const char* why = nullptr;
    if (e.session != cs.client_session) {
        why = "a move was dropped: the client session changed before it was due";
    } else if (!world || !cs.local_player) {
        why = "a move was dropped: no client world or local player when it was due";
    } else {
        uintptr_t client = 0, client_world = 0;
        if (client_of(app, &client, &client_world) < 0) {
            latch_off(KILN_CAP_REASON_FAULTED, "reading the game client from the UI command loop faulted", false);
        } else if (!client || !client_world) {
            why = "a move was dropped: the game client had no world when it was due";
        } else if (client_world != world) {
            latch_off(KILN_CAP_REASON_SYMBOL_MISSING,
                      "the game client's world (clientitems/app.client_host, host.client, client.world) is not Kiln's client world",
                      false);
        } else {
            alignas(16) uint8_t cmd[cm::kBuffer];
            if (!cm::encode(g_cmd, g_command, g_values, e.move, cmd))
                why = "a move was dropped: a value it needs is not on this build";
            else if (!dispatch(client, cmd))
                latch_off(KILN_CAP_REASON_FAULTED, "the game's UI dispatcher faulted on a move", false);
            else
                state = KILN_ITEMS_CLIENT_MOVE_SENT;
        }
    }
    std::lock_guard lock(g_mu);
    g_queue.finish(e, state, cs.client_steps, now);
    g_pending = g_queue.queued();
    if (why) set_detail_locked(why);
    if (state == KILN_ITEMS_CLIENT_MOVE_SENT) g_sent.fetch_add(1, std::memory_order_relaxed);
}

void hk_loop(void* app) {
    if (g_pending.load(std::memory_order_relaxed)) pump(reinterpret_cast<uintptr_t>(app));
    g_hook.call<void>(app);
}

void KILN_CALL on_world(const KilnWorldEvent* ev, void*) {
    if (!ev || ev->kind != KILN_WORLD_CLIENT) return;
    if (ev->event != KILN_WORLD_STARTED && ev->event != KILN_WORLD_STOPPING) return;
    names_client_world_closed();  // the next world has its own string table
    std::lock_guard lock(g_mu);
    if (g_queue.drop(KILN_ITEMS_CLIENT_MOVE_DROPPED)) set_detail_locked("queued moves were dropped: their client world stopped");
    g_pending = g_queue.queued();
}

void KILN_CALL on_owner_retiring(KilnOwner retiring, void*) {
    std::lock_guard lock(g_mu);
    g_retired.insert(retiring);
    g_queue.drop(KILN_ITEMS_CLIENT_MOVE_CANCELLED, retiring);
    g_pending = g_queue.queued();
}

bool retired(KilnOwner owner) {
    std::lock_guard lock(g_mu);
    return g_retired.count(owner) != 0;
}

// ---- the table ----

KilnResult KILN_CALL t_status(KilnItemsClientStatus* out) {
    if (!out || out->size != sizeof *out) return KILN_ERR_INVALID_ARGUMENT;
    std::memset(out, 0, sizeof *out);
    out->size = sizeof *out;
    const bool client = g_api && g_api->side() == KILN_SIDE_CLIENT;
    const int moves = g_moves.load(std::memory_order_acquire);
    out->reads = client && g_reads.load();
    out->moves = client && moves != 0 && !g_off.load();
    out->world = client && g_api->world(KILN_WORLD_CLIENT) != 0;
    out->hooked = moves == 2 && !g_off.load();
    out->command = out->moves ? g_command : 0;
    out->sent = g_sent.load();
    std::lock_guard lock(g_mu);
    out->queued = g_queue.queued();
    std::snprintf(out->detail, sizeof out->detail, "%s", g_detail);
    return KILN_OK;
}

// The reads' common refusals; *world is the client world on success.
KilnResult reads_gate(uintptr_t* world) {
    *world = 0;
    if (!g_api || g_api->side() != KILN_SIDE_CLIENT || !g_reads.load()) return KILN_ERR_UNAVAILABLE;
    if (!g_api->on_world_thread(KILN_WORLD_CLIENT)) return KILN_ERR_WRONG_THREAD;
    *world = g_api->world(KILN_WORLD_CLIENT);
    return *world ? KILN_OK : KILN_ERR_UNAVAILABLE;
}

KilnResult KILN_CALL t_read(KilnEntity entity, KilnItemsInventory* info, KilnItemsSlot* slots, uint32_t capacity,
                            uint32_t* out_count) {
    if (out_count) *out_count = 0;
    if (entity == 0 || (capacity && !slots) || (info && info->size < sizeof(KilnItemsInventory))) return KILN_ERR_INVALID_ARGUMENT;
    uintptr_t world = 0;
    if (const KilnResult g = reads_gate(&world); g != KILN_OK) return g;
    ReadOut ro{};
    ro.info.size = sizeof ro.info;
    ro.slots = slots;
    ro.capacity = capacity;
    ro.no_stamp = true;  // the client world's item entities: never into the server world's stamp table
    unsigned long code = 0;
    void* const registry = reinterpret_cast<void*>(g_api->singleton(world, str("g38_items::ItemRegistry")));
    if (!read_inventory(world, registry, entity, &ro, &code)) {
        CILOGW("client items: reading entity %u's inventory in the client world faulted (0x%08lx)", entity, code);
        return KILN_ERR_INTERNAL;
    }
    if (!ro.found) return KILN_ERR_NOT_FOUND;
    if (info) *info = ro.info;
    if (out_count) *out_count = ro.written;
    return ro.written < ro.info.slot_total ? KILN_ERR_BUFFER_TOO_SMALL : KILN_OK;
}

KilnResult KILN_CALL t_find(uint32_t flags, KilnEntity* out, uint32_t capacity, uint32_t* out_count) {
    if (out_count) *out_count = 0;
    constexpr uint32_t kKnown = KILN_ITEMS_FIND_CONTAINERS | KILN_ITEMS_FIND_PLAYERS | KILN_ITEMS_FIND_NPCS | KILN_ITEMS_FIND_NONEMPTY;
    if ((capacity && !out) || (flags & ~kKnown)) return KILN_ERR_INVALID_ARGUMENT;
    uintptr_t world = 0;
    if (const KilnResult g = reads_gate(&world); g != KILN_OK) return g;
    if (!E.scan_ok) return KILN_ERR_UNAVAILABLE;
    uint32_t total = 0;
    unsigned long code = 0;
    if (!scan_inventories(world, flags, out, capacity, &total, &code)) {
        CILOGW("client items: scanning the client world's entities faulted (0x%08lx)", code);
        return KILN_ERR_INTERNAL;
    }
    if (out_count) *out_count = total;
    return total > capacity ? KILN_ERR_BUFFER_TOO_SMALL : KILN_OK;
}

KilnResult KILN_CALL t_name(KilnEntity entity, char* buf, uint32_t capacity, uint32_t* out_len) {
    if (out_len) *out_len = 0;
    if (entity == 0 || !buf || capacity == 0) return KILN_ERR_INVALID_ARGUMENT;
    buf[0] = 0;
    uintptr_t world = 0;
    if (const KilnResult g = reads_gate(&world); g != KILN_OK) return g;
    return name_of_client(world, entity, buf, capacity, out_len);
}

KilnResult KILN_CALL t_position(KilnEntity entity, KilnVec3* out) {
    if (entity == 0 || !out) return KILN_ERR_INVALID_ARGUMENT;
    uintptr_t world = 0;
    if (const KilnResult g = reads_gate(&world); g != KILN_OK) return g;
    if (!kw::g_transform_source.positions(kw::kTransformMinSize)) return KILN_ERR_UNAVAILABLE;  // not reflected on this build
    TransformRead r{world, entity, {}, false};
    if (!read_transform(&r)) {
        CILOGW("client items: reading entity %u's transform in the client world faulted", entity);
        return KILN_ERR_INTERNAL;
    }
    KilnVec3 position{};
    if (!r.found || !kw::transform_position(r.bytes, kw::kTransformMinSize, &position)) return KILN_ERR_NOT_FOUND;
    *out = position;
    return KILN_OK;
}

KilnResult KILN_CALL t_submit(KilnOwner owner, uint64_t expected_session, const KilnItemsClientMove* move, uint32_t* move_id) {
    if (move_id) *move_id = 0;
    if (!move || !move_id || !owner || move->size < sizeof(KilnItemsClientMove)) return KILN_ERR_INVALID_ARGUMENT;
    // Serialize the retirement check with enqueueing: cleanup must not drop this owner's queue and then have a
    // submit that passed an earlier check put another move back into it.
    std::lock_guard lock(g_mu);
    if (g_retired.count(owner)) return KILN_ERR_REVOKED;
    if (!g_api || g_api->side() != KILN_SIDE_CLIENT || g_off.load() || g_moves.load() == 0) return KILN_ERR_UNAVAILABLE;
    if (ensure_checked() != KILN_OK) return KILN_ERR_UNAVAILABLE;
    if (cm::check(*move) != KILN_OK || g_values.amount[move->amount] < 0 || (move->flag && g_values.flag[move->flag] < 0))
        return KILN_ERR_INVALID_ARGUMENT;
    KilnClientState cs;
    if (!client_state(&cs) || !g_api->world(KILN_WORLD_CLIENT) || !cs.local_player ||
        (expected_session && expected_session != cs.client_session))
        return KILN_ITEMS_CLIENT_ERR_STALE;
    const KilnResult rc = g_queue.add(owner, cs.client_session, *move, now_ms(), move_id);
    g_pending = g_queue.queued();
    return rc;
}

KilnResult KILN_CALL t_move_status(KilnOwner owner, uint32_t move_id, KilnItemsClientMoveStatus* out) {
    if (!out || out->size != sizeof *out || !owner) return KILN_ERR_INVALID_ARGUMENT;
    std::memset(out, 0, sizeof *out);
    out->size = sizeof *out;
    if (retired(owner)) return KILN_ERR_REVOKED;
    if (!g_api || g_api->side() != KILN_SIDE_CLIENT) return KILN_ERR_UNAVAILABLE;
    const uint64_t now = now_ms();
    std::lock_guard lock(g_mu);
    g_queue.expire(now);
    g_pending = g_queue.queued();
    cm::Entry e;
    if (!g_queue.find(owner, move_id, &e)) return KILN_OK;  // UNKNOWN
    out->state = e.state;
    out->age_ms = now - e.at_ms;
    out->step = e.step;
    out->move = e.move;
    return KILN_OK;
}

KilnResult KILN_CALL t_cancel(KilnOwner owner, uint32_t move_id, uint32_t* cancelled) {
    if (cancelled) *cancelled = 0;
    if (!cancelled || !owner) return KILN_ERR_INVALID_ARGUMENT;
    if (retired(owner)) return KILN_ERR_REVOKED;
    if (!g_api || g_api->side() != KILN_SIDE_CLIENT) return KILN_ERR_UNAVAILABLE;
    std::lock_guard lock(g_mu);
    *cancelled = g_queue.cancel(owner, move_id);
    g_pending = g_queue.queued();
    return KILN_OK;
}

const KilnItemsClientApi kTable = {{sizeof(KilnItemsClientApi), KILN_ITEMS_CLIENT_VERSION}, &t_status, &t_read, &t_find,
                                   &t_name, &t_position, &t_submit, &t_move_status, &t_cancel};

void resolve_moves() {
    if (!g_api->feature(str(kMoves))) {
        std::lock_guard lock(g_mu);
        set_detail_locked("items.client_moves did not resolve on this game build");
        return;
    }
    cm::CommandLayout l;
    int64_t last = -1, index_at = 0, cases_at = 0;
    bool consts = cst("clientitems/app.client_host", &g_client_host) && cst("clientitems/host.client", &g_host_client) &&
                  cst("clientitems/client.world", &g_client_world) && cst("clientitems/command.last", &last) &&
                  cst("clientitems/command.index_table", &index_at) && cst("clientitems/command.case_table", &cases_at) &&
                  cst("clientitems/event.size", &g_event_size) && cst("clientitems/cmd.target", &l.target) &&
                  cst("clientitems/cmd.target_slot", &l.target_slot) && cst("clientitems/cmd.source", &l.source) &&
                  cst("clientitems/cmd.source_slot", &l.source_slot) && cst("clientitems/cmd.type", &l.type) &&
                  cst("clientitems/cmd.amount", &l.amount) && cst("clientitems/cmd.flag_index", &l.flag_index) &&
                  cst("clientitems/cmd.flag_on", &l.flag_on);
    for (int i = 0; i < kEventFieldCount; ++i) consts = consts && cst(kEventFields[i].capture, &g_event_at[i]);
    uintptr_t loop = 0, dispatch_at = 0, transfer = 0;
    const bool fns = sym("clientitems/UiCommandLoop", &loop) && sym("clientitems/UiDispatch", &dispatch_at) &&
                     sym("clientitems/UiTransferCase", &transfer);
    char why[160] = "";
    if (!consts) std::snprintf(why, sizeof why, "a constant of items.client_moves is missing");
    else if (!fns) std::snprintf(why, sizeof why, "a function of items.client_moves did not resolve");
    else if (!cm::layout_ok(l)) std::snprintf(why, sizeof why, "the UI command's layout does not check out");
    if (!why[0]) {
        const uint32_t id = find_command(transfer, last, index_at, cases_at, why, sizeof why);
        g_command = static_cast<uint8_t>(id);
    }
    if (why[0]) {
        latch_off(KILN_CAP_REASON_SYMBOL_MISSING, why, false);
        return;
    }
    g_cmd = l;
    g_loop = loop;
    g_dispatch = reinterpret_cast<DispatchFn>(dispatch_at);
    std::lock_guard lock(g_mu);
    set_detail_locked("");
    g_moves.store(1, std::memory_order_release);
}

}  // namespace

void client_items_resolve() {
    g_api = items_api();
    g_owner = items_owner();
    if (!g_api) return;
    if (g_api->side() != KILN_SIDE_CLIENT) {
        std::lock_guard lock(g_mu);
        set_detail_locked("a dedicated server has no client world: kiln.items reads and moves the server's inventories");
        report(kReads, KILN_CAP_UNAVAILABLE, KILN_CAP_REASON_WRONG_SIDE, "a dedicated server has no client world (kiln.items has the server's)");
        return;
    }
    g_reads = E.read_ok;
    if (E.read_ok)
        report(kReads, KILN_CAP_AVAILABLE, KILN_CAP_REASON_NONE, "");
    else
        report(kReads, KILN_CAP_UNAVAILABLE, KILN_CAP_REASON_SYMBOL_MISSING, "kiln.items' inventory reads (items.read) are off on this game build");
    resolve_moves();
    CILOGI("client items: reads %s, moves %s (transfer command 0x%02x)", g_reads.load() ? "on" : "OFF",
           g_moves.load() ? "possible (checked and hooked at the first move)" : "OFF", g_command);
}

void client_items_register() {
    if (!g_api || g_api->side() != KILN_SIDE_CLIENT) return;
    KilnHandle h = 0;
    g_api->subscribe_world(g_owner, &on_world, nullptr, &h);  // queued moves die with their client world
    client_api();
}

KilnResult client_items_publish(const KilnApi* api, KilnOwner owner) {
    const auto* hooks = static_cast<const KilnHooksApi*>(api->service(str(KILN_HOOKS_SERVICE), 2));
    if (hooks && hooks->header.size >= offsetof(KilnHooksApi, subscribe_owner_retiring) + sizeof(void*) &&
        hooks->subscribe_owner_retiring) {
        KilnHandle h = 0;
        hooks->subscribe_owner_retiring(owner, &on_owner_retiring, nullptr, &h);  // a mod's moves go with it
    }
    return api->register_service(owner, str(KILN_ITEMS_CLIENT_SERVICE), &kTable);
}

}  // namespace kitems
