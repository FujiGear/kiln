// SPDX-License-Identifier: MIT
// Host test (the Gate, lane G4; DESIGN 3.2): a data pack of a mod built for the Gate is that mod's registry edits
// (pack_lowering.h). The lowering of each section and value form (what becomes a raw path, a typed field, a list edit, and what
// stays a data pack rule with its reason), the IR it gives read back by the registry's own reader against the generated schema
// (no edit refused), the rest of the document byte for byte what the old path applies, and the edits composed with the stage's
// rules: the mod's rows are generation-1 Registry rows of the mod, on the Kiln field a member maps one to one (the raw cover) or
// on the member's own raw chain, stacking on the value beneath (an older mod's pack), whatever the load order.
#include <cstdio>
#include <string>

#include "../pack_lowering.h"
#include "../registry/compose.h"
#include "../registry/schema_ir.h"

using namespace kc;
using ojson = nlohmann::ordered_json;
using json = nlohmann::json;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, what)                                              \
    do {                                                               \
        if (cond) ++g_pass;                                            \
        else {                                                         \
            ++g_fail;                                                  \
            std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, what);  \
        }                                                              \
    } while (0)

static packlow::Lowered low(const char* text, const std::string& mod = "gatemod") {
    return packlow::lower(ojson::parse(text), mod, "1.0.0", "content/" + mod + ".json");
}
static const json& edit(const packlow::Lowered& L, size_t i) {
    static const json none;
    return L.ir.is_object() && i < L.ir["edits"].size() ? L.ir["edits"][i] : none;
}
static bool kept_has(const packlow::Lowered& L, const std::string& part) {
    for (const std::string& k : L.kept)
        if (k.find(part) != std::string::npos) return true;
    return false;
}
// the IR as the registry reads it (the generated schema): every edit taken
static size_t accepted(const packlow::Lowered& L, std::string* first_refusal = nullptr) {
    if (L.ir.is_null()) return 0;
    static const registry::Schema schema = registry::generated_schema();
    registry::Batch b;
    std::vector<registry::Refusal> refused;
    std::string err;
    if (!registry::parse_batch(L.ir, schema, &b, &refused, &err)) {
        if (first_refusal) *first_refusal = err;
        return 0;
    }
    if (!refused.empty() && first_refusal) *first_refusal = "#" + std::to_string(refused[0].n) + ": " + refused[0].reason;
    return refused.empty() ? b.edits.size() : 0;
}

