// SPDX-License-Identifier: MIT
// kiln.items.layout host test (GitHub issue 168): the checks, the planner and the executor of an equipment layout
// (layout.h) against a fake game that stages a transaction as the game does it: stacks move in place before the commit,
// the equipment selection is written at the commit, a rollback restores the stacks; the game's equip into an occupied
// slot is a swap (counted: a layout must never make one). The issue's cases: A -> B -> A with a full backpack, two
// occupied replacements (two items of one type) and one explicit clear, the same item entities kept; a stale cell; an
// injected failure at every step and a fault at every engine call (nothing changed, or an indeterminate result); plus the
// argument rules, the storage filter, the cells a layout may name, a dry run, the commit's guards and a commit that rolls
// back by itself. What the real game does is not shown here (docs/kiln/services/items.md "Equipment layouts").
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "../layout.h"

using namespace kitems;
using namespace kitems::sets;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    failures += !ok;
}

// the player 1: two backpack pages (full), three equipment pages, an action bar; a storage holder 900 with two pages
constexpr uint32_t P = 1, G1 = 2001, G2 = 2002, EQA = 2003, EQB = 2005, EQC = 2006, BAR = 3001, ST = 900, S1 = 2101, S2 = 2102;
constexpr uint8_t kHead = 5, kRing0 = 10, kRing1 = 11, kRanged = 12, kShield = 13, kArrow = 14, kBackpack = 23, kGlider = 22;
constexpr uint32_t Helm = 0x10000001, Crown = 0x10000002, Ring = 0x20000001, Buckler = 0x30000001, Wood = 0x40000001;
constexpr uint32_t W1 = 5001, W2 = 5002, W3 = 5003, I1 = 5011, I2 = 5012;  // W2 and I2 are two rings of one item type
constexpr uint32_t Staff = 0x50000001, R1 = 5021, R2 = 5022;

uint64_t slot(uint32_t inv, uint32_t i) { return KILN_SLOT_ID(inv, i); }
uint64_t page_slot(uint32_t x) { return x < 8 ? slot(EQA, x) : x < 16 ? slot(EQB, x - 8) : slot(EQC, x - 16); }

uint8_t type_of(uint32_t item, void*) {
    switch (item) {
        case Helm: case Crown: return 13;
        case Ring: return 37;
        case Buckler: return 18;
        case Staff: return 5;
        default: return 0;
    }
}

struct FakeGame final : LayoutEngine {
    SetModel live, before_tx;
    uint64_t pending[kSelectionSlots] = {};
    bool pending_set[kSelectionSlots] = {};
    bool open = false;
    int fail_step = -1;
    uint8_t deselect_error = 0;
    long fault_call = -1;
    bool guards_roll_back = false, commit_rolls_back = false, corrupt_commit = false, rollback_leaks = false;
    bool corrupt_empty_selection = false;
    long calls = 0, calls_after_fault = 0;
    bool faulted = false;
    int tx_opens = 0, commits = 0, rollbacks = 0, frees = 0, steps = 0, swaps = 0;
    bool rollback_after_commit = false;
    std::vector<std::string> log;
    std::map<uint32_t, std::vector<uint8_t>> own;  // each item's own bytes (gem, durability, ...): outside the canonical model

    bool enter() {
        if (faulted) ++calls_after_fault;
        if (calls++ == fault_call) return faulted = true, false;
        return true;
    }
    Stack& at(uint64_t s) { return const_cast<Stack&>(*live.stack_at(s)); }
    void sync() {
        for (ItemRec& r : live.items)
            if (const Stack* s = live.stack_of(r.pide)) r.contained = s->slot, r.owner = KILN_SLOT_INVENTORY(s->slot);
    }
    void mv(uint64_t from, uint64_t to) {
        log.emplace_back("move");
        Stack& a = at(from);
        Stack& b = at(to);
        const Stack moving = a, old = b;
        b.item = moving.item, b.count = moving.count, b.pide = moving.pide;
        a.item = old.item, a.count = old.count, a.pide = old.pide;
        if (!is_empty(old)) ++swaps;
        sync();
    }
    bool read(SetModel* m, SnapStatus* st) override {
        if (!enter()) return false;
        *m = live;
        *st = SnapStatus::Ok;
        return true;
    }
    long tx_open_call = -1;
    bool tx_open(bool) override {
        tx_open_call = calls;
        if (!enter()) return false;
        ++tx_opens;
        open = true;
        before_tx = live;
        std::memset(pending_set, 0, sizeof pending_set);
        return true;
    }
    bool step() { return steps++ == fail_step; }
    bool equip(uint64_t source, uint8_t game_slot, uint8_t* error) override {
        if (!enter()) return false;
        if (step()) return *error = 0x11, true;
        *error = 0;
        const int x = selection_index(game_slot);
        if (game_slot == kRanged) {
            log.push_back("select 12 " + std::to_string(at(source).pide));
            pending[x] = source, pending_set[x] = true;
            return true;  // staff/bow: selection in place, never a move into an equipment page
        }
        uint64_t target = pending_set[x] && pending[x] ? pending[x] : live.equipment[x];
        if (!target)  // the game: the first free cell of an equipment page
            for (uint32_t e : {EQA, EQB, EQC})
                for (uint32_t k = 0; k < 8 && !target; ++k)
                    if (is_empty(at(slot(e, k)))) target = slot(e, k);
        mv(source, target);
        pending[x] = target, pending_set[x] = true;
        return true;
    }
    bool unequip(uint64_t, uint8_t, uint8_t*) override { return enter() && (faulted = true, false); }  // a layout never calls it
    bool locate(uint32_t, uint64_t*) override { return enter() && (faulted = true, false); }
    bool peek(uint64_t cell, Stack* out) override {
        if (!enter()) return false;
        const Stack* s = live.stack_at(cell);
        *out = s ? *s : Stack{};
        return true;
    }
    void queue_deselect(uint8_t game_slot, uint32_t pide, uint8_t* error) {
        log.push_back("deselect " + std::to_string(game_slot) + " " + std::to_string(pide));
        *error = deselect_error;
        if (*error) return;
        const int x = selection_index(game_slot);
        pending[x] = 0, pending_set[x] = true;  // the selection removal, written at the commit
    }
    bool deselect(uint8_t game_slot, uint32_t pide, uint32_t, uint8_t* error) override {
        if (!enter()) return false;
        if (step()) return *error = 0x11, true;
        queue_deselect(game_slot, pide, error);
        return true;
    }
    bool remove_to(uint8_t game_slot, uint64_t equipped, uint64_t to, uint32_t pide, uint32_t, uint8_t* error) override {
        if (!enter()) return false;
        if (step()) return *error = 0x11, true;
        if (at(equipped).pide != pide || !is_empty(at(to))) return *error = 0x15, true;
        queue_deselect(game_slot, pide, error);
        if (*error) return true;
        mv(equipped, to);
        return true;
    }
    bool move(uint64_t from, uint64_t to, uint8_t* error) override {
        if (!enter()) return false;
        if (step()) return *error = 0x11, true;
        *error = 0;
        mv(from, to);
        return true;
    }
    bool guards(bool* would) override {
        if (!enter()) return false;
        *would = guards_roll_back;
        return true;
    }
    bool force_guard_bit() override { return enter(); }
    bool full(const SetModel& m, std::vector<uint8_t>* out) override {
        if (!enter()) return false;
        out->clear();
        auto record = [out](uint32_t e, uint8_t part, const std::vector<uint8_t>& b) {
            const uint32_t n = static_cast<uint32_t>(b.size());
            out->insert(out->end(), reinterpret_cast<const uint8_t*>(&e), reinterpret_cast<const uint8_t*>(&e) + 4);
            out->push_back(part);
            out->insert(out->end(), reinterpret_cast<const uint8_t*>(&n), reinterpret_cast<const uint8_t*>(&n) + 4);
            out->insert(out->end(), b.begin(), b.end());
        };
        std::vector<uint8_t> slots;
        encode(SnapPrefix{}, live, &slots);
        record(m.player, 1, slots);
        for (const ItemRec& r : m.items) record(r.pide, 4, own[r.pide]);
        return true;
    }
    void restore() {
        live.leaves = before_tx.leaves;
        if (rollback_leaks) at(slot(S2, 7)).item = Wood, at(slot(S2, 7)).count = 1;
        sync();
        open = false;
    }
    bool commit() override {
        if (!enter()) return false;
        ++commits;
        if (commit_rolls_back) return restore(), true;
        for (uint32_t x = 0; x < kSelectionSlots; ++x)
            if (pending_set[x]) live.equipment[x] = pending[x];
        if (corrupt_commit) live.equipment[selection_index(kHead)] = slot(S1, 0);  // the selection follows the wrong stack
        if (corrupt_empty_selection) live.equipment[selection_index(kArrow)] = slot(S2, 6);
        open = false;
        return true;
    }
    bool rollback() override {
        if (!enter()) return false;
        ++rollbacks;
        if (commits) rollback_after_commit = true;
        restore();
        return true;
    }
    bool free_arrays() override {
        if (!enter()) return false;
        ++frees;
        return true;
    }
};

