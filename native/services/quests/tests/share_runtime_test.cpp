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
static bool cat_ready = false;  // the quest-reward refusal asks the journal (kf-quest-xp)
bool catalog_ready() { return cat_ready; }
uint32_t catalog_count(uint32_t) { return 0; }
const CatNpc* catalog_npc(uint32_t) { return nullptr; }
const CatQuest* catalog_quest(uint32_t) { return nullptr; }
const CatQuery* catalog_query_by_id(uint32_t) { return nullptr; }
const CatQuery* catalog_query_at(uint32_t) { return nullptr; }
bool catalog_resolve(const std::string&, KilnKnowledgeName*) { return false; }
// 0x77: a quest's own entry id (its rewarded mark); 0x7701: one of its steps' ids, which is no reward
std::string catalog_name_of(uint32_t id, uint32_t) {
    return id == 0x77 ? "quest:00000077" : id == 0x7701 ? "quest:00000077.step1.done" : std::string();
}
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
// kiln.progression's side of a quest reward (kf-quest-xp): what it was told
struct Told { KilnEntity player = 0; uint32_t entry = 0, count = 0, amounts[8] = {}; uint8_t withheld = 0; int calls = 0; } told;
static KilnProgressionInternalApi progression{};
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
        if (n == KILN_PROGRESSION_INTERNAL_SERVICE) return &progression;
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
    // the per-player apply queues the player's XP entry for a gain (the guard's detour cuts it back out)
    F.apply_player = reinterpret_cast<uintptr_t>(+[](void*, void* xp, const void*, uint64_t) -> uint64_t {
        if (xp) ++static_cast<Sink*>(xp)->list->count;
        return 0;
    });
    g_know_ok = g_changes_ok = g_xp_ok = g_world_ok = g_applying = true;
    g_reg_any = reinterpret_cast<uintptr_t>(&reg);
    g_res_any = reinterpret_cast<uintptr_t>(&reg);
    cat_ready = true;  // the journal is read once a player is in game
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
    // a release from a revoked or an unknown owner is accepted and touches only its own (owner, player) ids
    revoke = false;
    CHECK(t_experience_guard(8, 1, &id, 1) == KILN_OK && g_guard_count == 1);
    revoke = true;
    CHECK(t_experience_guard(7, 1, nullptr, 0) == KILN_OK && g_guard_count == 1);
    CHECK(t_experience_guard(99, 1, nullptr, 0) == KILN_OK && g_guard_count == 1 && guarded(1, id));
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
// quests.quest_rewards (kf-quest-xp): a stand-in for trigger_quest_rewards' helper. It resolves two amounts into its
// list (12-byte {source, ..., amount at +8} entries, as the sigdb captures say), "pushes the mark", runs the paid-site
// mid hook with rax = the length and rsi = the list, then pays what the length says.
struct RewardEntry { uint8_t source; uint8_t pad[7]; uint32_t amount; };
static uint32_t paid = 0, list_length = 2;
static bool push_ok = true;
void* fake_reward(void* out, void*, const uint32_t*, void*, uint32_t) {
    RewardEntry list[2] = {{3, {}, 500}, {3, {}, 250}};
    paid = 0;
    if (!push_ok) return out;
    safetyhook::Context c{};
    c.rax = list_length;
    c.rsi = reinterpret_cast<uintptr_t>(list);
    hk_quest_reward_paid(c);
    for (uint64_t i = 0; i < c.rax && i < 2; ++i) paid += list[i].amount;
    return out;
}
void quest_setup() {
    progression.header = {sizeof progression, KILN_PROGRESSION_INTERNAL_VERSION};
    progression.quest_reward = [](KilnEntity p, uint32_t e, const uint32_t* a, const uint8_t*, uint32_t n, uint8_t w) {
        told.player = p, told.entry = e, told.count = n, told.withheld = w, ++told.calls;
        for (uint32_t i = 0; i < n && i < 8; ++i) told.amounts[i] = a[i];
    };
    L.quest_amount = offsetof(RewardEntry, amount);
    L.quest_stride = sizeof(RewardEntry);
    if (!g_quest_hook)  // once: a second install revokes the first link, and the fake kiln.hooks has no revoke
        CHECK(g_quest_hook.install(&api, 1, reinterpret_cast<uintptr_t>(&fake_reward), reinterpret_cast<void*>(&hk_quest_reward), "test"));
    g_quest_state = 1;
}
void quest_rewards_guarded() {
    Block block;
    Registry reg;
    setup(block, reg);
    quest_setup();
    uint8_t out[8] = {};
    const uint32_t player = 1, quest = 0x77;
    // not guarded: the game pays, kiln.progression gets the entry id for the announcements
    hk_quest_reward(out, nullptr, &player, nullptr, quest);
    CHECK(paid == 750 && told.calls == 1 && told.withheld == 0 && told.entry == quest && told.player == 1 &&
          told.count == 2 && told.amounts[0] == 500 && told.amounts[1] == 250);
    // guarded for this player: the mark is pushed, nothing is paid, the amounts are told as withheld
    CHECK(t_experience_guard(7, 1, &quest, 1) == KILN_OK);
    hk_quest_reward(out, nullptr, &player, nullptr, quest);
    CHECK(paid == 0 && told.calls == 2 && told.withheld == 1 && told.count == 2 && told.amounts[0] == 500);
    CHECK(g_quest_withheld == 750);
    KilnKnowledgeShareStatus st{};
    st.size = sizeof st;
    CHECK(t_share_status(&st) == KILN_OK && st.quest_guard == 1 && st.quest_experience_withheld == 750);
    // another player, another quest: paid
    const uint32_t other = 2;
    hk_quest_reward(out, nullptr, &other, nullptr, quest);
    CHECK(paid == 750 && told.withheld == 0);
    hk_quest_reward(out, nullptr, &player, nullptr, 0x78);
    CHECK(paid == 750 && told.withheld == 0 && told.entry == 0x78);
    // the push failed: the game pays nothing and nobody is told
    push_ok = false;
    hk_quest_reward(out, nullptr, &player, nullptr, quest);
    CHECK(paid == 0 && told.calls == 4);
    push_ok = true;
    // a list longer than Kiln's bound: never guessed, the game pays, the quest part turns off with a reason
    list_length = 9;
    hk_quest_reward(out, nullptr, &player, nullptr, quest);
    CHECK(g_quest_state == -1 && told.calls == 4);
    list_length = 2;
    st = {};
    st.size = sizeof st;
    CHECK(t_share_status(&st) == KILN_OK && st.quest_guard == 0 && std::strstr(st.reason, "quest rewards not guarded"));
    // the guard itself stays on: the ids stay held (their knowledge XP is still withheld), only quest rewards pay
    CHECK(st.guard == 1 && st.guarded_ids == 1 && guarded(1, quest));
    // off: the game pays as it would, and nothing is read or told any more (QuestEntryId stays 0 while the row is off)
    hk_quest_reward(out, nullptr, &player, nullptr, quest);
    CHECK(paid == 750 && told.calls == 4);
    // off: an id that is a quest's rewarded mark is refused, others are not (a quest step's id is no reward); unknown
    // while the journal is not read
    cat_ready = true;
    CHECK(t_experience_guard(7, 1, &quest, 1) == KILN_ERR_UNAVAILABLE);
    const uint32_t plain = 0x99, step = 0x7701;
    CHECK(t_experience_guard(7, 1, &plain, 1) == KILN_OK);
    CHECK(t_experience_guard(7, 1, &step, 1) == KILN_OK);
    CHECK(t_experience_guard(7, 1, nullptr, 0) == KILN_OK);
    cat_ready = false;
    CHECK(t_experience_guard(7, 1, &plain, 1) == KILN_ERR_UNAVAILABLE);
    g_quest_state = 0;
    world_reset();
}
// guard-fault-release (Kindred Flame review): once the guard is off, whatever turned it off, nothing is withheld any more
// (its ids go and every withholding path checks that it works), a release is always accepted and new ids are refused.
void guard_after_faults() {
    const uint32_t player = 1, quest = 0x77, id = 19, both[2] = {19, 0x77};
    uint8_t out[8] = {};
    XpList list;
    Sink sink{&list};
    KilnKnowledgeShareStatus st{};
    {
        // XP suppression faults (the pending XP list did not validate or could not be cut)
        Block block;
        Registry reg;
        setup(block, reg);
        xp_setup();
        quest_setup();
        CHECK(t_experience_guard(7, player, both, 2) == KILN_OK && g_guard_count == 2);
        hk_quest_reward(out, nullptr, &player, nullptr, quest);
        CHECK(paid == 0 && told.withheld == 1);  // working: withheld
        xp_fault();
        CHECK(g_guard_count == 0 && g_guard_players == 0);
        hk_quest_reward(out, nullptr, &player, nullptr, quest);
        CHECK(paid == 750 && told.withheld == 0);
        CHECK(t_experience_guard(7, player, nullptr, 0) == KILN_OK);  // the mod can always clear its guard
        CHECK(t_experience_guard(7, player, &id, 1) == KILN_ERR_UNAVAILABLE);
        st = {};
        st.size = sizeof st;
        CHECK(t_share_status(&st) == KILN_OK && !st.guard && !st.quest_guard && st.guarded_ids == 0);
        g_xp_faulted = false;
        world_reset();
    }
    {
        // the in-step apply faults (the game's apply threw under a grant): the guard goes off with it
        Block block;
        Registry reg;
        setup(block, reg);
        xp_setup();
        quest_setup();
        CHECK(t_experience_guard(7, player, both, 2) == KILN_OK);
        list.count = 2;
        const uint64_t withheld = g_xp_withheld;
        hk_apply_player(nullptr, &sink, &id, player);
        CHECK(list.count == 2 && g_xp_withheld == withheld + 1);  // working: the player's XP entry is cut
        F.apply_op = [](void*, void*, const void*) { throw 1; };   // a structured exception on Windows
        Req q;
        q.r.op = KILN_KNOW_OP_GRANT;
        q.r.target = player;
        q.r.id = 0x55;
        q.type = KILN_KNOW_BOOL;
        Done d;
        apply_request(reinterpret_cast<uintptr_t>(&reg), nullptr, q, d);
        CHECK(!g_changes_ok && d.res.status == KILN_ERR_INTERNAL);
        CHECK(g_guard_count == 0 && g_guard_players == 0);
        hk_apply_player(nullptr, &sink, &id, player);
        CHECK(list.count == 3 && g_xp_withheld == withheld + 1);  // paid
        hk_quest_reward(out, nullptr, &player, nullptr, quest);
        CHECK(paid == 750 && told.withheld == 0);
        CHECK(t_experience_guard(7, player, nullptr, 0) == KILN_OK);
        CHECK(t_experience_guard(7, player, &id, 1) == KILN_ERR_UNAVAILABLE);
        world_reset();
    }
    {
        // a part that is off with ids still held (the check alone, not the drop): nothing is withheld, the release clears
        Block block;
        Registry reg;
        setup(block, reg);
        xp_setup();
        quest_setup();
        CHECK(t_experience_guard(7, player, both, 2) == KILN_OK);
        g_changes_ok = false;
        list.count = 2;
        hk_apply_player(nullptr, &sink, &id, player);
        CHECK(list.count == 3);
        hk_quest_reward(out, nullptr, &player, nullptr, quest);
        CHECK(paid == 750 && told.withheld == 0);
        CHECK(t_experience_guard(7, player, nullptr, 0) == KILN_OK && g_guard_count == 0);
        // the per-player detour did not install: a release is accepted, ids are refused
        g_changes_ok = true;
        g_guard_hook_state = -1;
        CHECK(t_experience_guard(7, player, nullptr, 0) == KILN_OK);
        CHECK(t_experience_guard(7, player, &id, 1) == KILN_ERR_UNAVAILABLE);
        g_guard_hook_state = 1;
        world_reset();
    }
    g_quest_state = 0;
}
int main() {
    xp_bounds_and_refusal();
    owner_cleanup();
    single_block_record();
    left_before_first_shadow();
    admission_world_lifetime();
    quest_rewards_guarded();
    guard_after_faults();
    std::printf("share_runtime_test: %d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