static void items_and_kept() {
    // BigStacks' rule: a member path one to one, an op, a glob of debug names
    {
        const auto L = low(R"({"format": 1, "items": {"Material_*": {"maxStackSize": {"mul": 4, "max": 9999, "raiseOnly": true}}}})");
        CHECK(L.edits == 1 && edit(L, 0)["registry"] == "items" && edit(L, 0)["select"]["id"] == "Material_*", "items: one edit of the items registry, the selector as written");
        CHECK(edit(L, 0)["raw"]["maxStackSize"] == json({{"mul", 4.0}, {"max", 9999.0}, {"raiseOnly", true}}), "the member path is a raw path, its op as written");
        CHECK(L.ir["mod"] == "gatemod" && L.ir["stage"] == "alter" && L.ir["source"] == "content/gatemod.json", "the mod's own alter batch, named by its file");
        CHECK(!L.rest.contains("items") && L.rest["format"] == 1 && L.kept.empty(), "nothing of it stays for the old path");
        std::string why;
        CHECK(accepted(L, &why) == 1, ("the registry's reader takes it: " + why).c_str());
    }
    // the forms with no registry form stay rules of the old path, each with its reason; the rest of a rule goes
    {
        const auto L = low(R"({"items": {
            "0x1234abcd": {"maxStackSize": 5},
            "4711": {"maxStackSize": 6},
            "Wood": {"@where": {"maxStackSize": ">=1"}, "maxStackSize": 7},
            "add": [{"id": "x"}],
            "Stone": {"@refs": true, "icon": "item:Wood", "visualModel": "item:Wood", "uiTag": "2f4b6c00-1111-2222-3333-444455556666",
                      "flags": ["A", "B"], "rarity": {"reset": true}, "list[*].x": 1, "odd": {"x": 1}, "maxStackSize": 8, "rarityLevel": "Epic"},
            "Odd Name": {"maxStackSize": 9}},
            "drops": {"*": {"count": {"mul": 2}}},
            "templates": {"T_*": {"a.b": 1}},
            "options": {"stackGuard": true}})");
        CHECK(L.edits == 2, "two values become edits (Stone's maxStackSize and its enum name)");
        CHECK(edit(L, 0)["select"]["id"] == "Stone" && edit(L, 0)["raw"]["maxStackSize"] == 8 && edit(L, 1)["raw"]["rarityLevel"] == "Epic",
              "Stone's plain values: an integer and a name");
        CHECK(kept_has(L, "items 0x1234abcd: stays a data pack rule") && kept_has(L, "items 4711:") && kept_has(L, "game's number"),
              "a selector by the game's number stays, and says why");
        CHECK(kept_has(L, "items Wood:") && kept_has(L, "@where names the game's members"), "an @where rule stays whole");
        CHECK(kept_has(L, "items add:") && kept_has(L, "definition"), "new entries stay (the registry's add is G6's)");
        CHECK(kept_has(L, "items Stone.icon:") && kept_has(L, "items Stone.visualModel:") && kept_has(L, "items Stone.uiTag:"), "references stay (kitbash)");
        CHECK(kept_has(L, "items Stone.flags:") && kept_has(L, "items Stone.rarity:") && kept_has(L, "items Stone.list[*].x:") && kept_has(L, "items Stone.odd:"),
              "a list, a reset, a \"*\" path and an object that is no op stay");
        CHECK(kept_has(L, "items Odd Name:") && kept_has(L, "drops: stays") && kept_has(L, "templates: stays"), "a name a Kiln id cannot be, the drops and templates sections stay");
        const ojson& r = L.rest["items"];
        CHECK(r.contains("0x1234abcd") && r.contains("4711") && r.contains("Wood") && r["Wood"].contains("@where") && r.contains("add") && r.contains("Odd Name"),
              "the rules that stay are in the rest as written");
        CHECK(r["Stone"].contains("@refs") && r["Stone"].contains("icon") && !r["Stone"].contains("maxStackSize") && !r["Stone"].contains("rarityLevel"),
              "Stone keeps its @refs with the keys that stay, without the ones that became edits");
        CHECK(L.rest["drops"] == ojson::parse(R"({"*": {"count": {"mul": 2}}})") && L.rest["templates"].contains("T_*") && L.rest["options"]["stackGuard"] == true,
              "the sections it does not read pass through untouched");
        std::string why;
        CHECK(accepted(L, &why) == 2, ("the registry's reader takes them: " + why).c_str());
    }
    // a document of nothing it reads: the rest is the document byte for byte, no IR (also what a mod built before the Gate never meets)
    {
        const char* text = R"({"format": 1, "drops": {"T": {"chance": 0.5}}, "registry": {"alter": []}, "gearRules": {"socketChance": [0, 0, 0, 0, 1]}, "comment": "x"})";
        const auto L = low(text);
        CHECK(L.ir.is_null() && L.edits == 0 && L.rest.dump() == ojson::parse(text).dump(), "no IR, and the rest is the document as it was");
    }
    // the lowering is a function of the text: the same IR every time (the section's hash at the start and at each world's load)
    {
        const char* text = R"({"items": {"B": {"maxStackSize": 2}, "A": {"maxStackSize": 1}}, "loot": {"A": {"stackSizeMin": 1}}})";
        CHECK(low(text).ir.dump() == low(text).ir.dump(), "the same text gives the same IR");
        CHECK(edit(low(text), 0)["select"]["id"] == "B" && edit(low(text), 1)["select"]["id"] == "A", "rules keep the file's order (a later rule wins, as in the pack)");
    }
}

