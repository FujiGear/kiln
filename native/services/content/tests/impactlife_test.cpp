// SPDX-License-Identifier: MIT
// The stamina impact templates' LifeTime (impactlife.h, since 0.2.0-dev.31.33, kiln#116) on hand-made template bytes and
// types: the four targets, the checks before a patch (a template, an Impact running program 1704a6f1, no LifeTime yet),
// the patched copy (LifeTime added in name order, zeroed but for lifeTime, every other component's data where it was)
// and the kiln.json switch. No game.
#include "../gamedata_bootstruct.cpp"
#include "../impactlife.h"
#include "impact_settings.h"  // kiln.json "impacts" (native/services/abilities, -I in impactlife_test.sh)
#include <cstdio>
#include <map>
#include <stdexcept>
namespace kc {
const KilnApi* g_api = nullptr;
namespace gd {
// types: a template (components at +8), keen::ecs::Component, Impact (24 B: program GUID +0, programId +0x10, impactId
// +0x14), LifeTime (24 B: lifeTime keen::Time +0, endOfLife +8, three bools), DoNotSave, ImpactHierarchy, keen::Time
TType comp_base, impact, lifetime, dns, hier, time_t_, s64, tmpl;
std::map<uint32_t, const TType*> by_hash;
const TType* TType::resolved() const { return this; }
const TType* TType::inner() const {
    if (this == &impact || this == &lifetime || this == &dns || this == &hier) return &comp_base;
    return reinterpret_cast<const TType*>(inner_rec);
}
const TType* TField::type() const { return reinterpret_cast<const TType*>(type_rec); }
const TField* TType::field(const std::string& n) const {
    for (const TField& f : fields) if (f.name == n) return &f;
    return nullptr;
}
const TType* type_hash(uint32_t h) { auto it = by_hash.find(h); return it == by_hash.end() ? nullptr : it->second; }
const TType* type_named(const std::string& n) {
    for (const TType* t : {&impact, &lifetime, &dns, &hier, &comp_base, &tmpl}) if (t->name == n) return t;
    return nullptr;
}
bool leaf_of(const TType*, Field*) { return false; }
bool parse_leaf(const Field&, const gjson&, const uint8_t*, uint8_t*, bool*, std::string* err) { return *err = "unused", false; }
bool resolve(Root, Node, const std::string&, std::vector<Resolved>*, std::string* err, bool*) { return *err = "unused", false; }
}  // namespace gd
}  // namespace kc