void put(FakeGame& g, uint64_t s, uint32_t item, uint32_t count, uint32_t pide) {
    Stack& st = g.at(s);
    st.item = item, st.count = count, st.pide = pide;
    if (pide) {
        ItemRec r{};
        r.pide = pide, r.item = item, r.stamp = pide - 4000, r.has_state = 1, r.contained = s, r.has_owner = 1, r.owner = KILN_SLOT_INVENTORY(s);
        g.live.items.push_back(r);
    }
}

// Set A worn (W1 helmet, W2 ring, W3 shield), set B in the storage (I1 helmet in S1:0, I2 ring in S1:1), the backpack
// full of wood, S1:2 .. S2:7 empty. W2 and I2 are two instances of one ring type.
FakeGame world() {
    FakeGame g;
    SetModel& m = g.live;
    m.player = P;
    NodeRec root{};
    root.entity = P;
    const uint32_t links[6] = {G1, G2, EQA, EQB, EQC, BAR};
    const uint8_t cats[6] = {4, 4, 2, 2, 2, 4};
    for (int k = 0; k < 6; ++k) root.link_entity[k] = links[k], root.link_cat[k] = cats[k];
    root.link_count = 6;
    root.initialized = 1;
    m.nodes.push_back(root);
    NodeRec store{};
    store.entity = ST;
    store.link_entity[0] = S1, store.link_entity[1] = S2, store.link_cat[0] = store.link_cat[1] = 4, store.link_count = 2, store.initialized = 1;
    m.nodes.push_back(store);
    m.roots = {ST};
    for (uint32_t e : {G1, G2, EQA, EQB, EQC, S1, S2, BAR}) {
        LeafRec l{};
        l.entity = e;
        for (uint32_t k = 0; k < 8; ++k) l.s[k].slot = slot(e, k);
        m.leaves.push_back(l);
    }
    std::sort(m.leaves.begin(), m.leaves.end(), [](const LeafRec& a, const LeafRec& b) { return a.entity < b.entity; });
    m.actionbar[0] = BAR;
    for (uint32_t e : {G1, G2})
        for (uint32_t k = 0; k < 8; ++k) put(g, slot(e, k), Wood, 50, 0);  // a full backpack
    put(g, page_slot(selection_index(kHead)), Helm, 1, W1);
    m.equipment[selection_index(kHead)] = page_slot(selection_index(kHead));
    put(g, page_slot(selection_index(kRing0)), Ring, 1, W2);
    m.equipment[selection_index(kRing0)] = page_slot(selection_index(kRing0));
    put(g, page_slot(selection_index(kShield)), Buckler, 1, W3);
    m.equipment[selection_index(kShield)] = page_slot(selection_index(kShield));
    put(g, slot(S1, 0), Crown, 1, I1);
    put(g, slot(S1, 1), Ring, 1, I2);
    std::sort(m.items.begin(), m.items.end(), [](const ItemRec& a, const ItemRec& b) { return a.pide < b.pide; });
    for (const ItemRec& r : m.items) g.own[r.pide] = {static_cast<uint8_t>(r.pide), 3, 0x41, 7};  // gem, durability, ...
    return g;
}

SnapPrefix prefix() {
    SnapPrefix p;
    p.world_epoch = 7;
    p.player = P;
    p.identity = KilnEventEntityKey{P, KILN_EVENT_KEY_PLAYER_SESSION, 0, 9, 4, 20};
    return p;
}

KilnLayoutSlotV1 lslot(uint8_t game_slot, uint32_t worn, uint32_t worn_item, uint64_t ret, uint32_t in, uint32_t in_item, uint64_t src) {
    KilnLayoutSlotV1 s{};
    s.size = sizeof s;
    s.equipment_slot = game_slot;
    if (worn) s.worn_kind = 1, s.worn_entity = worn, s.worn_item = worn_item, s.worn_stamp = worn - 4000, s.return_cell = ret;
    if (in) s.incoming_kind = 1, s.incoming_entity = in, s.incoming_item = in_item, s.incoming_stamp = in - 4000, s.source_cell = src;
    return s;
}

SetJob job_of(const FakeGame& g, std::vector<KilnLayoutSlotV1> slots, std::vector<uint64_t> empties = {}, uint32_t flags = 0) {
    SetJob j;
    j.ticket = 1;
    j.player = P;
    j.flags = flags;
    j.prefix = prefix();
    encode(j.prefix, g.live, &j.baseline);
    j.layout = std::move(slots);
    j.empties = std::move(empties);
    j.roots = {ST};
    j.count = layout_set_ops(j.layout.data(), static_cast<uint32_t>(j.layout.size()), j.entries);
    return j;
}

bool accepts_no_wood(void*, uint64_t, uint32_t item, bool) { return item != Wood; }
bool accepts_no_buckler(void*, uint64_t cell, uint32_t item, bool) { return !(item == Buckler && KILN_SLOT_INVENTORY(cell) == S2); }

LayoutRules rules() {
    LayoutRules r;
    r.slot_type = &type_of;
    r.accepts = &accepts_no_wood;
    return r;
}

// A -> B: the helmet and the ring return into the cells their replacements come from (exchanges), the shield is cleared
// into S2:0.
std::vector<KilnLayoutSlotV1> to_b() {
    return {lslot(kHead, W1, Helm, slot(S1, 0), I1, Crown, slot(S1, 0)), lslot(kRing0, W2, Ring, slot(S1, 1), I2, Ring, slot(S1, 1)),
            lslot(kShield, W3, Buckler, slot(S2, 0), 0, 0, 0)};
}
// B -> A: back again (the shield's slot is empty and gets W3 from S2:0)
std::vector<KilnLayoutSlotV1> to_a() {
    return {lslot(kHead, I1, Crown, slot(S1, 0), W1, Helm, slot(S1, 0)), lslot(kRing0, I2, Ring, slot(S1, 1), W2, Ring, slot(S1, 1)),
            lslot(kShield, 0, 0, 0, W3, Buckler, slot(S2, 0))};
}

uint32_t worn(const FakeGame& g, uint8_t game_slot) {
    const uint64_t at = g.live.equipment[selection_index(game_slot)];
    const Stack* s = at ? g.live.stack_at(at) : nullptr;
    return s && !is_empty(*s) ? s->pide : 0;
}
uint32_t in_cell(const FakeGame& g, uint64_t c) {
    const Stack* s = g.live.stack_at(c);
    return s && !is_empty(*s) ? (s->pide ? s->pide : s->item) : 0;
}

