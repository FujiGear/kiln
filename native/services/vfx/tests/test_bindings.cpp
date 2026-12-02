// SPDX-License-Identifier: MIT
// The particle modules' binding layouts (cook/bindings.cpp, cook/bindings.json): the game's lists decoded from each build's
// vfx/vfx.gpc (tests/fixtures), the committed data checked against them, the layout each build gets at boot, the late check, and a
// layout that moves a slot (made up here: no game build has one yet), for which the modules are rebuilt. No game, no GPU.
//   tests/bindings_test.sh
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

#include "../cook/vfxcook.h"

namespace fs = std::filesystem;
using namespace kvb;

static int g_checks = 0;
static void require(bool ok, const std::string& what) {
    ++g_checks;
    if (!ok) throw std::runtime_error("bindings: " + what);
}

static Bytes slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return Bytes(std::istreambuf_iterator<char>(f), {});
}

static std::vector<GpcBinding> list_of(const Bytes& gpc) {
    std::vector<GpcBinding> l;
    require(read_gpc_bindings(gpc.data(), gpc.size(), &l), "the fixture's list reads");
    return l;
}

static bool same(const GpcBinding& a, const GpcBinding& b) { return a.name == b.name && a.type == b.type && a.stride == b.stride; }

// The set-1 bindings a module decorates, sorted.
static std::vector<uint32_t> set1(const uint8_t* p, size_t n) {
    std::vector<uint32_t> v;
    for (const auto& [set, binding] : module_bindings(p, n))
        if (set == 1) v.push_back(binding);
    std::sort(v.begin(), v.end());
    return v;
}

