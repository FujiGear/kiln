// SPDX-License-Identifier: MIT
// Shared progression's production glue over synthetic memory. No game, Wine, or physical detours.
#include <condition_variable>
#include <future>
#include <mutex>

// Pause exactly one synthetic game-memory read to exercise admission racing a world stop, without timing a copy.
namespace {
std::mutex read_mu;
std::condition_variable read_cv;
const void* watched_read = nullptr;
bool read_entered = false, read_release = false;
thread_local bool pause_read = false;
}
extern "C" void* __real_memcpy(void*, const void*, size_t);
extern "C" void* __wrap_memcpy(void* dst, const void* src, size_t n) {
    if (pause_read && src == watched_read) {
        pause_read = false;
        std::unique_lock lock(read_mu);
        read_entered = true;
        read_cv.notify_all();
        read_cv.wait(lock, [] { return read_release; });
    }
    return __real_memcpy(dst, src, n);
}
#include "../knowledge.cpp"
#include "../../../core/src/owners_internal.h"

using namespace kiln::knowledge;

static int passed = 0, failed = 0;
#define CHECK(c) do { if (c) ++passed; else { ++failed; std::printf("FAIL %d: %s\n", __LINE__, #c); } } while (0)

// Unrelated modules are absent. The production service table still names their entry points under ASan.
namespace kiln::survivors {
void survivors_main(const KilnApi*, KilnOwner) {}
void survivors_ready() {}
}
namespace kiln::knowledge {
void catalog_clear() {}
void catalog_build(uintptr_t, uintptr_t) {}
bool catalog_ready() { return false; }
uint32_t catalog_count(uint32_t) { return 0; }
const CatNpc* catalog_npc(uint32_t) { return nullptr; }
const CatQuest* catalog_quest(uint32_t) { return nullptr; }
const CatQuery* catalog_query_by_id(uint32_t) { return nullptr; }
const CatQuery* catalog_query_at(uint32_t) { return nullptr; }
bool catalog_resolve(const std::string&, KilnKnowledgeName*) { return false; }
std::string catalog_name_of(uint32_t, uint32_t) { return {}; }
std::string catalog_entry_name(uint32_t, uint32_t) { return {}; }
bool catalog_resolve_line(const std::string&, uint32_t*) { return false; }
std::string knowledge_resource_origin(uintptr_t) { return {}; }
void native_pack_install() {}
void native_pack_ready() {}
bool native_pack_boot() { return false; }
std::string native_pack_manifest() { return {}; }
bool native_pack_resolve(const std::string&, uint32_t*) { return false; }
KilnResult flame_status(KilnFlameStatus*) { return KILN_ERR_UNAVAILABLE; }
KilnResult flame_set(KilnOwner, uint32_t, uint64_t*) { return KILN_ERR_UNAVAILABLE; }
KilnResult flame_result(uint64_t, KilnFlameResult*) { return KILN_ERR_UNAVAILABLE; }
void flame_ready() {}
bool npc_unlock_pages_server(uint64_t[2], uint32_t*, uint16_t*, uint32_t*) { return false; }
void roster_main() {}
void roster_ready() {}
void roster_world_event(const KilnWorldEvent*) {}
KilnResult roster_world(uint32_t, uint32_t*, uint32_t*) { return KILN_ERR_UNAVAILABLE; }
KilnResult roster_budget(uint32_t, uint32_t, KilnCapacityInfo*) { return KILN_ERR_UNAVAILABLE; }
KilnResult npc_unlock_at(uint32_t, uint32_t, uint32_t, KilnNpcUnlockReply*) { return KILN_ERR_UNAVAILABLE; }
void start_stop_main() {}
}