void run_deselect() {
    FakeGame g = world();
    LayoutEngine& engine = g;
    const SetModel before = g.live;
    const auto own_before = g.own;
    std::vector<uint8_t> baseline, staged, expected, done;
    encode(prefix(), before, &baseline);
    check(engine.tx_open(false), "deselect only: open one transaction");
    uint8_t error = 0xFF;
    check(engine.deselect(kHead, W1, Helm, &error) && error == 0, "deselect only: success clears the native error");
    check(g.log == std::vector<std::string>{"deselect 5 5001"}, "deselect only: records slot and item entity, no move");
    encode(prefix(), g.live, &staged);
    check(staged == baseline, "deselect only: no selection or cell changes before commit");
    check(engine.commit() && engine.free_arrays(), "deselect only: commit and free succeed");
    bool selections = true;
    for (uint32_t x = 0; x < kSelectionSlots; ++x)
        selections = selections && g.live.equipment[x] == (x == static_cast<uint32_t>(selection_index(kHead)) ? 0 : before.equipment[x]);
    check(selections, "deselect only: commit clears only the named slot's raw selection");
    SetModel wanted = before;
    wanted.equipment[selection_index(kHead)] = 0;
    encode(prefix(), wanted, &expected);
    encode(prefix(), g.live, &done);
    check(done == expected && g.own == own_before && g.swaps == 0, "deselect only: every cell, item and owner stays untouched");
    check(g.tx_opens == 1 && g.commits == 1 && g.rollbacks == 0 && g.frees == 1, "deselect only: one transaction, one commit, one free");
}

void run_deselect_error() {
    FakeGame g = world();
    LayoutEngine& engine = g;
    g.deselect_error = 0x2A;
    std::vector<uint8_t> baseline, after;
    encode(prefix(), g.live, &baseline);
    check(engine.tx_open(false), "deselect error: open one transaction");
    uint8_t error = 0;
    const bool called = engine.deselect(kHead, W1, Helm, &error);
    if (called && error == 0) engine.move(g.live.equipment[selection_index(kHead)], slot(S2, 0), &error);
    check(called && error == 0x2A, "deselect error: the native error propagates through the out parameter");
    check(g.log == std::vector<std::string>{"deselect 5 5001"} && g.steps == 1 &&
              std::none_of(std::begin(g.pending_set), std::end(g.pending_set), [](bool pending) { return pending; }),
          "deselect error: the caller queues no move or selection change after refusal");
    check(engine.rollback() && engine.free_arrays() && g.commits == 0 && g.rollbacks == 1 && g.frees == 1,
          "deselect error: one rollback and one free, no commit");
    encode(prefix(), g.live, &after);
    check(after == baseline, "deselect error: selection and all cells stay as before");

    FakeGame h = world();
    h.deselect_error = 0x2A;
    const SetJob j = job_of(h, to_b());
    const SetOutcome o = execute_layout(h, j, rules());
    check(o.status == SetStatus::Refused && o.game_error == 0x2A && o.failed_operation == 0 && o.steps == 1,
          "remove_to deselect error: the layout reports the native error at the first step");
    check(h.log == std::vector<std::string>{"deselect 5 5001"} && h.rollbacks == 1 && h.frees == 1 && h.commits == 0,
          "remove_to deselect error: no transfer or later layout step is queued, one rollback and free");
    encode(j.prefix, h.live, &after);
    check(after == j.baseline, "remove_to deselect error: the whole canonical model is restored");
}

void run_remove_order() {
    FakeGame g = world();
    LayoutEngine& engine = g;
    const uint64_t equipped = g.live.equipment[selection_index(kHead)], to = slot(S2, 0);
    check(engine.tx_open(false), "remove_to: open one transaction");
    uint8_t error = 0xFF;
    check(engine.remove_to(kHead, equipped, to, W1, Helm, &error) && error == 0, "remove_to: deselection and transfer succeed");
    check(g.log == std::vector<std::string>{"deselect 5 5001", "move"}, "remove_to: deselect slot pide is recorded before move");
    check(g.live.equipment[selection_index(kHead)] == equipped && in_cell(g, equipped) == 0 && in_cell(g, to) == W1,
          "remove_to: the stack moves now, selection is unchanged until commit");
    check(engine.commit() && engine.free_arrays() && g.live.equipment[selection_index(kHead)] == 0 && in_cell(g, to) == W1 &&
              g.tx_opens == 1 && g.commits == 1 && g.rollbacks == 0 && g.frees == 1,
          "remove_to: commit clears the selection and keeps the transferred item");
}

void run_ab_a() {
    FakeGame g = world();
    const SetModel start = g.live;
    const auto own_before = g.own;
    SetJob b = job_of(g, to_b());
    SetOutcome o = execute_layout(g, b, rules());
    check(o.status == SetStatus::Done, "A -> B with a full backpack: Done");
    check(worn(g, kHead) == I1 && worn(g, kRing0) == I2 && worn(g, kShield) == 0, "B is worn: the crown, the second ring, no shield");
    check(in_cell(g, slot(S1, 0)) == W1 && in_cell(g, slot(S1, 1)) == W2 && in_cell(g, slot(S2, 0)) == W3, "A lies in its declared return cells");
    check(g.swaps == 0, "no step was a swap");
    check(g.commits == 1 && g.rollbacks == 0 && g.frees == 1, "one commit, no rollback, one free");
    check(o.changes.size() == 3, "three equipment slots changed");
    check(o.cells.size() == 3, "three storage cells changed (S1:0, S1:1, S2:0)");
    bool backpack = true;
    for (uint32_t e : {G1, G2})
        for (uint32_t k = 0; k < 8; ++k) backpack = backpack && in_cell(g, slot(e, k)) == Wood && g.live.stack_at(slot(e, k))->count == 50;
    check(backpack, "the full backpack is untouched");
    check(g.own == own_before, "every item entity keeps its own bytes (gem, durability): the same instances moved");
    // the plan: the shield's removal into its free cell does not take the cell the exchanges pass through first
    LayoutPlan plan = plan_layout(start, b.layout.data(), 3, nullptr, 0, rules());
    bool order = plan.steps.size() == 7;
    check(order, "A -> B plans 7 steps (two exchanges of three steps, one removal)");
    if (order) {
        check(plan.steps[0].op == LayoutOp::Remove && plan.steps[0].to == slot(S2, 0) && plan.steps[1].op == LayoutOp::Fill &&
                  plan.steps[2].op == LayoutOp::Move && plan.steps[2].from == slot(S2, 0) && plan.steps[2].to == slot(S1, 0),
              "an exchange: the helmet passes through the shield's free return cell, the crown goes in, the helmet goes on");
        check(plan.steps.back().op == LayoutOp::Remove && plan.steps.back().game_slot == kShield && plan.steps.back().to == slot(S2, 0),
              "the shield's removal into that cell comes last, once the cell is free again");
    }
    // B -> A, without equipping either set again by hand
    g.steps = 0;
    SetJob a = job_of(g, to_a());
    o = execute_layout(g, a, rules());
    check(o.status == SetStatus::Done, "B -> A: Done");
    check(worn(g, kHead) == W1 && worn(g, kRing0) == W2 && worn(g, kShield) == W3, "A is worn again, the same item entities");
    bool same = true;
    for (const LeafRec& l : start.leaves)
        for (const Stack& s : l.s) {
            const Stack* now = g.live.stack_at(s.slot);
            bool eq_cell = false;
            for (uint64_t e : start.equipment) eq_cell = eq_cell || e == s.slot;
            for (uint64_t e : g.live.equipment) eq_cell = eq_cell || e == s.slot;
            if (!eq_cell) same = same && now->item == s.item && now->count == s.count && now->pide == s.pide;
        }
    check(same, "every backpack and storage cell is as before A -> B");
    check(g.swaps == 0 && g.own == own_before, "B -> A: no swap, every item's own bytes kept");
}