int main(int argc, char** argv) {
    require(argc == 3, "usage: test_bindings FIXTURES REPO");
    const fs::path fixtures = argv[1], repo = argv[2];
    const Bytes now = slurp(fixtures / "vfx-f4783aed.gpc"), before = slurp(fixtures / "vfx-e69e178e.gpc");
    require(now.size() == 7656 && before.size() == 7656, "both fixtures are there");

    // 1. The lists. 27054636 / 27063612: 84 bindings; 26430625: 83, the same without g_cellData at 81.
    const std::vector<GpcBinding> ln = list_of(now), lb = list_of(before);
    require(ln.size() == 84 && binding_hash(ln) == 0xf4783aedu, "27063612's list: 84 bindings, hash f4783aed (the 32.10 log's)");
    require(lb.size() == 83 && binding_hash(lb) == 0xe69e178eu, "26430625's list: 83 bindings, hash e69e178e (what the modules were built against)");
    for (size_t i = 0; i < 81; ++i) require(same(ln[i], lb[i]), "binding " + std::to_string(i) + " is the same on both");
    require(ln[81].name == "g_cellData" && ln[81].type == 9 && ln[81].stride == 16, "the update added g_cellData (StructuredBuffer, 16) at 81");
    require(ln[82].name == "g_breadcrumbsStartedMarkers" && lb[81].name == ln[82].name, "the started breadcrumbs moved from 81 to 82");
    require(ln[83].name == "g_breadcrumbsFinishedMarkers" && lb[82].name == ln[83].name, "the finished breadcrumbs moved from 82 to 83");
    require(ln[0].name == "g_update" && ln[0].type == 7 && ln[0].stride == 1392, "g_update is the 1392-byte uniform buffer at 0");
    {
        uint32_t h = 0, n = 0;
        require(binding_hash_of_gpc(now.data(), now.size(), &h, &n) && h == 0xf4783aedu && n == 84, "binding_hash_of_gpc agrees");
        // a cut resource is refused, or (cut after everything the list needs) read whole; never read past its end (ASan watches the
        // exact-size copies, every length)
        size_t refused = 0;
        for (size_t cut = 0; cut < now.size(); ++cut) {
            const Bytes part(now.begin(), now.begin() + static_cast<std::ptrdiff_t>(cut));
            std::vector<GpcBinding> l;
            if (!read_gpc_bindings(part.data(), part.size(), &l)) {
                ++refused;
                continue;
            }
            require(l.size() == ln.size() && std::equal(l.begin(), l.end(), ln.begin(), same), "a gpc cut at " + std::to_string(cut) + " reads whole or not at all");
        }
        require(refused > now.size() / 2, "most cuts are refused");
        Bytes wild = now;
        const int32_t far = 0x7fffff00;
        std::memcpy(wild.data() + 0x28, &far, 4);
        std::vector<GpcBinding> l;
        require(!read_gpc_bindings(wild.data(), wild.size(), &l), "an offset out of the resource is refused");
    }

    // 2. The committed data, against those lists.
    const BindingLayouts& all = binding_layouts();
    require(binding_layouts_error().empty(), "cook/bindings.json parses: " + binding_layouts_error());
    require(all.made_for == 0xe69e178eu && all.slots.size() == 13 && all.layouts.size() == 2, "made for e69e178e, 13 slots, 2 layouts");
    for (const BindingLayout& L : all.layouts) {
        char name[32];
        std::snprintf(name, sizeof name, "vfx-%08x.gpc", L.hash);
        const std::vector<GpcBinding> l = list_of(slurp(fixtures / name));
        require(binding_hash(l) == L.hash && l.size() == L.count, std::string(name) + ": the hash and count bindings.json says");
        for (const BindingSlot& s : all.slots) {
            const uint32_t at = L.bindings.at(s.name);
            require(at < l.size() && l[at].name == s.name && l[at].type == s.type && l[at].stride == s.stride,
                    std::string(name) + ": " + s.name + " is at " + std::to_string(at) + " with its type and stride");
        }
    }
    // every committed module binds set 1 only at slots, as numbered on the layout it was built against
    {
        std::set<uint32_t> slots;
        for (const auto& [n, at] : all.find(all.made_for)->bindings) slots.insert(at);
        for (Module m : {Module::Emitter, Module::Sprite, Module::Light}) {
            const ModuleInfo& i = starter_module(m);
            for (uint32_t b : set1(i.data, i.size)) require(slots.count(b), std::string(i.name) + " binds set 1 binding " + std::to_string(b) + ", a slot");
            require(!set1(i.data, i.size).empty(), std::string(i.name) + " has set-1 bindings");
        }
        const ModuleInfo& h = linkable_sprite();
        for (uint32_t b : set1(h.data, h.size)) require(slots.count(b), "kiln_sprite_hooked binds only slots");
    }

    // 3. Which layout a build gets at boot: its row, else the newest.
    {
        bool listed = false;
        const BindingLayout* p = all.for_build("5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77", &listed);
        require(p && p->hash == 0xe69e178eu && listed, "26430625 gets e69e178e");
        p = all.for_build("9DC2F50DBC4E1734E75BDFC1F76CBA141E5013529FA2B6B3F1AF04398470253C", &listed);
        require(p && p->hash == 0xf4783aedu && listed, "27054636 gets f4783aed (the sha256 in any case)");
        p = all.for_build("20f1d447dffba3f027295ce8923296305b3ca7cd3db7e582c6030b958c306e9d", &listed);
        require(p && p->hash == 0xf4783aedu && listed, "27063612 gets f4783aed");
        p = all.for_build(std::string(64, 'a'), &listed);
        require(p && p->hash == 0xf4783aedu && !listed, "a build not listed gets the newest layout");
        p = all.for_build("", &listed);
        require(p && p->hash == 0xf4783aedu && !listed, "an unknown exe too");
    }
    // ...and the modules for both real layouts are the committed ones, untouched
    for (const BindingLayout& L : all.layouts) {
        ModuleSet set;
        std::string why;
        require(module_set_for(all, L, &set, &why) && why.empty(), "a module set for each layout: " + why);
        require(set.layout == L.hash && set.moves.empty(), "no slot moves on a real layout");
        for (Module m : {Module::Emitter, Module::Sprite, Module::Light})
            require(set.starter(m).data == starter_module(m).data && set.starter(m).hash == starter_module(m).hash, "the committed module itself");
        Bytes linked(linkable_sprite().data, linkable_sprite().data + linkable_sprite().size);
        const Bytes copy = linked;
        require(set.apply(&linked, &why) && linked == copy, "a linked sprite is served as linked");
    }

    // 4. The late check: the game's list against the layout the modules were built for.
    {
        BindingCheck c = check_bindings(all, all.made_for, now.data(), now.size());
        require(c.found && c.ok && c.hash == 0xf4783aedu && c.count == 84 && c.layout && c.layout->hash == 0xf4783aedu,
                "27063612's list passes with the committed modules (32.10 refused it)");
        c = check_bindings(all, 0xf4783aedu, before.data(), before.size());
        require(c.ok && c.layout && c.layout->hash == 0xe69e178eu, "26430625's list passes with modules built for f4783aed (same slots)");
        c = check_bindings(all, 0, now.data(), now.size());
        require(c.ok, "0: the committed modules");
        // an unknown list keeps the refusal: g_update's stride changed
        Bytes odd = now;
        std::vector<GpcBinding> l = list_of(odd);
        l[0].stride = 1408;
        uint32_t h = binding_hash(l);
        // g_update's record in the fixture (GpcResource +0x28 -> the layouts, +0x0c -> the bindings; a record's stride at +0x10)
        auto at = [&](size_t field, uint32_t* n) {
            int32_t rel;
            std::memcpy(&rel, odd.data() + field, 4);
            std::memcpy(n, odd.data() + field + 4, 4);
            return field + static_cast<size_t>(static_cast<int64_t>(rel));
        };
        bool patched = false;
        uint32_t nl = 0;
        const size_t layouts = at(0x28, &nl);
        for (uint32_t i = 0; i < nl && !patched; ++i) {
            uint32_t len = 0, nb = 0;
            const size_t name = at(layouts + size_t{i} * 28, &len);
            if (std::string(reinterpret_cast<const char*>(odd.data() + name), len) != "VfxUpdateDescriptorSetLayout") continue;
            const size_t rec = at(layouts + size_t{i} * 28 + 0x0c, &nb);
            const uint32_t stride = 1408;
            std::memcpy(odd.data() + rec + 0x10, &stride, 4);
            patched = true;
        }
        c = check_bindings(all, all.made_for, odd.data(), odd.size());
        require(patched && c.found && !c.ok && !c.layout && c.hash == h, "an unknown list is refused");
        require(c.why.find("e69e178e") != std::string::npos && c.why.find("f4783aed") != std::string::npos, "the refusal names the layouts Kiln knows: " + c.why);
        c = check_bindings(all, all.made_for, now.data(), 0x30);
        require(!c.found && !c.ok && !c.why.empty(), "no list, no particles");
        BindingLayouts none;
        c = check_bindings(none, 0, now.data(), now.size());
        require(c.found && !c.ok, "without Kiln's list nothing passes");
    }

    // 5. A layout that moves slots (made up: one binding more at 5 shifts 9..42 by one). Its modules are rebuilt for it.
    {
        std::vector<GpcBinding> moved = ln;
        moved.insert(moved.begin() + 5, GpcBinding{"g_somethingNew", 9, 4});
        const uint32_t mh = binding_hash(moved);
        std::ifstream jf(repo / "native/services/vfx/cook/bindings.json", std::ios::binary);
        ojson doc = ojson::parse(std::string(std::istreambuf_iterator<char>(jf), {}));
        ojson L = ojson::object();
        char hx[16];
        std::snprintf(hx, sizeof hx, "%08x", mh);
        L["hash"] = hx;
        L["count"] = moved.size();
        L["seen"] = "made up";
        L["bindings"] = ojson::object();
        for (size_t i = 0; i < moved.size(); ++i)
            if (doc["slots"].contains(moved[i].name)) L["bindings"][moved[i].name] = i;
        doc["layouts"].push_back(L);
        doc["builds"].push_back({{"exe", std::string(64, 'b')}, {"steamBuild", 1}, {"layout", hx}});
        BindingLayouts with;
        std::string why;
        require(parse_binding_layouts(doc.dump(), &with, &why), "the made-up layout parses: " + why);
        const BindingLayout* ml = with.for_build(std::string(64, 'b'));
        require(ml && ml->hash == mh, "its build gets it");
        ModuleSet set;
        require(module_set_for(with, *ml, &set, &why), "a module set for it: " + why);
        const std::map<uint32_t, uint32_t> want = {{9, 10}, {10, 11}, {13, 14}, {17, 18}, {39, 40}, {40, 41}, {41, 42}, {42, 43}};
        require(set.moves == want, "the slots at 9..42 move by one; 0..4 stay");
        for (Module m : {Module::Emitter, Module::Sprite, Module::Light}) {
            const ModuleInfo a = starter_module(m), b = set.starter(m);
            require(b.size == a.size && !(b.hash == a.hash) && check_module(b.data, b.size).empty(), std::string(a.name) + ": rebuilt, same shape");
            std::vector<uint32_t> expect;
            for (uint32_t x : set1(a.data, a.size)) expect.push_back(want.count(x) ? want.at(x) : x);
            std::sort(expect.begin(), expect.end());
            require(set1(b.data, b.size) == expect, std::string(a.name) + ": each set-1 binding moved to its slot's number");
            // nothing but the binding numbers differs
            size_t diff = 0;
            for (size_t i = 0; i < a.size; ++i) diff += a.data[i] != b.data[i];
            require(diff > 0 && diff <= 4 * 13, std::string(a.name) + ": only binding words change");
        }
        // a mod's hooks linked into Kiln's sprite get the same moves
        const Bytes swirl = slurp(repo / "mods/samples/ShaderSample/shaders/build/swirl.spv");
        Bytes linked;
        require(link_hook_module(swirl.data(), swirl.size(), &linked, nullptr).empty(), "the sample's hooks link");
        const std::vector<uint32_t> before_move = set1(linked.data(), linked.size());
        require(set.apply(&linked, &why) && check_module(linked.data(), linked.size()).empty(), "the linked module moves: " + why);
        std::vector<uint32_t> expect;
        for (uint32_t x : before_move) expect.push_back(want.count(x) ? want.at(x) : x);
        std::sort(expect.begin(), expect.end());
        require(set1(linked.data(), linked.size()) == expect, "the linked module's bindings moved");
        // the late check: the moved list passes only with modules built for it
        BindingCheck c = check_binding_list(with, mh, moved);
        require(c.ok && c.layout == ml, "the moved list passes with modules built for it");
        c = check_binding_list(with, with.made_for, moved);
        require(!c.ok && c.layout == ml && c.why.find("built") != std::string::npos, "and not with the committed ones: " + c.why);
        c = check_binding_list(with, mh, ln);
        require(!c.ok && c.layout && c.layout->hash == 0xf4783aedu, "nor modules built for it on f4783aed");
        // a list whose hash is listed but whose slot isn't where the data says is refused (the data is checked, not trusted)
        BindingLayouts lying = with;
        for (BindingLayout& x : lying.layouts)
            if (x.hash == 0xf4783aedu) x.bindings["g_emitterStates"] = 14;
        c = check_binding_list(lying, 0xf4783aedu, ln);
        require(!c.ok && c.why.find("g_emitterStates") != std::string::npos, "a slot not where Kiln's list says is refused: " + c.why);

        // the cook serves the rebuilt modules and its VFX name them
        ModInput mod;
        mod.id = "bindings-test";
        mod.dir = (fs::temp_directory_path()).string();
        mod.documents.emplace_back("test", R"({"format":1,"vfx":{"spark":{"particles":[{"burst":4}]},"glow":{"light":{"radius":3}}}})");
        CookOptions plain, moved_opt;
        moved_opt.modules = &set;
        const CookResult r0 = cook_mods({mod}, plain), r1 = cook_mods({mod}, moved_opt);
        require(r0.errors.empty() && r1.errors.empty() && r0.blocks.size() == 2 && r1.blocks.size() == 2, "both cook");
        auto has = [](const CookResult& r, const ContentHash& h) {
            return std::any_of(r.blobs.begin(), r.blobs.end(), [&](const ServedBlob& b) { return b.hash == h; });
        };
        for (Module m : {Module::Emitter, Module::Sprite, Module::Light}) {
            require(has(r0, starter_module(m).hash) && !has(r0, set.starter(m).hash), "the plain cook serves the committed modules");
            require(has(r1, set.starter(m).hash) && !has(r1, starter_module(m).hash), "the moved cook serves only the rebuilt ones");
        }
        auto names = [](const CookResult& r, const ContentHash& h) {
            for (const ServedResource& s : r.resources)
                if (s.type == kTypeVfx)
                    for (size_t o = 0; o + sizeof h <= s.data.size(); o += 4)
                        if (std::memcmp(s.data.data() + o, &h, sizeof h) == 0) return true;
            return false;
        };
        require(names(r1, set.starter(Module::Sprite).hash) && !names(r1, starter_module(Module::Sprite).hash), "its VFX name the rebuilt sprite");
        require(names(r0, starter_module(Module::Sprite).hash), "the plain VFX name the committed sprite");
        // and a set for a real layout cooks byte for byte as before
        ModuleSet same_set;
        require(module_set_for(all, all.layouts.back(), &same_set, &why), "f4783aed's set");
        CookOptions real;
        real.modules = &same_set;
        const CookResult r2 = cook_mods({mod}, real);
        require(r2.resources.size() == r0.resources.size() && r2.blobs.size() == r0.blobs.size(), "f4783aed cooks as the committed modules");
        for (size_t i = 0; i < r0.resources.size(); ++i) require(r2.resources[i].data == r0.resources[i].data, "the same bytes");
    }

    // 6. Refusals of the data and of a module that binds a binding no slot names.
    {
        std::string why;
        Bytes m(starter_module(Module::Sprite).data, starter_module(Module::Sprite).data + starter_module(Module::Sprite).size);
        require(!move_bindings(&m, {{13, 14}}, {0, 1, 2, 3, 4, 9, 10, 17, 39, 40, 41, 42}, &why) && why.find("13") != std::string::npos,
                "a module binding a set-1 binding that is no slot is refused: " + why);
        BindingLayouts out;
        for (const std::string& bad : std::vector<std::string>{
                 R"({"format": 2})",
                 R"({"format": 1, "madeFor": "e69e178e", "slots": {}, "layouts": []})",
                 R"({"format": 1, "madeFor": "e69e178e", "slots": {"a": {"type": 7, "stride": 4}}, "layouts": [{"hash": "e69e178e", "count": 1, "bindings": {}}]})",
                 R"({"format": 1, "madeFor": "e69e178e", "slots": {"a": {"type": 7, "stride": 4}}, "layouts": [{"hash": "e69e178e", "count": 1, "bindings": {"a": 1}}]})",
                 R"({"format": 1, "madeFor": "e69e178e", "slots": {"a": {"type": 7, "stride": 4}, "b": {"type": 7, "stride": 4}}, "layouts": [{"hash": "e69e178e", "count": 2, "bindings": {"a": 0, "b": 0}}]})",
                 R"({"format": 1, "madeFor": "00000001", "slots": {"a": {"type": 7, "stride": 4}}, "layouts": [{"hash": "e69e178e", "count": 1, "bindings": {"a": 0}}]})",
                 R"({"format": 1, "madeFor": "e69e178e", "slots": {"a": {"type": 7, "stride": 4}}, "layouts": [{"hash": "e69e178e", "count": 1, "bindings": {"a": 0}}], "builds": [{"exe": "x", "layout": "e69e178e"}]})",
                 R"({"format": 1, "madeFor": "e69e178e", "slots": {"a": {"type": 7, "stride": 4}}, "layouts": [{"hash": "e69e178e", "count": 1, "bindings": {"a": 0}}], "builds": [{"exe": ")" + std::string(64, 'c') + R"(", "layout": "12345678"}]})",
                 R"({"format": 1, "madeFor": "e69e178e", "slots": {"a": {"type": 7, "stride": 4}}, "layouts": [{"hash": "e69e178e", "count": 1, "bindings": {"a": 0}}, {"hash": "e69e178e", "count": 1, "bindings": {"a": 0}}]})",
                 "not json"}) {
            require(!parse_binding_layouts(bad, &out, &why) && !why.empty() && out.layouts.empty(), "refused: " + bad);
        }
    }
    std::printf("bindings: %d checks passed\n", g_checks);
    return 0;
}
