// SPDX-License-Identifier: MIT
// Host test of the petState binder (../pet_state.h) under the real Gate core and G10's action store: reads of what Kiln.Pets
// and Kiln.Taming publish, the held taming refunds (a LIST field the binder keeps: list ops, the journal's list rows, the
// record G1b's save stages, the value handed back at a restart's load, a removed mod's revert), refusals, the key forms and
// Kiln.Pets' requests counted as noted actions. Run by test-pet-state.sh (ASan/UBSan). PETSTATE_RED=1: no binder.
#include <cstdlib>

#include "../../../core/tests/gate_test_support.h"
#include "../../../core/src/services/gate_actions_store.h"
#include "../pet_state.h"

using namespace gt;
using kcc::petstate::Binder;
using kiln::gate::Gate;

namespace {

kiln::gate::ActionStore* g_store = nullptr;
const KilnGateActionsInternalApi kActionsInternal = {
    {sizeof(KilnGateActionsInternalApi), KILN_GATE_ACTIONS_INTERNAL_VERSION},
    sizeof(KilnGateActionDesc),
    sizeof(KilnGateActionRecord),
    [](KilnOwner s, const KilnGateKindDesc* k, uint32_t f, const KilnGateActionDesc* a, uint32_t n) -> KilnResult {
        return g_store->register_actions(s, k, f, a, n);
    },
    [](const KilnGateActionRecord* r) -> KilnResult { return g_store->record(r); },
};

constexpr const char* kPet = "0f8e1c2a-3b4d-4e5f-8a9b-0c1d2e3f4a5b";
constexpr const char* kAttempt = "c0ffee00-1111-4222-8333-444455556666";

struct Fixture {
    Core core;
    std::unique_ptr<Gate> g;
    std::unique_ptr<kiln::gate::ActionStore> store;
    Binder b;
    KilnOwner svc = 0;
    uint32_t kind = 0, first = 0;
    bool registered = false;
    uint64_t step = 0;
    Fixture() {
        core.world_thread[0] = core.world_thread[1] = core.world_thread[2] = std::this_thread::get_id();
        g = std::make_unique<Gate>(core.env());
        core.gate = g.get();
        kiln::gate::ActionsEnv env;
        env.user = this;
        env.owner_label = [](void* u, KilnOwner o) {
            auto* f = static_cast<Fixture*>(u);
            std::lock_guard l(f->core.mu);
            auto it = f->core.ids.find(o);
            return it == f->core.ids.end() ? std::string() : it->second.substr(it->second.find(':') + 1);
        };
        env.field_by_name = [](void* u, std::string_view r, std::string_view n) { return static_cast<Fixture*>(u)->g->field_by_name(r, n); };
        env.now_us = [](void*) { return uint64_t{1000}; };
        env.log = [](void*, int, const char*) {};
        store = std::make_unique<kiln::gate::ActionStore>(env);
        g_store = store.get();
        svc = core.make("service:kiln-pets");
        if (!std::getenv("PETSTATE_RED")) {
            registered = g->register_kind(svc, &b.desc(), &kind, &first) == KILN_OK;
            if (registered) b.actions().attach(&kActionsInternal, svc, b.desc(), first);
        }
    }
    void turn() { g->turn(KILN_WORLD_SERVER, ++step); }
    uint32_t field(const char* n) { return first + b.index_of(n); }
    static KilnGateKey key(const char* guid) {
        uint64_t a = 0;
        kcc::petstate::key_of_text(guid, &a);
        return KilnGateKey{sizeof(KilnGateKey), KILN_GATE_KEY_PET, a, 0};
    }
    uint64_t list(KilnOwner o, const char* guid, const std::string& ops, uint32_t removal = KILN_GATE_REMOVAL_KEEP) {
        KilnGateWrite w = wr(field("taming.heldRefunds"), key(guid), KilnContentValue{});
        w.json = ks(ops);
        w.removal = removal;
        uint64_t t = 0;
        return g->write(o, &w, &t) == KILN_OK ? t : 0;
    }
    std::string refunds(const char* guid) {
        char buf[4096];
        size_t len = 0;
        const std::string ref = std::string("petState[pet:") + guid + "].taming.heldRefunds";
        if (g->read_json(svc, ks(ref), buf, sizeof buf, &len) != KILN_OK) return "?";
        return std::string(buf, len);
    }
    KilnContentValue read(const char* f, const char* guid) {
        KilnContentValue v{};
        const KilnGateKey k = key(guid);
        if (g->read(svc, field(f), &k, &v) != KILN_OK) v.type = 99;
        return v;
    }
};

const std::string kList = R"([{"item":"game:food_t2_dog_bait","taken":2,"owner":"0110000100abcdef.1f3e","definition":"tamer:hound","secondsLeft":3550}])";

void test_publish_and_read() {
    Fixture f;
    check(f.registered, "kiln.pets' petState kind registers with the Gate");
    std::string why;
    check(f.b.publish(std::string(R"({"pets":[{"id":")") + kPet + R"(","summoned":true,"order":1,"downed":false,"level":7,"health":90,"healthMax":120}],)" +
                          R"("attempts":[{"id":")" + kAttempt + R"(","progress":1,"steps":3}]})",
                      &why),
          "Kiln.Pets and Kiln.Taming publish a pet and an attempt");
    check(f.read("summoned", kPet).i == 1 && f.read("order", kPet).i == 1 && f.read("level", kPet).i == 7 &&
              f.read("health", kPet).i == 90 && f.read("healthMax", kPet).i == 120,
          "petState reads what Kiln.Pets published (summoned, stay, level 7, health 90/120)");
    check(f.read("taming.progress", kAttempt).i == 1 && f.read("taming.steps", kAttempt).i == 3, "an attempt's progress and steps (1 of 3)");
    check(f.read("summoned", kAttempt).type == 99, "an attempt has no pet fields (not found)");
    KilnGateField fd{};
    fd.size = sizeof fd;
    KilnGateKey k{};
    check(f.g->resolve(ks(std::string("petState[pet:") + kPet + "].level"), &fd, &k) == KILN_OK && k.a == Fixture::key(kPet).a,
          "petState[pet:<guid>] resolves to the folded key");
    char text[64];
    size_t n = 0;
    f.b.desc().format_key(f.b.desc().user, &k, text, sizeof text, &n);
    check(std::string(text, n) == "pet:" + std::to_string(k.a), "its text form is pet:<a> (G1b's persistent key)");
    check(f.g->resolve(ks("petState[pet:" + std::to_string(k.a) + "].level"), &fd, &k) == KILN_OK && k.a == Fixture::key(kPet).a,
          "pet:<a> resolves back to the same key");
    check(!f.b.publish("[1]", &why) && !f.b.publish(R"({"pets":[{"summoned":true}]})", &why), "a document that is not one is refused");
    f.b.publish(std::string(R"({"gone":[")") + kPet + R"("]})", &why);
    check(f.read("level", kPet).type == 99, "a pet that is gone reads nothing");
}

void test_held_refunds() {
    Fixture f;
    const KilnOwner tamer = f.core.make("mod:tamer");
    const uint64_t t = f.list(tamer, kAttempt, R"({"set":)" + kList + "}");
    f.turn();
    check(res(*f.g, t).outcome == KILN_GATE_APPLIED && f.refunds(kAttempt) == nlohmann::json::parse(kList).dump(),
          "Kiln.Taming's held refunds are written as the taming mod's list (APPLIED) and read back");
    // G1b's save stages it: a list row with the list before and after the mod's op
    bool staged = false;
    f.g->for_each_record(KILN_WORLD_SERVER, true, [&](const kiln::gate::Record& r) {
        if (r.field_name == "taming.heldRefunds" && r.mod == "tamer" && r.last_json == nlohmann::json::parse(kList).dump() &&
            r.base_json == "[]" && r.removal == KILN_GATE_REMOVAL_KEEP)
            staged = true;
    });
    check(staged, "the save stages it: a saved list row of the mod (base [], last the list, KEEP)");
    // refusals
    const uint64_t bad = f.list(tamer, kAttempt, R"({"push":[1]})");
    const uint64_t ro = [&] {
        KilnGateWrite w = wr(f.field("level"), Fixture::key(kPet), vi(3));
        uint64_t x = 0;
        f.g->write(tamer, &w, &x);
        return x;
    }();
    f.turn();
    check(res(*f.g, bad).outcome == KILN_GATE_REFUSED && has(res(*f.g, bad).reason, "list ops"), "an unknown list op: REFUSED");
    check(res(*f.g, ro).outcome == KILN_GATE_REFUSED && has(res(*f.g, ro).reason, "gate:read_only"), "a published pet field is read only");
    const uint64_t clr = f.list(tamer, kAttempt, R"({"clear":true})");
    f.turn();
    check(res(*f.g, clr).outcome == KILN_GATE_APPLIED && f.refunds(kAttempt) == "[]", "clear: the refunds were given back");
}

void test_restart_restores() {
    // the first session: a held refund, staged by the save
    kiln::gate::Record saved;
    {
        Fixture f;
        const KilnOwner tamer = f.core.make("mod:tamer");
        f.list(tamer, kAttempt, R"({"set":)" + kList + "}");
        f.turn();
        f.g->for_each_record(KILN_WORLD_SERVER, true, [&](const kiln::gate::Record& r) {
            if (r.field_name == "taming.heldRefunds") saved = r;
        });
    }
    check(!saved.last_json.empty(), "a record to load");
    // a restart: a new process, an empty binder; G1b's load restores the record of the loaded mod
    Fixture f;
    f.g->set_mod_order(ks(R"([{"mod":"tamer","gate":1,"state":"loaded"}])"));
    check(f.refunds(kAttempt) == "[]", "after the restart the binder has nothing of its own");
    kiln::gate::Record r = saved;
    r.field = f.field("taming.heldRefunds");
    std::string why;
    check(f.g->restore(r, &why) == KILN_OK, "G1b restores the record (the mod loaded)");
    f.turn();
    check(f.refunds(kAttempt) == nlohmann::json::parse(kList).dump(),
          "the held refund is back after the restart: the Gate handed the saved list to the binder (F_RESTORE)");
    // the mod is removed: its row reverts to the list before its first op (the saved base)
    Fixture d;
    kiln::gate::Record rr = saved;
    rr.field = d.field("taming.heldRefunds");
    rr.removal = KILN_GATE_REMOVAL_REVERT;
    d.g->restore(rr, &why);
    d.turn();
    kiln::gate::Record gone = saved;
    gone.field = d.field("taming.heldRefunds");
    gone.removal = KILN_GATE_REMOVAL_REVERT;
    d.g->remove_absent(gone);
    for (int i = 0; i < 2; ++i) d.turn();
    check(d.refunds(kAttempt) == "[]", "an uninstalled mod's held refunds revert to the saved base ([])");
}

void test_noted_requests() {
    Fixture f;
    const KilnOwner m = f.core.make("mod:kennel");
    f.b.actions().noted(m, kiln::gate::schema::kPetStateActSummon, Fixture::key(kPet), 3, R"({"request":{}})", "", "Pets.Summon");
    size_t len = 0;
    f.store->records_json(nullptr, 0, &len);
    std::string rec(len + 1, '\0');
    f.store->records_json(rec.data(), rec.size(), &len);
    rec.resize(len);
    check(has(rec, R"("action":"petState.summon","who":"kennel","calls":1,"noted":1)"), "a Kiln.Pets request is counted per mod (noted)");
    KilnGateWrite w = wr(f.field("summon"), Fixture::key(kPet), KilnContentValue{}, KILN_GATE_OP_SET, KILN_GATE_ACTION);
    uint64_t t = 0;
    f.g->write(m, &w, &t);
    f.turn();
    check(res(*f.g, t).outcome == KILN_GATE_REFUSED && has(res(*f.g, t).reason, "gate:unproven"), "a Gate call of summon: unproven");
}

}  // namespace

int main() {
    test_publish_and_read();
    test_held_refunds();
    test_restart_restores();
    test_noted_requests();
    return finish("pet_state_test");
}