void run_stale() {
    FakeGame g = world();
    SetJob j = job_of(g, to_b());
    j.layout[0].worn_entity = W3;  // the slot holds W1
    SetOutcome o = execute_layout(g, j, rules());
    check(o.status == SetStatus::StaleSnapshot && g.tx_opens == 0, "an expected worn item that is not there: StaleSnapshot, no transaction");
    FakeGame h = world();
    SetJob k = job_of(h, to_b(), {slot(S2, 1)});
    put(h, slot(S2, 1), Wood, 3, 0);
    encode(k.prefix, h.live, &k.baseline);
    o = execute_layout(h, k, rules());
    check(o.status == SetStatus::StaleSnapshot && h.tx_opens == 0, "a stale cell (an explicit empty that holds wood): StaleSnapshot, nothing changed");
    FakeGame s = world();
    SetJob l = job_of(s, to_b());
    put(s, slot(S2, 3), Wood, 1, 0);  // the storage changed after the layout was checked
    o = execute_layout(s, l, rules());
    check(o.status == SetStatus::StaleSnapshot && s.tx_opens == 0, "a storage change after the check: StaleSnapshot (the model with the storage is compared)");
    FakeGame r = world();
    SetJob q = job_of(r, {lslot(kShield, W3, Buckler, slot(S1, 0), 0, 0, 0)});  // S1:0 holds the crown, nothing moves it
    o = execute_layout(r, q, rules());
    check(o.status == SetStatus::StaleSnapshot && r.tx_opens == 0, "a return cell that holds an item nothing moves out: StaleSnapshot");
}

void run_refusals() {
    FakeGame g = world();
    // an exchange with no free named cell: the helmet alone, its return cell its replacement's source
    SetJob j = job_of(g, {lslot(kHead, W1, Helm, slot(S1, 0), I1, Crown, slot(S1, 0))});
    SetOutcome o = execute_layout(g, j, rules());
    check(o.status == SetStatus::Refused && o.refusal == KILN_SET_REFUSAL_NO_ROOM && g.tx_opens == 0, "an exchange without a free named cell: NoRoom before mutation");
    j = job_of(g, {lslot(kHead, W1, Helm, slot(S1, 0), I1, Crown, slot(S1, 0))}, {slot(S2, 5)});
    o = execute_layout(g, j, rules());
    check(o.status == SetStatus::Done && in_cell(g, slot(S2, 5)) == 0 && in_cell(g, slot(S1, 0)) == W1,
          "the same with an explicit empty cell: Done, the cell is empty again");
    FakeGame f = world();
    LayoutRules r = rules();
    r.accepts = &accepts_no_buckler;
    SetJob k = job_of(f, {lslot(kShield, W3, Buckler, slot(S2, 0), 0, 0, 0)});
    o = execute_layout(f, k, r);
    check(o.status == SetStatus::Refused && o.refusal == KILN_SET_REFUSAL_FILTERED && f.tx_opens == 0, "a return cell whose storage filter refuses the item: Filtered");
    FakeGame n = world();
    SetJob a = job_of(n, {lslot(kShield, W3, Buckler, slot(EQB, 7), 0, 0, 0)});  // an equipment page cell
    o = execute_layout(n, a, rules());
    check(o.status == SetStatus::Refused && o.refusal == KILN_SET_REFUSAL_NOT_HERE, "an equipment page cell as a return cell: NotHere");
    SetJob b2 = job_of(n, {lslot(kShield, W3, Buckler, slot(BAR, 2), 0, 0, 0)});  // the action bar
    o = execute_layout(n, b2, rules());
    check(o.status == SetStatus::Refused && o.refusal == KILN_SET_REFUSAL_NOT_HERE, "an action-bar cell as a return cell: NotHere");
    SetJob c = job_of(n, {lslot(kShield, W3, Buckler, slot(4444, 0), 0, 0, 0)});  // nobody's
    o = execute_layout(n, c, rules());
    check(o.status == SetStatus::Refused && o.refusal == KILN_SET_REFUSAL_NOT_HERE, "a cell outside the player's tree and storages: NotHere");
    SetJob d = job_of(n, {lslot(kRing1, 0, 0, 0, I1, Crown, slot(S1, 0))});  // a crown into a ring slot
    o = execute_layout(n, d, rules());
    check(o.status == SetStatus::Refused && o.refusal == KILN_SET_REFUSAL_SLOT_TYPE, "an item that does not fit its slot: SlotType");
    SetJob e = job_of(n, {lslot(kGlider, 0, 0, 0, 0, 0, 0)});
    o = execute_layout(n, e, rules());
    check(o.status == SetStatus::NoChange && n.tx_opens == 0, "an expectation only (the glider slot is empty): NoChange");
}

// review: a cell an equipment selection names (an arrow, spell, bait or ranged weapon selected where it lies; also an empty
// one, a spent stack's) is never a layout cell: an item put there would be what that slot holds after the commit
void run_selected_cells() {
    FakeGame g = world();
    g.live.equipment[selection_index(kArrow)] = slot(S2, 3);  // the arrow slot still names an empty storage cell
    SetJob j = job_of(g, {lslot(kShield, W3, Buckler, slot(S2, 3), 0, 0, 0)});
    SetOutcome o = execute_layout(g, j, rules());
    check(o.status == SetStatus::Refused && o.refusal == KILN_SET_REFUSAL_NOT_HERE && g.tx_opens == 0 && worn(g, kShield) == W3,
          "a return cell an equipment slot selects (an empty arrow cell): NotHere before mutation");
    FakeGame h = world();
    h.live.equipment[selection_index(kArrow)] = slot(S2, 5);
    SetJob k = job_of(h, {lslot(kHead, W1, Helm, slot(S1, 0), I1, Crown, slot(S1, 0))}, {slot(S2, 5)});
    o = execute_layout(h, k, rules());
    check(o.status == SetStatus::Refused && o.refusal == KILN_SET_REFUSAL_NOT_HERE && h.tx_opens == 0,
          "an explicit empty cell an equipment slot selects (the cell an exchange would pass through): NotHere");
    FakeGame s = world();
    s.live.equipment[selection_index(kArrow)] = slot(S1, 0);  // a cell that holds the incoming crown, selected by another slot
    SetJob l = job_of(s, {lslot(kHead, W1, Helm, slot(S2, 0), I1, Crown, slot(S1, 0))});
    o = execute_layout(s, l, rules());
    check(o.status == SetStatus::Refused && o.refusal == KILN_SET_REFUSAL_NOT_HERE && s.tx_opens == 0, "a source cell an equipment slot selects: NotHere");
}

// review: a storage the layout names must be one kiln.items.storage can change now (its persistence on, not being taken
// down), at the call and again inside the program, as a single equip from a storage cell checks it
bool writable_no_s2(void*, uint64_t cell) { return KILN_SLOT_INVENTORY(cell) != S2; }
void run_storage_writable() {
    LayoutRules r = rules();
    r.writable = &writable_no_s2;
    FakeGame g = world();
    const LayoutPlan plan = plan_layout(g.live, to_b().data(), 3, nullptr, 0, r);
    check(plan.status == LayoutPlan::Unavailable && plan.steps.empty(), "a cell of a storage that cannot be changed now: the plan is Unavailable");
    SetJob j = job_of(g, to_b());
    SetOutcome o = execute_layout(g, j, r);
    check(o.status == SetStatus::Unavailable && g.tx_opens == 0 && worn(g, kHead) == W1 && in_cell(g, slot(S1, 0)) == I1,
          "the same inside the program (persistence went off after the call): Unavailable, no transaction, nothing changed");
    FakeGame h = world();
    SetJob k = job_of(h, {lslot(kHead, W1, Helm, slot(S1, 0), I1, Crown, slot(S1, 0))}, {slot(S1, 5)});
    o = execute_layout(h, k, r);
    check(o.status == SetStatus::Done, "a layout that names no cell of that storage still runs");
}