static void gear_recipes_others() {
    {
        const auto L = low(R"({"gear": {"Sword_*": {"power": 30, "speed": {"mul": 1.1}, "levels": [5, 7], "armor": {"fog": 12, "physical": 30},
            "damage": {"fire": 0.5}, "rarity": "Epic", "rolled": false, "socket": true, "maxStack": 1, "block": 0.5, "staminaCost": 4,
            "perks": ["P"], "recipe": {"inputs": {"mul": 2}}, "durabilityMod": 1.5}}})");
        auto field = [&](const std::string& f) -> json {
            for (const json& e : L.ir["edits"])
                if (e.value("field", "") == f) return e["op"];
            return json();
        };
        CHECK(field("power") == 30 && field("speed") == json({{"mul", 1.1}}) && field("levels.min") == 5 && field("levels.max") == 7,
              "gear: power, speed and levels are the items registry's typed fields");
        CHECK(field("armor.shroud") == 12 && field("armor.physical") == 30 && field("damage.fire") == 0.5, "armour and damage kinds (fog is shroud)");
        CHECK(field("rarity") == "epic" && field("rolled") == false && field("socket") == true && field("maxStack") == 1 && field("block") == 0.5 &&
              field("staminaCost") == 4, "rarity by its Kiln name, the flags and numbers");
        bool raw = false;
        for (const json& e : L.ir["edits"]) raw = raw || (e.contains("raw") && e["raw"].contains("durabilityMod"));
        CHECK(raw, "a gear rule's own item path is a raw path, as in items");
        CHECK(kept_has(L, "gear Sword_*.perks:") && kept_has(L, "gear Sword_*.recipe:") && L.rest["gear"]["Sword_*"].contains("perks") &&
              L.rest["gear"]["Sword_*"].contains("recipe") && !L.rest["gear"]["Sword_*"].contains("power"), "perks and the recipe part stay for the old path");
        std::string why;
        CHECK(accepted(L, &why) == L.edits && L.edits == 14, ("the registry's reader takes all 14: " + why).c_str());
    }
    {
        const auto L = low(R"({"recipes": {"Planks": {"craftingDuration": 5, "inputs": [{"item": "Material_T1_Wood_Logs", "count": 3}, {"item": "mymod:nail"}],
                                                       "outputs": {"mul": 2, "max": 99999}},
                                            "Bench": {"inputs": [{"category": "0x10", "count": 2}]}}})");
        CHECK(edit(L, 0)["raw"]["craftingDuration"] == 5, "a recipe's member path is a raw path");
        CHECK(edit(L, 1)["field"] == "inputs" && edit(L, 1)["list"]["replace"] ==
                  json::parse(R"([{"item": "game:material_t1_wood_logs", "count": 3}, {"item": "mymod:nail", "count": 1}])"),
              "a list of inputs replaces the registry's list, item names as Kiln ids, a count of 1 when none");
        CHECK(edit(L, 2)["field"] == "outputs[*].count" && edit(L, 2)["op"] == json({{"mul", 2.0}, {"min", 1.0}, {"max", 65535.0}}),
              "a list's op scales every element's count, clamped to 1..65535 as the pack clamps it");
        CHECK(kept_has(L, "recipes Bench.inputs:") && kept_has(L, "category") && L.rest["recipes"]["Bench"].contains("inputs") && !L.rest["recipes"].contains("Planks"),
              "an input by category number stays");
        std::string why;
        CHECK(accepted(L, &why) == 3, ("the registry's reader takes them: " + why).c_str());
    }
    {
        const auto L = low(R"({"loot": {"Material_*": {"stackSizeMax": {"mul": 2}}}, "itemdata": {"Ring_A": {"impactValues.ManaCost": 3}},
                               "perks": {"Perk_A": {"value": 2}}, "arsenals": {"Ars_A": {"attacks[0].cooldown": 1.5}}, "buffs": {"B": {"x": 1}}, "skills": {"S": {"x": 1}}})");
        CHECK(edit(L, 0)["registry"] == "loot" && edit(L, 1)["registry"] == "items" && edit(L, 2)["registry"] == "perks" && edit(L, 3)["registry"] == "arsenals",
              "loot, itemdata, perks and arsenals rules are raw edits of their registries");
        CHECK(kept_has(L, "buffs: stays") && kept_has(L, "skills: stays") && L.rest.contains("buffs") && L.rest.contains("skills"),
              "buffs and skills (registries without a raw tier) stay");
        std::string why;
        CHECK(accepted(L, &why) == 4, ("the registry's reader takes them: " + why).c_str());
    }
    CHECK(packlow::kiln_id_of("Material_T1_Wood_Logs") == "game:material_t1_wood_logs" && packlow::kiln_id_of("MyMod:Nail") == "mymod:nail",
          "an item name is the Kiln id the stage reads it as (D3)");
}

