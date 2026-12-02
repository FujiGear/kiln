// SPDX-License-Identifier: MIT
// kiln.progression's plan (respec-apis, since 0.2.0-dev.32.11): can this player's skill tree be raised to a target build
// with Kiln's own unlock (Progression.Unlock without force), and in which order. Pure logic over the game's functions:
// progression.cpp passes the game's own link check (SkillReachable) and node setter (SkillNodeSet) on a COPY of the
// player's UnlockedSkillNodes, the tree rebuild and the game's whole-tree connectivity check (SkillTreeConnected); the host
// test passes fakes. Nothing here re-implements the game's link rule: a node joins the plan only when the game's own check
// says it is reachable from what the copy holds at that moment, exactly the check Kiln's unlock makes before each level.
//
// Points: Kiln's unlock (apply_skill) refuses when total < spent + the node's game price, spent being the scoped sum the
// player's progression read gives (shadow nodes and skill-cost discounts counted as paid). Its scoped NodeSet writes no
// skill-cost record, so each level it takes counts at the game's price: the plan needs start + sum(price of each step) <=
// total, which is the last step's check and covers every earlier one (spent only grows).
#pragma once
#include <cstdint>
#include <vector>

namespace kiln::progression::plan {

/// Why a build cannot be restored (KilnSkillPlanResult.problem; Kiln.Players SkillBuildProblem has the same numbers).
enum Problem : uint32_t {
    kOk = 0,
    kNotAPlayer = 1,      // not a player in game (the caller answers NOT_FOUND)
    kUnavailable = 2,     // the tree is not set up, or a game function faulted, or the points did not read
    kUnknownNode = 3,     // node: no such node in the tree
    kDuplicate = 4,       // node: listed twice
    kBadLevel = 5,        // node, level, max: a plain node needs level 1, a node with levels 1..max
    kShadowNode = 6,      // node: a Kiln node past the game's 256 that the build raises: not planned
    kNeedsReset = 7,      // node, current, level: the player has it (at current) and the build has it lower or not at all
    kNotConnected = 8,    // node: the game's link check cannot reach it (0: the game's whole-tree check said no)
    kNotEnoughPoints = 9, // need, have
    kListFull = 10,       // node: the game's setter refused it on the copy (its node list is full)
};

struct Want {
    uint32_t id;
    uint32_t level;
};

/// What the tree says about one node.
struct NodeFacts {
    bool known = false;   // in the tree
    bool root = false;    // a root: always unlocked, never in the list
    bool shadow = false;  // a Kiln shadow node (its level lives in kiln.skills' table)
    uint8_t max = 0;      // 0: one unlock; else levels 1..max
    uint16_t cost = 0;    // the game's price of one level
};

struct Outcome {
    Problem problem = kOk;
    uint32_t node = 0, level = 0, current = 0, max = 0;
    int64_t need = 0, have = 0;
    uint32_t steps = 0;   // unlock steps the plan holds (on kOk: all of them)
};

/// Ops: NodeFacts facts(uint32_t id); int rebuild(); int reachable(uint32_t id); int unlock(uint32_t id); int connected().
/// Each int is 1 yes, 0 no, -1 a fault. `current` is what the player has now (id, level > 0), native and shadow nodes;
/// `start` the scoped points spent, `total` the player's points (both < 0: unreadable). `order` gets one id per unlock.
template <class Ops>
Outcome make(const std::vector<Want>& build, const std::vector<Want>& current, int64_t start, int64_t total, Ops& ops,
             std::vector<uint32_t>* order) {
    Outcome o;
    order->clear();
    struct Pending {
        uint32_t id, left, cost;
    };
    std::vector<NodeFacts> facts;
    facts.reserve(build.size());
    for (size_t i = 0; i < build.size(); ++i) {
        const Want& w = build[i];
        for (size_t k = 0; k < i; ++k)
            if (build[k].id == w.id) return Outcome{kDuplicate, w.id, w.level};
        const NodeFacts f = ops.facts(w.id);
        if (!f.known) return Outcome{kUnknownNode, w.id, w.level};
        const uint32_t max = f.max ? f.max : 1;
        if (w.level < 1 || w.level > max) return Outcome{kBadLevel, w.id, w.level, 0, f.max};
        facts.push_back(f);
    }
    auto level_now = [&](uint32_t id) -> uint32_t {
        for (const Want& c : current)
            if (c.id == id) return c.level;
        return 0;
    };
    // the current tree must be a subset of the build: Kiln's unlock only adds
    for (const Want& c : current) {
        uint32_t want = 0;
        bool listed = false;
        for (const Want& w : build)
            if (w.id == c.id) want = w.level, listed = true;
        if (!listed || want < c.level) return Outcome{kNeedsReset, c.id, listed ? want : 0, c.level};
    }
    std::vector<Pending> pending;
    int64_t price = 0;
    for (size_t i = 0; i < build.size(); ++i) {
        const Want& w = build[i];
        if (facts[i].root) continue;  // always unlocked
        const uint32_t now = level_now(w.id);
        if (w.level <= now) continue;
        if (facts[i].shadow) return Outcome{kShadowNode, w.id, w.level, now, facts[i].max};
        pending.push_back({w.id, w.level - now, facts[i].cost});
        price += static_cast<int64_t>(w.level - now) * facts[i].cost;
    }
    // one level of each node the game's link check reaches per pass, the copy updated after the pass: Kiln's unlock asks
    // the same check before each level, and what the copy holds only grows, so every step stays reachable in this order
    while (!pending.empty()) {
        if (ops.rebuild() != 1) return Outcome{kUnavailable};
        std::vector<size_t> take;
        for (size_t i = 0; i < pending.size(); ++i) {
            const int r = ops.reachable(pending[i].id);
            if (r < 0) return Outcome{kUnavailable, pending[i].id};
            if (r == 1) take.push_back(i);
        }
        if (take.empty()) {
            o = Outcome{kNotConnected, pending.front().id};
            o.steps = static_cast<uint32_t>(order->size());
            return o;
        }
        for (size_t i : take) {
            const int r = ops.unlock(pending[i].id);
            if (r < 0) return Outcome{kUnavailable, pending[i].id};
            if (r != 1) return Outcome{kListFull, pending[i].id};
            order->push_back(pending[i].id);
            --pending[i].left;
        }
        std::vector<Pending> next;
        for (const Pending& p : pending)
            if (p.left) next.push_back(p);
        pending.swap(next);
    }
    // the game's whole-tree rule on the result (the join check's own test): a plan it rejects is no plan
    if (!order->empty()) {
        if (ops.rebuild() != 1) return Outcome{kUnavailable};
        const int c = ops.connected();
        if (c < 0) return Outcome{kUnavailable};
        if (c != 1) return Outcome{kNotConnected, 0};
    }
    if (start < 0 || total < 0) return Outcome{kUnavailable};
    o.steps = static_cast<uint32_t>(order->size());
    o.need = start + price;
    o.have = total;
    if (o.need > total) {
        o.problem = kNotEnoughPoints;
        return o;
    }
    return o;
}

}  // namespace kiln::progression::plan
