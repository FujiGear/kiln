// SPDX-License-Identifier: MIT
// kiln.content registry views (registry/views.h, dev.32 J1), on the host: the Kiln names of views and fields derived from
// hand-made reflection, the alias table (a renamed member or type keeps its Kiln name, a removed member is refused, never
// reused), the registry rows that cover a member, the catalog (every registry of the schema as a stable view, a fixture
// registry included, every resource type as an advanced one, clashes), values in Kiln form, ids and selectors, and that the
// JSON the native table gives names no game type or member.
#include <cstdio>
#include <string>

#include "../registry/schema_ir.h"
#include "../registry/views.h"

using namespace kc::registry;
using views::FieldKind;
using views::TypeDesc;
using views::TypeKind;

static int g_fail = 0, g_pass = 0;
#define CHECK(c)                                                                  \
    do {                                                                          \
        if (c) ++g_pass;                                                          \
        else { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } \
    } while (0)

namespace {
using P = std::shared_ptr<const TypeDesc>;
P leaf(TypeKind k, const std::string& name = "") {
    auto t = std::make_shared<TypeDesc>();
    t->kind = k, t->name = name;
    return t;
}
P en(std::vector<std::string> values, TypeKind k = TypeKind::Enum) {
    auto t = std::make_shared<TypeDesc>();
    t->kind = k, t->name = "keen::QuestKind", t->values = std::move(values);
    return t;
}
P ref(const std::string& target) {
    auto t = std::make_shared<TypeDesc>();
    t->kind = TypeKind::Ref, t->name = "keen::ObjectReference<" + target + ">", t->target = target;
    return t;
}
P list(P element, uint32_t fixed = 0) {
    auto t = std::make_shared<TypeDesc>();
    t->kind = TypeKind::List, t->name = "keen::BlobArray<x>", t->element = std::move(element), t->fixed = fixed;
    return t;
}
P st(const std::string& name, std::vector<std::pair<std::string, P>> fields) {
    auto t = std::make_shared<TypeDesc>();
    t->kind = TypeKind::Struct, t->name = name, t->fields = std::move(fields);
    return t;
}
TypeDesc root(const std::string& name, std::vector<std::pair<std::string, P>> fields, uint32_t hash = 0x1234abcd) {
    TypeDesc t = *st(name, std::move(fields));
    t.hash = hash;
    return t;
}

// A quest-like resource type with every kind a member can have.
TypeDesc quest() {
    auto reward = st("keen::QuestReward", {{"item", ref("keen::ItemInfo")}, {"count", leaf(TypeKind::Int)}});
    return root("keen::QuestResource",
                {{"debugName", leaf(TypeKind::Text)},
                 {"objectId", leaf(TypeKind::Guid)},
                 {"xpReward", leaf(TypeKind::Int)},
                 {"Duration", leaf(TypeKind::Time)},
                 {"m_weight", leaf(TypeKind::Float)},
                 {"repeatable", leaf(TypeKind::Bool)},
                 {"kind", en({"Main", "Side_Quest", "Daily"})},
                 {"tags", en({"Combat", "Gather"}, TypeKind::Flags)},
                 {"rewardItems", list(reward)},
                 {"stageXp", list(leaf(TypeKind::Int), 4)},
                 {"setup", st("keen::QuestSetup", {{"radius", leaf(TypeKind::Float)}, {"giver", ref("keen::NpcDialogResource")}})},
                 {"events", list(leaf(TypeKind::Variant))},
                 {"impactValues", leaf(TypeKind::Configs)},
                 {"maybe", leaf(TypeKind::Optional)}});
}

const views::ViewField* field(const views::View& v, const std::string& p) { return v.field(p); }
// Null-safe reads, so a red run counts failures instead of stopping at the first missing field.
const views::ViewField kNone{};
const views::ViewField& at(const views::View* v, const std::string& p) {
    const views::ViewField* f = v ? v->field(p) : nullptr;
    return f ? *f : kNone;
}
const views::View kNoView{};
const views::View& view(const views::Catalog& c, const std::string& name) {
    const views::View* v = c.find(name);
    return v ? *v : kNoView;
}
// dev.32 J1d: a member holding one of several kinds of value, the struct types deriving from its base
P variant(std::vector<std::pair<std::string, uint32_t>> kinds) {
    auto t = std::make_shared<TypeDesc>();
    t->kind = TypeKind::Variant, t->name = "keen::BlobVariant<x>", t->kinds = std::move(kinds);
    return t;
}
// A template-like resource and its component kinds (describe()).
const std::vector<std::pair<std::string, uint32_t>> kComponents = {
    {"keen::ecs::ColliderResourceComponent", 0x103}, {"keen::ecs::Component", 0x100}, {"keen::ecs::Health", 0x104},
    {"keen::ecs::Level", 0x102}, {"keen::ecs::LifeTime", 0x101}, {"keen::other::Health", 0x105}};
TypeDesc tmpl_type() {
    return root("keen::ecs::TemplateResource", {{"name", leaf(TypeKind::Text)}, {"components", list(variant(kComponents))}}, 0x39768775);
}
TypeDesc kind_type(const std::string& type) {
    if (type == "keen::ecs::LifeTime") return root(type, {{"lifeTime", leaf(TypeKind::Time)}}, 0x101);
    if (type == "keen::ecs::Level") return root(type, {{"dataStorage", list(leaf(TypeKind::Int), 2)}}, 0x102);
    if (type == "keen::ecs::ColliderResourceComponent")
        return root(type, {{"colliders", list(st("keen::ecs::ColliderMode", {{"dataArray", list(variant({{"keen::ecs::BoxColliderData", 0x202},
                                                                                                       {"keen::ecs::SphereColliderData", 0x201}}))}}), 2)}},
                    0x103);
    if (type == "keen::ecs::SphereColliderData") {  // SphereColliderShape {radius}: a struct of one scalar, the walker's leaf
        auto shape = std::make_shared<TypeDesc>(*leaf(TypeKind::Float, "keen::ecs::SphereColliderShape"));
        shape->leaf_member = "radius";
        return root(type, {{"shape", shape}, {"continuous", leaf(TypeKind::Bool)}}, 0x201);
    }
    if (type == "keen::ecs::Health" || type == "keen::other::Health") return root(type, {{"maxHealth", leaf(TypeKind::Int)}}, 0x104);
    return root(type, {}, 0x100);
}
map::RegMap template_regmap() {
    map::RegMap rm;
    std::vector<std::string> errs;
    map::load_common(map::json::parse(R"({"regmap": 1, "registry": "impacts",
        "entries": {"kind": "resource", "resourceType": "keen::ecs::TemplateResource", "name": "name", "unnamed": "template_%.8s",
                    "key": "templates", "withComponent": ["Impact"]},
        "rows": {
          "kind": {"paths": ["Projectile", "Impact"], "conv": "component", "values": {"projectile": "Projectile", "area": "Impact"}, "read": "now", "backend": "none"},
          "lifetime": {"paths": ["LifeTime.lifeTime"], "conv": "time", "read": "now", "backend": "live"},
          "pushBack": {"paths": ["ImpactConfiguration.configValues"], "conv": "impactConfig", "config": "0xe5254945",
                       "values": {"none": "None"}, "read": "now", "backend": "live"},
          "radius": {"paths": ["ColliderResourceComponent.colliders[0].dataArray[keen::ecs::SphereColliderData#0].shape.radius"], "conv": "float",
                     "read": "now", "backend": "live"}}})"),
                     &rm.registries["impacts"], &errs);
    map::load_common(map::json::parse(R"({"regmap": 1, "registry": "creatures",
        "entries": {"kind": "resource", "resourceType": "keen::ecs::TemplateResource", "name": "name", "unnamed": "template_%.8s", "key": "templates"},
        "rows": {
          "level": {"paths": ["Level.dataStorage[0]"], "conv": "int", "read": "now", "backend": "live"},
          "levelMax": {"paths": ["Level.dataStorage[1]"], "conv": "int", "read": "now", "backend": "live"}}})"),
                     &rm.registries["creatures"], &errs);
    for (const auto& e : errs) std::printf("regmap fixture: %s\n", e.c_str());
    return rm;
}
const views::ViewField& kat(const views::KindView& kv, const char* p) {
    const views::ViewField* f = kv.field_at(p);
    return f ? *f : kNone;
}
const views::Kind kNoKind{};
const views::Kind& kind(const views::ViewField& f, const char* name) {
    const views::Kind* k = f.kind_named(name);
    return k ? *k : kNoKind;
}
const views::Cover* cover_at(const views::ViewField& f, const char* at) {
    for (const auto& c : f.covers)
        if (c.at == at) return &c;
    return nullptr;
}
std::string type_of(const views::Catalog& c, const std::string& type) {
    const auto it = c.by_type.find(type);
    return it == c.by_type.end() ? "" : it->second;
}