void run_rules() {
    char why[200];
    auto ok = [&](std::vector<KilnLayoutSlotV1> s, std::vector<uint64_t> em = {}) {
        return valid_layout(s.data(), static_cast<uint32_t>(s.size()), em.data(), static_cast<uint32_t>(em.size()), why, sizeof why);
    };
    check(ok(to_b()) && ok(to_a()), "the issue's two layouts are well-formed");
    check(!ok({}), "no slot: refused");
    check(std::strcmp(why, "a layout names 1 to 20 slots") == 0, "v1 validation keeps the original empty-layout refusal text");
    check(!valid_layout(nullptr, 1, nullptr, 0, why, sizeof why) && std::strcmp(why, "a layout names 1 to 20 slots") == 0,
          "v1 validation keeps the original null-slot-list refusal text");
    check(!ok({lslot(kArrow, 0, 0, 0, I1, Crown, slot(S1, 0))}) && !ok({lslot(kBackpack, W1, Helm, slot(S2, 0), 0, 0, 0)}),
          "the arrow and backpack slots are not layout slots");
    // review: the ranged weapon's type (RangeWeapon, 5) is one the game selects where it lies (EquipLocationKind 4,
    // docs/re/items.md section 22), like the arrow, spell and bait slots: its equip moves nothing into the slot, so a fill
    // would leave the item in its source cell (the commit's check then fails: indeterminate, equips off)
    check(!ok({lslot(kRanged, 0, 0, 0, I1, Crown, slot(S1, 0))}) && !ok({lslot(kRanged, 0, 0, 0, 0, 0, 0)}),
          "the ranged weapon slot is not a layout slot (selected where it lies)");
    check(!ok({lslot(kHead, W1, Helm, slot(S2, 0), 0, 0, 0), lslot(kHead, 0, 0, 0, 0, 0, 0)}), "a slot named twice");
    check(!ok({lslot(kHead, W1, Helm, slot(S2, 0), 0, 0, 0), lslot(kShield, W3, Buckler, slot(S2, 0), 0, 0, 0)}), "two worn items, one return cell");
    check(!ok({lslot(kHead, 0, 0, 0, I1, Crown, slot(S1, 0)), lslot(kRing0, 0, 0, 0, I1, Crown, slot(S1, 1))}), "one item comes in twice");
    check(!ok({lslot(kHead, W1, Helm, slot(S2, 0), W1, Helm, slot(S1, 0))}), "a slot that keeps its item");
    check(!ok({lslot(kRing0, W2, Ring, slot(S2, 0), 0, 0, 0), lslot(kRing1, 0, 0, 0, W2, Ring, page_slot(10))}), "an item moving between two worn slots");
    KilnLayoutSlotV1 bad = lslot(kHead, W1, Helm, 0, 0, 0, 0);
    check(!ok({bad}), "a worn item without a return cell");
    check(!ok({lslot(kHead, 0, 0, 0, I1, Crown, slot(S1, 0))}, {slot(S1, 0)}), "an explicit empty that is a source cell");
    check(!ok({lslot(kHead, 0, 0, 0, 0, 0, 0)}, {slot(S2, 0), slot(S2, 0)}), "an empty cell named twice");
    KilnLayoutSlotV1 size = lslot(kHead, 0, 0, 0, 0, 0, 0);
    size.size = 40;
    check(!ok({size}), "a bad entry size");
    KilnSetOpV1 ops[20];
    auto b = to_b();
    check(layout_set_ops(b.data(), 3, ops) == 3 && ops[0].kind == 1 && ops[0].item_entity == I1 && ops[2].kind == 0,
          "the decision sees the layout as a set: what each slot gets");
}

void run_failures() {
    // the game refuses at each step: rollback once, both inventories compared and as before
    const FakeGame base = world();
    const LayoutPlan plan = plan_layout(base.live, to_b().data(), 3, nullptr, 0, rules());
    for (int k = 0; k < static_cast<int>(plan.steps.size()); ++k) {
        FakeGame g = world();
        g.fail_step = k;
        SetJob j = job_of(g, to_b());
        const SetModel before = g.live;
        SetOutcome o = execute_layout(g, j, rules());
        std::vector<uint8_t> a, b;
        encode(j.prefix, before, &a);
        encode(j.prefix, g.live, &b);
        char what[160];
        std::snprintf(what, sizeof what, "an injected failure at step %d: Refused, one rollback, worn gear and storage as before", k);
        check(o.status == SetStatus::Refused && o.failed_operation == static_cast<uint32_t>(k) && g.rollbacks == 1 && g.commits == 0 && g.frees == 1 && a == b,
              what);
    }
    // a fault at every engine call: InvariantFailure, never another call after it, MayHaveMutated once the tx is open
    for (long c = 0; c < 40; ++c) {
        FakeGame g = world();
        g.fault_call = c;
        SetJob j = job_of(g, to_b());
        SetOutcome o = execute_layout(g, j, rules());
        if (!g.faulted) break;
        char what[160];
        const bool open = g.tx_open_call >= 0 && c >= g.tx_open_call;  // from the transaction's set-up on
        std::snprintf(what, sizeof what, "a fault at engine call %ld: InvariantFailure, no further call, MayHaveMutated %s", c,
                      open ? "(the transaction was open)" : "unset (before the transaction)");
        const bool mutated = (o.flags & kResultMayHaveMutated) != 0;
        check(o.status == SetStatus::InvariantFailure && o.engine_fault && g.calls_after_fault == 0 && mutated == open && !g.rollback_after_commit, what);
    }
    FakeGame d = world();
    SetJob j = job_of(d, to_b(), {}, kRequestDryRun);
    const SetModel before = d.live;
    SetOutcome o = execute_layout(d, j, rules());
    check(o.status == SetStatus::Simulated && d.commits == 0 && d.rollbacks == 1 && worn(d, kHead) == W1, "a dry run: Simulated, rolled back, nothing changed");
    FakeGame gr = world();
    gr.guards_roll_back = true;
    j = job_of(gr, to_b());
    o = execute_layout(gr, j, rules());
    check(o.status == SetStatus::Refused && gr.commits == 0 && gr.rollbacks == 1, "the commit's own guards: refused before the commit");
    FakeGame cr = world();
    cr.commit_rolls_back = true;
    j = job_of(cr, to_b());
    o = execute_layout(cr, j, rules());
    check(o.status == SetStatus::CommitRolledBack && cr.rollbacks == 0, "a commit that rolls back by itself: CommitRolledBack, no second rollback");
    FakeGame bad = world();
    bad.corrupt_commit = true;
    j = job_of(bad, to_b());
    o = execute_layout(bad, j, rules());
    check(o.status == SetStatus::InvariantFailure && (o.flags & kResultMayHaveMutated) && (o.flags & kResultCommitted) && bad.rollbacks == 0,
          "a commit that leaves a slot pointing at the wrong cell: InvariantFailure (indeterminate), never rolled back");
    FakeGame leak = world();
    leak.fail_step = 1;
    leak.rollback_leaks = true;
    j = job_of(leak, to_b());
    o = execute_layout(leak, j, rules());
    check(o.status == SetStatus::InvariantFailure && (o.flags & kResultMayHaveMutated), "a rollback that does not give the storage back: InvariantFailure");
}

FakeGame ranged_world(bool stored = true) {
    FakeGame g = world();
    put(g, slot(G1, 0), Staff, 1, R1);
    put(g, stored ? slot(S1, 3) : slot(G1, 1), Staff, 1, R2);
    g.live.equipment[selection_index(kRanged)] = slot(G1, 0);
    g.own[R1] = {1, 2, 3, 4};
    g.own[R2] = {5, 6, 7, 8};
    return g;
}

RangedIntent ranged_change(const FakeGame& g, uint64_t source, uint64_t final_cell, uint64_t old_return = 0) {
    RangedIntent r;
    r.present = true;
    r.expect_cell = g.live.equipment[selection_index(kRanged)];
    r.expect_pide = worn(g, kRanged);
    r.source_cell = source;
    r.want_pide = final_cell ? R2 : 0;
    r.want_item = final_cell ? Staff : 0;
    r.final_cell = final_cell;
    r.old_return = old_return;
    return r;
}

LayoutPlan ranged_plan(const FakeGame& g, const SetJob& j, const RangedIntent& r) {
    return plan_layout(g.live, j.layout.data(), static_cast<uint32_t>(j.layout.size()), j.empties.data(), static_cast<uint32_t>(j.empties.size()), rules(), r);
}