// The lowered edits composed with the stage's rules over a base: generation-1 rows of the mod, stacking on what is beneath.
static void composed() {
    using namespace kc::registry;
    Schema s;
    RegistrySpec items;
    items.name = "items";
    items.raw = true;
    FieldSpec ms;
    ms.name = "maxStack", ms.type = FieldType::Int, ms.min = 1, ms.max = 65535, ms.applies = Applies::WorldLoad;
    items.fields[ms.name] = ms;
    s.registries["items"] = items;
    const std::string logs = "game:material_t1_wood_logs";
    BaseModel b;
    BaseModel::Entry e;
    e.id = logs;
    e.fields["maxStack"] = Value::integer(250);
    b.registries["items"] = {e};
    b.raw_cover["items"]["maxStackSize"] = {"maxStack", false};
    b.raw = [](const std::string&, const std::string&, const std::string& key, std::string* why) -> std::optional<RawMember> {
        if (key != "durabilitymod") return *why = "no such member", std::nullopt;
        RawMember m;
        m.spec.name = "durabilityMod", m.spec.type = FieldType::Float, m.spec.applies = Applies::WorldLoad;
        m.value = Value::number(1.0);
        return m;
    };
    auto batch_of = [&](const char* text, const std::string& mod) {
        const auto L = low(text, mod);
        Batch out;
        std::vector<Refusal> r;
        std::string err;
        parse_batch(L.ir, s, &out, &r, &err);
        return out;
    };
    auto old_pack = [&](const std::string& mod, Op op) {
        OldWrite w;
        w.kind = WriterKind::OldPack;
        w.mod = mod, w.who = mod + ": content/" + mod + ".json";
        w.field = {"items", logs, "maxStack"};
        w.op = op;
        return w;
    };
    Op x4;
    x4.mul = 4, x4.max = 9999, x4.raise_only = true;
    Op set2000;
    set2000.set = true, set2000.value = Value::integer(2000);
    const char* bigstacks = R"({"items": {"Material_*": {"maxStackSize": {"mul": 4, "max": 9999, "raiseOnly": true}, "durabilityMod": {"mul": 2}}}})";
    // BigStacks rebuilt for the Gate over an older mod's pack of 2000: 2000 x 4 (DESIGN 3.4), its row the mod's, generation 1
    {
        ModInput m;
        m.id = "bigstacks", m.generation = 1, m.batches = {batch_of(bigstacks, "bigstacks")};
        const Result r = compose(s, b, {old_pack("registry-mixed-test", set2000)}, {m});
        const auto it = r.fields.find({"items", logs, "maxStack"});
        CHECK(it != r.fields.end() && it->second.result.as_double() == 8000, "a generation-1 pack's x4 stacks on the older pack's 2000: 8000");
        const ChainRow* last = it == r.fields.end() || it->second.chain.empty() ? nullptr : &it->second.chain.back();
        CHECK(last && last->kind == WriterKind::Registry && last->mod == "bigstacks" && last->generation == 1 && last->source == "content/bigstacks.json",
              "its row is a Registry row of the mod, generation 1, named by its file");
        CHECK(last && last->raw == "maxStackSize", "on the Kiln field the member maps one to one (the raw cover), the path it wrote kept");
        const auto raw = r.fields.find({"items", logs, "raw:durabilitymod"});
        CHECK(raw != r.fields.end() && raw->second.result.as_double() == 2.0 && !raw->second.chain.empty() && raw->second.chain.back().generation == 1,
              "a member no Kiln field covers is the raw fallback: its own chain, resolved on this build");
        CHECK(r.refused.empty(), "nothing refused");
    }
    // an older BigStacks (its pack, game-value base) under a generation-1 pack of 2000: 2000, whatever the load order
    {
        ModInput m;
        m.id = "newpack", m.generation = 1, m.batches = {batch_of(R"({"items": {"Material_T1_Wood_Logs": {"maxStackSize": 2000}}})", "newpack")};
        const Result r = compose(s, b, {old_pack("bigstacks", x4)}, {m});
        CHECK(r.fields.at({"items", logs, "maxStack"}).result.as_double() == 2000, "a generation-1 pack's value lies above an older mod's pack: 2000");
    }
    // a member that does not resolve on this build is refused for that entry, loudly, never written blind
    {
        ModInput m;
        m.id = "gatemod", m.generation = 1, m.batches = {batch_of(R"({"items": {"Material_T1_Wood_Logs": {"noSuchMember": 3}}})", "gatemod")};
        const Result r = compose(s, b, {}, {m});
        CHECK(r.refused.size() == 1 && r.refused[0].mod == "gatemod" && r.refused[0].reason.find("does not resolve") != std::string::npos,
              "an unresolved raw path is refused for its entry, with the reason");
    }
}