bool no_game_words(const std::string& text) {
    return text.find("keen::") == std::string::npos && text.find("QuestResource") == std::string::npos &&
           text.find("m_weight") == std::string::npos && text.find("Side_Quest") == std::string::npos;
}

map::RegMap items_regmap() {
    map::RegMap rm;
    std::vector<std::string> errs;
    map::load_common(map::json::parse(R"({"regmap": 1, "registry": "items",
        "entries": {"kind": "resource", "resourceType": "keen::ItemInfo", "name": "debugName", "guid": "objectId", "id": "itemId"},
        "rows": {
          "maxStack": {"paths": ["maxStackSize"], "conv": "int", "read": "worldLoad", "backend": "live"},
          "power": {"paths": ["damageSetup.dmgMod", "levels.min"], "conv": "formula", "formula": "gear.power", "read": "now", "backend": "live"}}})"),
                     &rm.registries["items"], &errs);
    map::load_common(map::json::parse(R"({"regmap": 1, "registry": "recipes",
        "entries": {"kind": "array", "resourceType": "keen::RecipeRegistryResource", "array": "recipes", "name": "debugName", "guid": "guid", "id": "recipeId"},
        "rows": {"duration": {"paths": ["craftingDuration"], "conv": "time", "read": "now", "backend": "live"}}})"),
                     &rm.registries["recipes"], &errs);
    return rm;
}
}  // namespace

