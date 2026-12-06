// SPDX-License-Identifier: MIT
// Production remove_building with fake kiln.build/items/content/world/spawn; includes the former v40 fallback
// so the red test exercises its original unavailable answer. Unrelated functions are discarded by the host link.
#include "../src/api_game.cpp"
#include "../src/api_v40.cpp"
#include <map>

static int checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAIL %d: %s\n", __LINE__, #x); } } while (0)
namespace kemf {
const KilnApi* g_api = nullptr;
KilnOwner g_owner = 7;
uint32_t g_side = KILN_SIDE_SERVER;
Services S;
thread_local Context t_ctx;
static Mod mod;
Mod* caller_mod(const void*) { return &mod; }
void unsupported(const Mod*, const char*, const char*) {}
void refuse(const Mod*, const char*, const char*, bool) {}
void mod_logf(const Mod*, int, const char*, ...) {}
void note_call(const char*) {}
uint64_t now_ms() { return 1000; }
static uint32_t session = 1;
uint32_t server_session() { return session; }
uint32_t fnv1a(std::string_view s) { uint32_t h = 2166136261u; for (auto c : s) h = (h ^ static_cast<uint8_t>(c)) * 16777619u; return h; }
}
using namespace kemf;
static bool tick = true, inventory = false, consume = true, read_on = true, pickup_on = true;
static uint32_t clock_tick = 1, removed = 0;
static uintptr_t world = 0x1000;
static KilnBuildPropInfo prop{};
static KilnResult read_rc = KILN_OK, spawn_rc = KILN_OK, give_rc = KILN_OK, content_rc = KILN_OK;
static std::vector<KilnItemsSlot> contents;
struct Pickup { uint32_t item, count, level, rarity; KilnVec3 pos; KilnOwner owner; };
static std::vector<Pickup> pickups;
static KilnItemsDoneFn given = nullptr;
static void* given_user = nullptr;
static KilnItemsRequest gift{};
static KilnResult KILN_CALL prop_info(KilnEntity e, KilnBuildPropInfo* out) { if (e != 3000) return KILN_ERR_NOT_FOUND; *out = prop; return KILN_OK; }
static KilnResult KILN_CALL remove_prop(KilnOwner owner, KilnEntity entity) { CHECK(owner == 42 && entity == 3000); ++removed; return KILN_OK; }
static const void* KILN_CALL component(KilnEntity e, uint32_t hash, uint32_t* size) {
    static uint64_t value = 0;
    if (size) *size = 8;
    if (hash == fnv1a("keen::ecs::PlayerState")) return e == 1 ? &value : nullptr;
    if (e == 3000 && inventory && hash == fnv1a("keen::ecs::InventorySetup")) return &value;
    return nullptr;
}
static KilnResult KILN_CALL read_items(KilnEntity e, KilnItemsInventory* info, KilnItemsSlot* slots, uint32_t cap, uint32_t* count) {
    CHECK(e == 3000);
    if (read_rc != KILN_OK) return read_rc;
    info->initialized = 1;
    info->slot_total = static_cast<uint32_t>(contents.size());
    *count = std::min<uint32_t>(cap, info->slot_total);
    for (uint32_t i = 0; i < *count; ++i) slots[i] = contents[i];
    return cap < info->slot_total ? KILN_ERR_BUFFER_TOO_SMALL : KILN_OK;
}
static KilnResult KILN_CALL item_info(uint32_t id, KilnItemInfo*) { return id == 99 ? KILN_ERR_NOT_FOUND : KILN_OK; }
static KilnResult KILN_CALL get_content(uint32_t, uint32_t, KilnStr field, KilnContentValue* out, KilnContentValue*) {
    if (content_rc != KILN_OK) return content_rc;
    CHECK(sv(field) == "placementConsume" || sv(field) == "equipment.placementConsume");
    out->type = KILN_CV_BOOL; out->i = consume;
    return KILN_OK;
}
static KilnResult KILN_CALL drop(KilnOwner owner, uint32_t item, uint32_t count, KilnVec3 pos, int32_t level, uint32_t rarity,
                                 uint32_t flags, KilnStr, KilnStr origin, KilnEntity* out) {
    CHECK(flags == KILN_SPAWN_NO_TRACK && sv(origin) == "emf:removal-test");
    if (spawn_rc != KILN_OK) return spawn_rc;
    pickups.push_back({item, count, static_cast<uint32_t>(level), rarity, pos, owner});
    *out = 5000 + static_cast<uint32_t>(pickups.size());
    return KILN_OK;
}
static KilnResult KILN_CALL give(KilnOwner owner, const KilnItemsRequest* request, KilnItemsDoneFn fn, void* user, uint64_t*) {
    CHECK(owner == 42 && request->item == 10 && request->count == 1 && request->entity == 1 && (request->flags & KILN_ITEMS_NOTIFY));
    if (give_rc != KILN_OK) return give_rc;
    gift = *request; given = fn; given_user = user;
    return KILN_OK;
}
static EmfRemoveBuilding request(uint32_t refund = EMF_REFUND_NONE, uint32_t flags = 0) {
    ++clock_tick; pickups.clear(); contents.clear(); inventory = false;
    prop.flags = KILN_BUILD_PROP_PLACED; prop.item_id = 10;
    EmfRemoveBuilding r{}; r.size = sizeof r; r.entity = 3000; r.refund = refund; r.flags = flags; r.player = 1;
    r.refunded = 123; std::strcpy(r.why, "dirty"); return r;
}
static void finish_give(uint32_t count, uint32_t status = KILN_ITEMS_NO_ROOM) {
    CHECK(given != nullptr);
    if (!given) return;
    auto fn = given; auto* user = given_user; given = nullptr; given_user = nullptr;
    KilnItemsResult result{}; result.size = sizeof result; result.done = count; result.status = count ? uint32_t(KILN_ITEMS_DONE) : status;
    fn(&result, user);
}
int main() {
    KilnApi api{};
    api.world = [](uint32_t kind) { return kind == KILN_WORLD_SERVER ? world : uintptr_t{0x2000}; };
    api.on_tick_thread = [] { return tick; };
    api.tick_info = [](KilnTickInfo* out) -> KilnResult { out->world_kind = KILN_WORLD_SERVER; out->clock = clock_tick; out->step = clock_tick; return KILN_OK; };
    g_api = &api;
    mod.owner = 42; mod.id = "removal-test";
    KilnBuildApi build{}; build.header.size = sizeof build; build.prop_info = &prop_info; build.prop_remove_by = &remove_prop; S.build = &build;
    KilnItemsApi items{}; items.header.size = sizeof items; items.read = &read_items; items.item_info = &item_info; items.give = &give; S.items = &items;
    KilnContentApi content{}; content.header.size = sizeof content; content.get = &get_content; S.content = &content;
    KilnSpawnApi spawn{}; spawn.header.size = sizeof spawn; spawn.spawn_item_ex = &drop;
    spawn.capabilities = [] { return pickup_on ? uint32_t{KILN_SPAWN_CAP_PICKUP_RARITY} : 0u; }; S.spawn = &spawn;
    KilnWorldApi entities{}; entities.header.size = sizeof entities; entities.component = &component;
    entities.capabilities = [] { return read_on ? uint32_t{KILN_WORLD_CAP_ECS_READ} : 0u; }; S.world = &entities;
    auto* w = reinterpret_cast<EmfWorld*>(world);
    ContextScope scope(&mod, w, true);
    prop.size = sizeof prop; prop.entity = 3000; prop.position = {10, 20, 30}; prop.kind = KILN_TEMPLATE_PROP;
    auto r = request();
    CHECK(api_remove_building(w, &r) && !r.refunded && !r.why[0] && removed == 1);
    CHECK(!api_remove_building(w, &r) && std::string(r.why) == "it was removed already" && removed == 1);
    r = request(EMF_REFUND_DROP);
    CHECK(api_remove_building(w, &r) && r.refunded == 10 && pickups.size() == 1);
    if (!pickups.empty()) CHECK(pickups[0].item == 10 && pickups[0].count == 1 && pickups[0].rarity == 0 && pickups[0].pos.y == 20.5 && pickups[0].owner == 42);
    r = request(EMF_REFUND_PLAYER);
    CHECK(api_remove_building(w, &r) && r.refunded == 10 && pickups.empty()); finish_give(0);
    CHECK(pickups.size() == 1 && pickups[0].item == 10);
    r = request(EMF_REFUND_PLAYER);
    CHECK(api_remove_building(w, &r)); finish_give(1); CHECK(pickups.empty());
    r = request(EMF_REFUND_PLAYER);
    CHECK(api_remove_building(w, &r)); ++session; finish_give(0); CHECK(pickups.empty());
    // items converts an engine fault (including after commit) into UNAVAILABLE/done=0.
    r = request(EMF_REFUND_PLAYER);
    CHECK(api_remove_building(w, &r)); finish_give(0, KILN_ITEMS_UNAVAILABLE); CHECK(pickups.empty());
    r = request(EMF_REFUND_DROP); consume = false;
    CHECK(api_remove_building(w, &r) && !r.refunded && pickups.empty()); consume = true;
    r = request(); inventory = true; contents.resize(1); contents[0].item = 20; contents[0].count = 1;
    auto before = removed;
    CHECK(!api_remove_building(w, &r) && removed == before && std::string(r.why).find("holds items") != std::string::npos);
    r = request(EMF_REFUND_NONE, EMF_REMOVE_FORCE); inventory = true; contents.resize(2);
    contents[0].item = 20; contents[0].count = 70000;
    contents[1].item = 21; contents[1].count = 1; contents[1].pide = 9999; contents[1].level = 17; contents[1].rarity = 4;
    CHECK(api_remove_building(w, &r) && pickups.size() == 3);
    if (pickups.size() == 3) CHECK(pickups[0].count == 65535 && pickups[1].count == 4465 && pickups[2].item == 21 && pickups[2].level == 17 && pickups[2].rarity == 4);
    for (int which = 0; which < 6; ++which) {
        r = request(EMF_REFUND_DROP, EMF_REMOVE_FORCE); before = removed;
        if (which == 0) prop.flags |= KILN_BUILD_PROP_ALTAR;
        if (which == 1) prop.item_id = 0;
        if (which == 2) read_on = false;
        if (which == 3) pickup_on = false;
        if (which == 4) { inventory = true; read_rc = KILN_ERR_UNAVAILABLE; }
        if (which == 5) content_rc = KILN_ERR_UNAVAILABLE;
        CHECK(!api_remove_building(w, &r) && !r.refunded && r.why[0] && removed == before && pickups.empty());
        read_on = pickup_on = true; read_rc = content_rc = KILN_OK;
    }
    r = request(); r.flags = 2; before = removed;
    CHECK(!api_remove_building(w, &r) && removed == before);
    r = request(); r.refund = 3;
    CHECK(!api_remove_building(w, &r) && removed == before);
    r = request(EMF_REFUND_PLAYER); r.player = 3000;
    CHECK(!api_remove_building(w, &r) && removed == before);
    r = request(); r.size = 143; const auto saved = r;
    CHECK(!api_remove_building(w, &r) && std::memcmp(&r, &saved, sizeof r) == 0);
    CHECK(!api_remove_building(w, nullptr));
    r = request(); t_ctx.world_cb = false;
    CHECK(!api_remove_building(w, &r) && removed == before); t_ctx.world_cb = true;
    tick = false; CHECK(!api_remove_building(w, &r) && removed == before); tick = true;
    r = request(EMF_REFUND_DROP); spawn_rc = KILN_ERR_INTERNAL;
    CHECK(api_remove_building(w, &r) && !r.refunded && !r.why[0]);
    std::printf("remove_building_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
