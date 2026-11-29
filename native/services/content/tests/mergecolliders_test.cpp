// SPDX-License-Identifier: MIT
// The collider merge of villager combat bodies ("$mergeColliders", gamedata_bootstruct.cpp boot_merge_colliders) on
// hand-made templates shaped as the game's keen::ecs::ColliderResourceComponent: a villager's Interaction and Steering
// shapes stay, the player's Combat and Solid shapes are added beside them, mode by mode. No game.
#include "../gamedata_bootstruct.cpp"
#include <cstdio>
#include <map>
#include <stdexcept>
namespace kc {
const KilnApi* g_api = nullptr;
namespace gd {
TType comp_base, tmpl, crc, entries, entry, shapes, var, flagdata, mask, u32t, u8t, f32, phys, joltlist, jolt, ixlist, data_base, capsule, sphere, box;
std::map<uint32_t, const TType*> by_hash;
const TType* TType::resolved() const { return this; }
const TType* TType::inner() const { return reinterpret_cast<const TType*>(inner_rec); }
const TField* TType::field(const std::string& n) const {
    for (const TField& f : fields) if (f.name == n) return &f;
    return nullptr;
}
const TType* TField::type() const { return reinterpret_cast<const TType*>(type_rec); }
const TType* type_hash(uint32_t h) { auto it = by_hash.find(h); return it == by_hash.end() ? nullptr : it->second; }
const TType* type_named(const std::string& n) {
    for (const TType* t : {&crc, &comp_base, &data_base}) if (t->name == n) return t;
    return nullptr;
}
// the collider mask: a flag set of 4 bytes
bool leaf_of(const TType* t, Field* f) {
    if (t != &mask) return false;
    f->bytes = 4, f->enum_kind = KILN_CONTENT_FLAGS;
    return true;
}
const std::map<std::string, uint32_t> kFlags = {{"Combat", 1}, {"Solid", 2}, {"BlockCamera", 4}, {"Steering", 8}, {"Interaction", 16}};
bool parse_leaf(const Field&, const gjson& v, const uint8_t*, uint8_t* out, bool* reset, std::string* err) {
    uint32_t m = 0;
    for (const auto& n : v) {
        auto it = kFlags.find(n.get<std::string>());
        if (it == kFlags.end()) return *err = "\"" + n.get<std::string>() + "\" is not a ColliderFlag", false;
        m |= it->second;
    }
    std::memcpy(out, &m, 4);
    *reset = false;
    return true;
}
bool resolve(Root, Node, const std::string&, std::vector<Resolved>*, std::string* err, bool*) { return *err = "not used", false; }
}  // namespace gd
}  // namespace kc

