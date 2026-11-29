// SPDX-License-Identifier: MIT
// Host test of Gate::read_json (src/services/gate_core.cpp) for text fields (G12, round 3b): an ENUM or ID field is read through
// its binder's read_json when the binder has one (a KilnContentValue carries no text: the asset registry's kind, source and
// override, a definitions kind's enums and refs), and through read() as before when the binder has none; LIST fields as before.
// Run by test-gate-read-json.sh (ASan/UBSan).
#include "gate_test_support.h"
#include "services/kiln_registry.h"

using namespace gt;
using kiln::gate::Gate;

namespace {
// one kind, three fields: an enum, an id and a whole number; `json`: the binder reads text (else it has no read_json)
struct Kind {
    bool json = true;
    std::string registry;
    KilnGateFieldDesc fields[3]{};
    KilnGateKindDesc desc{};
    int reads = 0, json_reads = 0;
    void add(Gate& g, KilnOwner svc) {
        const char* names[3] = {"kind", "target", "count"};
        const uint32_t types[3] = {KILN_REGISTRY_TYPE_ENUM, KILN_REGISTRY_TYPE_ID, KILN_REGISTRY_TYPE_INT};
        for (int i = 0; i < 3; ++i) {
            fields[i].name = ks(names[i]);
            fields[i].type = types[i];
            fields[i].applies = KILN_REGISTRY_APPLIES_NOW;
            fields[i].flags = KILN_GATE_F_READ_ONLY;
            fields[i].save = KILN_GATE_SAVE_SESSION;
            fields[i].min = 1.0, fields[i].max = 0.0;
        }
        desc.size = sizeof desc;
        desc.space = KILN_GATE_SPACE_ASSET;
        desc.registry = ks(registry);
        desc.fields = fields, desc.field_count = 3;
        desc.key_kind = KILN_GATE_KEY_ASSET;
        desc.world_kind = KILN_WORLD_SERVER, desc.side = KILN_SIDE_SERVER;
        desc.flags = KILN_GATE_KIND_LAYERED | KILN_GATE_KIND_NO_SAVE | KILN_GATE_KIND_READ_ANY_THREAD;
        desc.user = this;
        desc.resolve_key = [](void*, KilnStr, KilnGateKey* out) -> KilnResult {
            *out = KilnGateKey{sizeof(KilnGateKey), KILN_GATE_KEY_ASSET, 1, 0};
            return KILN_OK;
        };
        desc.read = [](void* u, const KilnGateKey*, uint32_t field, KilnContentValue* out) -> KilnResult {
            auto* k = static_cast<Kind*>(u);
            ++k->reads;
            *out = vi(field == 2 ? 42 : 3);  // an enum's index as a number: what a binder without text gives
            return KILN_OK;
        };
        if (json)
            desc.read_json = [](void* u, const KilnGateKey*, uint32_t field, char* buf, size_t cap, size_t* len) -> KilnResult {
                auto* k = static_cast<Kind*>(u);
                ++k->json_reads;
                const std::string t = field == 0 ? "\"texture\"" : field == 1 ? "\"game:texture/abc\"" : "42";
                *len = t.size();
                if (cap < t.size() + 1) return KILN_ERR_BUFFER_TOO_SMALL;
                std::memcpy(buf, t.data(), t.size());
                buf[t.size()] = 0;
                return KILN_OK;
            };
        desc.write = [](void*, const KilnGateKey*, const KilnGateBindWrite*, KilnGateResult* out) -> KilnResult {
            out->outcome = KILN_GATE_REFUSED;
            return KILN_OK;
        };
        uint32_t kind = 0, first = 0;
        check(g.register_kind(svc, &desc, &kind, &first) == KILN_OK, registry + ": registered");
    }
};
std::string rj(Gate& g, KilnOwner o, const std::string& ref, KilnResult* rc = nullptr) {
    char buf[256];
    size_t n = 0;
    const KilnResult r = g.read_json(o, ks(ref), buf, sizeof buf, &n);
    if (rc) *rc = r;
    return r == KILN_OK ? std::string(buf, n) : "<" + std::to_string(r) + ">";
}
}  // namespace

int main() {
    Core core;
    core.world_thread[0] = core.world_thread[1] = core.world_thread[2] = std::this_thread::get_id();
    Gate g(core.env());
    core.gate = &g;
    const KilnOwner svc = core.make("service:kiln-assets"), m = core.make("mod:reader");
    Kind text, plain;
    text.registry = "assets";
    plain.registry = "plain";
    plain.json = false;
    text.add(g, svc);
    plain.add(g, svc);

    std::puts("-- an ENUM and an ID field with a binder that reads JSON: its text");
    check(rj(g, m, "assets[game:texture/abc].kind") == "\"texture\"", "an enum field reads its name: " + rj(g, m, "assets[game:texture/abc].kind"));
    check(rj(g, m, "assets[game:texture/abc].target") == "\"game:texture/abc\"", "an id field reads its id");
    const int before = text.json_reads;
    check(rj(g, m, "assets[game:texture/abc].count") == "42" && text.json_reads == before, "a whole number still reads through read()");

    std::puts("-- a binder without read_json: read() as before");
    check(rj(g, m, "plain[x].kind") == "3" && plain.reads >= 1, "an enum field falls back to read(): its number");
    check(rj(g, m, "plain[x].target") == "3", "an id field too");
    check(rj(g, m, "plain[x].count") == "42", "and a number");
    return finish("gate-read-json");
}