void run_ranged_selection() {
    FakeGame g = ranged_world(false);
    const SetModel before = g.live;
    const auto own_before = g.own;
    const SetJob j = job_of(g, {});
    const RangedIntent r = ranged_change(g, slot(G1, 1), slot(G1, 1));
    const LayoutPlan plan = ranged_plan(g, j, r);
    check(plan.status == LayoutPlan::Planned && plan.steps.size() == 2 && plan.steps.front().op == LayoutOp::Deselect &&
              plan.steps.back().op == LayoutOp::Select, "ranged selection only: deselect first, select last, no moves");
    const SetOutcome o = execute_layout(g, j, rules(), r);
    check(o.status == SetStatus::Done && worn(g, kRanged) == R2 && g.live.equipment[selection_index(kRanged)] == r.final_cell,
          "ranged selection only: the second backpack staff is selected");
    SetModel expected = before;
    expected.equipment[selection_index(kRanged)] = r.final_cell;
    std::vector<uint8_t> a, b;
    encode(j.prefix, expected, &a);
    encode(j.prefix, g.live, &b);
    check(a == b && g.own == own_before && o.cells.empty(), "ranged selection only: all cells, other selections and item bytes stay untouched");
    check(g.log == std::vector<std::string>{"deselect 12 5021", "select 12 5022"} && g.tx_opens == 1 && g.commits == 1 && g.frees == 1 && g.swaps == 0,
          "ranged selection only: both operations use one transaction, with no move or swap");

    FakeGame h = ranged_world(false);
    h.live.equipment[selection_index(kRanged)] = 0;
    const SetJob k = job_of(h, {});
    RangedIntent empty = ranged_change(h, slot(G1, 1), slot(G1, 1));
    const LayoutPlan ep = ranged_plan(h, k, empty);
    const SetOutcome eo = execute_layout(h, k, rules(), empty);
    check(ep.status == LayoutPlan::Planned && ep.steps.size() == 1 && ep.steps[0].op == LayoutOp::Select &&
              eo.status == SetStatus::Done && worn(h, kRanged) == R2 && h.log == std::vector<std::string>{"select 12 5022"},
          "nothing selected before: select the backpack staff without a deselect or move");

    FakeGame from_storage = ranged_world();
    from_storage.live.equipment[selection_index(kRanged)] = 0;
    from_storage.at(slot(G1, 1)).item = from_storage.at(slot(G1, 1)).count = 0;
    const SetJob sj = job_of(from_storage, {});
    const RangedIntent sr = ranged_change(from_storage, slot(S1, 3), slot(G1, 1));
    const LayoutPlan sp = ranged_plan(from_storage, sj, sr);
    const SetOutcome so = execute_layout(from_storage, sj, rules(), sr);
    check(sp.status == LayoutPlan::Planned && sp.steps.size() == 2 && sp.steps[0].op == LayoutOp::Move && sp.steps[1].op == LayoutOp::Select &&
              so.status == SetStatus::Done && worn(from_storage, kRanged) == R2 && in_cell(from_storage, slot(S1, 3)) == 0,
          "nothing selected before: move a stored staff into a free linked backpack cell, then select it");

    FakeGame f = ranged_world(false);
    RangedIntent already = ranged_change(f, slot(S2, 7), slot(G1, 1));
    check(execute_layout(f, job_of(f, {}), rules(), already).status == SetStatus::Done && worn(f, kRanged) == R2,
          "the desired staff already in final_cell is accepted even when source_cell no longer holds it");
}

void run_ranged_exchange() {
    FakeGame g = ranged_world();
    const uint64_t p = slot(G1, 0), s = slot(S1, 3), scratch = slot(S2, 4);
    const SetModel before = g.live;
    const auto own_before = g.own;
    const SetJob j = job_of(g, {}, {scratch});
    const RangedIntent r = ranged_change(g, s, p, s);
    const LayoutPlan plan = ranged_plan(g, j, r);
    const bool five = plan.status == LayoutPlan::Planned && plan.steps.size() == 5;
    check(five, "ranged exchange: a full backpack and one named scratch plan five steps");
    if (five) {
        check(plan.steps[0].op == LayoutOp::Deselect && plan.steps[0].game_slot == kRanged && plan.steps[0].pide == R1 &&
                  plan.steps[1].op == LayoutOp::Move && plan.steps[1].from == p && plan.steps[1].to == scratch &&
                  plan.steps[2].op == LayoutOp::Move && plan.steps[2].from == s && plan.steps[2].to == p &&
                  plan.steps[3].op == LayoutOp::Move && plan.steps[3].from == scratch && plan.steps[3].to == s &&
                  plan.steps[4].op == LayoutOp::Select && plan.steps[4].from == p,
              "ranged exchange order: deselect, old P -> E, new S -> P, old E -> S, select P");
    }
    const SetOutcome o = execute_layout(g, j, rules(), r);
    check(o.status == SetStatus::Done && o.steps == 5 && g.live.equipment[selection_index(kRanged)] == p && worn(g, kRanged) == R2 &&
              in_cell(g, s) == R1 && in_cell(g, scratch) == 0,
          "ranged exchange: the new staff is selected, the old staff returns to storage, scratch is empty");
    SetModel expected = before;
    for (LeafRec& leaf : expected.leaves)
        for (Stack& st : leaf.s)
            if (st.slot == p) st.pide = R2;
            else if (st.slot == s) st.pide = R1;
    for (ItemRec& item : expected.items)
        if (item.pide == R1) item.contained = s, item.owner = S1;
        else if (item.pide == R2) item.contained = p, item.owner = G1;
    std::vector<uint8_t> a, b;
    encode(j.prefix, expected, &a);
    encode(j.prefix, g.live, &b);
    check(a == b && g.own == own_before && g.swaps == 0 && o.cells.size() == 2,
          "ranged exchange: only the declared cells and owners change, every instance and other selection is conserved");
    check(g.log == std::vector<std::string>{"deselect 12 5021", "move", "move", "move", "select 12 5022"} &&
              g.tx_opens == 1 && g.commits == 1 && g.rollbacks == 0 && g.frees == 1,
          "ranged exchange: deselect first and select last in one commit, no rollback, one free");

    FakeGame mixed = ranged_world();
    const SetJob mj = job_of(mixed, to_b(), {scratch});
    const RangedIntent mr = ranged_change(mixed, s, p, s);
    const LayoutPlan mp = ranged_plan(mixed, mj, mr);
    const SetOutcome mo = execute_layout(mixed, mj, rules(), mr);
    check(mp.status == LayoutPlan::Planned && mp.steps.front().op == LayoutOp::Deselect && mp.steps.back().op == LayoutOp::Select &&
              mo.status == SetStatus::Done && worn(mixed, kHead) == I1 && worn(mixed, kRing0) == I2 && worn(mixed, kShield) == 0 &&
              worn(mixed, kRanged) == R2 && in_cell(mixed, s) == R1,
          "a ranged exchange and the existing worn-gear layout run in the same ordered transaction");
}

void run_ranged_mixed_cycle_scratch() {
    // One cycle spans head H -> staff source S -> ranged final P -> crown source T -> H.
    // The shield's free return is named by gear, but is not an explicitly declared empty scratch cell.
    FakeGame g = ranged_world();
    const uint64_t p = slot(G1, 0), s = slot(S1, 3), t = slot(S1, 0), scratch = slot(S2, 4);
    const auto gear = std::vector<KilnLayoutSlotV1>{lslot(kHead, W1, Helm, s, I1, Crown, t),
                                                 lslot(kShield, W3, Buckler, slot(S2, 0), 0, 0, 0)};
    const RangedIntent r = ranged_change(g, s, p, t);
    const SetOutcome refused = execute_layout(g, job_of(g, gear), rules(), r);
    check(refused.status == SetStatus::Refused && refused.refusal == KILN_SET_REFUSAL_NO_ROOM && g.tx_opens == 0 && g.log.empty(),
          "a cycle mixing ranged and gear moves still requires an explicitly named empty scratch cell");
    FakeGame h = ranged_world();
    const SetOutcome done = execute_layout(h, job_of(h, gear, {scratch}), rules(), r);
    check(done.status == SetStatus::Done && worn(h, kHead) == I1 && worn(h, kRanged) == R2 && in_cell(h, s) == W1 &&
              in_cell(h, t) == R1 && in_cell(h, scratch) == 0 && h.log.front() == "deselect 12 5021" && h.log.back() == "select 12 5022",
          "the mixed cycle runs with declared scratch, deselect first and select last");
}

