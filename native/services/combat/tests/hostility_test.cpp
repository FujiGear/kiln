// SPDX-License-Identifier: MIT
// kiln.combat.hostility on the host: the group tables, the snapshot's effective rule, and each wrapped native's decision
// over a fake game (entities with factions and roots, lists, the leaves). No game, no Wine.
#include "../hostility_core.h"

#include <cstdio>
#include <map>
#include <thread>
#include <vector>

using namespace kc::hostility;

namespace {
int checks = 0, failed = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failed; std::printf("FAIL %d %s\n", __LINE__, #x); } } while (0)

// The game's leaves as docs/re/admin-protect.md 1.1 reads them (S 0x94a160 / 0x94a6f0).
bool side(uint8_t f) { return f == 7 || f == 8 || f == 11; }
bool leaf_enemy(uint8_t a, uint8_t b) {
    if (a == 0) return false;
    if (side(a) && side(b)) return false;
    if (a == 1) return true;
    if (a == b) return false;
    return true;  // the fixed creature pairs do not matter here
}
bool leaf_friend(uint8_t a, uint8_t b) { return a == b || (side(a) && side(b)); }

struct FakeGame {
    uint32_t self_ = 0, program_ = 0x1234, site_ = 7;
    std::map<uint32_t, uint8_t> factions;
    std::map<uint32_t, uint32_t> root_;
    std::map<uint64_t, std::vector<uint32_t>> lists;
    int root_reads = 0, removes = 0;

    uint32_t self() { return self_; }
    uint32_t program() { return program_; }
    uint32_t site() { return site_; }
    uint32_t root(uint32_t e) {
        ++root_reads;
        auto it = root_.find(e);
        return it == root_.end() ? 0 : it->second;
    }
    uint8_t faction_of(uint32_t e) {
        auto it = factions.find(e);
        if (it != factions.end()) return it->second;
        auto r = root_.find(e);  // the program's read falls back to the root's Faction
        return r != root_.end() && factions.count(r->second) ? factions[r->second] : 0;
    }
    uint8_t faction(uint32_t e) { return faction_of(e); }
    bool is_enemy_faction(uint8_t a, uint8_t b) { return leaf_enemy(a, b); }
    bool is_friend_faction(uint8_t a, uint8_t b) { return leaf_friend(a, b); }
    uint32_t list_count(uint64_t l) { return static_cast<uint32_t>(lists[l].size()); }
    uint32_t list_element(uint64_t l, uint32_t i, uint32_t) { return i < lists[l].size() ? lists[l][i] : 0; }
    void list_remove(uint64_t l, uint32_t i) {
        ++removes;
        auto& v = lists[l];
        if (i < v.size()) v.erase(v.begin() + i);
    }
};

// ImpactVariable.offsetInBytes as all 7 builds' isEnemy reads it (sigdb combat/pvp.var_offset since 0.2.0-dev.32.16).
constexpr int64_t kVarOffset = 0x0e;

// An instance's variables: slot i at offset 16 * i (handles 0xFFFF0000 | i), the offset at `at` of each 24-byte entry.
struct FakeVars {
    std::vector<uint8_t> layout = std::vector<uint8_t>(24 * 8, 0);
    std::vector<uint8_t> data = std::vector<uint8_t>(16 * 8, 0);
    uint32_t args[8] = {};
    uint32_t argc = 0;
    int64_t at = kVarOffset;
    explicit FakeVars(int64_t where = kVarOffset) : at(where) {
        for (uint16_t i = 0; i < 8; ++i) {
            const uint16_t off = static_cast<uint16_t>(16 * i);
            std::memcpy(&layout[i * 24 + static_cast<size_t>(where)], &off, 2);
        }
    }
    template <typename T>
    void set(uint32_t arg, uint32_t slot, T value) {
        args[arg] = 0xFFFF0000u | slot;
        std::memcpy(&data[16 * slot], &value, sizeof value);
        argc = std::max(argc, arg + 1);
    }
    void none(uint32_t arg) {
        args[arg] = 0;
        argc = std::max(argc, arg + 1);
    }
    template <typename T>
    T get(uint32_t slot) const {
        T v;
        std::memcpy(&v, &data[16 * slot], sizeof v);
        return v;
    }
    Vars view() { return Vars{args, argc, layout.data(), 8, data.data(), data.size(), at}; }
};

constexpr uint64_t A = 101, B = 202;  // two owners (mods)

void test_registry() {
    Registry r;
    CHECK(r.set_group(A, 0, 1) == Registry::BadArgument);     // not a player
    CHECK(r.set_group(A, 1024, 1) == Registry::BadArgument);  // past the player range
    CHECK(r.set_group(A, 3, kMaxGroup + 1) == Registry::BadArgument);
    CHECK(r.set_hostile(A, 0, 1, true) == Registry::BadArgument);  // group 0 is never hostile
    CHECK(r.set_hostile(A, 1, kMaxGroup + 1, true) == Registry::BadArgument);
    CHECK(r.set_group(A, 3, 1) == Registry::Ok && r.group_of(A, 3) == 1 && r.group_of(B, 3) == 0);
    CHECK(r.set_group(A, 4, 2) == Registry::Ok);
    auto s = r.build();
    CHECK(!s->any() && !s->hostile(3, 4));  // groups but no pair: nothing armed
    CHECK(r.set_hostile(A, 2, 1, true) == Registry::Ok);
    s = r.build();
    CHECK(s->any() && s->pairs == 1 && s->grouped == 2);
    CHECK(s->hostile(3, 4) && s->hostile(4, 3));  // symmetric
    CHECK(!s->hostile(3, 3));                     // nobody hits themself
    CHECK(!s->hostile(3, 5));                     // 5 has no group
    // friendly fire inside a group
    CHECK(r.set_group(A, 5, 1) == Registry::Ok);
    s = r.build();
    CHECK(!s->hostile(3, 5));
    CHECK(r.set_hostile(A, 1, 1, true) == Registry::Ok);
    s = r.build();
    CHECK(s->hostile(3, 5) && s->hostile(5, 4));
    // another owner's groups do not combine with A's pairs
    Registry r2;
    r2.set_group(A, 3, 1);
    r2.set_hostile(A, 1, 2, true);
    r2.set_group(B, 4, 2);
    s = r2.build();
    CHECK(!s->hostile(3, 4));
    r2.set_hostile(B, 2, 7, true);
    r2.set_group(B, 3, 7);
    s = r2.build();
    CHECK(s->hostile(3, 4) && s->owner_count == 2);  // any owner: B makes 3 and 4 hostile
    // a player leaving clears every owner's group of the entity
    CHECK(r2.clear_player(3));
    s = r2.build();
    CHECK(!s->hostile(3, 4) && r2.group_of(A, 3) == 0 && r2.group_of(B, 3) == 0);
    // an owner unloading
    CHECK(r.clear_owner(A) && !r.clear_owner(A));
    s = r.build();
    CHECK(!s->any() && s->pairs == 0 && s->grouped == 0 && s->owner_count == 0);
    // the service skips a change that changes nothing (no snapshot rebuilt for a mod that re-applies every few steps)
    Registry r4;
    r4.set_group(A, 3, 1);
    r4.set_hostile(A, 1, 2, true);
    CHECK(r4.has_pair(A, 2, 1) && r4.has_pair(A, 1, 2) && !r4.has_pair(B, 1, 2) && !r4.has_pair(A, 1, 1));
    // a world change: every player's groups go, every owner's pairs stay (the mod's own declarations)
    r4.set_group(B, 4, 9);
    r4.set_hostile(B, 9, 9, true);
    CHECK(r4.clear_groups() && !r4.clear_groups());
    CHECK(r4.group_of(A, 3) == 0 && r4.group_of(B, 4) == 0 && r4.has_pair(A, 1, 2) && r4.has_pair(B, 9, 9));
    auto s4 = r4.build();
    CHECK(!s4->any() && s4->pairs == 2 && s4->grouped == 0);
    // withdrawing the pair
    Registry r3;
    r3.set_group(A, 3, 1);
    r3.set_group(A, 4, 2);
    r3.set_hostile(A, 1, 2, true);
    r3.set_hostile(A, 2, 1, false);
    CHECK(!r3.build()->hostile(3, 4));
}

std::unique_ptr<Snap> two_teams() {
    Registry r;
    r.set_group(A, 1, 1);
    r.set_group(A, 2, 2);
    r.set_group(A, 3, 1);
    r.set_hostile(A, 1, 2, true);
    return r.build();
}

FakeGame world() {
    FakeGame g;
    g.factions = {{1, 7}, {2, 7}, {3, 7}, {5050, 3}};
    g.root_ = {{5900, 1}, {5901, 2}, {5950, 5050}};  // 5900: player 1's swing, 5901: player 2's arrow, 5950: a Vukah's attack
    return g;
}

void test_pair() {
    auto s = two_teams();
    Census census;
    {  // isEnemy(unconnected, 2) from player 1's swing: the game says friends; Kiln says enemy
        FakeGame g = world();
        g.self_ = 5900;
        FakeVars v;
        v.none(0);
        v.set<uint32_t>(1, 1, 2);
        const Answer a = decide_pair(*s, v.view(), g, IsEnemy, &census);
        CHECK(a.decided && a.error == 0 && a.value == 1 && a.hit);
        const Answer f = decide_pair(*s, v.view(), g, IsFriend, &census);
        CHECK(f.decided && f.value == 0 && f.hit);
    }
    {  // teammates (1 and 3): the game's answer stands
        FakeGame g = world();
        g.self_ = 5900;
        FakeVars v;
        v.none(0);
        v.set<uint32_t>(1, 1, 3);
        CHECK(!decide_pair(*s, v.view(), g, IsEnemy, nullptr).decided);
    }
    {  // a connected first entity (player 2's arrow) against player 1
        FakeGame g = world();
        g.self_ = 5950;
        FakeVars v;
        v.set<uint32_t>(0, 2, 5901);
        v.set<uint32_t>(1, 3, 1);
        CHECK(decide_pair(*s, v.view(), g, IsEnemy, nullptr).decided);
    }
    {  // a creature's attack: not armed, one root read, no answer
        FakeGame g = world();
        g.self_ = 5950;
        FakeVars v;
        v.none(0);
        v.set<uint32_t>(1, 1, 1);
        CHECK(!decide_pair(*s, v.view(), g, IsEnemy, nullptr).decided && g.root_reads == 1);
    }
    {  // a player hitting themself, and an unconnected target
        FakeGame g = world();
        g.self_ = 5900;
        FakeVars v;
        v.none(0);
        v.set<uint32_t>(1, 1, 1);
        CHECK(!decide_pair(*s, v.view(), g, IsEnemy, nullptr).decided);
        FakeVars w;
        w.none(0);
        w.none(1);
        CHECK(!decide_pair(*s, w.view(), g, IsEnemy, nullptr).decided);
    }
    {  // nothing declared: nothing answered and no root read for a player's own entity
        Registry r;
        auto empty = r.build();
        FakeGame g = world();
        g.self_ = 1;
        FakeVars v;
        v.none(0);
        v.set<uint32_t>(1, 1, 2);
        CHECK(!decide_pair(*empty, v.view(), g, IsEnemy, nullptr).decided && g.root_reads == 0);
    }
    const auto rows = census.rows();
    CHECK(rows.empty());  // census off: nothing recorded
}

// Since 0.2.0-dev.32.16 the variable offset is the build's (sigdb combat/pvp.var_offset). Not captured: no variable is
// read, so every native runs as the game's; a build that moves it: the variables are read where it says.
void test_var_offset() {
    auto s = two_teams();
    {
        FakeGame g = world();
        g.self_ = 5900;
        FakeVars v;
        v.none(0);
        v.set<uint32_t>(1, 1, 2);
        Vars lost = v.view();
        lost.var_offset = -1;
        CHECK(lost.var(1, 4) == nullptr && !decide_pair(*s, lost, g, IsEnemy, nullptr).decided);
        lost.var_offset = 23;  // a u16 past the 24-byte entry: refused
        CHECK(lost.var(1, 4) == nullptr && !decide_pair(*s, lost, g, IsEnemy, nullptr).decided);
        CHECK(decide_pair(*s, v.view(), g, IsEnemy, nullptr).decided);
    }
    {
        FakeGame g = world();
        g.self_ = 5900;
        FakeVars moved(0x10);
        moved.none(0);
        moved.set<uint32_t>(1, 1, 2);
        const Answer a = decide_pair(*s, moved.view(), g, IsEnemy, nullptr);
        CHECK(a.decided && a.value == 1);
        Vars old = moved.view();
        old.var_offset = kVarOffset;  // the old compiled offset reads the wrong bytes on that build
        CHECK(old.var(1, 4) != moved.view().var(1, 4));
    }
}

void test_filter_friends() {
    auto s = two_teams();
    for (int enemies = 0; enemies < 2; ++enemies) {
        FakeGame g = world();
        g.self_ = 5900;  // player 1's swing
        g.lists[77] = {5050, 2, 3};  // a Vukah, a hostile player, a teammate
        FakeVars v;
        v.set<uint64_t>(0, 0, 0);  // out list
        v.set<uint8_t>(1, 1, static_cast<uint8_t>(enemies));
        v.set<uint64_t>(2, 2, 77);
        v.none(3);
        const Answer a = decide_filter_friends(*s, v.view(), g, nullptr);
        CHECK(a.decided && a.error == 0 && a.value == 1 && a.hit);
        CHECK(v.get<uint64_t>(0) == 77);  // the native copies in to out first
        if (enemies) CHECK((g.lists[77] == std::vector<uint32_t>{5050, 2}));  // the Vukah and the hostile player
        else CHECK((g.lists[77] == std::vector<uint32_t>{3}));             // the teammate only
    }
    {  // no hostile player in the list: the game's native runs
        FakeGame g = world();
        g.self_ = 5900;
        g.lists[77] = {5050, 3};
        FakeVars v;
        v.none(0);
        v.set<uint8_t>(1, 1, 1);
        v.set<uint64_t>(2, 2, 77);
        CHECK(!decide_filter_friends(*s, v.view(), g, nullptr).decided && g.removes == 0);
    }
    {  // switched off by its enabled argument: copied, nothing removed, value 1
        FakeGame g = world();
        g.self_ = 5900;
        g.lists[77] = {5050, 2};
        FakeVars v;
        v.set<uint64_t>(0, 0, 0);
        v.set<uint8_t>(1, 1, 1);
        v.set<uint64_t>(2, 2, 77);
        v.set<uint8_t>(3, 3, 0);
        const Answer a = decide_filter_friends(*s, v.view(), g, nullptr);
        CHECK(a.decided && a.value == 1 && g.removes == 0 && v.get<uint64_t>(0) == 77);
    }
    {  // a creature's program: never answered
        FakeGame g = world();
        g.self_ = 5950;
        g.lists[77] = {1, 2};
        FakeVars v;
        v.none(0);
        v.set<uint8_t>(1, 1, 1);
        v.set<uint64_t>(2, 2, 77);
        CHECK(!decide_filter_friends(*s, v.view(), g, nullptr).decided);
    }
    {  // a list element that is an attack of the hostile player resolves through its root
        FakeGame g = world();
        g.self_ = 5900;
        g.lists[77] = {5901};
        FakeVars v;
        v.none(0);
        v.set<uint8_t>(1, 1, 1);
        v.set<uint64_t>(2, 2, 77);
        CHECK(decide_filter_friends(*s, v.view(), g, nullptr).decided && g.lists[77].size() == 1);
    }
}

void test_masks() {
    auto s = two_teams();
    const uint16_t enemies = kExpectedEnemyMask;
    {  // a mask of creature factions (Vukah 3, Wildlife 5): the hostile player joins it, the teammate does not
        FakeGame g = world();
        g.self_ = 5900;
        g.lists[5] = {5050, 2, 3};
        FakeVars v;
        v.none(0);
        v.set<uint16_t>(1, 1, (1u << 3) | (1u << 5));
        v.set<uint64_t>(2, 2, 5);
        v.none(3);
        v.none(4);
        const Answer a = decide_filter_faction(*s, v.view(), g, enemies, nullptr);
        CHECK(a.decided && a.value == 1 && a.hit && (g.lists[5] == std::vector<uint32_t>{5050, 2}));
    }
    {  // the override mask (argument 4) wins; a mask of the player side only adds no one
        FakeGame g = world();
        g.self_ = 5900;
        g.lists[5] = {5050, 2};
        FakeVars v;
        v.none(0);
        v.set<uint16_t>(1, 1, 1u << 3);
        v.set<uint64_t>(2, 2, 5);
        v.none(3);
        v.set<uint16_t>(4, 4, 1u << 7);
        CHECK(!decide_filter_faction(*s, v.view(), g, enemies, nullptr).decided);
    }
    {  // Environment alone is not a mask a hostile player joins
        FakeGame g = world();
        g.self_ = 5900;
        g.lists[5] = {2};
        FakeVars v;
        v.none(0);
        v.set<uint16_t>(1, 1, 1u << 0);
        v.set<uint64_t>(2, 2, 5);
        CHECK(!decide_filter_faction(*s, v.view(), g, enemies, nullptr).decided);
    }
    {  // hasFaction
        FakeGame g = world();
        g.self_ = 5900;
        FakeVars v;
        v.set<uint16_t>(0, 0, 1u << 3);
        v.set<uint32_t>(1, 1, 2);
        v.none(2);
        const Answer a = decide_has_faction(*s, v.view(), g, enemies, nullptr);
        CHECK(a.decided && a.value == 1 && a.hit);
        FakeVars w;
        w.set<uint16_t>(0, 0, 1u << 3);
        w.set<uint32_t>(1, 1, 3);  // the teammate
        CHECK(!decide_has_faction(*s, w.view(), g, enemies, nullptr).decided);
        FakeVars x;
        x.set<uint16_t>(0, 0, 1u << 3);
        x.set<uint32_t>(1, 1, 2);
        x.set<uint16_t>(2, 2, 1u << 7);  // override: the player side only
        CHECK(!decide_has_faction(*s, x.view(), g, enemies, nullptr).decided);
    }
}

void test_leaf_mask_and_census() {
    CHECK(enemy_mask_from(leaf_enemy) == kExpectedEnemyMask);
    CHECK(kExpectedEnemyMask == 0xF67E);
    auto s = two_teams();
    Census c;
    c.start();
    FakeGame g = world();
    g.self_ = 5900;
    FakeVars v;
    v.none(0);
    v.set<uint32_t>(1, 1, 5050);
    for (int i = 0; i < 3; ++i) decide_pair(*s, v.view(), g, IsEnemy, &c);
    v.set<uint32_t>(1, 1, 2);
    decide_pair(*s, v.view(), g, IsEnemy, &c);
    auto rows = c.rows();
    CHECK(rows.size() == 1 && rows[0].native == IsEnemy && rows[0].program == 0x1234 && rows[0].site == 7 &&
          rows[0].calls == 4 && rows[0].players == 1);
    c.stop();
    decide_pair(*s, v.view(), g, IsEnemy, &c);
    CHECK(c.rows()[0].calls == 4);
    // concurrent notes (impact jobs may run on workers)
    c.start();
    std::vector<std::thread> t;
    for (int k = 0; k < 4; ++k)
        t.emplace_back([&c, k] {
            for (int i = 0; i < 1000; ++i) c.note(IsFriend, 0x100u + static_cast<uint32_t>(k), 1, i % 2 == 0);
        });
    for (auto& x : t) x.join();
    rows = c.rows();
    uint32_t calls = 0;
    for (auto& r : rows) calls += r.calls;
    CHECK(rows.size() == 4 && calls == 4000);
}
// The snapshot store: the attachments read inside the step with no lock; is_hostile and status read from any thread
// while the tick thread publishes and Post frees the retired snapshots (ASan / TSan see a read of a freed one).
void test_snap_store() {
    SnapStore store;
    CHECK(!store.step_view()->any());
    std::atomic<bool> stop{false};
    std::atomic<uint64_t> reads{0}, hostile{0};
    std::vector<std::thread> readers;
    for (int k = 0; k < 3; ++k)
        readers.emplace_back([&] {
            while (!stop.load(std::memory_order_relaxed)) {
                if (store.read([](const Snap& sn) { return sn.hostile(1, 2); })) hostile.fetch_add(1);
                reads.fetch_add(1);
            }
        });
    Registry r;
    r.set_group(A, 1, 1);
    r.set_group(A, 2, 2);
    for (int i = 0; i < 400; ++i) {
        r.set_hostile(A, 1, 2, i % 2 == 0);  // a mod toggling the pair: each change a new snapshot
        store.publish(r.build());
        if (i % 4 == 3) store.reclaim();  // Post
    }
    while (reads.load() < 1000) std::this_thread::yield();
    stop = true;
    for (auto& x : readers) x.join();
    store.reclaim();
    CHECK(store.retired() == 0);
    CHECK(!store.step_view()->hostile(1, 2));  // the last change withdrew the pair
    CHECK(reads.load() >= 1000);
}
}  // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    test_registry();
    test_pair();
    test_var_offset();
    test_filter_friends();
    test_masks();
    test_leaf_mask_and_census();
    test_snap_store();
    std::printf("hostility: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