namespace {
struct XpList { uintptr_t data = 0; uint64_t count = 2, capacity = 8; };
struct Sink { XpList* list; };
static int applies = 0;
static bool revoke = false;
static KilnOwnerRetiringFn retiring = nullptr;
static void* retiring_user = nullptr;
static KilnHooksApi hooks{};
static KilnOwnersInternalApi owners{};
static KilnApi api{};
struct Block { uint64_t capacity = 0; uintptr_t values = 0; uint8_t valid = 1; };
struct Registry { Block* blocks; uint64_t count = 1; uint8_t single = 0; };

void xp_setup() {
    g_xp_ok = true;
    L.xp_list = offsetof(Sink, list);
    L.xplist_count = offsetof(XpList, count);
    L.xplist_cap = offsetof(XpList, capacity);
    F.context = [](uint32_t p) { return p; };
    F.apply_op = [](void*, void* s, const void*) { ++applies; ++static_cast<Sink*>(s)->list->count; };
}
void xp_bounds_and_refusal() {
    xp_setup();
    XpList list;
    Sink sink{&list};
    auto mark = xp_mark(&sink);
    CHECK(mark.ok);
    list.count = 4;
    bool dropped = false;
    CHECK(xp_since(mark, true, &dropped) == 2 && dropped && list.count == 2);
    // An invalid post-apply count must never be written back as though it were a known append range.
    mark = xp_mark(&sink);
    list.count = list.capacity + 1;
    dropped = false;
    xp_since(mark, true, &dropped);
    CHECK(!dropped && list.count == list.capacity + 1);
    // A requested no-XP grant refuses before calling the game if its pending list cannot be marked.
    sink.list = nullptr;
    applies = 0;
    F.apply_op = [](void*, void*, const void*) { ++applies; };
    const auto bad = grant_op(1, &sink, 1, 9, KILN_KNOW_BOOL, 1, true);
    CHECK(!bad.ok && applies == 0);
    // A readable pre-mark alone does not prove that the post-apply list could be read.
    xp_setup();
    sink.list = &list;
    list.count = 2;
    F.apply_op = [](void*, void* s, const void*) { static_cast<Sink*>(s)->list = nullptr; };
    const auto lost = grant_op(1, &sink, 1, 9, KILN_KNOW_BOOL, 1, true);
    CHECK(!lost.ok && !lost.xp_known);
}

Registry* setup(Block& block, Registry& reg) {
    hooks.header = {sizeof hooks, 2};
    hooks.raw_detour = [](KilnOwner, uintptr_t target, const KilnHookOrder*, void*, void** original, KilnHandle* out) -> KilnResult {
        *original = reinterpret_cast<void*>(target); *out = 1; return KILN_OK;
    };
    hooks.subscribe_owner_retiring = [](KilnOwner, KilnOwnerRetiringFn fn, void* user, KilnHandle* out) -> KilnResult {
        retiring = fn; retiring_user = user; *out = 2; return KILN_OK;
    };
    owners.header = {sizeof owners, 2};
    owners.grants = [](KilnOwner, uint32_t* out) -> KilnResult { *out = 0; return revoke ? KILN_ERR_REVOKED : KILN_OK; };
    api.size = sizeof api;
    api.service = [](KilnStr name, uint32_t) -> const void* {
        const std::string_view n(name.ptr, name.len);
        if (n == KILN_HOOKS_SERVICE) return &hooks;
        if (n == KILN_OWNERS_INTERNAL_SERVICE) return &owners;
        return nullptr;
    };
    api.log = [](KilnOwner, int32_t, KilnStr) {};
    api.on_tick_thread = [] { return true; };
    g_api = &api;
    reg.blocks = &block;
    L.single = offsetof(Registry, single);
    L.blocks = offsetof(Registry, blocks);
    L.block_valid = offsetof(Block, valid);
    L.block_cap = offsetof(Block, capacity);
    L.block_values = offsetof(Block, values);
    L.stride = sizeof(Block);
    L.data_player_map = 0;
    F.player_find = [](const void*, uint32_t) -> const uint8_t* { return nullptr; };
    F.index = [](const void*, const uint32_t*) -> uint64_t { return 0; };
    F.apply_player = reinterpret_cast<uintptr_t>(+[](void*, void*, const void*, uint64_t) -> uint64_t { return 0; });
    g_know_ok = g_changes_ok = g_xp_ok = g_world_ok = g_applying = true;
    g_reg_any = reinterpret_cast<uintptr_t>(&reg);
    g_res_any = reinterpret_cast<uintptr_t>(&reg);
    return &reg;
}
void owner_cleanup() {
    Block block;
    Registry reg;
    setup(block, reg);
    uint32_t id = 19;
    CHECK(t_experience_guard(7, 1, &id, 1) == KILN_OK && g_guard_count == 1);
    CHECK(retiring != nullptr);
    const KilnKnowledgeEntry entry{19, 1};
    KilnKnowledgeCatchUpRequest req{sizeof req, 1, &entry, 1, 0, 1, 0};
    uint64_t cu = 0;
    CHECK(t_catchup_start(7, &req, &cu) == KILN_OK);
    revoke = true;
    if (retiring) retiring(7, retiring_user);
    CHECK(g_guard_count == 0 && g_guard_players == 0);
    KilnKnowledgeCatchUpStatus status{};
    CHECK(t_catchup_status(cu, &status) == KILN_OK && status.state == KILN_KNOW_CATCHUP_CANCELLED);
    CHECK(t_experience_guard(7, 1, &id, 1) != KILN_OK);
    CHECK(t_catchup_start(7, &req, nullptr) != KILN_OK);
    revoke = false;
    world_reset();
}
void left_before_first_shadow() {
    Block block;
    Registry reg;
    setup(block, reg);
    const uint32_t id = 21;
    CHECK(t_experience_guard(8, 1, &id, 1) == KILN_OK);
    g_w.reg = reinterpret_cast<uintptr_t>(&reg);
    g_applying = false;
    block.valid = 0;  // player left before Post established its first shadow
    KilnTickInfo tick{};
    tick.step = 1;
    on_post(&tick, nullptr);
    CHECK(g_guard_count == 0 && g_guard_players == 0);
    world_reset();
}
void admission_world_lifetime() {
    Block block;
    Registry reg;
    setup(block, reg);
    const KilnKnowledgeEntry entry{19, 1};
    KilnKnowledgeCatchUpRequest req{sizeof req, 1, &entry, 1, 0, 1, 0};
    watched_read = &reg.single;
    read_entered = read_release = false;
    auto admission = std::async(std::launch::async, [&] {
        pause_read = true;
        return t_catchup_start(0, &req, nullptr);
    });
    {
        std::unique_lock lock(read_mu);
        CHECK(read_cv.wait_for(lock, std::chrono::seconds(2), [] { return read_entered; }));
    }
    auto stopping = std::async(std::launch::async, [] { world_reset(); });
    // The world stop must not return (allowing the game to free the registry) while admission still reads it.
    CHECK(stopping.wait_for(std::chrono::milliseconds(100)) == std::future_status::timeout);
    {
        std::lock_guard lock(read_mu);
        read_release = true;
    }
    read_cv.notify_all();
    admission.get();
    stopping.get();
    watched_read = nullptr;
    world_reset();
}
void single_block_record() {
    Block block;
    Registry reg;
    setup(block, reg);
    reg.single = 1;
    g_rec_seen[0] = true;
    g_rec_seen[63] = false;
    const KilnKnowledgeEntry entry{19, 1};
    KilnKnowledgeCatchUpRequest req{sizeof req, 64, &entry, 1, 0, 1, 0};
    uint64_t cu = 0;
    CHECK(t_catchup_start(0, &req, &cu) == KILN_OK);
    run_catch_ups(reinterpret_cast<uintptr_t>(&reg), nullptr, 0, 0);
    KilnKnowledgeCatchUpStatus status{};
    CHECK(t_catchup_status(cu, &status) == KILN_OK && status.state == KILN_KNOW_CATCHUP_DONE);
    world_reset();
}
}
int main() {
    xp_bounds_and_refusal();
    owner_cleanup();
    single_block_record();
    left_before_first_shadow();
    admission_world_lifetime();
    std::printf("share_runtime_test: %d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