void run_ranged_clear() {
    FakeGame g = ranged_world();
    const SetModel before = g.live;
    const SetJob j = job_of(g, {});
    const RangedIntent r = ranged_change(g, 0, 0);
    const LayoutPlan plan = ranged_plan(g, j, r);
    const SetOutcome o = execute_layout(g, j, rules(), r);
    check(plan.status == LayoutPlan::Planned && plan.steps.size() == 1 && plan.steps[0].op == LayoutOp::Deselect &&
              o.status == SetStatus::Done && g.live.equipment[selection_index(kRanged)] == 0 && in_cell(g, slot(G1, 0)) == R1,
          "ranged clear: one deselect leaves the old staff in place and clears the raw selection to zero");
    SetModel expected = before;
    expected.equipment[selection_index(kRanged)] = 0;
    std::vector<uint8_t> a, b;
    encode(j.prefix, expected, &a);
    encode(j.prefix, g.live, &b);
    check(a == b && o.cells.empty(), "ranged clear: no inventory cell or other selection changes");

    FakeGame h = ranged_world();
    const RangedIntent move_out = ranged_change(h, 0, 0, slot(S2, 0));
    const SetJob hj = job_of(h, {});
    const SetOutcome ho = execute_layout(h, hj, rules(), move_out);
    check(ho.status == SetStatus::Done && h.live.equipment[selection_index(kRanged)] == 0 && in_cell(h, slot(S2, 0)) == R1 &&
              in_cell(h, slot(G1, 0)) == 0 && h.log == std::vector<std::string>{"deselect 12 5021", "move"},
          "ranged clear with old_return: deselect before moving the old staff, no select");
    SetModel stale_selection = h.live;
    stale_selection.equipment[selection_index(kRanged)] = move_out.expect_cell;
    char why[160];
    check(!layout_detail::layout_desired(h.before_tx, stale_selection, hj, why, sizeof why, move_out),
          "ranged clear terminal check rejects a nonzero selection even when its old cell is now empty");
    SetModel wrong_return = h.live;
    for (LeafRec& leaf : wrong_return.leaves)
        for (Stack& st : leaf.s)
            if (st.slot == slot(S2, 0)) st.pide = R2;
    check(!layout_detail::layout_desired(h.before_tx, wrong_return, hj, why, sizeof why, move_out),
          "ranged terminal check requires the old weapon's actual entity in old_return");
}

void run_ranged_checks() {
    const FakeGame base = ranged_world();
    const SetJob j = job_of(base, {}, {slot(S2, 4)});
    const RangedIntent intent = ranged_change(base, slot(S1, 3), slot(G1, 0), slot(S1, 3));
    for (int k = 0; k < 3; ++k) {
        FakeGame g = base;
        RangedIntent r = intent;
        if (k == 0) r.expect_cell = slot(G1, 1);
        if (k == 1) r.expect_pide = R2;
        if (k == 2) r.want_pide = 9999;
        const SetOutcome o = execute_layout(g, j, rules(), r);
        char what[160];
        std::snprintf(what, sizeof what, "ranged stale %d (wrong expected cell, expected entity, missing wanted entity): no transaction", k);
        check(o.status == SetStatus::StaleSnapshot && g.tx_opens == 0 && g.log.empty(), what);
    }
    FakeGame storage = base;
    RangedIntent bad_final = intent;
    bad_final.final_cell = slot(S2, 5);
    const SetOutcome so = execute_layout(storage, j, rules(), bad_final);
    check(so.status == SetStatus::Refused && storage.tx_opens == 0 && std::strstr(so.reason, "backpack"),
          "a PlayerStorage final_cell is refused with a linked-backpack reason before opening a transaction");
    FakeGame full = base;
    const SetOutcome no_scratch = execute_layout(full, job_of(full, {}), rules(), intent);
    check(no_scratch.status == SetStatus::Refused && no_scratch.refusal == KILN_SET_REFUSAL_NO_ROOM && full.tx_opens == 0,
          "a full-backpack ranged cycle without a free named empty is refused before mutation");

    FakeGame protected_old = base;
    protected_old.live.equipment[selection_index(kArrow)] = intent.expect_cell;
    const SetOutcome po = execute_layout(protected_old, job_of(protected_old, {}, {slot(S2, 4)}), rules(), intent);
    check(po.status == SetStatus::Refused && po.refusal == KILN_SET_REFUSAL_NOT_HERE && protected_old.tx_opens == 0,
          "the slot-12 exemption never releases a cell also selected by another slot");
    FakeGame protected_source = base;
    protected_source.live.equipment[selection_index(kArrow)] = intent.source_cell;
    const SetOutcome ps = execute_layout(protected_source, job_of(protected_source, {}, {slot(S2, 4)}), rules(), intent);
    check(ps.status == SetStatus::Refused && ps.refusal == KILN_SET_REFUSAL_NOT_HERE && protected_source.tx_opens == 0,
          "a ranged incoming source selected by another equipment slot remains protected");
    FakeGame occupied = base;
    RangedIntent into_wood = intent;
    into_wood.final_cell = slot(G1, 1);
    const SetOutcome ow = execute_layout(occupied, j, rules(), into_wood);
    check(ow.status == SetStatus::Refused && occupied.tx_opens == 0 && occupied.swaps == 0,
          "a final backpack cell occupied by an item the layout does not move is refused, never swapped");
}

void run_ranged_failures() {
    const FakeGame base = ranged_world();
    const SetJob j = job_of(base, {}, {slot(S2, 4)});
    const RangedIntent r = ranged_change(base, slot(S1, 3), slot(G1, 0), slot(S1, 3));
    const LayoutPlan plan = ranged_plan(base, j, r);
    for (int k = 0; k < static_cast<int>(plan.steps.size()); ++k) {
        FakeGame g = base;
        std::vector<uint8_t> before, after;
        g.full(g.live, &before);
        g.fail_step = k;
        const SetOutcome o = execute_layout(g, j, rules(), r);
        g.full(g.live, &after);
        char what[200];
        std::snprintf(what, sizeof what, "ranged failure at staged step %d: one rollback/free, no later step, every modeled component byte restored", k);
        check(o.status == SetStatus::Refused && o.failed_operation == static_cast<uint32_t>(k) && o.game_error == 0x11 &&
                  g.steps == k + 1 && g.rollbacks == 1 && g.commits == 0 && g.frees == 1 && before == after, what);
    }
    FakeGame dry = base;
    const SetJob dj = job_of(dry, {}, {slot(S2, 4)}, kRequestDryRun);
    const SetOutcome d = execute_layout(dry, dj, rules(), r);
    std::vector<uint8_t> bytes;
    encode(dj.prefix, dry.live, &bytes);
    check(d.status == SetStatus::Simulated && dry.rollbacks == 1 && dry.frees == 1 && dry.commits == 0 && bytes == dj.baseline,
          "ranged dry run: one rollback and free restore selection, cells and owners");
    FakeGame bad = base;
    bad.corrupt_commit = true;
    const SetOutcome b = execute_layout(bad, j, rules(), r);
    check(b.status == SetStatus::InvariantFailure && (b.flags & kResultCommitted) && (b.flags & kResultMayHaveMutated) &&
              bad.commits == 1 && bad.rollbacks == 0,
          "a post-commit change to an unrelated selection is indeterminate, never rolled back");
    FakeGame empty = base;
    empty.live.equipment[selection_index(kArrow)] = slot(S2, 7);
    empty.corrupt_empty_selection = true;
    const SetOutcome e = execute_layout(empty, job_of(empty, {}, {slot(S2, 4)}), rules(), r);
    check(e.status == SetStatus::InvariantFailure && (e.flags & kResultCommitted) && (e.flags & kResultMayHaveMutated) && empty.rollbacks == 0,
          "a post-commit change between two empty cells of an untouched selection is indeterminate too");
}