// Review of G4: the buffs and skills sections of a Gate mod's pack are their registries' edits too. Those registries take no raw path,
// so a member is the Kiln field it is one to one (FieldOf: registry_one_to_one over the stage's regmap; a fake here), a buff or
// skill node by its 0x id (or a decimal one) is its Kiln id game:buff_<8 hex> / game:skill_<8 hex>, and what has no such form
// stays a rule with its reason (an "item:<ability>" node, a member no Kiln field is, a new entry).
static void buffs_and_skills() {
    const packlow::FieldOf fake = [](const std::string& reg, const std::string& path, const json& v, std::string* field, json* kiln, std::string* why) {
        if (reg == "buffs" && path == "defaultLifeTime") return *field = "duration", *kiln = v, true;
        if (reg == "buffs" && path == "applyType") {
            if (!v.is_string()) return *why = "buffs.stacking takes a name", false;
            if (v == "Replace") return *field = "stacking", *kiln = "replace", true;
            return *why = "no such name", false;
        }
        if (reg == "skills" && path == "costs") return *field = "cost", *kiln = v, true;
        return *why = "no Kiln field of " + reg + " is the member " + path + " one to one on this game build", false;
    };
    const char* text = R"({"buffs": {"0xCDBE9C80": {"defaultLifeTime": {"mul": 2}, "applyType": "Replace", "slot": "Debuff"},
                                      "buff_00000001": {"defaultLifeTime": 5},
                                      "add": [{"guid": "c7a1e5d2-49b6-4f80-a3d1-2e6b9f0c4a58", "name": "Kiln_Sample", "base": "0x5f425faf"}]},
                           "skills": {"0x4475e8dd": {"costs": 0}, "item:Ability_DoubleJump": {"costs": 1}, "17": {"costs": 3}}})";
    const auto L = packlow::lower(ojson::parse(text), "gatemod", "1.0.0", "content/gatemod.json", fake);
    CHECK(L.edits == 5, ("five values become edits: " + L.ir.dump()).c_str());
    bool dur = false, stack = false, named = false, cost = false, dec = false;
    for (size_t i = 0; i < L.edits; ++i) {
        const json& e = edit(L, i);
        dur = dur || (e["registry"] == "buffs" && e["select"]["id"] == "game:buff_cdbe9c80" && e["field"] == "duration" && e["op"] == json({{"mul", 2.0}}));
        stack = stack || (e["select"]["id"] == "game:buff_cdbe9c80" && e["field"] == "stacking" && e["op"] == "replace");
        named = named || (e["select"]["id"] == "buff_00000001" && e["field"] == "duration" && e["op"] == 5);
        cost = cost || (e["registry"] == "skills" && e["select"]["id"] == "game:skill_4475e8dd" && e["field"] == "cost" && e["op"] == 0);
        dec = dec || (e["select"]["id"] == "game:skill_00000011" && e["op"] == 3);
    }
    CHECK(dur && stack && named && cost && dec, "a buff by its 0x id (its Kiln id), its name, a skill node by 0x and decimal ids: each member its field");
    CHECK(kept_has(L, "buffs 0xCDBE9C80.slot: stays") && kept_has(L, "skills item:Ability_DoubleJump: stays") && kept_has(L, "buffs add: stays"),
          "a member no Kiln field is one to one, a node named by its ability item, a new buff: each stays, named");
    CHECK(L.rest["buffs"] == ojson::parse(R"({"0xCDBE9C80": {"slot": "Debuff"}, "add": [{"guid": "c7a1e5d2-49b6-4f80-a3d1-2e6b9f0c4a58", "name": "Kiln_Sample", "base": "0x5f425faf"}]})") &&
              L.rest["skills"] == ojson::parse(R"({"item:Ability_DoubleJump": {"costs": 1}})"),
          ("the old path applies only what stays: " + L.rest.dump()).c_str());
    std::string why;
    CHECK(accepted(L, &why) == 5, ("the registry's reader takes every edit: " + why).c_str());
    // without the stage's regmap (no registry this start): the sections stay whole, said
    const auto none = packlow::lower(ojson::parse(text), "gatemod", "1.0.0", "content/gatemod.json");
    CHECK(none.edits == 0 && kept_has(none, "buffs: stays") && kept_has(none, "skills: stays") && none.rest == ojson::parse(text),
          "no FieldOf: buffs and skills stay rules, named");
    // templates and sequences name the registry form to use
    const auto t = low(R"({"templates": {"T": {"a.b": 1}}, "sequences": {"S": {"length": 2}}})");
    CHECK(kept_has(t, "templates: stays") && kept_has(t, "add with \"like\"") && kept_has(t, "Advanced tier's raw entry") && kept_has(t, "sequences: stays"),
          "templates and sequences: the registry's add with like (new ones), the Advanced tier's raw entry (members)");
}

