// SPDX-License-Identifier: MIT
// kiln.content, host test (dev.32 round 3, lane G7): the creatures registry's taming fields written live over kiln.gamedata's
// templates section, on the real store, IR and composition and the repository's regmap rows (every build row ok):
//   - creatures.tameable (conv flag, bind_flag): false clears the Tameable bit and leaves the others; true sets it only on a
//     template with a pet interaction sequence, else refused "the game cannot tame it"; revert puts the game's mask back;
//   - creatures.favoriteBait (conv ref, bind_ref, generic for scalar ref rows): another bait template's GUID written into the
//     16-byte reference; an id the stage does not know refused; a template that is no bait refused by the row's rule; revert;
#define main registry_live_baseline_main
#include "registry_live_test.cpp"
#undef main
#include "services/kiln_registry_live.h"

namespace {
constexpr uint32_t DOG = 0xd0d0d0d1u, FISH = 0xf15f15f1u;
constexpr size_t DOG_AT = 0x60000, FISH_AT = 0x61000;
constexpr size_t FEAT = 0x10, SEQ = 0x20, BAIT = 0x40;  // Wildlife.enabledFeatures (u8), its pet sequence (16), its favourite food (16)
const uint8_t DOG_G[16] = {0xd0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
const uint8_t FISH_G[16] = {0xf1, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
const uint8_t DOG_BAIT[16] = {0x21, 0xeb, 0x90, 0xbe, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
const uint8_t CAT_BAIT[16] = {0x49, 0x36, 0x99, 0x04, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2};
const uint8_t ROCK[16] = {0x77, 0x77, 0x77, 0x77, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3};
const uint8_t SEQUENCE[16] = {0x2e, 0x70, 0xd8, 0x13, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4};
constexpr uint32_t GD_TEMPLATES = 16 + 9;
constexpr uint8_t ROAMING = 1u << 0, FLEE = 1u << 1, TAMEABLE = 1u << 3, RUN_AWAY = 1u << 4;

std::shared_ptr<EnumInfo> features() {
    auto en = std::make_shared<EnumInfo>();
    en->values = {{"Roaming", 0}, {"Flee", 1}, {"Hide", 2}, {"Tameable", 3}, {"RunAway", 4}};
    return en;
}
GdValueSlot slot(uintptr_t addr, Field f, uint32_t id, int32_t field) {
    GdValueSlot s;
    s.addr = addr, s.f = std::move(f), s.kind = GD_TEMPLATES, s.id = id, s.field = field;
    return s;
}
void sections() {
    GdSectionFake& T = g_gd_sections[KILN_GD_TEMPLATES];
    T = GdSectionFake{};
    Field feat;
    feat.bytes = 1, feat.vt = KILN_CV_INT, feat.enum_kind = KILN_CONTENT_FLAGS, feat.en = features(), feat.writable = true;
    Field ref;
    ref.bytes = 16, ref.vt = KILN_CV_GUID, ref.ref = true, ref.writable = true, ref.type_name = "keen::ecs::TemplateReference";
    for (auto [id, at, g] : {std::tuple{DOG, DOG_AT, DOG_G}, std::tuple{FISH, FISH_AT, FISH_G}}) {
        Entry e;
        e.id = id, e.addr = A(at), e.name = id == DOG ? "Animal_Wildlife_Dog_05_white_AG2" : "Animal_Wildlife_Fish_Small01";
        T.entries[guid_text(g)] = e;
        T.slots[{id, "Wildlife.enabledFeatures"}] = slot(A(at + FEAT), feat, id, 1);
        T.slots[{id, "Wildlife.tamingPetInteractionSequence"}] = slot(A(at + SEQ), ref, id, 2);
        T.slots[{id, "Wildlife.tamingSetup.favoriteFood"}] = slot(A(at + BAIT), ref, id, 3);
    }
}
void world_bytes() {
    world();
    sections();
    mem<uint8_t>(DOG_AT + FEAT, ROAMING | FLEE | TAMEABLE | RUN_AWAY);
    mem<uint8_t>(FISH_AT + FEAT, ROAMING | FLEE | RUN_AWAY);
    for (int i = 0; i < 16; ++i)
        mem<uint8_t>(DOG_AT + SEQ + i, SEQUENCE[i]), mem<uint8_t>(DOG_AT + BAIT + i, DOG_BAIT[i]), mem<uint8_t>(FISH_AT + SEQ + i, 0),
            mem<uint8_t>(FISH_AT + BAIT + i, 0);
}
registry::BaseModel tbase() {
    registry::BaseModel b = base();
    registry::BaseModel::Entry dog, fish;
    dog.id = "game:animal_wildlife_dog_05_white_ag2";
    dog.fields["tameable"] = registry::Value::boolean(true), dog.fields["favoriteBait"] = registry::Value::text("game:foodbait_t2_dog");
    fish.id = "game:animal_wildlife_fish_small01";
    fish.fields["tameable"] = registry::Value::boolean(false);
    b.registries["creatures"].push_back(dog);
    b.registries["creatures"].push_back(fish);
    return b;
}
void stage() {
    const registry::Schema& sc = registry_schema();
    RegistryLive in;
    in.schema = std::make_shared<const registry::Schema>(sc);
    in.on_world_thread = [](uint32_t) { return true; };
    in.regmap = g_regmap;
    in.base = tbase();
    in.result = registry::compose(sc, in.base, {}, {});
    in.report = [](const registry::Result& r, bool) { g_last_report = r, ++g_reports; };
    in.ids["creatures|game:animal_wildlife_dog_05_white_ag2"] = guid_text(DOG_G);
    in.ids["creatures|game:animal_wildlife_fish_small01"] = guid_text(FISH_G);
    in.ids["templates|game:foodbait_t2_dog"] = guid_text(DOG_BAIT), in.ids["templates|game:foodbait_t2_cat"] = guid_text(CAT_BAIT);
    in.ids["templates|game:rock_t1_small"] = guid_text(ROCK);
    for (const char* f : {"creatures.tameable", "creatures.favoriteBait"}) in.decoded.insert(f);
    registry_live_install(std::move(in));
}
void fresh() {
    world_bytes();
    stage();
    registry_live_world_begin();
}
std::string doc_of(const std::string& mod, const std::string& edits) { return "{\"ir\":1,\"mod\":\"" + mod + "\",\"stage\":\"alter\",\"edits\":" + edits + "}"; }
uint64_t change(KilnOwner owner, const std::string& mod, const std::string& edits, RegistryLiveReply* reply) {
    uint64_t h = 0;
    check(registry_live_begin(owner, mod, 4, &h) == KILN_OK, "begin");
    check(registry_live_submit(owner, h, doc_of(mod, edits), reply, nullptr) == KILN_OK, "submit");
    registry_live_commit(owner, h, reply);
    return h;
}
std::string read(const std::string& id, const std::string& field) {
    std::string v;
    return registry_live_read("creatures", id, field, &v) == KILN_OK ? v : "ERR";
}
const std::string dog = R"("registry":"creatures","select":"game:animal_wildlife_dog_05_white_ag2",)";
const std::string fish = R"("registry":"creatures","select":"game:animal_wildlife_fish_small01",)";
bool bytes_are(size_t addr, const uint8_t* g) {
    for (int i = 0; i < 16; ++i)
        if (::at<uint8_t>(addr + i) != g[i]) return false;
    return true;
}
std::string reasons(const RegistryLiveReply& r) { return r.reason; }

void tameable_flag() {
    fresh();
    RegistryLiveReply reply;
    check(read("game:animal_wildlife_dog_05_white_ag2", "tameable") == "true", "tameable reads the dog's Tameable bit: " + read("game:animal_wildlife_dog_05_white_ag2", "tameable"));
    const auto h = change(71, "a", "[{" + dog + R"("field":"tameable","op":false}])", &reply);
    check(reply.outcome == RegistryLiveOutcome::Applied && ::at<uint8_t>(DOG_AT + FEAT) == (ROAMING | FLEE | RUN_AWAY),
          "false clears the Tameable bit alone (Roaming, Flee, RunAway stay): " + reasons(reply));
    check(read("game:animal_wildlife_dog_05_white_ag2", "tameable") == "false", "read back false");
    registry_live_revert(71, h, &reply);
    check(::at<uint8_t>(DOG_AT + FEAT) == (ROAMING | FLEE | TAMEABLE | RUN_AWAY), "revert puts the game's mask back");
    // true on an animal the game was not made to tame: no pet interaction sequence (and no Animal component on this build)
    RegistryLiveReply r2;
    change(72, "b", "[{" + fish + R"("field":"tameable","op":true}])", &r2);
    check(::at<uint8_t>(FISH_AT + FEAT) == (ROAMING | FLEE | RUN_AWAY) && reasons(r2).find("the game cannot tame it") != std::string::npos,
          "true on a fish is refused: the game cannot tame it (" + reasons(r2) + ")");
    // true where the template has the sequence: accepted (the dog after another mod cleared it)
    RegistryLiveReply r3, r4;
    change(73, "c", "[{" + dog + R"("field":"tameable","op":false}])", &r3);
    check(::at<uint8_t>(DOG_AT + FEAT) == (ROAMING | FLEE | RUN_AWAY), "c cleared it");
    change(74, "d", "[{" + dog + R"("field":"tameable","op":true}])", &r4);
    check(r4.outcome == RegistryLiveOutcome::Applied && ::at<uint8_t>(DOG_AT + FEAT) == (ROAMING | FLEE | TAMEABLE | RUN_AWAY),
          "true on the dog (it has its pet sequence) is accepted above c's false: " + reasons(r4));
}

void favorite_bait_ref() {
    fresh();
    RegistryLiveReply reply;
    check(read("game:animal_wildlife_dog_05_white_ag2", "favoriteBait") == "\"game:foodbait_t2_dog\"",
          "favoriteBait reads the dog's bait as a templates id: " + read("game:animal_wildlife_dog_05_white_ag2", "favoriteBait"));
    const auto h = change(71, "a", "[{" + dog + R"("field":"favoriteBait","op":"game:foodbait_t2_cat"}])", &reply);
    check(reply.outcome == RegistryLiveOutcome::Applied && bytes_are(DOG_AT + BAIT, CAT_BAIT), "another bait's GUID is written at once: " + reasons(reply));
    check(read("game:animal_wildlife_dog_05_white_ag2", "favoriteBait") == "\"game:foodbait_t2_cat\"", "read back the cat bait");
    registry_live_revert(71, h, &reply);
    check(bytes_are(DOG_AT + BAIT, DOG_BAIT), "revert puts the dog bait back");
    RegistryLiveReply r2, r3;
    change(72, "b", "[{" + dog + R"("field":"favoriteBait","op":"game:rock_t1_small"}])", &r2);
    check(bytes_are(DOG_AT + BAIT, DOG_BAIT) && reasons(r2).find("is not a bait") != std::string::npos,
          "a template that is no bait is refused by the row's rule (" + reasons(r2) + ")");
    change(73, "c", "[{" + dog + R"("field":"favoriteBait","op":"game:no_such_template"}])", &r3);
    check(bytes_are(DOG_AT + BAIT, DOG_BAIT) && !reasons(r3).empty(), "an id the stage does not know is refused, never a dangling reference (" + reasons(r3) + ")");
}

}  // namespace

int main() {
    std::vector<std::string> errs;
    g_regmap = std::make_shared<registry::map::RegMap>();
    if (!registry::map::load_dir(KILN_REGMAP_DIR, "server", "f0d824be7fcd48ebfe2458ff5c28da26060c2074e3ec1fcac587e5a1d508aeb2", g_regmap.get(), &errs)) return 2;
    int failed = 0;
    const std::pair<const char*, void (*)()> tests[] = {{"tameable_flag", tameable_flag}, {"favorite_bait_ref", favorite_bait_ref}};
    for (const auto& [name, fn] : tests) {
        try {
            fn();
        } catch (const std::exception& e) {
            ++failed;
            std::printf("registry-live-taming-test: FAIL %s: %s\n", name, e.what());
        }
    }
    std::printf("registry-live-taming-test: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