void run_layout_request() {
    static_assert(sizeof(KilnLayoutRangedV1) == 72);
    static_assert(sizeof(KilnLayoutRequestV1) == 120 && offsetof(KilnLayoutRequestV1, ranged) == 112);
    static_assert(sizeof(KilnLayoutResultV1) == 6376);  // unchanged: no outer size field, no result tail
    KilnLayoutSlotV1 gear = lslot(kGlider, 0, 0, 0, 0, 0, 0);
    KilnLayoutRequestV1 r{};
    r.size = 112, r.player = P, r.slot_count = 1, r.slots = &gear;
    r.ranged = reinterpret_cast<const KilnLayoutRangedV1*>(uintptr_t{1});
    alignas(KilnLayoutRequestV1) uint8_t legacy[112];
    std::memcpy(legacy, &r, sizeof legacy);
    KilnLayoutRangedV1 out{};
    char why[256];
    check(valid_layout_request(reinterpret_cast<const KilnLayoutRequestV1*>(legacy), &out, why, sizeof why) && out.size == 0,
          "request v1: a real 112-byte allocation is accepted without reading a tail");
    r.size = sizeof r;
    check(valid_layout_request(&r, &out, why, sizeof why) && out.size == 0, "request v2 without flag: the ranged pointer is ignored");
    r.flags = KILN_LAYOUT_REQUEST_RANGED;
    r.size = 112;
    check(!valid_layout_request(&r, &out, why, sizeof why), "request ranged flag without the 120-byte tail: invalid");
    r.size = sizeof r, r.ranged = nullptr;
    check(!valid_layout_request(&r, &out, why, sizeof why), "request ranged flag with a null ranged pointer: invalid");
    KilnLayoutRangedV1 ranged{};
    ranged.size = sizeof ranged;
    ranged.expect_entity = R1, ranged.expect_item = Staff, ranged.expect_stamp = R1 - 4000, ranged.expect_cell = slot(G1, 0);
    ranged.want_entity = R2, ranged.want_item = Staff, ranged.want_stamp = R2 - 4000;
    ranged.source_cell = slot(S1, 3), ranged.final_cell = slot(G1, 0), ranged.old_return = slot(S1, 3);
    r.ranged = &ranged, r.slot_count = 0, r.slots = nullptr;
    check(valid_layout_request(&r, &out, why, sizeof why) && out.want_entity == R2 && out.expect_stamp == R1 - 4000,
          "request v2: zero gear slots with a ranged change carries identities, stamps and cells");
    r.flags = 0;
    check(!valid_layout_request(&r, &out, why, sizeof why), "request without ranged flag: zero gear slots stays invalid");
    r.flags = KILN_LAYOUT_REQUEST_RANGED | 4u;
    check(!valid_layout_request(&r, &out, why, sizeof why), "request unknown flag bits remain invalid");
    r.flags = KILN_LAYOUT_REQUEST_RANGED;
    for (int k = 0; k < 4; ++k) {
        const KilnLayoutRangedV1 good = ranged;
        if (k == 0) ranged.size = 8;
        if (k == 1) ranged.reserved = 1;
        if (k == 2) ranged.want_stamp = 1ull << 32;
        if (k == 3) ranged.expect_entity = 1;
        check(!valid_layout_request(&r, &out, why, sizeof why), "request ranged: bad size, reserved bits, stamp or entity is invalid");
        ranged = good;
    }
    SetJob j = job_of(ranged_world(), {}, {slot(S2, 4)});
    j.ranged = ranged;
    check(j.is_layout(), "a ranged-only job stays a layout throughout the shared queue");
    KilnSetOpV1 ops[kSelectionSlots]{};
    check(layout_set_ops(nullptr, 0, ops, &ranged) == 1 && ops[0].equipment_slot == 12 && ops[0].item_entity == R2 &&
              ops[0].instance_stamp == ranged.want_stamp, "the layout decision includes the ranged slot and desired stamped identity");
    for (int k = 0; k < 3; ++k) {
        FakeGame g = ranged_world();
        KilnLayoutRangedV1 bad = ranged;
        if (k == 0) ++bad.expect_stamp;
        if (k == 1) bad.expect_item = Helm;
        if (k == 2) ++bad.want_stamp;
        const SetOutcome o = execute_layout(g, j, rules(), ranged_intent(bad));
        check(o.status == SetStatus::StaleSnapshot && g.tx_opens == 0, "ranged item type and stamps are checked before opening the transaction");
    }
}

void run_snapshot() {
    FakeGame g = world();
    SetModel no_roots = g.live;
    no_roots.roots.clear();
    std::vector<uint8_t> a, b;
    encode(prefix(), no_roots, &a);
    encode(prefix(), g.live, &b);
    check(b.size() == a.size() + 8 && std::equal(a.begin(), a.end(), b.begin()), "a model with roots appends them; without, the bytes are a set's");
}

// read_model_roots: the player's tree and a storage's pages, through a reader on made-up components
struct MemReader final : SnapReader {
    std::map<std::pair<int, uint32_t>, std::vector<uint8_t>> parts;
    const uint8_t* get(Part part, uint32_t e) override {
        auto it = parts.find({static_cast<int>(part), e});
        return it == parts.end() ? nullptr : it->second.data();
    }
    uint32_t stamp(uint32_t pide, uint32_t) override { return pide - 4000; }
};
void run_reader() {
    SetLayout L;
    MemReader r;
    auto setup = [&](uint32_t e, std::vector<std::pair<uint32_t, uint8_t>> links) {
        std::vector<uint8_t> s(L.setup_size, 0);
        for (size_t k = 0; k < links.size(); ++k) {
            std::memcpy(&s[L.setup_links + 4 * k], &links[k].first, 4);
            s[L.setup_cats + k] = links[k].second;
        }
        s[L.setup_initialized] = 1;
        r.parts[{static_cast<int>(Part::Setup), e}] = s;
    };
    auto inv = [&](uint32_t e, uint32_t item, uint32_t pide) {
        std::vector<uint8_t> s(L.inv_size, 0);
        if (item) {
            const uint32_t one = 1;
            std::memcpy(&s[0], &item, 4), std::memcpy(&s[4], &one, 4), std::memcpy(&s[8], &pide, 4);
        }
        r.parts[{static_cast<int>(Part::Inventory), e}] = s;
    };
    setup(P, {{G1, 4}, {EQA, 2}});
    setup(ST, {{S1, 4}});
    inv(G1, 0, 0), inv(EQA, Helm, W1), inv(S1, Crown, I1);
    std::vector<uint8_t> sel(L.sel_size, 0);
    const uint32_t bar = BAR;
    std::memcpy(&sel[L.sel_actionbar], &bar, 4);
    r.parts[{static_cast<int>(Part::Selection), P}] = sel;
    SetModel m;
    const SnapStatus st = read_model_roots(r, L, P, {ST}, &m);
    check(st == SnapStatus::Ok && m.roots.size() == 1 && m.leaves.size() == 3 && m.items.size() == 2 && m.item(I1) && m.item(I1)->stamp == I1 - 4000,
          "read_model_roots: the storage's page and its item entity are in the model");
    SetModel m2;
    check(read_model_roots(r, L, P, {777}, &m2) == SnapStatus::MissingNode, "a root without an inventory setup: MissingNode");
    check(read_model_roots(r, L, P, {ST, ST}, &m2) == SnapStatus::MissingNode, "roots must be sorted and distinct");
    SetModel plain;
    check(read_model(r, L, P, &plain) == SnapStatus::Ok && plain.roots.empty() && plain.leaves.size() == 2, "read_model reads the player's tree only");
}

}  // namespace

int main() {
    run_rules();
    run_layout_request();
    run_snapshot();
    run_reader();
    run_deselect();
    run_deselect_error();
    run_remove_order();
    run_ab_a();
    run_stale();
    run_refusals();
    run_selected_cells();
    run_storage_writable();
    run_failures();
    run_ranged_selection();
    run_ranged_exchange();
    run_ranged_mixed_cycle_scratch();
    run_ranged_clear();
    run_ranged_checks();
    run_ranged_failures();
    std::printf("%s: %d failure(s)\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}