namespace {
using namespace kc;
using namespace kc::gd;
int checks = 0;
void check(bool ok, const std::string& why) {
    if (!ok) throw std::runtime_error(why);
    ++checks;
}
template <class T> T at(const std::vector<uint8_t>& b, size_t o) { T v; std::memcpy(&v, b.data() + o, sizeof v); return v; }
template <class T> void put(std::vector<uint8_t>& b, size_t o, T v) { std::memcpy(b.data() + o, &v, sizeof v); }
uintptr_t rec(const TType& t) { return reinterpret_cast<uintptr_t>(&t); }

constexpr uint32_t kCombat = 1, kSolid = 2, kCamera = 4, kSteering = 8, kInteraction = 16;
constexpr uint32_t kCrc = 0x11, kCapsule = 0x21, kSphere = 0x22, kBox = 0x23;

void types() {
    comp_base.name = "keen::ecs::Component", comp_base.kind = K_STRUCT, comp_base.size = 1;
    tmpl.name = "keen::ecs::TemplateResource", tmpl.kind = K_STRUCT, tmpl.size = 0x10, tmpl.fields = {{"components", 0, 8}};
    u32t.name = "uint32", u32t.kind = K_U32, u32t.size = 4;
    u8t.name = "uint8", u8t.kind = K_U8, u8t.size = 1;
    f32.name = "float", f32.kind = K_F32, f32.size = 4;
    mask.name = "keen::ecs::ColliderMask", mask.kind = K_BM8 + 1, mask.size = 4;
    flagdata.name = "keen::ecs::ColliderFlagData", flagdata.kind = K_STRUCT, flagdata.size = 8, flagdata.fields = {{"isA", rec(mask), 0}, {"checkAgainst", rec(mask), 4}};
    phys.name = "keen::ecs::ColliderPhysicsSetup", phys.kind = K_STRUCT, phys.size = 24, phys.fields = {{"physicsMode", rec(u32t), 0}, {"gravityFactor", rec(f32), 20}};
    var.name = "keen::BlobVariant<keen::ecs::ColliderData>", var.kind = K_BLOBVAR, var.size = 12;
    shapes.name = "keen::ecs::ColliderDataArray", shapes.kind = K_BLOBARRAY, shapes.size = 8, shapes.inner_rec = rec(var);
    ixlist.name = "keen::BlobArray<keen::uint8>", ixlist.kind = K_BLOBARRAY, ixlist.size = 8, ixlist.inner_rec = rec(u8t);
    jolt.name = "keen::ecs::JoltObjectSetup", jolt.kind = K_STRUCT, jolt.size = 20,
    jolt.fields = {{"flags", rec(flagdata), 0}, {"hash", rec(u32t), 8}, {"shapeIndexList", rec(ixlist), 12}};
    joltlist.name = "keen::BlobArray<keen::ecs::JoltObjectSetup>", joltlist.kind = K_BLOBARRAY, joltlist.size = 8, joltlist.inner_rec = rec(jolt);
    entry.name = "keen::ecs::ColliderResourceData", entry.kind = K_STRUCT, entry.size = 56,
    entry.fields = {{"dataArray", rec(shapes), 0}, {"combinedFlags", rec(flagdata), 8}, {"resolveMask", rec(u32t), 16}, {"physicsSetup", rec(phys), 20},
                    {"attachmentSlot", rec(u32t), 44}, {"joltObjects", rec(joltlist), 48}};
    entries.name = "keen::BlobArray<keen::ecs::ColliderResourceData>", entries.kind = K_BLOBARRAY, entries.size = 8, entries.inner_rec = rec(entry);
    crc.name = "keen::ecs::ColliderResourceComponent", crc.brief = "ColliderResourceComponent", crc.hash = kCrc, crc.kind = K_STRUCT, crc.size = 8,
    crc.fields = {{"colliders", rec(entries), 0}}, crc.inner_rec = rec(comp_base);
    by_hash[kCrc] = &crc;
    data_base.name = "keen::ecs::ColliderData", data_base.kind = K_STRUCT, data_base.size = 80, data_base.fields = {{"flags", rec(flagdata), 0}, {"stickyness", rec(f32), 60}};
    auto shape = [&](TType& t, const char* name, uint32_t hash, uint32_t size) {
        t.name = name, t.hash = hash, t.kind = K_STRUCT, t.size = size;
        t.fields = data_base.fields;  // the base chain's fields first, as the game's reflection lists them
        t.fields.push_back({"radius", rec(f32), 80});
        by_hash[hash] = &t;
    };
    shape(capsule, "keen::ecs::CapsuleColliderData", kCapsule, 92);
    shape(sphere, "keen::ecs::SphereColliderData", kSphere, 84);
    shape(box, "keen::ecs::BoxColliderData", kBox, 92);
}

// A template's bytes, built front to back: the components list (one ColliderResourceComponent), its entries, their
// shape headers and data, their Jolt objects and index lists. Every offset is self-relative, as the game's.
struct Shape { uint32_t hash, size, is_a; float radius; };
struct Jolt { uint32_t is_a, hash; std::vector<uint8_t> ix; };
struct Mode { uint32_t slot, physics; std::vector<Shape> shapes; std::vector<Jolt> jolts; };
struct Built { std::vector<uint8_t> b; size_t entries = 0; };
size_t a16(size_t n) { return (n + 15) & ~size_t(15); }
size_t grow_to(std::vector<uint8_t>& b, size_t n) { const size_t at = a16(b.size()); b.resize(at + n, 0); return at; }
void list(std::vector<uint8_t>& b, size_t field, size_t data, uint32_t count) {
    put<int32_t>(b, field, count ? static_cast<int32_t>(data - field) : 0);
    put<uint32_t>(b, field + 4, count);
}
Built build(const std::vector<Mode>& modes) {
    Built r;
    auto& b = r.b;
    b.resize(0x20, 0);
    const size_t comps = grow_to(b, 12);
    list(b, 8, comps, 1);
    const size_t crc_data = grow_to(b, 8);
    put<uint32_t>(b, comps, kCrc);
    put<int32_t>(b, comps + 4, static_cast<int32_t>(crc_data - (comps + 4)));
    put<uint32_t>(b, comps + 8, 8);
    r.entries = grow_to(b, modes.size() * 56);
    list(b, crc_data, r.entries, static_cast<uint32_t>(modes.size()));
    for (size_t i = 0; i < modes.size(); ++i) {
        const size_t E = r.entries + i * 56;
        const Mode& m = modes[i];
        put<uint32_t>(b, E + 44, m.slot);
        put<uint32_t>(b, E + 20, m.physics);
        put<float>(b, E + 40, 2.0f + static_cast<float>(m.physics));  // gravityFactor
        uint32_t all = 0;
        if (!m.shapes.empty()) {
            const size_t hs = grow_to(b, m.shapes.size() * 12);
            list(b, E + 0, hs, static_cast<uint32_t>(m.shapes.size()));
            for (size_t k = 0; k < m.shapes.size(); ++k) {
                const size_t d = grow_to(b, m.shapes[k].size);
                put<uint32_t>(b, d, m.shapes[k].is_a);
                put<float>(b, d + 80, m.shapes[k].radius);
                put<uint32_t>(b, hs + k * 12, m.shapes[k].hash);
                put<int32_t>(b, hs + k * 12 + 4, static_cast<int32_t>(d - (hs + k * 12 + 4)));
                put<uint32_t>(b, hs + k * 12 + 8, m.shapes[k].size);
                all |= m.shapes[k].is_a;
            }
        }
        put<uint32_t>(b, E + 8, all);
        if (!m.jolts.empty()) {
            const size_t js = grow_to(b, m.jolts.size() * 20);
            list(b, E + 48, js, static_cast<uint32_t>(m.jolts.size()));
            for (size_t j = 0; j < m.jolts.size(); ++j) {
                put<uint32_t>(b, js + j * 20, m.jolts[j].is_a);
                put<uint32_t>(b, js + j * 20 + 8, m.jolts[j].hash);
                const size_t ix = grow_to(b, m.jolts[j].ix.size());
                std::memcpy(b.data() + ix, m.jolts[j].ix.data(), m.jolts[j].ix.size());
                list(b, js + j * 20 + 12, ix, static_cast<uint32_t>(m.jolts[j].ix.size()));
            }
        }
    }
    return r;
}

// What one entry holds now, read through its offsets.
struct Seen {
    std::vector<Shape> shapes;
    std::vector<Jolt> jolts;
    uint32_t combined = 0, slot = 0, physics = 0;
};
size_t follow(const std::vector<uint8_t>& b, size_t field, uint32_t* count) {
    *count = at<uint32_t>(b, field + 4);
    return static_cast<size_t>(static_cast<int64_t>(field) + at<int32_t>(b, field));
}
Seen seen(const std::vector<uint8_t>& b, size_t entries, size_t i) {
    Seen s;
    const size_t E = entries + i * 56;
    s.combined = at<uint32_t>(b, E + 8), s.slot = at<uint32_t>(b, E + 44), s.physics = at<uint32_t>(b, E + 20);
    uint32_t n = 0;
    const size_t hs = follow(b, E, &n);
    for (uint32_t k = 0; k < n; ++k) {
        const size_t h = hs + k * 12;
        const size_t d = static_cast<size_t>(static_cast<int64_t>(h) + 4 + at<int32_t>(b, h + 4));
        check(d + at<uint32_t>(b, h + 8) <= b.size(), "a shape's data lies inside the copy");
        s.shapes.push_back({at<uint32_t>(b, h), at<uint32_t>(b, h + 8), at<uint32_t>(b, d), at<float>(b, d + 80)});
    }
    const size_t js = follow(b, E + 48, &n);
    for (uint32_t j = 0; j < n; ++j) {
        Jolt jo{at<uint32_t>(b, js + j * 20), at<uint32_t>(b, js + j * 20 + 8), {}};
        uint32_t c = 0;
        const size_t ix = follow(b, js + j * 20 + 12, &c);
        for (uint32_t q = 0; q < c; ++q) jo.ix.push_back(b[ix + q]);
        s.jolts.push_back(jo);
    }
    return s;
}

// a villager (Gunther's shape): mode 0 Interaction box + Steering sphere; mode 1 empty; mode 2 an Interaction box on another bone
std::vector<Mode> villager() {
    return {{0, 1, {{kBox, 92, kInteraction, 0.5f}, {kSphere, 84, kSteering, 0.6f}}, {{kInteraction, 101, {0}}, {kSteering, 102, {1}}}},
            {0, 0, {}, {}},
            {5, 1, {{kBox, 92, kInteraction, 0.5f}}, {{kInteraction, 103, {0}}}}};
}
// the player (1_Player's shape): mode 0 Combat + Solid/BlockCamera capsules + Steering; mode 1 Steering + Combat spheres; mode 2
// a Combat capsule on the pelvis
std::vector<Mode> player() {
    return {{0, 1, {{kCapsule, 92, kCombat, 0.3f}, {kCapsule, 92, kSolid | kCamera, 0.35f}, {kSphere, 84, kSteering, 0.4f}},
             {{kCombat, 201, {0}}, {kSolid | kCamera, 202, {1}}, {kSteering, 203, {2}}}},
            {0, 1, {{kSphere, 84, kSteering, 0.4f}, {kSphere, 84, kCombat, 0.45f}}, {{kSteering, 204, {0}}, {kCombat, 205, {1}}}},
            {7, 1, {{kCapsule, 92, kCombat, 0.25f}}, {{kCombat, 206, {0}}}}};
}

void merge() {
    Built dst = build(villager());
    const Built src = build(player());
    MergeSource m{"1_Player", src.b.data(), src.b.size(), "", {"Combat", "Solid", "BlockCamera"}};
    size_t added = 0, skipped = 0;
    std::string err;
    const size_t was = dst.b.size();
    const std::vector<uint8_t> mode2_before(dst.b.begin() + static_cast<long>(dst.entries + 112), dst.b.begin() + static_cast<long>(dst.entries + 168));
    check(boot_merge_colliders(&tmpl, m, &dst.b, &added, &err, 64u << 20, &skipped), "the merge: " + err);
    check(added == 3 && skipped == 1, "three shapes added, one mode on another bone left alone");
    check(dst.b.size() > was, "the copy grew (nothing moved in place)");
    Seen s0 = seen(dst.b, dst.entries, 0);
    check(s0.shapes.size() == 4, "mode 0: his two shapes and the player's Combat and Solid ones");
    check(s0.shapes[0].hash == kBox && s0.shapes[0].is_a == kInteraction && s0.shapes[1].hash == kSphere && s0.shapes[1].is_a == kSteering,
          "his Interaction and Steering shapes stay first, as they were");
    check(s0.shapes[2].hash == kCapsule && s0.shapes[2].is_a == kCombat && s0.shapes[2].radius == 0.3f &&
              s0.shapes[3].is_a == (kSolid | kCamera) && s0.shapes[3].radius == 0.35f,
          "the player's Combat and Solid shapes, their data copied whole");
    check(s0.jolts.size() == 4 && s0.jolts[0].ix == std::vector<uint8_t>({0}) && s0.jolts[1].ix == std::vector<uint8_t>({1}) &&
              s0.jolts[2].hash == 201 && s0.jolts[2].ix == std::vector<uint8_t>({2}) && s0.jolts[3].hash == 202 && s0.jolts[3].ix == std::vector<uint8_t>({3}),
          "his Jolt objects stay, the player's Combat and Solid ones follow, their shape indices re-numbered; not the Steering one");
    check(s0.combined == (kInteraction | kSteering | kCombat | kSolid | kCamera), "the combined flags take the new shapes'");
    Seen s1 = seen(dst.b, dst.entries, 1);
    check(s1.shapes.size() == 1 && s1.shapes[0].is_a == kCombat && s1.shapes[0].radius == 0.45f, "mode 1 (empty before): the player's Combat sphere only");
    check(s1.jolts.size() == 1 && s1.jolts[0].hash == 205 && s1.jolts[0].ix == std::vector<uint8_t>({0}), "with its Jolt object, index 0");
    check(s1.physics == 1 && s1.slot == 0 && at<float>(dst.b, dst.entries + 56 + 40) == 3.0f, "an empty mode takes the player's physics setup");
    const std::vector<uint8_t> mode2_after(dst.b.begin() + static_cast<long>(dst.entries + 112), dst.b.begin() + static_cast<long>(dst.entries + 168));
    check(mode2_after == mode2_before, "mode 2 (his shape on another bone than the player's) is not touched");
    // the merge made again adds nothing: the shapes are there, byte for byte
    const size_t size1 = dst.b.size();
    check(boot_merge_colliders(&tmpl, m, &dst.b, &added, &err, 64u << 20, &skipped) && added == 0, "made twice, the merge adds nothing: " + err);
    check(seen(dst.b, dst.entries, 0).shapes.size() == 4 && seen(dst.b, dst.entries, 1).shapes.size() == 1, "still four and one shapes");
    check(dst.b.size() == size1, "and the copy does not grow");
}

void refusals() {
    Built dst = build(villager());
    const Built src = build(player());
    size_t added = 0;
    std::string err;
    const std::vector<uint8_t> before = dst.b;
    MergeSource none{"1_Player", nullptr, 0, "", {"Combat"}};
    check(!boot_merge_colliders(&tmpl, none, &dst.b, &added, &err) && err.find("MissingResource") != std::string::npos, "no source template");
    MergeSource bad{"1_Player", src.b.data(), src.b.size(), "", {"Hitbox"}};
    check(!boot_merge_colliders(&tmpl, bad, &dst.b, &added, &err) && err.find("Hitbox") != std::string::npos, "an unknown collider flag");
    // a source with no ColliderResourceComponent
    std::vector<uint8_t> empty(0x20, 0);
    MergeSource bare{"Bare", empty.data(), empty.size(), "", {"Combat"}};
    check(!boot_merge_colliders(&tmpl, bare, &dst.b, &added, &err) && err.find("has no ColliderResourceComponent") != std::string::npos,
          "a source without colliders");
    // a size cap the merge would pass
    MergeSource m{"1_Player", src.b.data(), src.b.size(), "", {"Combat"}};
    check(!boot_merge_colliders(&tmpl, m, &dst.b, &added, &err, dst.b.size() + 8) && err.find("size cap") != std::string::npos, "over the cap");
    check(dst.b == before, "a refused merge leaves the bytes as they were");
    // a layout the reflection does not name: refused, never guessed
    entry.fields.erase(entry.fields.begin() + 5);
    check(!boot_merge_colliders(&tmpl, m, &dst.b, &added, &err) && err.find("joltObjects") != std::string::npos, "no joltObjects member");
    entry.fields.push_back({"joltObjects", rec(joltlist), 48});
}
}  // namespace

int main() {
    try {
        types();
        merge();
        refusals();
    } catch (const std::exception& e) {
        std::printf("mergecolliders-test: FAIL %s (after %d checks)\n", e.what(), checks);
        return 1;
    }
    std::printf("mergecolliders-test: %d checks passed\n", checks);
}
