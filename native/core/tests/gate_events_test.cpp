// SPDX-License-Identifier: MIT
// Host test of the Gate's event writers (lane G10, src/gate_events.h) over the real Gate core: an event kind of a
// service, a handler's write accepted only inside the running dispatch, counted per (event field, mod) with who overrode
// whom inside one cast, nothing kept per cast. Run by test-gate-actions.sh (ASan/UBSan).
#include "gate_test_support.h"

#include "../src/gate_events.h"

using namespace gt;
using kiln::gate::Gate;
namespace E = kiln::gate::events;

namespace {

Gate* g_gate = nullptr;

void test_event_kind() {
    Core core;
    core.world_thread[0] = core.world_thread[1] = core.world_thread[2] = std::this_thread::get_id();
    Gate g(core.env(), kiln::gate::Config());
    core.gate = &g;
    g_gate = &g;
    KilnGateInternalApi gi{};
    gi.header = {sizeof gi, KILN_GATE_INTERNAL_VERSION};
    gi.kind_desc_size = sizeof(KilnGateKindDesc);
    gi.bind_write_size = sizeof(KilnGateBindWrite);
    gi.register_kind = [](KilnOwner s, const KilnGateKindDesc* d, uint32_t* k, uint32_t* f) { return g_gate->register_kind(s, d, k, f); };
    KilnGateApi ga{};
    ga.header = {sizeof ga, KILN_GATE_VERSION};
    ga.event_write = [](KilnOwner o, const void* c, uint32_t f, const KilnContentValue* v) { return g_gate->event_write(o, c, f, v); };
    E::Kind k("event:ImpactStarting", {{"cancel", KILN_REGISTRY_TYPE_BOOL}, {"variable", KILN_REGISTRY_TYPE_FLOAT}});
    const KilnOwner svc = core.make("service:kiln-abilities");
    check(k.attach(&gi, &ga, svc), "the event kind registers");
    KilnGateField fd{};
    fd.size = sizeof fd;
    KilnGateKey key{};
    check(g.resolve(ks("event:ImpactStarting[event].variable"), &fd, &key) == KILN_OK && fd.id == k.field(1) &&
              fd.space == KILN_GATE_SPACE_EVENT,
          "its ref: event:ImpactStarting[event].variable");
    const KilnOwner a = core.make("mod:hotter"), b = core.make("mod:colder");
    struct Ev {
        int x;
    } batch[3] = {};
    // outside a dispatch: refused, nothing counted
    check(!k.write(a, 1, vf(2), &batch[0]), "outside the dispatch: not counted");
    {
        E::Dispatch d(k, batch, sizeof batch);
        check(k.write(a, 1, vf(2), &batch[0]) && k.write(b, 1, vf(0.5), &batch[0]), "inside: two mods write one cast's variable");
        check(k.write(a, 0, vb(true), &batch[2]), "another cast's cancel");
        int other = 0;
        check(!k.write(a, 1, vf(1), &other), "a context that is not one of the dispatch's casts: refused");
    }
    check(!k.write(b, 1, vf(1), &batch[1]), "after the dispatch: refused");
    const std::string rep = report(g);
    check(has(rep, R"({"field":"event:ImpactStarting[event].variable","who":"hotter","writes":1,"overridden":1,"overriddenBy":"colder"})"),
          "report: hotter's write, overridden by colder in the same cast");
    check(has(rep, R"({"field":"event:ImpactStarting[event].variable","who":"colder","writes":1,"overridden":0})"), "report: colder's");
    check(has(rep, R"({"field":"event:ImpactStarting[event].cancel","who":"hotter","writes":1,"overridden":0})"), "report: the cancel");
    check(k.accepted() == 3 && k.refused() == 3, "binder: 3 accepted, 3 refused (before, a foreign context, after)");
    KilnGateStatus st{};
    st.size = sizeof st;
    g.status(&st);
    check(st.journal_fields == 0, "no journal record per cast (D4)");
}

// A service reuses its dispatch buffer (kiln.abilities' batch, kiln.repl's message on the stack): the same context in a
// later dispatch is another cast. Only writes inside one dispatch override each other (review of G10).
void test_reused_contexts() {
    Core core;
    core.world_thread[0] = core.world_thread[1] = core.world_thread[2] = std::this_thread::get_id();
    Gate g(core.env(), kiln::gate::Config());
    core.gate = &g;
    g_gate = &g;
    KilnGateInternalApi gi{};
    gi.header = {sizeof gi, KILN_GATE_INTERNAL_VERSION};
    gi.kind_desc_size = sizeof(KilnGateKindDesc);
    gi.bind_write_size = sizeof(KilnGateBindWrite);
    gi.register_kind = [](KilnOwner s, const KilnGateKindDesc* d, uint32_t* k, uint32_t* f) { return g_gate->register_kind(s, d, k, f); };
    KilnGateApi ga{};
    ga.header = {sizeof ga, KILN_GATE_VERSION};
    ga.event_write = [](KilnOwner o, const void* c, uint32_t f, const KilnContentValue* v) { return g_gate->event_write(o, c, f, v); };
    E::Kind k("event:ReplMessage", {{"drop", KILN_REGISTRY_TYPE_BOOL}, {"rewrite", KILN_REGISTRY_TYPE_INT}});
    check(k.attach(&gi, &ga, core.make("service:kiln-repl")), "the event kind registers");
    const KilnOwner a = core.make("mod:filter_a"), b = core.make("mod:filter_b");
    struct Msg {
        int x;
    } m{};  // one message record on the service's stack, reused for every message
    {
        E::Dispatch d(k, &m, sizeof m);
        check(k.write(a, 1, vi(40), &m), "message 1: filter_a rewrites it");
    }
    {
        E::Dispatch d(k, &m, sizeof m);
        check(k.write(b, 1, vi(12), &m), "message 2 (same record, another dispatch): filter_b rewrites it");
    }
    {
        E::Dispatch d(k, &m, sizeof m);
        check(k.write(a, 1, vi(40), &m) && k.write(b, 1, vi(12), &m), "message 3: filter_a, then filter_b rewrites the same message");
    }
    const std::string rep = report(g);
    check(has(rep, R"({"field":"event:ReplMessage[event].rewrite","who":"filter_a","writes":2,"overridden":1,"overriddenBy":"filter_b"})"),
          "filter_a overridden once (message 3), not for message 2: " + rep.substr(0, 400));
    check(has(rep, R"({"field":"event:ReplMessage[event].rewrite","who":"filter_b","writes":2,"overridden":0})"), "filter_b never overridden");
}

}  // namespace

int main() {
    test_event_kind();
    test_reused_contexts();
    return finish("gate_events_test");
}