namespace {
using namespace kc;
using namespace kc::gd;
int checks = 0;
void check(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
    ++checks;
}
template <class T> T at(const std::vector<uint8_t>& b, size_t o) { T v; std::memcpy(&v, b.data() + o, sizeof v); return v; }
template <class T> void put(std::vector<uint8_t>& b, size_t o, T v) { std::memcpy(b.data() + o, &v, sizeof v); }

void types() {
    auto rec = [](const TType& t) { return reinterpret_cast<uintptr_t>(&t); };
    comp_base.name = "keen::ecs::Component", comp_base.kind = K_STRUCT, comp_base.size = 1;
    auto comp = [](TType& t, const char* brief, uint32_t hash, uint32_t size) {
        t.name = std::string("keen::ecs::") + brief, t.brief = brief, t.hash = hash, t.size = size, t.kind = K_STRUCT;
        by_hash[hash] = &t;
    };
    s64.name = "keen::sint64", s64.kind = K_S64, s64.size = 8;
    time_t_.name = "keen::Time", time_t_.kind = K_STRUCT, time_t_.size = 8, time_t_.fields = {{"value", rec(s64), 0}};
    comp(impact, "Impact", 0xd6086b0d, 24);
    comp(lifetime, "LifeTime", 0xf22c253c, 24);
    lifetime.fields = {{"lifeTime", rec(time_t_), 0}, {"endOfLife", rec(time_t_), 8}};
    comp(dns, "DoNotSave", 0x41e678ea, 1);
    comp(hier, "ImpactHierarchy", 0xcd3947e0, 16);
    tmpl.name = "keen::ecs::TemplateResource", tmpl.kind = K_STRUCT, tmpl.size = 0x10;
    tmpl.fields.push_back({"components", 0, 8});
}

// A stamina impact template as the game ships it: DoNotSave, Impact (program 1704a6f1), ImpactHierarchy (sorted by name;
// ImpactConfiguration left out of the fake). List at 0x40, data from 0x80.
std::vector<uint8_t> stamina_template(const uint8_t program[16], bool with_lifetime = false) {
    std::vector<uint8_t> b(0xd0, 0);
    const uint32_t n = with_lifetime ? 4 : 3;
    put<int32_t>(b, 8, 0x40 - 8);
    put<uint32_t>(b, 12, n);
    auto var = [&](size_t i, uint32_t hash, size_t data, uint32_t size) {
        const size_t e = 0x40 + i * 12;
        put<uint32_t>(b, e, hash);
        put<int32_t>(b, e + 4, static_cast<int32_t>(data - (e + 4)));
        put<uint32_t>(b, e + 8, size);
    };
    var(0, 0x41e678ea, 0x80, 1);
    var(1, 0xd6086b0d, 0x90, 24);
    var(2, 0xcd3947e0, 0xb0, 16);
    if (with_lifetime) var(3, 0xf22c253c, 0xc0, 8);  // (a short fake: only its lifeTime)
    std::memcpy(b.data() + 0x90, program, 16);
    put<uint32_t>(b, 0xb0, 0x12345678u);  // ImpactHierarchy's data, which must not move
    return b;
}

void targets() {
    check(sizeof(impactlife::kStamina) / sizeof(impactlife::kStamina[0]) == 4, "four stamina templates");
    for (const auto& t : impactlife::kStamina) {
        uint8_t g[16];
        check(impactlife::parse_guid(t.guid, g) && std::strstr(t.name, "ApplyStaminaDamage") != nullptr, "each has a GUID and a stamina name");
    }
    uint8_t p[16];
    check(impactlife::parse_guid(impactlife::kProgram, p) && impactlife::fnv(p) == 0x565222b9u, "the program's GUID gives the program id 0x565222b9");
    check(impactlife::kLifeNs == 2000000000ll, "the LifeTime is 2 s");
    // Windows byte order (as the game keeps a GUID): 0c3a7176-... is program id 175368754 (Fuzen777's probe)
    check(impactlife::parse_guid("0c3a7176-9336-47a3-ae98-d9433ac5ffbb", p) && impactlife::fnv(p) == 175368754u && p[0] == 0x76 && p[3] == 0x0c,
          "GUID text -> the game's bytes");
    check(!impactlife::parse_guid("0c3a7176-9336-47a3-ae98-d9433ac5ffb", p) && !impactlife::parse_guid("zz3a7176-9336-47a3-ae98-d9433ac5ffbb", p),
          "a malformed GUID is refused");
}

void patches() {
    uint8_t prog[16], other[16] = {1, 2, 3};
    impactlife::parse_guid(impactlife::kProgram, prog);
    const auto b = stamina_template(prog);
    std::vector<uint8_t> out;
    std::string why;
    check(impactlife::patch(&tmpl, b.data(), b.size(), prog, impactlife::kLifeNs, &out, &why) == impactlife::Verdict::Patched, "patched");
    impactlife::Found f;
    check(impactlife::components_of(&tmpl, out.data(), out.size(), &f, &why) && f.impact && f.lifetime, "the copy has Impact and LifeTime");
    check(at<int64_t>(out, f.life_data) == 2000000000ll, "lifeTime = 2 s in ns");
    for (size_t i = 8; i < 24; ++i) check(out[f.life_data + i] == 0, "endOfLife and the flags stay zero (lifetime_init sets the end)");
    check(f.life_data % 16 == 0 && f.life_data >= b.size() && f.life_data + 24 <= out.size(), "LifeTime's data behind the original bytes");
    check(f.impact_data == 0x90 && std::memcmp(out.data() + 0x90, prog, 16) == 0, "Impact's data stays where it was");
    check(at<uint32_t>(out, 0xb0) == 0x12345678u && std::memcmp(out.data(), b.data(), 8) == 0 &&
              std::memcmp(out.data() + 0x10, b.data() + 0x10, b.size() - 0x10) == 0,
          "every original byte but the list's own field is kept (the new list goes behind them)");
    // sorted by type name: DoNotSave, Impact, ImpactHierarchy, LifeTime
    const size_t l = 8 + at<int32_t>(out, 8);
    check(at<uint32_t>(out, 12) == 4 && at<uint32_t>(out, l) == 0x41e678ea && at<uint32_t>(out, l + 12) == 0xd6086b0d &&
              at<uint32_t>(out, l + 24) == 0xcd3947e0 && at<uint32_t>(out, l + 36) == 0xf22c253c,
          "the component list stays sorted by name");
    // the checks before a patch
    check(impactlife::patch(&tmpl, b.data(), b.size(), other, impactlife::kLifeNs, &out, &why) == impactlife::Verdict::OtherProgram,
          "an Impact running another program: not patched");
    const auto has = stamina_template(prog, true);
    check(impactlife::patch(&tmpl, has.data(), has.size(), prog, impactlife::kLifeNs, &out, &why) == impactlife::Verdict::HasLifeTime,
          "a template that has a LifeTime already (a game update or another mod): left as it is");
    auto none = b;
    put<uint32_t>(none, 0x40 + 12, 0x11111111u);  // the Impact entry is something else
    check(impactlife::patch(&tmpl, none.data(), none.size(), prog, impactlife::kLifeNs, &out, &why) == impactlife::Verdict::NoImpact,
          "no Impact component: not patched");
    check(impactlife::patch(&impact, b.data(), b.size(), prog, impactlife::kLifeNs, &out, &why) == impactlife::Verdict::NotTemplate,
          "not a template type: not patched");
    auto cut = b;
    cut.resize(0x44);
    check(impactlife::patch(&tmpl, cut.data(), cut.size(), prog, impactlife::kLifeNs, &out, &why) == impactlife::Verdict::NotTemplate && !why.empty(),
          "a component list past the bytes: not a template it can read");
}

void setting() {
    check(kab::iw::impact_settings("").stamina_lifetime, "on by default");
    check(!kab::iw::impact_settings(R"({"impacts": {"staminaLifeTime": false}})").stamina_lifetime, "kiln.json switches it off");
}
}  // namespace

int main() {
    try {
        types();
        targets();
        patches();
        setting();
    } catch (const std::exception& e) {
        std::printf("FAIL: %s (after %d checks)\n", e.what(), checks);
        return 1;
    }
    std::printf("impactlife: %d checks passed\n", checks);
    return 0;
}
