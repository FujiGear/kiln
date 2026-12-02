// SPDX-License-Identifier: MIT
// progression_plan.h: the restore plan over a fake tree whose link check and setter play the game's (respec-apis).
#include <chrono>
#include <cstdio>
#include <map>
#include <set>
#include <utility>
#include <vector>

#include "../progression_plan.h"

namespace {
int pass = 0, fail = 0;
#define CHECK(x) ((x) ? ++pass : (++fail, std::printf("FAIL line %d: %s\n", __LINE__, #x)))

using namespace kiln::progression::plan;

// A tree: roots, nodes with a price and levels, links (both ways, as the game's reachability reads them).
struct FakeTree {
    std::map<uint32_t, NodeFacts> nodes;
    std::multimap<uint32_t, uint32_t> links;
    void node(uint32_t id, uint16_t cost, uint8_t max = 0, bool root = false, bool shadow = false) {
        NodeFacts f;
        f.known = true, f.root = root, f.shadow = shadow, f.max = max, f.cost = cost, f.paid = cost;
        nodes[id] = f;
    }
    // unlock-pricing: what each level costs the player under a PlayerRules.SkillCost factor (kiln.skills cost_unlock:
    // the price times the factor, rounded up; here half)
    void half() {
        for (auto& [id, f] : nodes) f.paid = static_cast<uint16_t>((f.cost + 1) / 2);
    }
    void link(uint32_t a, uint32_t b) { links.emplace(a, b), links.emplace(b, a); }
};

// The ops progression.cpp passes, over a copy of the player's list. The "game" reads only the masks the last rebuild made.
struct FakeOps {
    explicit FakeOps(const FakeTree& t, std::map<uint32_t, uint32_t> list = {}) : tree(t), copy(std::move(list)) {}
    const FakeTree& tree;
    std::map<uint32_t, uint32_t> copy;    // the scratch list: id -> level
    std::set<uint32_t> masks;              // unlocked ids as of the last rebuild
    size_t capacity = 256;
    int rebuilds = 0, reach_calls = 0, sets = 0;
    bool fault_reach = false, deny_connected = false;
    int free = 0;  // the world's free-skills flag as the game's own function answers it (-1: not read)
    int free_skills() const { return free; }
    NodeFacts facts(uint32_t id) const {
        auto it = tree.nodes.find(id);
        return it == tree.nodes.end() ? NodeFacts{} : it->second;
    }
    bool on(uint32_t id) const { return masks.count(id) || facts(id).root; }
    int rebuild() {
        ++rebuilds;
        masks.clear();
        for (auto& [id, lv] : copy)
            if (lv) masks.insert(id);
        return 1;
    }
    int reachable(uint32_t id) {
        ++reach_calls;
        if (fault_reach) return -1;
        auto [a, b] = tree.links.equal_range(id);
        for (auto it = a; it != b; ++it)
            if (on(it->second)) return 1;
        return 0;
    }
    int unlock(uint32_t id) {
        ++sets;
        const NodeFacts f = facts(id);
        uint32_t& lv = copy[id];
        size_t used = 0;
        for (auto& [k, l] : copy) used += l ? 1 : 0;
        if (lv == 0 && used >= capacity) return 0;
        if (f.max ? lv >= f.max : lv >= 1) return 0;
        ++lv;
        return 1;
    }
    int connected() {
        if (deny_connected) return 0;
        std::set<uint32_t> seen;
        std::vector<uint32_t> todo;
        for (auto& [id, f] : tree.nodes)
            if (f.root) todo.push_back(id), seen.insert(id);
        while (!todo.empty()) {
            const uint32_t n = todo.back();
            todo.pop_back();
            auto [a, b] = tree.links.equal_range(n);
            for (auto it = a; it != b; ++it)
                if (masks.count(it->second) && seen.insert(it->second).second) todo.push_back(it->second);
        }
        for (uint32_t id : masks)
            if (!seen.count(id)) return 0;
        return 1;
    }
};

// root 1 - 10 (cost 1) - 11 (cost 2, 3 levels) - 12 (cost 3); root 1 - 20 (cost 1); 30 is linked to nothing; 40 shadow on 20
FakeTree tree() {
    FakeTree t;
    t.node(1, 0, 0, true);
    t.node(10, 1);
    t.node(11, 2, 3);
    t.node(12, 3);
    t.node(20, 1);
    t.node(30, 1);
    t.node(40, 1, 0, false, true);
    t.link(1, 10), t.link(10, 11), t.link(11, 12), t.link(1, 20), t.link(20, 40);
    return t;
}

// What Kiln's unlock would do with the order, one step at a time on the player's own list, with its own checks: the game's
// unlock handler's (S 0xbbc60): no cost check for a price of 0 or under free skills, else spent + the price the player
// pays <= total; each level then counts what was paid.
bool replay(const FakeTree& t, std::map<uint32_t, uint32_t> list, const std::vector<uint32_t>& order, int64_t spent, int64_t total,
            int free = 0) {
    FakeOps ops{t, list};
    for (uint32_t id : order) {
        ops.rebuild();
        if (ops.reachable(id) != 1) return false;
        const NodeFacts f = ops.facts(id);
        if (f.cost != 0 && free != 1 && total < spent + f.paid) return false;
        if (ops.unlock(id) != 1) return false;
        spent += f.paid;
    }
    return true;
}

void test_empty_tree_to_a_build() {
    const FakeTree t = tree();
    FakeOps ops{t};
    std::vector<uint32_t> order;
    // listed deepest first: the plan still unlocks in an order the link check accepts
    const std::vector<Want> build{{12, 1}, {11, 3}, {10, 1}, {20, 1}, {1, 1}};
    const Outcome o = make(build, {}, 0, 20, ops, &order);
    CHECK(o.problem == kOk);
    CHECK(order.size() == 6);  // 10, 20, 11 x3, 12 (the root needs nothing)
    CHECK(o.need == 1 + 1 + 3 * 2 + 3 && o.have == 20 && o.steps == 6);
    CHECK(replay(t, {}, order, 0, 20));
    CHECK(order.front() == 10 || order.front() == 20);
    size_t first11 = order.size(), at12 = order.size();
    for (size_t i = 0; i < order.size(); ++i) {
        if (order[i] == 11 && first11 == order.size()) first11 = i;
        if (order[i] == 12) at12 = i;
    }
    CHECK(first11 < at12 && at12 < order.size());  // 12 only once 11 has a level
}

void test_partial_tree_continues_without_a_reset() {
    const FakeTree t = tree();
    std::map<uint32_t, uint32_t> have{{10, 1}, {11, 1}};
    FakeOps ops{t, have};
    std::vector<uint32_t> order;
    const Outcome o = make({{10, 1}, {11, 2}, {12, 1}}, {{10, 1}, {11, 1}}, 3, 8, ops, &order);
    CHECK(o.problem == kOk);
    CHECK(order == (std::vector<uint32_t>{11, 12}));
    CHECK(o.need == 3 + 2 + 3);
    CHECK(replay(t, have, order, 3, 8));
    // the same build already complete: nothing to do, ok
    std::vector<uint32_t> none;
    FakeOps done{t, {{10, 1}, {11, 2}, {12, 1}}};
    const Outcome d = make({{10, 1}, {11, 2}, {12, 1}}, {{10, 1}, {11, 2}, {12, 1}}, 8, 8, done, &none);
    CHECK(d.problem == kOk && none.empty() && d.need == 8);
}

void test_reasons() {
    const FakeTree t = tree();
    std::vector<uint32_t> order;
    {
        FakeOps ops{t};
        const Outcome o = make({{10, 1}, {99, 1}}, {}, 0, 50, ops, &order);
        CHECK(o.problem == kUnknownNode && o.node == 99);
    }
    {
        FakeOps ops{t};
        CHECK(make({{10, 1}, {10, 1}}, {}, 0, 50, ops, &order).problem == kDuplicate);
    }
    {
        FakeOps ops{t};
        const Outcome o = make({{10, 1}, {11, 4}}, {}, 0, 50, ops, &order);
        CHECK(o.problem == kBadLevel && o.node == 11 && o.level == 4 && o.max == 3);
        CHECK(make({{10, 2}}, {}, 0, 50, ops, &order).problem == kBadLevel);   // a plain node: level 1 only
        CHECK(make({{10, 0}}, {}, 0, 50, ops, &order).problem == kBadLevel);
    }
    {
        // the player has 20 and 11 at 2: a build without 20, or with 11 at 1, needs a reset first
        FakeOps ops{t, {{10, 1}, {11, 2}, {20, 1}}};
        const Outcome a = make({{10, 1}, {11, 2}}, {{10, 1}, {11, 2}, {20, 1}}, 6, 50, ops, &order);
        CHECK(a.problem == kNeedsReset && a.node == 20 && a.current == 1 && a.level == 0);
        const Outcome b = make({{10, 1}, {11, 1}, {20, 1}}, {{10, 1}, {11, 2}, {20, 1}}, 6, 50, ops, &order);
        CHECK(b.problem == kNeedsReset && b.node == 11 && b.current == 2 && b.level == 1);
        CHECK(ops.sets == 0);  // refused before anything was tried
    }
    {
        FakeOps ops{t};
        const Outcome o = make({{10, 1}, {30, 1}}, {}, 0, 50, ops, &order);
        CHECK(o.problem == kNotConnected && o.node == 30);
    }
    {
        FakeOps ops{t};
        const Outcome o = make({{10, 1}, {11, 3}, {12, 1}}, {}, 0, 9, ops, &order);
        CHECK(o.problem == kNotEnoughPoints && o.need == 10 && o.have == 9);
        FakeOps spent{t, {{20, 1}}};
        const Outcome s = make({{20, 1}, {10, 1}}, {{20, 1}}, 5, 5, spent, &order);  // 5 already spent (discounts in it)
        CHECK(s.problem == kNotEnoughPoints && s.need == 6 && s.have == 5);
    }
    {
        FakeOps ops{t, {{20, 1}}};
        const Outcome o = make({{20, 1}, {40, 1}}, {{20, 1}}, 1, 50, ops, &order);
        CHECK(o.problem == kShadowNode && o.node == 40);
        // a shadow node the player already has at the build's level needs nothing
        FakeOps has{t, {{20, 1}}};
        CHECK(make({{20, 1}, {40, 1}}, {{20, 1}, {40, 1}}, 2, 50, has, &order).problem == kOk);
    }
    {
        FakeOps ops{t};
        ops.capacity = 1;
        const Outcome o = make({{10, 1}, {20, 1}}, {}, 0, 50, ops, &order);
        CHECK(o.problem == kListFull);
    }
    {
        FakeOps ops{t};
        ops.fault_reach = true;
        CHECK(make({{10, 1}}, {}, 0, 50, ops, &order).problem == kUnavailable);
        FakeOps deny{t};
        deny.deny_connected = true;
        const Outcome c = make({{10, 1}}, {}, 0, 50, deny, &order);
        CHECK(c.problem == kNotConnected && c.node == 0);
        FakeOps unread{t};
        CHECK(make({{10, 1}}, {}, -1, 50, unread, &order).problem == kUnavailable);
    }
}

// unlock-pricing (owner 12-02): the plan's points follow what Kiln's unlock charges, which is what the game's own unlock
// charges under the player's rules: the SkillCost price, no cost check under free skills or for a free node.
void test_points_follow_the_game_unlock_price() {
    std::vector<uint32_t> order;
    // no rule: the game's price (10 for 10, 11 x3, 12)
    {
        const FakeTree t = tree();
        FakeOps ops{t};
        const Outcome o = make({{10, 1}, {11, 3}, {12, 1}}, {}, 0, 9, ops, &order);
        CHECK(o.problem == kNotEnoughPoints && o.need == 10 && o.have == 9);
    }
    // No Unlock calls are needed: unreadable points do not prevent restoring a build already held.
    {
        const FakeTree t = tree();
        FakeOps ops{t, {{10, 1}}};
        const Outcome o = make({{10, 1}}, {{10, 1}}, -1, -1, ops, &order);
        CHECK(o.problem == kOk && order.empty() && o.need == 0 && o.have == 0);
        CHECK(ops.sets == 0 && ops.rebuilds == 0);
    }
    // a factor of 0.5: 1 + 3 x 1 + 2 = 6 of 9: ok, and Kiln's unlock passes every step at that price
    FakeTree half = tree();
    half.half();
    {
        FakeOps ops{half};
        const Outcome o = make({{10, 1}, {11, 3}, {12, 1}}, {}, 0, 9, ops, &order);
        CHECK(o.problem == kOk && o.need == 6 && o.have == 9 && order.size() == 5);
        CHECK(replay(half, {}, order, 0, 9));
        CHECK(!replay(tree(), {}, order, 0, 9));  // the game's price would not
    }
    // under the factor, still too few: NotEnoughPoints with the discounted need
    {
        FakeOps ops{half};
        const Outcome o = make({{10, 1}, {11, 3}, {12, 1}}, {}, 2, 7, ops, &order);
        CHECK(o.problem == kNotEnoughPoints && o.need == 8 && o.have == 7);
        CHECK(order.empty() || !replay(half, {}, order, 2, 7));
    }
    // the world's free-skills flag on: the game's unlock skips its cost check, and so does the plan (spent still grows)
    {
        const FakeTree t = tree();
        FakeOps ops{t};
        ops.free = 1;
        const Outcome o = make({{10, 1}, {11, 3}, {12, 1}}, {}, 0, 0, ops, &order);
        CHECK(o.problem == kOk && o.need == 10 && o.have == 0 && order.size() == 5);
        CHECK(replay(t, {}, order, 0, 0, 1));
        FakeOps unknown{t};
        unknown.free = -1;  // not read on this build: checked, as the flag is off in every shipped build
        CHECK(make({{10, 1}, {11, 3}, {12, 1}}, {}, 0, 0, unknown, &order).problem == kNotEnoughPoints);
    }
    // a node of price 0 is never cost-checked by the game: an over-budget tree may still take it
    {
        FakeTree t = tree();
        t.node(50, 0);
        t.link(1, 50);
        FakeOps ops{t};
        const Outcome o = make({{50, 1}}, {}, 5, 3, ops, &order);
        CHECK(o.problem == kOk && order == (std::vector<uint32_t>{50}));
        CHECK(replay(t, {}, order, 5, 3));
        FakeOps more{t};
        CHECK(make({{50, 1}, {20, 1}}, {}, 5, 3, more, &order).problem == kNotEnoughPoints);
    }
}

// The player's own list is never touched: the ops get a copy (progression.cpp copies it the same way).
void test_reads_only() {
    const FakeTree t = tree();
    const std::map<uint32_t, uint32_t> player{{10, 1}};
    FakeOps ops{t, player};
    std::vector<uint32_t> order;
    make({{10, 1}, {11, 3}, {12, 1}, {20, 1}}, {{10, 1}}, 1, 50, ops, &order);
    CHECK(player.size() == 1 && player.at(10) == 1);
    CHECK(ops.copy.at(11) == 3);  // the copy got the plan
}

// Bounded: a tree shaped like the game's (12 roots, 240 nodes 20 deep, listed deepest first) takes one pass per depth.
void test_bounds() {
    {
        FakeTree t;
        std::vector<Want> build;
        for (uint32_t r = 0; r < 12; ++r) {
            const uint32_t root = 1 + r;
            t.node(root, 0, 0, true);
            for (uint32_t d = 0; d < 20; ++d) {
                const uint32_t id = 1000 + r * 100 + d;
                t.node(id, 1, d % 3 ? 0 : 2);
                t.link(d ? id - 1 : root, id);
                build.insert(build.begin(), Want{id, static_cast<uint32_t>(d % 3 ? 1 : 2)});
            }
        }
        FakeOps ops{t};
        std::vector<uint32_t> order;
        const auto t0 = std::chrono::steady_clock::now();
        const Outcome o = make(build, {}, 0, 1000, ops, &order);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        CHECK(o.problem == kOk && order.size() == 240 + 12 * 7);
        CHECK(ops.rebuilds <= 22);
        std::printf("240-node tree 20 deep: %d reachable calls, %d rebuilds, %.2f ms (fakes, sanitizers)\n", ops.reach_calls, ops.rebuilds, ms);
    }
    // the pathological shape: one 255-node chain listed deepest first (n passes, n*n/2 link checks)
    FakeTree t;
    t.node(1, 0, 0, true);
    std::vector<Want> build;
    for (uint32_t i = 0; i < 255; ++i) {
        t.node(100 + i, 1);
        t.link(i ? 99 + i : 1, 100 + i);
        build.push_back({100 + 254 - i, 1});  // deepest first: the worst order
    }
    FakeOps ops{t};
    std::vector<uint32_t> order;
    const auto t0 = std::chrono::steady_clock::now();
    const Outcome o = make(build, {}, 0, 1000, ops, &order);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(o.problem == kOk && order.size() == 255);
    CHECK(ops.rebuilds == 256);  // one per pass + the final check
    std::printf("255-node chain: %d reachable calls, %d rebuilds, %.2f ms (fakes, sanitizers)\n", ops.reach_calls, ops.rebuilds, ms);
}
}  // namespace

int main() {
    test_empty_tree_to_a_build();
    test_partial_tree_continues_without_a_reset();
    test_reasons();
    test_points_follow_the_game_unlock_price();
    test_reads_only();
    test_bounds();
    std::printf("progression_plan_test: %d pass, %d fail\n", pass, fail);
    return fail ? 1 : 0;
}
