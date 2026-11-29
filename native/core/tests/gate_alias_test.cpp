// SPDX-License-Identifier: MIT
// Host test of the Gate core's aliases (lane G8, kiln.internal.gate register_alias, appended to v1): a field of one kind
// that is another kind's field under another key. playerState[c:<character>].attributes.stamina is
// creatureState[<the character's entity>].attributes.stamina while the character is in game: one cell, one stack. Two mods
// holding through the two refs compose (Q3: pin then min in load order), the journal of either ref lists both owners,
// releasing one leaves the other, a character not in game is gate:no_key, a missing target is gate:unmapped, and the
// alias's handle with a character key is redirected like its ref. Run by test-gate-alias.sh (ASan/UBSan).
#include "gate_test_support.h"
#include "services/kiln_registry.h"

#include <cstdlib>

using namespace gt;
using kiln::gate::Gate;

namespace {

// a fake playerState: one character-keyed kind with an alias field (index 1) and a field of its own (index 0)
struct Players {
    std::vector<KilnGateFieldDesc> descs;
    KilnGateKindDesc kind{};
    uint32_t kind_id = 0, first = 0;
    std::mutex mu;
    std::map<uint64_t, uint64_t> in_game;  // character -> its entity (absent: away)
    int64_t level = 1;
    double stamina = 0;  // playerState's own copy (only without an alias)
    int own_writes = 0;  // binder writes of playerState's own fields (an alias never reaches them)
    void build() {
        descs = {Creatures::fd("level", 1, (1u << 1) | (1u << 2), KILN_GATE_CADENCE_STEP, 0, 1, 1000),
                 Creatures::fd("attributes.stamina", 2, Creatures::ALL, KILN_GATE_CADENCE_STEP, 0)};
        kind = KilnGateKindDesc{};
        kind.size = sizeof kind;
        kind.space = KILN_GATE_SPACE_INST;
        kind.registry = ks("playerState");
        kind.fields = descs.data();
        kind.field_count = static_cast<uint32_t>(descs.size());
        kind.key_kind = KILN_GATE_KEY_CHARACTER;
        kind.world_kind = KILN_WORLD_SERVER;
        kind.side = KILN_SIDE_SERVER;
        kind.user = this;
        kind.resolve_key = [](void*, KilnStr t, KilnGateKey* out) -> KilnResult {
            unsigned long long a = 0;
            if (std::sscanf(std::string(t.ptr, t.len).c_str(), "c:%llu", &a) != 1) return KILN_ERR_NOT_FOUND;
            *out = KilnGateKey{sizeof(KilnGateKey), KILN_GATE_KEY_CHARACTER, a, 0};
            return KILN_OK;
        };
        kind.format_key = [](void*, const KilnGateKey* k, char* buf, size_t cap, size_t* len) -> KilnResult {
            *len = static_cast<size_t>(std::snprintf(buf, cap, "c:%llu", static_cast<unsigned long long>(k->a)));
            return KILN_OK;
        };
        kind.read = [](void* u, const KilnGateKey*, uint32_t f, KilnContentValue* out) -> KilnResult {
            *out = f == 0 ? vi(static_cast<Players*>(u)->level) : vf(static_cast<Players*>(u)->stamina);
            return KILN_OK;
        };
        kind.write = [](void* u, const KilnGateKey*, const KilnGateBindWrite* w, KilnGateResult*) -> KilnResult {
            auto* p = static_cast<Players*>(u);
            ++p->own_writes;
            if (w->field == 0) p->level = w->value.i;
            else p->stamina = w->value.f;
            return KILN_OK;
        };
    }
    static KilnResult KILN_CALL map(void* u, const KilnGateKey* k, char* buf, size_t cap, size_t* len) {
        auto* p = static_cast<Players*>(u);
        std::lock_guard l(p->mu);
        auto it = p->in_game.find(k->a);
        if (k->kind != KILN_GATE_KEY_CHARACTER || it == p->in_game.end()) return KILN_ERR_NOT_FOUND;
        // the target's own text form: creatureState reads it with its resolve_key (here e:<id>.<generation>)
        *len = static_cast<size_t>(std::snprintf(buf, cap, "e:%llu.1", static_cast<unsigned long long>(it->second)));
        return KILN_OK;
    }
    bool add(Gate& g, KilnOwner service) {
        build();
        return g.register_kind(service, &kind, &kind_id, &first) == KILN_OK;
    }
    uint32_t field(uint32_t i) const { return first + i; }
    static KilnGateKey key(uint64_t c) { return KilnGateKey{sizeof(KilnGateKey), KILN_GATE_KEY_CHARACTER, c, 0}; }
};

struct Fixture {
    Core core;
    std::unique_ptr<Gate> g;
    Creatures cr;
    Players pl;
    KilnOwner combat = 0, players = 0;
    uint64_t step = 0;
    explicit Fixture(bool with_creatures = true) {
        core.world_thread[0] = core.world_thread[1] = core.world_thread[2] = std::this_thread::get_id();
        g = std::make_unique<Gate>(core.env());
        core.gate = g.get();
        combat = core.make("service:kiln-combat");
        players = core.make("service:kiln-players");
        if (with_creatures) {
            cr.registry = "creatureState";
            cr.add(*g, combat);
            for (uint64_t i = 1; i <= 4; ++i) cr.spawn(i);
        }
        pl.add(*g, players);
        pl.in_game[7] = 1;  // character 7 plays entity 1
    }
    void turn() { g->turn(KILN_WORLD_SERVER, ++step); }
    KilnOwner mod(const std::string& id) { return core.make("mod:" + id); }
    KilnResult alias() {
        return g->register_alias(players, pl.field(1), ks("creatureState.stamina"), &Players::map, &pl);
    }
    uint64_t put_ref(KilnOwner o, const std::string& ref, KilnContentValue v) {
        KilnGateWrite w = wr(0, KilnGateKey{}, v);
        w.ref = ks(ref);
        uint64_t t = 0;
        return g->write(o, &w, &t) == KILN_OK ? t : 0;
    }
    KilnResult hold_ref(KilnOwner o, const std::string& ref, uint32_t kind, KilnContentValue lo, KilnHandle* out) {
        KilnGateHold h = hd(0, KilnGateKey{}, kind, lo);
        h.ref = ks(ref);
        return g->hold(o, &h, out, nullptr);
    }
};

void test_register() {
    Fixture f;
    check(f.alias() == KILN_OK, "register_alias: a field of the caller's own kind names creatureState.stamina");
    check(f.g->register_alias(f.combat, f.pl.field(1), ks("creatureState.stamina"), &Players::map, &f.pl) == KILN_ERR_NOT_FOUND,
          "register_alias: only the kind's own service may alias its field");
    check(f.g->register_alias(f.players, f.pl.field(1), ks("playerState.level"), &Players::map, &f.pl) == KILN_ERR_INVALID_ARGUMENT,
          "register_alias: an alias names another kind");
    check(f.g->register_alias(f.players, f.pl.field(1), ks("creatureState"), &Players::map, &f.pl) == KILN_ERR_INVALID_ARGUMENT,
          "register_alias: the target is <registry>.<field>");
    check(f.g->register_alias(f.players, f.pl.field(1), ks("creatureState.stamina"), nullptr, &f.pl) == KILN_ERR_INVALID_ARGUMENT,
          "register_alias: a key map is required");
}

void test_one_stack() {
    Fixture f;
    f.alias();
    f.g->set_mod_order(ks(R"([{"mod":"a","gate":1},{"mod":"b","gate":1}])"));
    const KilnOwner a = f.mod("a"), b = f.mod("b");
    // a once write through the alias lands in the creature's cell
    const uint64_t t = f.put_ref(a, "playerState[c:7].attributes.stamina", vf(30));
    f.turn();
    check(res(*f.g, t).outcome == KILN_GATE_APPLIED && f.cr.get(1).stamina == 30, "a write through the alias is the entity's stamina (30)");
    check(f.pl.own_writes == 0, "the alias never reaches playerState's own binder");
    // two mods hold through the two refs: one stack (pin 80 of a, then min 90 of b, in load order)
    KilnHandle ha = 0, hb = 0;
    check(f.hold_ref(a, "creatureState[e:1.1].stamina", KILN_GATE_PIN, vf(80), &ha) == KILN_OK && ha, "mod a pins through creatureState");
    check(f.hold_ref(b, "playerState[c:7].attributes.stamina", KILN_GATE_MIN, vf(90), &hb) == KILN_OK && hb, "mod b holds a min through playerState");
    f.turn();
    check(f.cr.get(1).stamina == 90, "the two refs' holds compose in one stack: pin 80, then min 90 = 90");
    const std::string j1 = journal(*f.g, "creatureState[e:1.1].stamina"), j2 = journal(*f.g, "playerState[c:7].attributes.stamina");
    check(has(j1, "\"who\":\"a\"") && has(j1, "\"who\":\"b\""), "the creature's journal lists both owners (a through creatureState, b through playerState)");
    check(j1 == j2, "the alias's journal is the target cell's journal");
    // the game drains it; the holds restore it
    f.cr.ents[1].stamina = 10;
    f.turn();
    check(f.cr.get(1).stamina == 90, "the game's change is undone by the composed holds (90)");
    // releasing b leaves a's pin
    check(f.g->release(b, hb, KILN_GATE_REMOVAL_DEFAULT) == KILN_OK, "mod b releases its hold");
    f.turn();
    check(f.cr.get(1).stamina == 80, "with b's min released, a's pin stays (80)");
    // reads through the alias: by ref, and by the alias's handle with a character key
    KilnContentValue v{};
    const KilnGateKey c7 = Players::key(7);
    check(f.g->read(a, f.pl.field(1), &c7, &v) == KILN_OK && v.f == 80,
          "a read of the alias's handle with the character key is the entity's value (80)");
    char buf[64] = {};
    size_t len = 0;
    check(f.g->read_json(a, ks("playerState[c:7].attributes.stamina"), buf, sizeof buf, &len) == KILN_OK && std::string(buf, len) == "80",
          "read_json of the alias ref reads the target");
    // the alias's handle with a binary character key writes the target (Kiln.Gate keeps a field's handle)
    KilnGateWrite w = wr(f.pl.field(1), Players::key(7), vf(5));
    uint64_t t2 = 0;
    f.g->release(a, ha, KILN_GATE_REMOVAL_KEEP);
    f.turn();
    f.g->write(b, &w, &t2);
    f.turn();
    check(res(*f.g, t2).outcome == KILN_GATE_APPLIED && f.cr.get(1).stamina == 5, "the alias's handle with a character key writes the entity (5)");
    // the report and the save see the target only
    bool cre = false, ply = false;
    f.g->for_each_record(KILN_WORLD_SERVER, false, [&](const kiln::gate::Record& r) {
        cre |= r.registry == "creatureState";
        ply |= r.registry == "playerState";
    });
    check(cre && !ply, "the records are the target's (creatureState): the save keeps one cell");
}

void test_away_and_missing() {
    Fixture f;
    f.alias();
    const KilnOwner a = f.mod("a");
    const KilnGateResult r = res(*f.g, f.put_ref(a, "playerState[c:9].attributes.stamina", vf(30)));
    check(r.outcome == KILN_GATE_REFUSED && has(r.reason, "gate:no_key") && has(r.reason, "not in game"),
          "a character not in game: REFUSED gate:no_key (never a guess)");
    KilnHandle h = 0;
    check(f.hold_ref(a, "playerState[c:9].attributes.stamina", KILN_GATE_PIN, vf(1), &h) == KILN_ERR_NOT_FOUND && h == 0,
          "a hold through the alias of a character not in game is not taken");
    KilnContentValue v{};
    const KilnGateKey away = Players::key(9);
    check(f.g->read(a, f.pl.field(1), &away, &v) == KILN_ERR_NOT_FOUND, "a read of a character not in game: NOT_FOUND");
    // playerState's own fields are untouched by aliases
    const uint64_t tl = f.put_ref(a, "playerState[c:9].level", vi(12));
    f.turn();
    check(res(*f.g, tl).outcome == KILN_GATE_APPLIED && f.pl.level == 12, "a field of playerState's own is written by its binder");

    // the target kind not registered (creatureState's lane absent): gate:unmapped
    Fixture n(false);
    n.alias();
    const KilnGateResult rn = res(*n.g, n.put_ref(n.mod("a"), "playerState[c:7].attributes.stamina", vf(30)));
    check(rn.outcome == KILN_GATE_REFUSED && has(rn.reason, "gate:unmapped") && has(rn.reason, "creatureState.stamina"),
          "an alias whose target kind is not here: REFUSED gate:unmapped naming the target");
    // an unaliased field of the same name behaves as before register_alias: its own binder
    Fixture u;
    const uint64_t tu = u.put_ref(u.mod("a"), "playerState[c:7].attributes.stamina", vf(30));
    u.turn();
    check(res(*u.g, tu).outcome == KILN_GATE_APPLIED && u.pl.own_writes == 1 && u.cr.get(1).stamina == 50,
          "without register_alias the field is playerState's own (no redirect)");
}

// claims (lane G8): playerState's own field claims creatureState.stamina's keys that are a character's entity; the
// character cell is the one stack and the persistent identity, applied to whatever entity the character plays now
struct ClaimPlayers {
    std::vector<KilnGateFieldDesc> descs;
    KilnGateKindDesc kind{};
    uint32_t kind_id = 0, first = 0;
    std::map<uint64_t, uint64_t> in_game;  // character -> its entity now
    Creatures* cr = nullptr;
    void build() {
        descs = {Creatures::fd("attributes.stamina", 2, Creatures::ALL, KILN_GATE_CADENCE_STEP, 0)};
        kind = KilnGateKindDesc{};
        kind.size = sizeof kind;
        kind.space = KILN_GATE_SPACE_INST;
        kind.registry = ks("playerState");
        kind.fields = descs.data();
        kind.field_count = 1;
        kind.key_kind = KILN_GATE_KEY_CHARACTER;
        kind.world_kind = KILN_WORLD_SERVER;
        kind.side = KILN_SIDE_SERVER;
        kind.user = this;
        kind.resolve_key = [](void*, KilnStr t, KilnGateKey* out) -> KilnResult {
            unsigned long long a = 0;
            if (std::sscanf(std::string(t.ptr, t.len).c_str(), "c:%llu", &a) != 1) return KILN_ERR_NOT_FOUND;
            *out = KilnGateKey{sizeof(KilnGateKey), KILN_GATE_KEY_CHARACTER, a, 0};
            return KILN_OK;
        };
        kind.format_key = [](void*, const KilnGateKey* k, char* buf, size_t cap, size_t* len) -> KilnResult {
            *len = static_cast<size_t>(std::snprintf(buf, cap, "c:%llu", static_cast<unsigned long long>(k->a)));
            return KILN_OK;
        };
        kind.key_alive = [](void* u, const KilnGateKey* k) -> int32_t { return static_cast<ClaimPlayers*>(u)->in_game.count(k->a) ? 1 : 0; };
        // the binder applies the character's value to its entity now (kiln.combat's own write in production)
        kind.read = [](void* u, const KilnGateKey* k, uint32_t, KilnContentValue* out) -> KilnResult {
            auto* p = static_cast<ClaimPlayers*>(u);
            auto it = p->in_game.find(k->a);
            if (it == p->in_game.end()) return KILN_ERR_NOT_FOUND;
            *out = vf(p->cr->get(it->second).stamina);
            return KILN_OK;
        };
        kind.write = [](void* u, const KilnGateKey* k, const KilnGateBindWrite* w, KilnGateResult*) -> KilnResult {
            auto* p = static_cast<ClaimPlayers*>(u);
            auto it = p->in_game.find(k->a);
            if (it == p->in_game.end()) return KILN_ERR_NOT_FOUND;
            std::lock_guard l(p->cr->mu);
            p->cr->ents[it->second].stamina = w->value.f;
            return KILN_OK;
        };
    }
    // creatureState's key (an entity) -> the character it is, as playerState's text; not a player: not claimed
    static KilnResult KILN_CALL map(void* u, const KilnGateKey* k, char* buf, size_t cap, size_t* len) {
        auto* p = static_cast<ClaimPlayers*>(u);
        for (auto& [c, e] : p->in_game)
            if (k->kind == KILN_GATE_KEY_ENTITY && e == k->a) {
                *len = static_cast<size_t>(std::snprintf(buf, cap, "c:%llu", static_cast<unsigned long long>(c)));
                return KILN_OK;
            }
        return KILN_ERR_NOT_FOUND;
    }
};

void test_claim() {
    Core core;
    core.world_thread[0] = core.world_thread[1] = core.world_thread[2] = std::this_thread::get_id();
    Gate g(core.env());
    core.gate = &g;
    const KilnOwner combat = core.make("service:kiln-combat"), players = core.make("service:kiln-players");
    ClaimPlayers pl;
    Creatures cr;
    pl.cr = &cr;
    pl.build();
    g.register_kind(players, &pl.kind, &pl.kind_id, &pl.first);  // playerState first: the claimed kind registers later
    check(g.register_claim(players, ks("creatureState.stamina"), pl.first, &ClaimPlayers::map, &pl) == KILN_OK,
          "claim: playerState.attributes.stamina claims creatureState.stamina before creatureState registers");
    check(g.register_claim(combat, ks("creatureState.stamina"), pl.first, &ClaimPlayers::map, &pl) == KILN_ERR_NOT_FOUND,
          "claim: only the claiming field's own service may claim for it");
    cr.add(g, combat);
    for (uint64_t i = 1; i <= 4; ++i) cr.spawn(i);
    pl.in_game[7] = 1;  // character 7 plays entity 1
    g.set_mod_order(ks(R"([{"mod":"a","gate":1},{"mod":"b","gate":1}])"));
    const KilnOwner a = core.make("mod:a"), b = core.make("mod:b");
    uint64_t step = 0;
    auto turn = [&] { g.turn(KILN_WORLD_SERVER, ++step); };
    auto hold = [&](KilnOwner o, const char* ref, uint32_t kind, double v) {
        KilnGateHold h = hd(0, KilnGateKey{}, kind, vf(v));
        h.ref = ks(ref);
        KilnHandle out = 0;
        g.hold(o, &h, &out, nullptr);
        return out;
    };
    const KilnHandle ha = hold(a, "creatureState[e:1.1].stamina", KILN_GATE_PIN, 80);
    const KilnHandle hb = hold(b, "playerState[c:7].attributes.stamina", KILN_GATE_MIN, 90);
    turn();
    check(ha && hb && cr.get(1).stamina == 90, "claim: a creatureState hold of a player's entity and a playerState hold are one stack (pin 80, min 90)");
    const std::string jc = journal(g, "creatureState[e:1.1].stamina"), jp = journal(g, "playerState[c:7].attributes.stamina");
    check(jc == jp && has(jp, "\"who\":\"a\"") && has(jp, "\"who\":\"b\"") && has(jp, "playerState[c:7]"),
          "claim: either ref's journal is the character cell's, with both owners");
    // a creature that is no player keeps its own cell
    KilnGateWrite w = wr(0, KilnGateKey{}, vf(12));
    w.ref = ks("creatureState[e:2.1].stamina");
    uint64_t t = 0;
    g.write(a, &w, &t);
    turn();
    check(res(g, t).outcome == KILN_GATE_APPLIED && cr.get(2).stamina == 12 && has(journal(g, "creatureState[e:2.1].stamina"), "creatureState[e:2.1]"),
          "claim: a creature that is no player's entity keeps creatureState's own cell");
    // the character plays another entity now (a rejoin): the character cell's holds apply to it
    pl.in_game[7] = 3;
    turn();
    check(cr.get(3).stamina == 90, "claim: the character on a new entity (3): its holds apply there (90)");
    // an old API's note of the player's entity lands in the character's journal; the claimer's own note is not doubled
    const KilnOwner old = core.make("mod:old");
    const KilnContentValue before = vf(90), after = vf(95);
    const KilnGateKey e3 = Creatures::key(3);
    g.note(old, cr.field(1), &e3, &before, &after, KILN_GATE_ONCE, ks("Attributes.Set"));
    g.note(players, cr.field(1), &e3, &before, &after, KILN_GATE_ONCE, ks("binder"));
    turn();
    const std::string jn = journal(g, "playerState[c:7].attributes.stamina");
    check(has(jn, "\"who\":\"old\"") && !has(jn, "kiln.players"), "claim: an old API's note of the player's entity is the character's; the claimer's own is not");
    bool ply = false, cre1 = false;
    g.for_each_record(KILN_WORLD_SERVER, false, [&](const kiln::gate::Record& r) {
        ply |= r.registry == "playerState";
        cre1 |= r.registry == "creatureState" && r.key.a != 2;
    });
    check(ply && !cre1, "claim: the records are the character's (saved by character), the player's entity has none");
    g.release(b, hb, 0);
    g.release(a, ha, 0);
}

// a claim whose claiming field is not mapped on this build (unproven) claims nothing (review of G8): playerState.health was
// unproven while creatureState.health is proven (G7's lab: a min hold on the bot player), and the claim made every
// creatureState write and hold of a player's entity refused gate:unproven; the claimed field keeps its own cell until the
// claiming field is mapped, then the claim applies
void test_claim_unmapped() {
    Core core;
    core.world_thread[0] = core.world_thread[1] = core.world_thread[2] = std::this_thread::get_id();
    Gate g(core.env());
    core.gate = &g;
    const KilnOwner combat = core.make("service:kiln-combat"), players = core.make("service:kiln-players");
    ClaimPlayers pl;
    Creatures cr;
    pl.cr = &cr;
    pl.build();
    pl.descs[0].mapping = KILN_REGISTRY_UNPROVEN;
    pl.descs[0].reason = ks("no lab proof of this field on this game build yet");
    g.register_kind(players, &pl.kind, &pl.kind_id, &pl.first);
    g.register_claim(players, ks("creatureState.stamina"), pl.first, &ClaimPlayers::map, &pl);
    cr.add(g, combat);
    cr.spawn(1);
    pl.in_game[7] = 1;
    const KilnOwner a = core.make("mod:a");
    uint64_t step = 0;
    KilnGateHold h = hd(0, KilnGateKey{}, KILN_GATE_MIN, vf(80));
    h.ref = ks("creatureState[e:1.1].stamina");
    KilnHandle hh = 0;
    uint64_t ticket = 0;
    const KilnResult rc = g.hold(a, &h, &hh, &ticket);
    g.turn(KILN_WORLD_SERVER, ++step);
    check(rc == KILN_OK && hh && cr.get(1).stamina == 80,
          "claim unmapped: creatureState's hold of a player's entity is creatureState's own while the claiming field is unproven (80): " +
              std::string(res(g, ticket).reason));
    g.release(a, hh, 0);
    g.turn(KILN_WORLD_SERVER, ++step);
    // the claiming field is proven now (a proof ran): the claim applies
    g.set_mapping(pl.first, KILN_REGISTRY_MAPPED, ks(""));
    KilnGateWrite w = wr(0, KilnGateKey{}, vf(33));
    w.ref = ks("creatureState[e:1.1].stamina");
    uint64_t t = 0;
    g.write(a, &w, &t);
    g.turn(KILN_WORLD_SERVER, ++step);
    check(res(g, t).outcome == KILN_GATE_APPLIED && has(journal(g, "creatureState[e:1.1].stamina"), "playerState[c:7]"),
          "claim unmapped: once the claiming field is mapped, the player's entity is the character's cell");
}

// a write by field handle (Kiln.Gate's GateField<T> path) whose claim's key map faults (review of G8): the handle path
// redirected the claim while it still held the kinds' lock (shared), so the fault guard's exclusive lock (marking the
// claiming kind failed) waited on the thread's own shared lock: the writer hung for ever (and every nested shared lock of a
// handle write was a recursive one, a deadlock on Windows whenever a writer of the kinds waits)
struct FaultingClaim {
    static KilnResult KILN_CALL map(void*, const KilnGateKey*, char*, size_t, size_t*) { throw std::runtime_error("fault"); }
};
void test_claim_map_fault() {
    Core core;
    core.any_thread = true;
    Gate g(core.env());
    core.gate = &g;
    const KilnOwner combat = core.make("service:kiln-combat"), players = core.make("service:kiln-players");
    ClaimPlayers pl;
    Creatures cr;
    pl.cr = &cr;
    pl.build();
    g.register_kind(players, &pl.kind, &pl.kind_id, &pl.first);
    cr.add(g, combat);
    cr.spawn(1);
    check(g.register_claim(players, ks("creatureState.stamina"), pl.first, &FaultingClaim::map, nullptr) == KILN_OK,
          "claim fault: a claim whose key map faults");
    const KilnOwner a = core.make("mod:a");
    std::atomic<int> done{0};
    std::atomic<KilnResult> rc{KILN_ERR_INTERNAL};
    std::thread w([&] {
        KilnGateWrite x = wr(cr.field(1), Creatures::key(1), vf(12));  // by handle, as GateField<T> writes
        uint64_t t = 0;
        rc = g.write(a, &x, &t);
        done = 1;
    });
    for (int i = 0; i < 300 && !done; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    check(done == 1, "claim fault: a write by handle returns when the claim's key map faults (it hung: the fault guard's "
                     "exclusive kinds lock under the handle path's own shared lock)");
    if (!done) {  // the writer is stuck on its own lock: nothing more can run in this process
        w.detach();
        std::fflush(stdout);
        std::_Exit(finish("gate_alias_test"));
    }
    w.join();
    check(rc == KILN_OK && core.logged("faulted"), "claim fault: the write is taken and the claiming kind is marked failed");
}

}  // namespace

int main() {
    test_register();
    test_one_stack();
    test_away_and_missing();
    test_claim();
    test_claim_unmapped();
    test_claim_map_fault();
    return finish("gate_alias_test");
}
