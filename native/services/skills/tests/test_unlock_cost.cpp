// SPDX-License-Identifier: MIT
// unlock-pricing (0.2.0-dev.32.11): Kiln's own unlock pays what the game's own unlock pays under PlayerRules.SkillCost.
// shadow.cpp itself (its real hooks and cost_unlock) over a fake game: the game's IsUnlocked / NodeSet / Reachable /
// PointsSpent are host functions the fake kiln.hooks links as the originals. No Windows, no game; SEH is not modelled.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

inline uint64_t GetTickCount64() { return 0; }  // the fake windows.h lacks it (login_waits only)

#include "../shadow.cpp"

namespace kiln::skills::shadow {
namespace {
int pass = 0, fail = 0;
#define CHECK(x) ((x) ? ++pass : (++fail, std::printf("FAIL line %d: %s\n", __LINE__, #x)))

// The fake game's tree: A (index 0, price 2, plain), B (index 1, price 3, 3 levels at level byte 0).
constexpr uint32_t A = 0x1001, B = 0x1002;
int tree_token;
void* const TREE = &tree_token;
constexpr KilnEntity kPlayer = 7, kOther = 8;

int index_of(uint32_t id) { return id == A ? 0 : id == B ? 1 : -1; }
uint16_t game_price(uint32_t id) { return id == A ? 2 : id == B ? 3 : 0; }

// An UnlockedSkillNodes: ids at +4, level bytes at +0x804 (the level in the top 3 bits); a PlayerSkillsUi: 32 mask bytes,
// then the level bytes (B's at 0).
struct Player {
    alignas(8) uint8_t list[0x904] = {};
    alignas(8) uint8_t ui[136] = {};
    void rebuild() {
        std::memset(ui, 0, sizeof ui);
        for (int i = 0; i < 256; ++i) {
            uint32_t id;
            std::memcpy(&id, list + 4 + i * 4, 4);
            const int at = index_of(id);
            const uint8_t lv = list[0x804 + i];
            if (at < 0 || !(lv >> 5)) continue;
            ui[at / 8] |= static_cast<uint8_t>(1u << (at % 8));
            if (id == B) ui[0x20] = lv;
        }
    }
};

bool game_is(uint32_t id, const uint8_t* masks, void*) {
    const int at = index_of(id);
    return at >= 0 && (masks[at / 8] >> (at % 8)) & 1;
}
bool game_set(uint32_t id, uint8_t* list, bool unlock, void*) {
    if (!unlock || index_of(id) < 0) return false;
    int slot = -1, free = -1;
    for (int i = 0; i < 256; ++i) {
        uint32_t v;
        std::memcpy(&v, list + 4 + i * 4, 4);
        if (v == id) slot = i;
        if (!v && free < 0) free = i;
    }
    if (slot < 0) {
        std::memcpy(list + 4 + free * 4, &id, 4);
        list[0x804 + free] = 0x20;
        return true;
    }
    if (id != B || (list[0x804 + slot] >> 5) >= 3) return false;
    list[0x804 + slot] = static_cast<uint8_t>(list[0x804 + slot] + 0x20);
    return true;
}
bool game_reach(uint32_t, const uint8_t*, void*) { return true; }
int32_t game_spent(const uint8_t* masks, const uint8_t* levels, void*) {
    int32_t s = 0;
    if (masks[0] & 1) s += 2;
    if (masks[0] & 2) s += (levels[0] >> 5) * 3;
    return s;
}
bool native_node(uint32_t id, void*, NativeNode* out) {
    if (index_of(id) < 0) return false;
    out->cost = game_price(id);
    out->max = id == B ? 3 : 0;
    out->level_index = 0;
    return true;
}

KilnHooksApi hooks{};
KilnApi api{};
KilnResult KILN_CALL fake_detour(KilnOwner, uintptr_t target, const KilnHookOrder*, void*, void** original, KilnHandle* out) {
    *original = reinterpret_cast<void*>(target);  // the "game" function itself continues the chain
    *out = 1;
    return KILN_OK;
}
void KILN_CALL fake_log(KilnOwner, int32_t, KilnStr) {}
const void* KILN_CALL fake_service(KilnStr name, uint32_t) {
    return std::strncmp(name.ptr, KILN_HOOKS_SERVICE, name.len) == 0 ? &hooks : nullptr;
}

void setup() {
    hooks.header = {sizeof hooks, 2};
    hooks.raw_detour = &fake_detour;
    api.size = sizeof api;
    api.log = &fake_log;
    api.service = &fake_service;
    g_api = &api;
    CHECK(h_is.install(&api, 1, reinterpret_cast<uintptr_t>(&game_is), reinterpret_cast<void*>(&hk_is), "IsUnlocked"));
    CHECK(h_set.install(&api, 1, reinterpret_cast<uintptr_t>(&game_set), reinterpret_cast<void*>(&hk_set), "NodeSet"));
    CHECK(h_reach.install(&api, 1, reinterpret_cast<uintptr_t>(&game_reach), reinterpret_cast<void*>(&hk_reach), "Reachable"));
    CHECK(h_spent.install(&api, 1, reinterpret_cast<uintptr_t>(&game_spent), reinterpret_cast<void*>(&hk_spent), "PointsSpent"));
    g_level.store(1);
    set_native_cost(&native_node);
}

// A fresh player, mapped as the server world's Pre maps a real one (their components' addresses).
void fresh(Player& p, KilnEntity e) {
    t_cost_forget(KILN_WORLD_SERVER, e);
    std::memset(p.list, 0, sizeof p.list);
    p.rebuild();
    std::lock_guard lock(g_mu);
    g_server_addrs.clear();
    g_server_addrs.push_back({reinterpret_cast<uintptr_t>(p.ui), key_of(KILN_WORLD_SERVER, e)});
    g_server_addrs.push_back({reinterpret_cast<uintptr_t>(p.list), key_of(KILN_WORLD_SERVER, e)});
    publish_owners_locked();
}

int32_t spent(Player& p) {
    p.rebuild();
    return hk_spent(p.ui, p.ui + 0x20, TREE);
}
std::vector<std::pair<uint32_t, uint16_t>> rows(KilnEntity e) {
    KilnSkillsPaid out[16];
    uint32_t n = 0;
    t_cost_paid(KILN_WORLD_SERVER, e, out, 16, &n);
    std::vector<std::pair<uint32_t, uint16_t>> r;
    for (uint32_t i = 0; i < n && i < 16; ++i) r.emplace_back(out[i].node, out[i].discount);
    return r;
}

// Kiln's own unlock as kiln.progression's apply_skill makes it: in the player's scope, the game's Reachable, the price
// with the note, then the game's NodeSet on the player's own list. Returns the price it was told.
uint32_t kiln_unlock(Player& p, KilnEntity e, uint32_t id, bool note = true) {
    t_scope(KILN_WORLD_SERVER, e);
    p.rebuild();
    CHECK(hk_reach(id, p.ui, TREE));
    uint32_t paid = 0xffff;
    CHECK(t_cost_unlock(KILN_WORLD_SERVER, e, id, TREE, note ? 1 : 0, &paid) == KILN_OK);
    CHECK(hk_set(id, p.list, true, TREE));
    t_scope(0, 0);
    return paid;
}

// The game's own unlock handler (S 0xbbc60): Reachable, PointsSpent + price <= points, NodeSet, on the player's own
// components (no scope). Returns the spent sum its cost check compared.
int32_t game_unlock(Player& p, uint32_t id) {
    p.rebuild();
    CHECK(hk_reach(id, p.ui, TREE));
    const int32_t s = hk_spent(p.ui, p.ui + 0x20, TREE);
    CHECK(hk_set(id, p.list, true, TREE));
    return s;
}

void no_rule_is_the_game_price() {
    Player p;
    fresh(p, kPlayer);
    uint32_t paid = 0;
    CHECK(t_cost_unlock(KILN_WORLD_SERVER, kPlayer, A, TREE, 0, &paid) == KILN_OK && paid == 2);
    CHECK(kiln_unlock(p, kPlayer, A) == 2);
    CHECK(kiln_unlock(p, kPlayer, B) == 3);
    CHECK(rows(kPlayer).empty());  // nothing to record: every PointsSpent counts the game's prices
    CHECK(spent(p) == 5);
}

void a_factor_below_one_charges_the_discounted_price() {
    Player p;
    fresh(p, kPlayer);
    CHECK(t_cost_set(KILN_WORLD_SERVER, kPlayer, 0.5f) == KILN_OK);
    uint32_t paid = 0;
    CHECK(t_cost_unlock(KILN_WORLD_SERVER, kPlayer, A, TREE, 0, &paid) == KILN_OK && paid == 1);  // 2 x 0.5
    CHECK(t_cost_unlock(KILN_WORLD_SERVER, kPlayer, B, TREE, 0, &paid) == KILN_OK && paid == 2);  // 3 x 0.5 rounds up
    CHECK(rows(kPlayer).empty());  // a price query notes nothing
    CHECK(kiln_unlock(p, kPlayer, A) == 1);
    CHECK(rows(kPlayer) == (std::vector<std::pair<uint32_t, uint16_t>>{{A, 1}}));  // recorded as the game's unlock records it
    CHECK(spent(p) == 1);  // the player's points count what was paid
    // a level of B through the game's own unlock, then one through Kiln's: the same discount each
    CHECK(game_unlock(p, B) == 1 - 1);  // the game's cost check: spent less the pending discount
    CHECK(kiln_unlock(p, kPlayer, B) == 2);
    const auto r = rows(kPlayer);
    CHECK(r.size() == 3 && spent(p) == 1 + 2 + 2);
    // the game's and Kiln's rows of B are the same
    int b_rows = 0;
    for (auto& [n, d] : r) b_rows += n == B && d == 1;
    CHECK(b_rows == 2);
    // a factor of 0: free, recorded with the whole price
    Player z;
    fresh(z, kOther);
    CHECK(t_cost_set(KILN_WORLD_SERVER, kOther, 0.0f) == KILN_OK);
    CHECK(kiln_unlock(z, kOther, A) == 0);
    CHECK(spent(z) == 0);
    t_cost_forget(KILN_WORLD_SERVER, kOther);
    t_cost_forget(KILN_WORLD_SERVER, kPlayer);
}

void a_factor_above_one_is_the_game_price() {
    Player p;
    fresh(p, kPlayer);
    // PlayerRules.SkillCost is 0..1; kiln.skills refuses more, so the price stays the game's (cost::paid: 1 or more)
    CHECK(t_cost_set(KILN_WORLD_SERVER, kPlayer, 1.5f) == KILN_ERR_INVALID_ARGUMENT);
    CHECK(t_cost_set(KILN_WORLD_SERVER, kPlayer, 1.0f) == KILN_OK);
    CHECK(kiln_unlock(p, kPlayer, B) == 3);
    CHECK(rows(kPlayer).empty() && spent(p) == 3);
    CHECK(cost::paid(3, 1.5f) == 3);
}

void without_the_note_nothing_is_recorded() {
    Player p;
    fresh(p, kPlayer);
    CHECK(t_cost_set(KILN_WORLD_SERVER, kPlayer, 0.5f) == KILN_OK);
    // force (no note): the game's price, no record, as before
    CHECK(kiln_unlock(p, kPlayer, A, false) == 1);
    CHECK(rows(kPlayer).empty() && spent(p) == 2);
    // a note the unlock never used ends with its scope: a later scoped NodeSet of the node records nothing
    Player s;
    fresh(s, kOther);
    CHECK(t_cost_set(KILN_WORLD_SERVER, kOther, 0.5f) == KILN_OK);
    uint32_t paid = 0;
    t_scope(KILN_WORLD_SERVER, kOther);
    CHECK(t_cost_unlock(KILN_WORLD_SERVER, kOther, A, TREE, 1, &paid) == KILN_OK && paid == 1);
    t_scope(0, 0);  // e.g. the cost check refused it
    t_scope(KILN_WORLD_SERVER, kOther);
    CHECK(hk_set(A, s.list, true, TREE));
    t_scope(0, 0);
    CHECK(rows(kOther).empty());
    // a note is for the node it named only
    t_scope(KILN_WORLD_SERVER, kOther);
    CHECK(t_cost_unlock(KILN_WORLD_SERVER, kOther, B, TREE, 1, &paid) == KILN_OK && paid == 2);
    CHECK(hk_set(B, s.list, true, TREE) && hk_set(B, s.list, true, TREE));  // the second NodeSet: the note is used up
    t_scope(0, 0);
    CHECK(rows(kOther) == (std::vector<std::pair<uint32_t, uint16_t>>{{B, 1}}));
    // a scoped Reachable (Kiln's own link check) still notes nothing by itself
    t_scope(KILN_WORLD_SERVER, kOther);
    s.rebuild();
    CHECK(hk_reach(B, s.ui, TREE));
    CHECK(hk_set(B, s.list, true, TREE));
    t_scope(0, 0);
    CHECK(rows(kOther).size() == 1);
    t_cost_forget(KILN_WORLD_SERVER, kPlayer);
    t_cost_forget(KILN_WORLD_SERVER, kOther);
}

void refusals() {
    uint32_t paid = 0;
    CHECK(t_cost_unlock(KILN_WORLD_SERVER, kPlayer, A, TREE, 0, nullptr) == KILN_ERR_INVALID_ARGUMENT);
    CHECK(t_cost_unlock(KILN_WORLD_SERVER, 0, A, TREE, 0, &paid) == KILN_ERR_INVALID_ARGUMENT);
    CHECK(t_cost_unlock(KILN_WORLD_SERVER, kPlayer, A, nullptr, 0, &paid) == KILN_ERR_INVALID_ARGUMENT);
    // a note outside the player's scope (none, or another player's) is refused: it could ride on someone else's NodeSet
    CHECK(t_cost_unlock(KILN_WORLD_SERVER, kPlayer, A, TREE, 1, &paid) == KILN_ERR_INVALID_ARGUMENT);
    t_scope(KILN_WORLD_SERVER, kOther);
    CHECK(t_cost_unlock(KILN_WORLD_SERVER, kPlayer, A, TREE, 1, &paid) == KILN_ERR_INVALID_ARGUMENT);
    t_scope(0, 0);
    // without the shadow hooks there is no rule to apply: the caller uses the game's price, as the game's unlock does
    g_level.store(0);
    CHECK(t_cost_unlock(KILN_WORLD_SERVER, kPlayer, A, TREE, 0, &paid) == KILN_ERR_UNAVAILABLE);
    g_level.store(1);
}

void the_game_unlock_is_unchanged() {
    Player p;
    fresh(p, kPlayer);
    CHECK(t_cost_set(KILN_WORLD_SERVER, kPlayer, 0.5f) == KILN_OK);
    CHECK(game_unlock(p, A) == -1);  // 0 spent less A's pending discount of 1: the check compares -1 + 2 <= points
    CHECK(rows(kPlayer) == (std::vector<std::pair<uint32_t, uint16_t>>{{A, 1}}));
    CHECK(spent(p) == 1);
    t_cost_forget(KILN_WORLD_SERVER, kPlayer);
}
}  // namespace
}  // namespace kiln::skills::shadow

int main() {
    using namespace kiln::skills::shadow;
    setup();
    no_rule_is_the_game_price();
    a_factor_below_one_charges_the_discounted_price();
    a_factor_above_one_is_the_game_price();
    without_the_note_nothing_is_recorded();
    refusals();
    the_game_unlock_is_unchanged();
    std::printf("test_unlock_cost: %d PASS, %d FAIL\n", pass, fail);
    return fail ? 1 : 0;
}