// Review of G4 (its lab C, again on the review's head: a 25.8 s whole base decode for gate-pack-test's one rule): a raw path makes
// the stage read the whole base (a raw member is resolved per entry), so a member a Kiln field is one to one on this build
// (FieldOf, the stage's regmap) is lowered to that field's edit, as the raw cover would make it at compose: the start then
// reads only items.maxStack (a data-only start). Without FieldOf (a host without the stage's regmap) it stays the raw path.
static void one_to_one_members_are_fields() {
    const packlow::FieldOf fake = [](const std::string& reg, const std::string& path, const json& v, std::string* field, json* kiln, std::string* why) {
        if (reg == "items" && path == "maxStackSize") return *field = "maxStack", *kiln = v, true;
        return *why = "no Kiln field of " + reg + " is the member " + path + " one to one", false;
    };
    const char* text = R"({"items": {"Material_T1_Wood_Logs": {"maxStackSize": {"mul": 2}, "damageSetup.dmgMod": 1.5}}})";
    const auto L = packlow::lower(ojson::parse(text), "gatemod", "1.0.0", "content/gatemod.json", fake);
    CHECK(L.edits == 2 && edit(L, 0).value("field", json()) == "maxStack" && edit(L, 0).value("op", json()) == json({{"mul", 2.0}}) &&
              !edit(L, 0).contains("raw"),
          ("a one-to-one member is its field's edit: " + L.ir.dump()).c_str());
    CHECK(edit(L, 1).value("raw", json::object()).value("damageSetup.dmgMod", json()) == 1.5, "any other member stays its raw path");
    std::string why;
    CHECK(accepted(L, &why) == 2, ("the registry's reader takes both: " + why).c_str());
}

int main() {
    one_to_one_members_are_fields();
    buffs_and_skills();
    items_and_kept();
    gear_recipes_others();
    composed();
    std::printf("pack-lowering: %d checks, %d failures\n", g_pass + g_fail, g_fail);
    return g_fail ? 1 : 0;
}