int main() {
    // ---- names
    CHECK(views::kiln_name("maxStackSize") == "maxStackSize");
    CHECK(views::kiln_name("ManaCost") == "manaCost");
    CHECK(views::kiln_name("m_weight") == "weight");
    CHECK(views::kiln_name("Side_Quest") == "sideQuest");
    CHECK(views::kiln_name("2dSize") == "n2dSize");
    CHECK(views::kiln_name("__") == "");
    CHECK(views::view_name("keen::NpcDialogResource") == "npcDialog");
    CHECK(views::view_name("keen::ecs::TemplateResource") == "template");
    CHECK(views::view_name("keen::ecs::TemplateResource", true) == "ecsTemplate");
    CHECK(views::view_name("keen::ItemInfo") == "itemInfo");
    CHECK(views::view_name("keen::Resource") == "resource");

    // ---- one advanced view
    const views::Aliases none;
    {
        const views::View v = views::derive(quest(), "quest", none, nullptr);
        CHECK(!v.stable && v.name == "quest" && v.name_member == "debugName");
        const auto* xp = field(v, "xpReward");
        CHECK(xp && xp->kind == FieldKind::Int && xp->read_only && xp->game == "xpReward");
        const auto* dur = field(v, "duration");
        CHECK(dur && dur->kind == FieldKind::Time && dur->game == "Duration");
        const auto* w = field(v, "weight");
        CHECK(w && w->kind == FieldKind::Float && w->game == "m_weight");
        const auto* kind = field(v, "kind");
        CHECK(kind && kind->kind == FieldKind::Enum && kind->values == (std::vector<std::string>{"main", "sideQuest", "daily"}));
        const auto* tags = field(v, "tags");
        CHECK(tags && tags->kind == FieldKind::Flags && tags->values.size() == 2 && tags->values[1] == "gather");
        const auto* rewards = field(v, "rewardItems");
        CHECK(rewards && rewards->kind == FieldKind::List && rewards->element == FieldKind::Struct);
        const auto* count = field(v, "rewardItems[].count");
        CHECK(count && count->kind == FieldKind::Int && count->game == "rewardItems[].count");
        CHECK(field(v, "rewardItems[3].count") == count);  // an index reads as the list's row
        const auto* item = field(v, "rewardItems[].item");
        CHECK(item && item->kind == FieldKind::Id && item->ref_type == "keen::ItemInfo" && item->ref.empty());  // the catalog names its view
        const auto* stage = field(v, "stageXp");
        CHECK(stage && stage->kind == FieldKind::List && stage->element == FieldKind::Int);
        CHECK(field(v, "setup.radius") && field(v, "setup.radius")->kind == FieldKind::Float);
        CHECK(!field(v, "setup"));  // a struct is not a field: its leaves are
        const auto* ev = field(v, "events");
        CHECK(ev && ev->kind == FieldKind::List && ev->element == FieldKind::Unread && !ev->reason.empty());
        const auto* cfg = field(v, "impactValues");
        CHECK(cfg && cfg->kind == FieldKind::Unread && cfg->reason.find("configuration") != std::string::npos);
        const auto* opt = field(v, "maybe");
        CHECK(opt && opt->kind == FieldKind::Unread && !opt->reason.empty());
        CHECK(field(v, "debugName") && field(v, "debugName")->kind == FieldKind::Text);
        CHECK(!field(v, "nope"));
        // game paths with indices
        const views::ViewField* f = nullptr;
        std::string why;
        auto gp = views::game_path(v, "rewardItems[2].count", &f, &why);
        CHECK(gp && *gp == "rewardItems[2].count" && f == count);
        gp = views::game_path(v, "weight", &f, &why);
        CHECK(gp && *gp == "m_weight");
        CHECK(!views::game_path(v, "rewardItems[x].count", &f, &why) && !why.empty());
        CHECK(!views::game_path(v, "nope", &f, &why) && why.find("quest has no field nope") != std::string::npos);
        // fields JSON: Kiln names only
        const std::string text = views::fields_json(v).dump();
        CHECK(no_game_words(text));
        CHECK(text.find("\"weight\"") != std::string::npos && text.find("\"sideQuest\"") != std::string::npos);
    }

    // ---- a member deeper than the limit, a struct reaching itself, the field cap
    {
        P deep = leaf(TypeKind::Int);
        for (int i = 0; i < views::kMaxDepth + 2; ++i) deep = st("keen::Deep", {{"inner", deep}});
        const views::View v = views::derive(root("keen::DeepResource", {{"d", deep}}), "deep", none, nullptr);
        bool unread_deep = false;
        for (const auto& f : v.fields) unread_deep |= f.kind == FieldKind::Unread && f.reason.find("deep") != std::string::npos;
        CHECK(unread_deep);
        std::vector<std::pair<std::string, P>> many;
        for (size_t i = 0; i < views::kMaxFields + 10; ++i) many.emplace_back("f" + std::to_string(i), leaf(TypeKind::Int));
        const views::View big = views::derive(root("keen::BigResource", many), "big", none, nullptr);
        CHECK(big.fields.size() == views::kMaxFields && big.truncated);
    }

    // ---- two members with one Kiln name: the first keeps it, the later one gets a number
    {
        const views::View v = views::derive(root("keen::TwinResource", {{"Speed", leaf(TypeKind::Float)}, {"speed", leaf(TypeKind::Int)}}), "twin", none, nullptr);
        CHECK(field(v, "speed") && field(v, "speed")->game == "Speed");
        CHECK(field(v, "speed2") && field(v, "speed2")->game == "speed");
    }

    // ---- the alias table
    {
        views::Aliases a;
        std::vector<std::string> errs;
        CHECK(views::load_aliases(views::json::parse(R"({"views": 1,
            "types": {"quest": "keen::QuestDefinitionResource"},
            "fields": {"quest": {"xpReward": "experienceReward", "rewardItems[].count": "rewardItems[].amount"}},
            "removed": {"quest": {"repeatable": "1300000"}},
            "ids": {"pinned": {"quest|00000000-0000-0000-0000-000000000001": "game:old_quest"}, "removed": {"quest|game:gone": "1300000"}}})"),
                                  &a, &errs));
        CHECK(errs.empty());
        // the game renamed xpReward to experienceReward and count to amount; repeatable is gone
        auto reward = st("keen::QuestReward", {{"amount", leaf(TypeKind::Int)}});
        const TypeDesc t = root("keen::QuestDefinitionResource",
                                {{"debugName", leaf(TypeKind::Text)}, {"experienceReward", leaf(TypeKind::Int)}, {"rewardItems", list(reward)}});
        const views::View v = views::derive(t, "quest", a, nullptr);
        CHECK(field(v, "xpReward") && field(v, "xpReward")->game == "experienceReward");
        CHECK(!field(v, "experienceReward"));  // one member, one Kiln name: the pinned one
        CHECK(field(v, "rewardItems[].count") && field(v, "rewardItems[].count")->game == "rewardItems[].amount");
        CHECK(!field(v, "rewardItems[].amount"));
        const auto* gone = field(v, "repeatable");
        CHECK(gone && gone->removed && gone->reason.find("1300000") != std::string::npos);
        // a pinned field whose member this build does not have is refused, not dropped
        views::Aliases b = a;
        b.fields["quest"]["bonus"] = "bonusMember";
        const views::View w = views::derive(t, "quest", b, nullptr);
        const auto* bonus = field(w, "bonus");
        CHECK(bonus && bonus->kind == FieldKind::Unread && !bonus->reason.empty());
        // a renamed type keeps its view's name
        const Schema schema = generated_schema();
        const views::Catalog c = views::catalog(schema, {t}, a, nullptr);
        CHECK(view(c, "quest").type == "keen::QuestDefinitionResource");
        CHECK(!c.find("questDefinition"));
        // ids: a pin keeps the old id, a removed id is never given again
        const auto ids = views::ids(view(c, "quest"), a,
                                    {{"00000000-0000-0000-0000-000000000001", "Quest_Renamed", 0, {}},
                                     {"00000000-0000-0000-0000-000000000002", "Gone", 0, {}},
                                     {"00000000-0000-0000-0000-000000000003", "", 0, {}}},
                                    nullptr);
        CHECK(ids.size() == 3 && ids[0] == "game:old_quest");
        CHECK(ids[1] != "game:gone");
        CHECK(ids[2] == "game:quest_00000000");
        CHECK(!views::load_aliases(views::json::parse(R"({"views": 2})"), &b, &errs));
        errs.clear();
        CHECK(!views::load_aliases(views::json::parse(R"({"views": 1, "fields": {"quest": {"Bad Name": "x"}}})"), &b, &errs) || !errs.empty());
    }

    // ---- dev.32 J1b: the alias table's "values": an enum's or flags' value the game renamed keeps its Kiln name
    {
        views::Aliases a;
        std::vector<std::string> errs;
        CHECK(views::load_aliases(views::json::parse(R"({"views": 1,
            "values": {"quest": {"kind": {"sideQuest": "Side_Mission", "main": "Main_Story", "gone": "Old_Kind"},
                                 "tags": {"combat": "Fighting"}, "kinds": {"sideQuest": "Side_Mission"}}}})"),
                                  &a, &errs));
        CHECK(errs.empty());
        // a later build renamed Side_Quest to Side_Mission, Main to Main_Story and Combat to Fighting, added Weekly and a value
        // whose derived name is a pinned one's (Gone), and dropped Old_Kind
        const TypeDesc t = root("keen::QuestResource", {{"debugName", leaf(TypeKind::Text)},
                                                        {"kind", en({"Main_Story", "Side_Mission", "Daily", "Weekly", "Gone"})},
                                                        {"tags", en({"Fighting", "Gather"}, TypeKind::Flags)},
                                                        {"kinds", list(en({"Main_Story", "Side_Mission"}))}});
        const views::View v = views::derive(t, "quest", a, nullptr);
        CHECK((at(&v, "kind").values == std::vector<std::string>{"main", "sideQuest", "daily", "weekly", "gone2"}));
        CHECK((at(&v, "tags").values == std::vector<std::string>{"combat", "gather"}));
        CHECK((at(&v, "kinds").values == std::vector<std::string>{"mainStory", "sideQuest"}));
        std::string why;
        const auto side = views::kiln_value(v, at(&v, "kind"), views::json("Side_Mission"), nullptr, &why);
        CHECK(side && *side == "sideQuest");
        const auto gone = views::kiln_value(v, at(&v, "kind"), views::json("Gone"), nullptr, &why);
        CHECK(gone && *gone == "gone2");  // "gone" stays the pinned value's, though this build does not hold it
        const auto tags = views::kiln_value(v, at(&v, "tags"), views::json::array({"Fighting", "Gather"}), nullptr, &why);
        CHECK(tags && *tags == views::json::array({"combat", "gather"}));
        CHECK(no_game_words(views::fields_json(v).dump()) && views::fields_json(v).dump().find("Side_Mission") == std::string::npos);
        // a row that is not a Kiln value name, or two Kiln names for one game value, is refused loudly
        views::Aliases b;
        errs.clear();
        CHECK(!views::load_aliases(views::json::parse(R"({"views": 1, "values": {"quest": {"kind": {"Bad Name": "X"}}}})"), &b, &errs) && !errs.empty());
        errs.clear();
        CHECK(!views::load_aliases(views::json::parse(R"({"views": 1, "values": {"quest": {"kind": {"one": "X", "two": "X"}}}})"), &b, &errs) && !errs.empty());
        errs.clear();
        CHECK(!views::load_aliases(views::json::parse(R"({"views": 1, "values": {"quest": {"kind": "X"}}})"), &b, &errs) && !errs.empty());
    }

    // ---- registry rows that cover a member: one to one, or through a formula; array entries
    {
        const map::RegMap rm = items_regmap();
        const TypeDesc item = root("keen::ItemInfo", {{"debugName", leaf(TypeKind::Text)}, {"maxStackSize", leaf(TypeKind::Int)},
                                                      {"damageSetup", st("keen::DamageSetup", {{"dmgMod", leaf(TypeKind::Float)}})},
                                                      {"weight", leaf(TypeKind::Float)}});
        const views::View v = views::derive(item, "itemInfo", none, &rm);
        CHECK(at(&v, "maxStackSize").covered_by == "items.maxStack" && at(&v, "maxStackSize").exact);
        CHECK(at(&v, "damageSetup.dmgMod").covered_by == "items.power" && !at(&v, "damageSetup.dmgMod").exact);
        CHECK(at(&v, "weight").path == "weight" && at(&v, "weight").covered_by.empty());
        // a member that one field maps one to one and others read through a formula (the game's own rows: itemLevelRange.minLevel
        // is items.levels.min, and an input of the armor and power formulas; damageSetup.speedMod is items.speed, and an input of
        // power): the field whose own member it is covers it, never a formula that only reads it
        map::RegMap formulas;
        std::vector<std::string> errs;
        map::load_common(map::json::parse(R"({"regmap": 1, "registry": "items",
            "entries": {"kind": "resource", "resourceType": "keen::ItemInfo", "name": "debugName", "guid": "objectId", "id": "itemId"},
            "rows": {
              "armor.blunt": {"paths": ["armorSetup.distribution.blunt", "itemLevelRange.minLevel"], "conv": "formula", "formula": "gear.armor", "read": "now", "backend": "live"},
              "levels.min": {"paths": ["itemLevelRange.minLevel"], "conv": "int", "read": "now", "backend": "live"},
              "power": {"paths": ["damageSetup.dmgMod", "damageSetup.speedMod", "itemLevelRange.minLevel"], "conv": "formula", "formula": "gear.power", "read": "now", "backend": "live"},
              "rarity": {"paths": ["rarity"], "conv": "enum", "values": {"common": "Common", "rare": "Rare"}, "read": "now", "backend": "live"},
              "speed": {"paths": ["damageSetup.speedMod"], "conv": "float", "read": "now", "backend": "live"}}})"),
                         &formulas.registries["items"], &errs);
        const TypeDesc gear = root("keen::ItemInfo", {{"debugName", leaf(TypeKind::Text)},
                                                      {"armorSetup", st("keen::ArmorSetup", {{"distribution", st("keen::Dist", {{"blunt", leaf(TypeKind::Float)}})}})},
                                                      {"itemLevelRange", st("keen::LevelRange", {{"minLevel", leaf(TypeKind::Int)}})},
                                                      {"damageSetup", st("keen::DamageSetup", {{"dmgMod", leaf(TypeKind::Float)}, {"speedMod", leaf(TypeKind::Float)}})},
                                                      {"rarity", en({"Common", "Rare"})}});
        const views::View g = views::derive(gear, "itemInfo", none, &formulas);
        CHECK(at(&g, "itemLevelRange.minLevel").covered_by == "items.levels.min" && at(&g, "itemLevelRange.minLevel").exact);
        CHECK(at(&g, "damageSetup.speedMod").covered_by == "items.speed" && at(&g, "damageSetup.speedMod").exact);
        CHECK(at(&g, "damageSetup.dmgMod").covered_by == "items.power" && !at(&g, "damageSetup.dmgMod").exact);
        CHECK(at(&g, "armorSetup.distribution.blunt").covered_by == "items.armor.blunt" && !at(&g, "armorSetup.distribution.blunt").exact);
        // an enum's Kiln names are the registry's, not the view's derived ones: covered, not the same value (as KILN124 says)
        CHECK(at(&g, "rarity").covered_by == "items.rarity" && !at(&g, "rarity").exact);
        const TypeDesc recipes = root("keen::RecipeRegistryResource",
                                      {{"recipes", list(st("keen::Recipe", {{"craftingDuration", leaf(TypeKind::Time)}, {"debugName", leaf(TypeKind::Text)}}))}});
        const views::View r = views::derive(recipes, "recipeRegistry", none, &rm);
        CHECK(at(&r, "recipes[].craftingDuration").covered_by == "recipes.duration" && at(&r, "recipes[].craftingDuration").exact);
    }

    // ---- review-int (J1 x the registry trial merge): a registry of kind "arrays" (randomLoot: the label tables and the world's
    // scene tables, each source the elements of an array member of its own resource type) covers each source's elements, as
    // the analyzers' hint table does since the integration (registrygen render_hints, one root per source). cover() looked at
    // the registry's one resource type only, which an "arrays" registry does not have, so no field of the
    // defaultLootLabelCollection or sceneRandomLoot views named randomLoot's rows
    {
        map::RegMap rl;
        std::vector<std::string> errs;
        CHECK(map::load_common(map::json::parse(R"({"regmap": 1, "registry": "randomLoot",
            "entries": {"kind": "arrays", "sources": [
              {"resourceType": "keen::DefaultLootLabelCollectionResource", "array": "lootSettings", "id": "id", "unnamed": "labels_%08x"},
              {"resourceType": "keen::SceneRandomLootResource", "array": "lootSettings",
               "usedBy": {"array": "lootContainer", "index": "lootSettingsIndex", "id": "nodeId"}, "unnamed": "world_%.8s_%08x"}]},
            "rows": {
              "level.mode": {"paths": ["modifier.level.mode"], "conv": "enum", "values": {"set": "Set", "add": "Add"}, "read": "now", "backend": "live"},
              "level.value": {"paths": ["modifier.level.value"], "conv": "float", "read": "now", "backend": "live"}}})"),
                               &rl.registries["randomLoot"], &errs) &&
              errs.empty());
        const P settings = list(st("keen::LootSettings", {{"id", leaf(TypeKind::Int)},
                                                         {"modifier", st("keen::LootModifier", {{"level", st("keen::LootValue", {{"mode", en({"Set", "Add"})},
                                                                                                                                 {"value", leaf(TypeKind::Float)}})}})}}));
        const views::View lv = views::derive(root("keen::DefaultLootLabelCollectionResource", {{"lootSettings", settings}}), "defaultLootLabelCollection", none, &rl);
        const views::View sv = views::derive(root("keen::SceneRandomLootResource", {{"lootSettings", settings},
                                                                                    {"lootContainer", list(st("keen::LootContainer", {{"lootSettingsIndex", leaf(TypeKind::Int)}}))}}),
                                             "sceneRandomLoot", none, &rl);
        CHECK(at(&lv, "lootSettings[].modifier.level.value").covered_by == "randomLoot.level.value" && at(&lv, "lootSettings[].modifier.level.value").exact);
        CHECK(at(&lv, "lootSettings[].modifier.level.mode").covered_by == "randomLoot.level.mode" && !at(&lv, "lootSettings[].modifier.level.mode").exact);
        CHECK(at(&sv, "lootSettings[].modifier.level.value").covered_by == "randomLoot.level.value" && at(&sv, "lootSettings[].modifier.level.value").exact);
        CHECK(at(&sv, "lootSettings[].modifier.level.mode").covered_by == "randomLoot.level.mode");
        // what no row maps stays uncovered: an element's id, the scene's chest list
        CHECK(at(&lv, "lootSettings[].id").path == "lootSettings[].id" && at(&lv, "lootSettings[].id").covered_by.empty());
        CHECK(at(&sv, "lootContainer[].lootSettingsIndex").path == "lootContainer[].lootSettingsIndex" && at(&sv, "lootContainer[].lootSettingsIndex").covered_by.empty());
        // another type with the same array member's name is no source of the registry
        const views::View other = views::derive(root("keen::OtherLootResource", {{"lootSettings", settings}}), "otherLoot", none, &rl);
        CHECK(at(&other, "lootSettings[].modifier.level.value").path == "lootSettings[].modifier.level.value" &&
              at(&other, "lootSettings[].modifier.level.value").covered_by.empty());
    }

    // ---- the catalog: every registry of the schema, a fixture registry with no code of its own, clashes
    {
        Schema schema = generated_schema();
        CHECK(schema.registries.count("items") && schema.registries.count("balance"));
        RegistrySpec creatures;  // a registry of a later lane, as its schema would give it
        creatures.name = "creatures";
        FieldSpec health;
        health.name = "health.perPlayer", health.type = FieldType::Float, health.applies = Applies::Now;
        creatures.fields[health.name] = health;
        schema.registries["creatures"] = creatures;
        const TypeDesc item = root("keen::ItemInfo", {{"maxStackSize", leaf(TypeKind::Int)}}, 1);
        const TypeDesc drops = root("keen::Drops", {{"x", leaf(TypeKind::Int)}}, 2);           // "drops" is a registry's name
        const TypeDesc q1 = root("keen::QuestResource", {{"x", leaf(TypeKind::Int)}}, 3);
        const TypeDesc q2 = root("keen::story::QuestResource", {{"y", leaf(TypeKind::Int)}}, 4);  // the same short name
        const TypeDesc q3 = root("keen::story::Quest", {{"z", leaf(TypeKind::Int)}}, 0xabcdef01);  // and its namespaced form too
        const views::Catalog c = views::catalog(schema, {q3, item, drops, q2, q1}, none, nullptr);
        for (const char* r : {"items", "recipes", "loot", "drops", "balance", "creatures"}) {
            CHECK(view(c, r).stable);
        }
        CHECK(at(c.find("creatures"), "health.perPlayer").kind == FieldKind::Float);
        CHECK(at(c.find("items"), "maxStack").path == "maxStack" && !at(c.find("items"), "maxStack").read_only);
        CHECK(c.find("itemInfo") && !view(c, "itemInfo").stable);
        CHECK(view(c, "drops").stable && c.find("keen") == nullptr);
        // keen::Drops cannot be "drops" (the registry's) and has no namespace of its own, so it gets a hash suffix. dev.32 J1b: three
        // types derive "quest", so none of them takes it (a later build that adds a type of the same short name never moves the
        // name to another type silently): "quest" is refused, naming the three; keen::QuestResource has no namespace, and the two
        // story types share their namespaced form "storyQuest", so each gets the hash form
        CHECK(type_of(c, "keen::Drops") == "drops_00000002" && c.find("drops_00000002") && !view(c, "drops_00000002").stable);
        CHECK(type_of(c, "keen::QuestResource") == "quest_00000003");
        CHECK(type_of(c, "keen::story::Quest") == "quest_abcdef01");
        CHECK(type_of(c, "keen::story::QuestResource") == "quest_00000004");
        CHECK(!c.find("quest") && !c.find("storyQuest"));
        CHECK(c.why_not("quest").find("more than one kind of game data") != std::string::npos &&
              c.why_not("quest").find("quest_00000003") != std::string::npos && c.why_not("quest").find("quest_abcdef01") != std::string::npos);
        CHECK(no_game_words(c.why_not("quest")) && c.why_not("itemInfo").empty() && c.why_not("nothing").empty());
        CHECK(type_of(c, "keen::ItemInfo") == "itemInfo");
        // an id field's view, by its target type
        const TypeDesc giver = root("keen::GiftResource", {{"item", ref("keen::ItemInfo")}, {"other", ref("keen::NotAResource")}}, 5);
        const views::Catalog d = views::catalog(schema, {giver, item}, none, nullptr);
        CHECK(at(d.find("gift"), "item").ref == "itemInfo");
        CHECK(at(d.find("gift"), "other").path == "other" && at(d.find("gift"), "other").ref.empty());
        // the JSON of the catalog
        const std::string text = views::views_json(c, {{"quest", 3}}).dump();
        CHECK(no_game_words(text));
        CHECK(text.find("\"creatures\"") != std::string::npos && text.find("\"stable\"") != std::string::npos &&
              text.find("\"advanced\"") != std::string::npos);
    }

    // ---- dev.32 J1b: name collisions: the alias table settles a contested name; a pinned name whose type is gone stays held
    {
        const Schema schema = generated_schema();
        const TypeDesc q1 = root("keen::QuestResource", {{"x", leaf(TypeKind::Int)}}, 3);
        const TypeDesc q2 = root("keen::story::QuestResource", {{"y", leaf(TypeKind::Int)}}, 4);
        const TypeDesc journal = root("keen::ui::Journal", {{"z", leaf(TypeKind::Int)}}, 6);
        const TypeDesc item = root("keen::ItemInfo", {{"maxStackSize", leaf(TypeKind::Int)}}, 1);
        views::Aliases a;
        a.types["quest"] = "keen::QuestResource";       // the name stays with the type that held it first
        a.types["journal"] = "keen::JournalResource";   // a type this build no longer has
        a.types["items"] = "keen::ItemInfo";            // a registry's name: never an advanced view's
        const views::Catalog c = views::catalog(schema, {q2, journal, item, q1}, a, nullptr);
        CHECK(type_of(c, "keen::QuestResource") == "quest" && c.why_not("quest").empty());
        CHECK(type_of(c, "keen::story::QuestResource") == "storyQuest");
        CHECK(!c.find("journal") && c.why_not("journal").find("not on this game build") != std::string::npos);
        CHECK(type_of(c, "keen::ui::Journal") == "uiJournal");  // "journal" is held for the type the table pins it to
        CHECK(view(c, "items").stable && type_of(c, "keen::ItemInfo") == "itemInfo");
        bool noted = false;
        for (const std::string& n : c.notes) noted = noted || (n.find("items") != std::string::npos && n.find("registry") != std::string::npos);
        CHECK(noted);  // the alias row that names a registry is not used, and says so
        // the catalog as JSON says, in Kiln words, which names collide and why (a maintainer's check reads it)
        const std::string text = views::views_json(c, {}).dump();
        CHECK(no_game_words(text) && text.find("\"collisions\"") != std::string::npos && text.find("\"journal\"") != std::string::npos);
        const views::Catalog d = views::catalog(schema, {q2, q1}, {}, nullptr);
        const views::json dj = views::views_json(d, {});
        bool quest_listed = false;
        for (const views::json& x : dj.value("collisions", views::json::array())) quest_listed = quest_listed || x["name"] == "quest";
        CHECK(quest_listed);
        // every advanced view carries its type's hash (an identifier, never a name), so two builds' catalogs compare
        bool hashed = false;
        for (const views::json& x : dj.value("views", views::json::array())) hashed = hashed || (x["tier"] == "advanced" && x.value("type", "") == "00000003");
        CHECK(hashed);
    }

    // ---- values in Kiln form
    {
        const views::Catalog c = views::catalog(generated_schema(), {quest(), root("keen::ItemInfo", {{"maxStackSize", leaf(TypeKind::Int)}}, 9)}, none, nullptr);
        const views::View* found = c.find("quest");
        CHECK(found != nullptr);
        const views::View& v = found ? *found : kNoView;
        CHECK(at(&v, "rewardItems[].item").ref == "itemInfo");
        std::string why;
        const views::RefFn refs = [](const std::string& view, const std::string& guid) -> std::optional<std::string> {
            if (view == "itemInfo" && guid == "00000000-0000-0000-0000-00000000000a") return std::string("game:wood");
            return std::nullopt;
        };
        auto val = views::kiln_value(v, at(&v, "kind"), views::json("Side_Quest"), refs, &why);
        CHECK(val && *val == "sideQuest");
        CHECK(!views::kiln_value(v, at(&v, "kind"), views::json("Nope"), refs, &why) && why.find("quest.kind") != std::string::npos);
        CHECK(no_game_words(why) && why.find("Nope") == std::string::npos);
        val = views::kiln_value(v, at(&v, "tags"), views::json::parse(R"(["Gather"])"), refs, &why);
        CHECK(val && *val == views::json::parse(R"(["gather"])"));
        val = views::kiln_value(v, at(&v, "tags"), views::json::parse(R"(["Gather", 64])"), refs, &why);
        CHECK(!val);  // a bit Kiln has no name for
        val = views::kiln_value(v, at(&v, "rewardItems"),
                                views::json::parse(R"([{"item": "00000000-0000-0000-0000-00000000000a", "count": 2}, {"item": "none", "count": 1}])"), refs, &why);
        CHECK(val && *val == views::json::parse(R"([{"item": "game:wood", "count": 2}, {"item": null, "count": 1}])"));
        val = views::kiln_value(v, at(&v, "rewardItems[].item"), views::json("00000000-0000-0000-0000-0000000000ff"), refs, &why);
        CHECK(val && *val == "00000000-0000-0000-0000-0000000000ff");  // no view entry for it: the GUID text stays
        val = views::kiln_value(v, at(&v, "duration"), views::json(2.5), refs, &why);
        CHECK(val && *val == 2.5);
        val = views::kiln_value(v, at(&v, "xpReward"), views::json("text"), refs, &why);
        CHECK(!val && !why.empty());
        CHECK(!views::kiln_value(v, at(&v, "events"), views::json::array(), refs, &why) && !why.empty());
        val = views::kiln_value(v, at(&v, "stageXp"), views::json::parse("[1, 2, 3, 4]"), refs, &why);
        CHECK(val && val->size() == 4);
    }

    // ---- Codex R4-02/R4-04: a conversion given a budget (a batch's answer: what it has left) charges each value as it makes it, exactly
    // the text dump writes of it (a list's brackets and commas, an element's braces, keys and members, a reference's Kiln id, a
    // float's digits): a value that fits is made whole with nothing left over, one byte less refuses it, and a long list stops at the
    // element that goes over (its references looked up no further)
    {
        const views::Catalog c = views::catalog(generated_schema(), {quest(), root("keen::ItemInfo", {{"maxStackSize", leaf(TypeKind::Int)}}, 9)}, none, nullptr);
        const views::View* found = c.find("quest");
        CHECK(found != nullptr);
        const views::View& v = found ? *found : kNoView;
        size_t looked = 0;
        const views::RefFn refs = [&looked](const std::string&, const std::string&) -> std::optional<std::string> {
            ++looked;
            return std::string("game:an_item_whose_kiln_id_is_longer_than_its_guid_text");
        };
        views::json game = views::json::array();
        for (int k = 0; k < 2000; ++k) game.push_back({{"item", "00000000-0000-0000-0000-00000000000a"}, {"count", k}});
        std::string why;
        const auto whole = views::kiln_value(v, at(&v, "rewardItems"), game, refs, &why);
        CHECK(whole && whole->size() == 2000 && looked == 2000 && whole->dump().size() > game.dump().size());  // the references grew
        const size_t text = whole ? whole->dump().size() : 0;
        views::Budget exact{text}, less{text - 1}, short_{4000};
        looked = 0;
        const auto fits = views::kiln_value(v, at(&v, "rewardItems"), game, refs, &why, {}, nullptr, &exact);
        CHECK(fits && *fits == *whole && exact.left == 0 && !exact.over && looked == 2000);
        CHECK(!views::kiln_value(v, at(&v, "rewardItems"), game, refs, &why, {}, nullptr, &less) && less.over);
        looked = 0;
        CHECK(!views::kiln_value(v, at(&v, "rewardItems"), game, refs, &why, {}, nullptr, &short_) && short_.over);
        const size_t one = (*whole)[0].dump().size();  // elements 0-9 are one byte shorter (their count's digits)
        CHECK(looked > 0 && looked <= 4000 / one + 2 && looked < 100);  // stopped at the element that went over
        // every kind of leaf, charged exactly
        const std::vector<std::pair<std::string, views::json>> leaves = {
            {"duration", 2.5}, {"duration", 2.0}, {"duration", 1e+20}, {"duration", 0.1}, {"duration", -0.0}, {"duration", 123456789.125},
            {"duration", 1e-7}, {"weight", 3.0}, {"xpReward", -12}, {"xpReward", 18446744073709551615ull}, {"repeatable", true},
            {"repeatable", 0}, {"kind", "Side_Quest"}, {"tags", views::json::parse(R"(["Combat", "Gather"])")}, {"stageXp", views::json::parse("[1, 22, 333, 4]")},
            {"debugName", "a \"quoted\" name\twith\\ escapes \u0001 and \u00e9"}, {"debugName", ""}, {"rewardItems", views::json::array()},
            {"setup.giver", "none"}};
        for (const auto& [f, g] : leaves) {
            const views::ViewField* row = v.field(f);
            CHECK(row != nullptr);
            if (!row) continue;
            const auto val = views::kiln_value(v, *row, g, refs, &why);
            CHECK(val.has_value());
            if (!val) continue;
            const size_t n = val->dump().size();
            views::Budget b{n}, b1{n - 1};
            const auto got = views::kiln_value(v, *row, g, refs, &why, {}, nullptr, &b);
            CHECK(got && *got == *val && b.left == 0);
            CHECK(!views::kiln_value(v, *row, g, refs, &why, {}, nullptr, &b1) && b1.over);
            if (!got || b.left) std::printf("  %s %s: charged %zu of %zu\n", f.c_str(), g.dump().c_str(), n - b.left, n);
        }
        // one element of a list at a time, as the list gives it
        views::Conv conv;
        views::Budget each{SIZE_MAX};
        const auto first = views::kiln_element(v, at(&v, "rewardItems"), game[0], refs, &why, {}, &conv, &each);
        CHECK(first && *first == (*whole)[0] && SIZE_MAX - each.left == (*whole)[0].dump().size());
        CHECK(!views::kiln_element(v, at(&v, "xpReward"), views::json(1), refs, &why, {}, &conv, &each));  // not a list
    }

    // ---- dev.32 J1d: a member that holds one of several kinds of value (a template's components): a variant field with its kinds'
    // Kiln names, a catalog per kind, nested variants, covers through the template's component rows, member paths, values
    {
        const map::RegMap rm = template_regmap();
        const views::View v = views::derive(tmpl_type(), "template", none, &rm);
        const views::ViewField& comps = *v.field("components");
        CHECK(comps.kind == FieldKind::List && comps.element == FieldKind::Variant && comps.variant() && comps.reason.empty());
        std::vector<std::string> names;
        for (const auto& k : comps.kinds) names.push_back(k.name);
        CHECK((names == std::vector<std::string>{"colliderResourceComponent", "component", "ecsHealth", "level", "lifeTime", "otherHealth"}));
        CHECK(kind(comps, "lifeTime").type == "keen::ecs::LifeTime" && kind(comps, "lifeTime").hash == 0x101);
        // two types of one last name: neither takes it, each its namespaced form, and the name is refused naming them
        CHECK(!comps.kind_named("health") && comps.kinds_refused.count("health") &&
              comps.kinds_refused.at("health").find("ecsHealth, otherHealth") != std::string::npos);
        CHECK(comps.covered_by.empty() && comps.covers.empty());  // a component row (impacts.kind) names a kind, not a field
        const std::string fj = views::fields_json(v).dump();
        CHECK(no_game_words(fj) && fj.find("\"element\":\"variant\"") != std::string::npos && fj.find("\"lifeTime\"") != std::string::npos &&
              fj.find("LifeTime") == std::string::npos);

        // one kind's catalog: its fields from the view's root, covered by the registry rows that name the component
        const views::KindView life = views::derive_kind(v, comps, kind(comps, "lifeTime"), kind_type("keen::ecs::LifeTime"), none, &rm);
        CHECK(life.prefix == "components[lifeTime]" && life.game_prefix == "components[keen::ecs::LifeTime]" && life.field == "components");
        const views::ViewField& lt = kat(life, "components[lifeTime].lifeTime");
        CHECK(lt.kind == FieldKind::Time && lt.game == "components[keen::ecs::LifeTime].lifeTime");
        CHECK(lt.covered_by == "impacts.lifetime" && lt.exact && lt.entry && lt.covers.empty());
        const std::string kj = views::kind_fields_json(life).dump();
        CHECK(no_game_words(kj) && kj.find("\"kind\":\"lifeTime\"") != std::string::npos && kj.find("\"coveredBy\":\"impacts.lifetime\"") != std::string::npos);
        // an element of a list a row maps one index of: one cover per index, the generic row itself uncovered
        const views::KindView level = views::derive_kind(v, comps, kind(comps, "level"), kind_type("keen::ecs::Level"), none, &rm);
        const views::ViewField& ds = kat(level, "components[level].dataStorage");
        CHECK(ds.kind == FieldKind::List && ds.element == FieldKind::Int && ds.covered_by.empty() && ds.covers.size() == 2);
        CHECK(cover_at(ds, "components[level].dataStorage[0]") && cover_at(ds, "components[level].dataStorage[0]")->by == "creatures.level" &&
              cover_at(ds, "components[level].dataStorage[0]")->exact && cover_at(ds, "components[level].dataStorage[0]")->entry);
        CHECK(cover_at(ds, "components[level].dataStorage[1]") && cover_at(ds, "components[level].dataStorage[1]")->by == "creatures.levelMax");
        // a variant inside a kind (a collider's shapes): its kinds, their catalogs, a row through both selectors
        const views::KindView crc = views::derive_kind(v, comps, kind(comps, "colliderResourceComponent"), kind_type("keen::ecs::ColliderResourceComponent"), none, &rm);
        const views::ViewField& da = kat(crc, "components[colliderResourceComponent].colliders[].dataArray");
        CHECK(da.kind == FieldKind::List && da.element == FieldKind::Variant && da.kind_named("sphereColliderData") && da.kind_named("boxColliderData"));
        CHECK(da.game == "components[keen::ecs::ColliderResourceComponent].colliders[].dataArray");
        const views::KindView sphere = views::derive_kind(v, da, kind(da, "sphereColliderData"), kind_type("keen::ecs::SphereColliderData"), none, &rm);
        const views::ViewField& radius = kat(sphere, "components[colliderResourceComponent].colliders[].dataArray[sphereColliderData].shape");
        CHECK(radius.kind == FieldKind::Float && radius.covered_by.empty() && radius.covers.size() == 1);
        const views::Cover* rc = cover_at(radius, "components[colliderResourceComponent].colliders[0].dataArray[sphereColliderData].shape");
        CHECK(rc && rc->by == "impacts.radius" && rc->exact && rc->entry);
        // which of them an edit through the view can take: exact rows over the registry's own entries whose fields take edits
        Schema schema = generated_schema();
        std::vector<views::ViewField> lf = life.fields, rf = sphere.fields, df = level.fields;
        views::mark_writable(&lf, schema), views::mark_writable(&rf, schema), views::mark_writable(&df, schema);
        CHECK(!lf[0].read_only);
        CHECK(rf[0].path == radius.path && rf[0].read_only && rf[0].covers.size() == 1 && rf[0].covers[0].writable);
        CHECK(df[0].read_only && df[0].covers.size() == 2 && df[0].covers[0].writable);
        CHECK(views::kind_fields_json(sphere).dump().find("\"writable\"") == std::string::npos);  // not marked: no schema given

        // member paths of Kiln paths through kinds: the walker's "[<type>#<k>]", indices kept
        std::vector<views::TypeCheck> checks;
        std::string why;
        auto gp = views::concrete_game_path("template", lt, "components[lifeTime#1].lifeTime", &checks, &why);
        CHECK(gp && *gp == "components[keen::ecs::LifeTime#1].lifeTime" && checks.empty());
        gp = views::concrete_game_path("template", radius, "components[colliderResourceComponent].colliders[1].dataArray[sphereColliderData#2].shape", &checks, &why);
        CHECK(gp && *gp == "components[keen::ecs::ColliderResourceComponent#0].colliders[1].dataArray[keen::ecs::SphereColliderData#2].shape");
        CHECK(!views::concrete_game_path("template", lt, "components[lifeTime#x].lifeTime", &checks, &why) && why.find("#k") != std::string::npos);
        CHECK(!views::concrete_game_path("template", radius, "components[colliderResourceComponent].colliders[a].dataArray[sphereColliderData].shape", &checks, &why));
        CHECK(views::kind_generic("components[lifeTime#1].dataStorage[2]") == "components[lifeTime].dataStorage[]");
        std::string var, k, rest;
        CHECK(views::last_kind("components[colliderResourceComponent].colliders[].dataArray[sphereColliderData].shape", &var, &k, &rest) &&
              var == "components[colliderResourceComponent].colliders[].dataArray" && k == "sphereColliderData" && rest == "shape");
        CHECK(views::last_kind("components[lifeTime]", &var, &k, &rest) && var == "components" && k == "lifeTime" && rest.empty());
        CHECK(!views::last_kind("rewardItems[].count", &var, &k, &rest));

        // values: a list of variants as objects with "$kind", each through its kind's fields; null an empty variant
        std::map<std::string, std::shared_ptr<views::KindView>> made;
        const views::KindFn kinds = [&](const views::ViewField& f, const views::Kind& kd, std::string*) -> const views::KindView* {
            auto& m = made[f.path + "[" + kd.name + "]"];
            if (!m) m = std::make_shared<views::KindView>(views::derive_kind(v, f, kd, kind_type(kd.type), none, &rm));
            return m.get();
        };
        const views::RefFn refs = [](const std::string&, const std::string&) { return std::nullopt; };
        auto val = views::kiln_value(v, comps, views::json::parse(R"([{"$type": "keen::ecs::LifeTime", "lifeTime": 5.0},
            {"$type": "keen::ecs::Level", "dataStorage": [3, 9]}, null,
            {"$type": "keen::ecs::ColliderResourceComponent", "colliders": [{"dataArray": [{"$type": "keen::ecs::SphereColliderData", "shape": 2.5}]},
                                                                            {"dataArray": []}]}])"), refs, &why, kinds);
        CHECK(val && *val == views::json::parse(R"([{"$kind": "lifeTime", "lifeTime": 5.0}, {"$kind": "level", "dataStorage": [3, 9]}, null,
            {"$kind": "colliderResourceComponent", "colliders": [{"dataArray": [{"$kind": "sphereColliderData", "shape": 2.5}]}, {"dataArray": []}]}])"));
        CHECK(!views::kiln_value(v, comps, views::json::parse(R"([{"$type": "keen::ecs::Unknown"}])"), refs, &why, kinds) &&
              why.find("kind of value Kiln has no name for") != std::string::npos && no_game_words(why));
        CHECK(!views::kiln_value(v, comps, views::json::parse(R"([{"$type": "keen::ecs::LifeTime"}])"), refs, &why, {}) && !why.empty());  // no catalogs
        val = views::kind_object(v, life, views::json::parse(R"({"$type": "keen::ecs::LifeTime", "lifeTime": 1.5})"), refs, &why, kinds);
        CHECK(val && *val == views::json::parse(R"({"$kind": "lifeTime", "lifeTime": 1.5})"));
        val = views::kind_value(v, level, ds, views::json::parse("[4, 8]"), refs, &why, kinds);
        CHECK(val && *val == views::json::parse("[4, 8]"));

        // one member holding a kind: the member is read, its kind a check
        const TypeDesc shaped = root("keen::ShapeResource", {{"a", st("keen::Holder", {{"shape", variant({{"keen::ecs::SphereColliderData", 0x201}})}})}}, 0x777);
        const views::View sv = views::derive(shaped, "shape", none, nullptr);
        const views::ViewField& one = *sv.field("a.shape");
        CHECK(one.kind == FieldKind::Variant && one.kind_named("sphereColliderData"));
        const views::KindView sk = views::derive_kind(sv, one, kind(one, "sphereColliderData"), kind_type("keen::ecs::SphereColliderData"), none, nullptr);
        CHECK(sk.game_prefix == "a.shape[=keen::ecs::SphereColliderData]");
        checks.clear();
        gp = views::concrete_game_path("shape", kat(sk, "a.shape[sphereColliderData].shape"), "a.shape[sphereColliderData].shape", &checks, &why);
        CHECK(gp && *gp == "a.shape.shape" && checks.size() == 1 && checks[0].path == "a.shape" && checks[0].type == "keen::ecs::SphereColliderData");
        CHECK(!views::concrete_game_path("shape", kat(sk, "a.shape[sphereColliderData].shape"), "a.shape[sphereColliderData#1].shape.radius", &checks, &why));
        val = views::kiln_value(sv, one, views::json::parse(R"({"$type": "keen::ecs::SphereColliderData", "shape": 0.5})"), refs, &why,
                                [&](const views::ViewField& f, const views::Kind& kd, std::string*) -> const views::KindView* {
                                    return f.path == "a.shape" && kd.name == "sphereColliderData" ? &sk : nullptr;
                                });
        CHECK(val && *val == views::json::parse(R"({"$kind": "sphereColliderData", "shape": 0.5})"));

        // the alias table: a pinned kind keeps its name (the other type of that name its namespaced form, nothing refused), a pinned
        // kind whose type the build lacks is held and refused, a renamed member inside a kind follows its pin
        views::Aliases a;
        std::vector<std::string> errs;
        CHECK(views::load_aliases(views::json::parse(R"({"views": 1,
            "kinds": {"template": {"components": {"health": "keen::ecs::Health", "gone": "keen::ecs::Gone"}}},
            "fields": {"template": {"components[lifeTime].life": "components[keen::ecs::LifeTime].lifeTime"}}})"), &a, &errs) && errs.empty());
        const views::View pv = views::derive(tmpl_type(), "template", a, nullptr);
        const views::ViewField& pc = *pv.field("components");
        CHECK(kind(pc, "health").type == "keen::ecs::Health" && kind(pc, "otherHealth").type == "keen::other::Health" && !pc.kinds_refused.count("health"));
        CHECK(!pc.kind_named("gone") && pc.kinds_refused.count("gone") && pc.kinds_refused.at("gone").find("not on this game build") != std::string::npos);
        const views::KindView pl = views::derive_kind(pv, pc, kind(pc, "lifeTime"), kind_type("keen::ecs::LifeTime"), a, nullptr);
        CHECK(kat(pl, "components[lifeTime].life").game == "components[keen::ecs::LifeTime].lifeTime" && !pl.field_at("components[lifeTime].lifeTime"));
        CHECK(!views::load_aliases(views::json::parse(R"({"views": 1, "kinds": {"template": {"components": {"Bad Name": "keen::X"}}}})"), &a, &errs));
        errs.clear();
        CHECK(!views::load_aliases(views::json::parse(R"({"views": 1, "kinds": {"template": {"components": {"a": "keen::X", "b": "keen::X"}}}})"), &a, &errs));
        errs.clear();

        // the catalog: a registry whose entries are an advanced view's names it (entryView), the catalog file lists each variant
        // field's kinds with their type hashes, and a registry's write is only possible through its own entries
        Schema s2 = generated_schema();
        const views::Catalog c = views::catalog(s2, {tmpl_type()}, none, &rm);
        CHECK(c.find("impacts") && c.find("impacts")->entry_view == "template" && c.find("creatures") && c.find("creatures")->entry_view == "template");
        CHECK(c.find("items") && c.find("items")->entry_view.empty());  // no item view in this catalog
        const views::json vj = views::views_json(c, {}, true);
        bool listed = false;
        for (const auto& x : vj["views"])
            if (x["name"] == "template") listed = x["kinds"]["components"]["lifeTime"] == "00000101" && x["kindsRefused"]["components"].contains("health");
        CHECK(listed && no_game_words(vj.dump()));
        CHECK(views::views_json(c, {}).dump().find("\"kinds\"") == std::string::npos);
    }

    // ---- selectors
    CHECK(views::selects("game:quest_main", "game:quest_main", "Quest_Main"));
    CHECK(views::selects("game:quest_*", "game:quest_main", "Quest_Main"));
    CHECK(views::selects("*", "game:quest_main", ""));
    CHECK(views::selects("Quest_Main", "game:quest_main", "Quest_Main"));
    CHECK(views::selects("quest_main", "game:quest_main", "Quest_Main"));
    CHECK(!views::selects("game:other", "game:quest_main", "Quest_Main"));
    CHECK(!views::selects("", "game:quest_main", "Quest_Main"));

    // ---- review of J1d (G3b): a resource in several parts (a world scene's chunks: one GUID, part = z * 40 + x, the last part the
    // global chunk) is one entry per part. Each resource gets the id ids() gives it over the resources' part 0 in the listing's order
    // (a listing without parts keeps every id it had; a resource listed without its part 0 comes after those, named by its first
    // part); part k is "<its id>.p<k>", a clash suffix staying last; a part id another entry holds takes its GUID's hex as the suffix
    {
        const views::View scene = views::derive(root("keen::SceneEntityChunkResource", {{"debugName", leaf(TypeKind::Text)}}), "sceneEntityChunk", none, nullptr);
        const std::string g1 = "00000000-0000-0000-0000-0000000000a1", g2 = "00000000-0000-0000-0000-0000000000b2",
                          g3 = "00000000-0000-0000-0000-0000000000c3", g4 = "00000000-0000-0000-0000-0000000000d4";
        // no parts: the same ids as ids()
        const std::vector<map::GameEntry> flat = {{g1, "Scene_World", 0, {}}, {g2, "Scene_World", 0, {}}};
        CHECK(views::part_ids(scene, none, flat, {0, 0}, nullptr) == views::ids(scene, none, flat, nullptr));
        // g1 in three parts, listed out of order with g2 (a second resource of the same name: a clash suffix), g3 only in part 3, g4
        // a real entry named like g1's first part id
        const std::vector<map::GameEntry> listed = {{g1, "Scene_World", 0, {}}, {g2, "Scene_World", 0, {}}, {g1, "", 0, {}},
                                                    {g1, "", 0, {}},             {g3, "Orphan", 0, {}},      {g2, "", 0, {}},
                                                    {g4, "Scene_World.p1", 0, {}}};
        const std::vector<uint32_t> parts = {0, 0, 2, 1600, 3, 1, 0};
        const auto ids = views::part_ids(scene, none, listed, parts, nullptr);
        CHECK(ids.size() == listed.size());
        if (ids.size() == listed.size()) {
            CHECK(ids[0] == "game:scene_world" && ids[1] == "game:scene_world~00000000");  // part 0: the ids they always had
            CHECK(ids[3] == "game:scene_world.p1600");                                     // the global chunk
            CHECK(ids[5] == "game:scene_world.p1~00000000");                               // the suffix stays last
            CHECK(ids[4] == "game:orphan.p3");                                             // a resource without its part 0
            CHECK(ids[6] == "game:scene_world.p1");                                        // a real entry keeps its name
            CHECK(ids[2] == "game:scene_world.p2");
            std::set<std::string> distinct(ids.begin(), ids.end());
            CHECK(distinct.size() == ids.size());
            for (const auto& id : ids) CHECK(map::is_kiln_id(id));
        }
        // a part id a real entry holds: the part takes its GUID's hex as the suffix
        const auto taken = views::part_ids(scene, none, {{g4, "Scene_World.p1", 0, {}}, {g1, "Scene_World", 0, {}}, {g1, "", 0, {}}}, {0, 0, 1}, nullptr);
        CHECK(taken.size() == 3 && taken[0] == "game:scene_world.p1" && taken[1] == "game:scene_world" && taken.size() == 3 &&
              taken[2] == "game:scene_world.p1~00000000");
    }

    // ---- review of J1d: the alias table's ids rows of a view whose name has capitals (itemInfo, npcDialog, actorSequence: most
    // advanced views) name its entries too (load_aliases keeps their keys in lower case; the pins were looked up under the view's
    // name as written, so none applied)
    {
        views::Aliases a;
        std::vector<std::string> errs;
        const std::string g = "00000000-0000-0000-0000-0000000000e5";
        CHECK(views::load_aliases(views::json::parse(R"({"views": 1, "ids": {"pinned": {"itemInfo|)" + g +
                                                         R"(": "game:kept_name"}, "removed": {"itemInfo|game:gone_name": "1287369"}}})"),
                                  &a, &errs) &&
              errs.empty());
        const views::View item = views::derive(root("keen::ItemInfo", {{"debugName", leaf(TypeKind::Text)}}), "itemInfo", a, nullptr);
        const auto got = views::ids(item, a, {{g, "Renamed", 0, {}}, {"00000000-0000-0000-0000-0000000000e6", "Gone_Name", 0, {}}}, nullptr);
        CHECK(got.size() == 2 && got[0] == "game:kept_name");  // the pin holds
        CHECK(got.size() == 2 && got[1] != "game:gone_name");  // a removed id is never given again
    }

    // ---- review of J1d: a registry's entries are a view's entries only where the registry's ids are the view's: a resource registry
    // of the view's type that names entries as the view does, or one keyed by the templates (impacts, creatures, storage). items
    // (clash suffixes from objectId, its own unnamed form and pins) and abilities (named by their first sub-sequence) have ids of
    // their own over the same resources, so one id can name another entry there: their rows are no entries of the view (no entry
    // view, nothing writable through it), and an edit through the view never becomes their edit
    {
        map::RegMap rm = template_regmap();
        rm.registries["items"] = items_regmap().registries.at("items");
        std::vector<std::string> errs;
        map::load_common(map::json::parse(R"({"regmap": 1, "registry": "perks",
            "entries": {"kind": "resource", "resourceType": "keen::Perk", "name": "debugName", "unnamed": "perk_%.8s"},
            "rows": {"armor.enabled": {"paths": ["perkArmorSetup.isSet"], "conv": "bool", "read": "now", "backend": "live"}}})"),
                         &rm.registries["perks"], &errs);
        map::load_common(map::json::parse(R"({"regmap": 1, "registry": "abilities",
            "entries": {"kind": "resource", "resourceType": "keen::actor::ActorSequenceResource", "name": "subSequences[0].name", "unnamed": "ability_%.8s"},
            "rows": {"length": {"paths": ["subSequences[0].length"], "conv": "time", "read": "now", "backend": "live"}}})"),
                         &rm.registries["abilities"], &errs);
        for (const auto& e : errs) std::printf("regmap fixture: %s\n", e.c_str());
        const TypeDesc item = root("keen::ItemInfo", {{"debugName", leaf(TypeKind::Text)}, {"objectId", leaf(TypeKind::Guid)}, {"maxStackSize", leaf(TypeKind::Int)}}, 0x2222);
        const TypeDesc perk = root("keen::Perk", {{"debugName", leaf(TypeKind::Text)}, {"perkArmorSetup", st("keen::PerkArmorSetup", {{"isSet", leaf(TypeKind::Bool)}})}}, 0x3333);
        const TypeDesc seq = root("keen::actor::ActorSequenceResource",
                                  {{"debugName", leaf(TypeKind::Text)}, {"subSequences", list(st("keen::actor::SubSequence", {{"name", leaf(TypeKind::Text)}, {"length", leaf(TypeKind::Time)}}))}},
                                  0x4444);
        const views::Catalog c = views::catalog(generated_schema(), {tmpl_type(), item, perk, seq}, none, &rm);
        CHECK(c.find("impacts") && c.find("impacts")->entry_view == "template" && c.find("perks") && c.find("perks")->entry_view == "perk");
        CHECK(c.find("items") && c.find("items")->entry_view.empty());
        CHECK(c.find("abilities") && c.find("abilities")->entry_view.empty());
        const views::ViewField& stack = at(c.find("itemInfo"), "maxStackSize");
        CHECK(stack.covered_by == "items.maxStack" && stack.exact);  // still the stable way to the same data
        CHECK(!stack.entry && stack.read_only);                         // but no edit through the view
        const views::ViewField& length = at(c.find("actorSequence"), "subSequences[].length");
        CHECK(length.covers.size() == 1 && length.covers[0].by == "abilities.length" && !length.covers[0].entry && !length.covers[0].writable);
        const views::ViewField& armor = at(c.find("perk"), "perkArmorSetup.isSet");
        CHECK(armor.covered_by == "perks.armor.enabled" && armor.entry && !armor.read_only);  // the perk view names perks as perks does
    }

    // ---- review of J1d: one id table. The template view's ids and the template registries' (impacts, creatures and storage are
    // keyed by Kiln's table of every template) follow one rule but had two pin tables: the registries the build record's
    // (renames, clash suffixes under "templates|<guid>"), the view the alias table's. After a game update that lists templates in
    // another order, a pinned template had one id in the registries and another in the view (Template, an edit through the view
    // and an id read from one into the other then named another template). The view takes the record's pins and removals; the
    // alias table's ids rows for it are not used, and say so
    {
        map::RegMap rm = template_regmap();
        const std::string g1 = "a1a1a1a1-0000-4000-8000-000000000001", g2 = "b2b2b2b2-0000-4000-8000-000000000002";
        rm.build.aliases.pinned["templates|" + g1] = "game:projectile~a1a1a1a1";  // the proven build listed g2 first
        rm.build.aliases.removed["templates|game:projectile_old"] = "1287369";
        views::Aliases a;
        std::vector<std::string> errs;
        CHECK(views::load_aliases(views::json::parse(R"({"views": 1, "ids": {"pinned": {"template|)" + g2 + R"(": "game:elsewhere"}}})"), &a, &errs) &&
              errs.empty());
        const views::Catalog c = views::catalog(generated_schema(), {tmpl_type()}, a, &rm);
        const views::View& t = view(c, "template");
        CHECK(t.id_registry == "templates");
        const std::vector<map::GameEntry> listed = {{g1, "Projectile", 0, {}}, {g2, "Projectile", 0, {}}, {"c3c3c3c3-0000-4000-8000-000000000003", "Projectile_Old", 0, {}}};
        std::vector<std::string> notes;
        const auto got = views::ids(t, a, listed, &notes, &rm);
        map::EntrySource templates;
        templates.kind = map::EntryKind::Resource, templates.resource_type = "keen::ecs::TemplateResource", templates.name = "name", templates.unnamed = "template_%.8s";
        const auto registry = map::assign_ids("templates", templates, rm.build.aliases, listed, nullptr, nullptr);
        CHECK(got == registry);  // one id per template, in the view and in the registries
        CHECK(got.size() == 3 && got[0] == "game:projectile~a1a1a1a1" && got[1] == "game:projectile" && got[2] != "game:projectile_old");
        bool said = false;
        for (const auto& n : notes) said = said || (n.find("ids.pinned.template|" + g2) != std::string::npos && n.find("not used") != std::string::npos);
        CHECK(said);
        // a view whose ids are no registry's keeps the alias table's rows (and without a regmap the template view too)
        CHECK(views::ids(t, a, listed, nullptr, nullptr)[1] == "game:elsewhere");
        CHECK(view(views::catalog(generated_schema(), {quest()}, none, &rm), "quest").id_registry.empty());
    }

    std::printf("registry-views-test: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
