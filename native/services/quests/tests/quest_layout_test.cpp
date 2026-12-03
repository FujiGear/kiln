// SPDX-License-Identifier: MIT
// The game's quest layouts by name (since 0.2.0-dev.32.15, pr-s5-quests): resolve_layout turns off only the parts a
// missing or changed name feeds, with the reason; the builders and readers refuse with that reason, never guess; the
// game's enum numbers are written by name. Synthetic resources only.
#include "quest_layout_fixture.h"

#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <tuple>
#include <vector>

namespace {
using namespace kiln::qb;
int checks = 0, failures = 0;
#define CHECK(value) do { ++checks; if (!(value)) { ++failures; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #value); } } while (0)
constexpr uint32_t kAll = kPartKnowledge | kPartJournal | kPartNpcs | kPartTemplates | kPartLines | kPartQueries | kPartEvents;
constexpr uint32_t kQueryUsers = kPartJournal | kPartNpcs | kPartTemplates | kPartLines;

void put32(Bytes& b, size_t at, uint32_t value) { std::memcpy(b.data() + at, &value, 4); }
void array(Bytes& b, size_t field, size_t bytes, uint32_t count) {
    const size_t at = b.size();
    b.resize(at + bytes);
    put32(b, field, static_cast<uint32_t>(at - field));
    put32(b, field + 4, count);
}
// A GameKnowledgeResource with one world object (id 1) and one player object (id 2), in the layout every build has.
Bytes knowledge() {
    Bytes b(72);
    for (const auto& [field, stride, id] : {std::tuple<size_t, size_t, uint32_t>{0, 12, 1}, {24, 24, 2}}) {
        array(b, field, 8, 1); put32(b, b.size() - 4, 1);
        array(b, field + 8, 4, 1); put32(b, b.size() - 4, id);
        array(b, field + 16, stride, 1); put32(b, b.size() - stride, id);
    }
    return b;
}
KnowledgeDef flags_def(uint32_t id) {
    KnowledgeDef d;
    d.id = id, d.type = kFlags, d.world = true, d.player = true, d.expected_flags = 3, d.name = "test:flags";
    return d;
}
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

// A part that does not read is off, with the reason; the rest stay on.
void one_name_off() {
    struct Case { const char* drop; uint32_t off; const char* why; };
    const Case cases[] = {
        {"quests/blob.count", kAll & ~kPartEvents, "sigdb quests/blob.count is not resolved"},  // events have no BlobArray
        {"keen::NpcResource.debugName", kPartNpcs, "keen::NpcResource.debugName is missing"},
        {"keen::KnowledgeType::Flags", kPartKnowledge | kPartLines, "keen::KnowledgeType::Flags is missing"},
        {"keen::CompareOperator::Equals", kQueryUsers, "keen::CompareOperator::Equals is missing"},
        {"keen::KnowledgeQueryData", kQueryUsers, "keen::KnowledgeQueryData is missing"},
        {"keen::NpcDialogFarewellResource:keen::NpcDialogOptionResourceBase", kPartLines,
         "keen::NpcDialogFarewellResource no longer derives from keen::NpcDialogOptionResourceBase"},
        {"keen::GameKnowledgeQueryResourceDb.queries", kPartQueries, "keen::GameKnowledgeQueryResourceDb.queries is missing"},
        {"keen::ecs::ServerSelectDialogOptionEvent.selectedOptionId", kPartEvents,
         "keen::ecs::ServerSelectDialogOptionEvent.selectedOptionId is missing"},
        {"keen::ecs::MapMarker.markerId", kPartTemplates, "keen::ecs::MapMarker.markerId is missing"},
        {"keen::JournalEntryResource.voiceover", kPartJournal, "keen::JournalEntryResource.voiceover is missing"},
        {"keen::PlayerKnowledgeMap.keys", kPartKnowledge, "keen::PlayerKnowledgeMap.keys is missing"},
    };
    for (const Case& c : cases) {
        Layout l;
        CHECK(!resolve_layout(quest_fixture::source(c.drop), &l));
        CHECK(l.ok == (kAll & ~c.off));
        CHECK(has(l.refusal(c.off), c.why));
        CHECK(has(l.refusal(c.off), "does not read on this build"));
        if (c.off != kAll) CHECK(l.refusal(kAll & ~c.off).empty());
    }
}

// A field of another width than Kiln reads, maps that differ, a non-u32 key: off, not read at the wrong width.
void shapes_off() {
    auto with_field = [](std::string type, std::string field, uint64_t at, uint32_t size) {
        LayoutSource s = quest_fixture::source();
        auto inner = s.field;
        s.field = [=](std::string_view t, std::string_view f, uint64_t* o, uint32_t* z) {
            if (t == type && f == field) { *o = at, *z = size; return true; }
            return inner(t, f, o, z);
        };
        return s;
    };
    Layout l;
    CHECK(!resolve_layout(with_field("keen::NpcResource", "id", 0, 8), &l));
    CHECK(l.ok == (kAll & ~kPartNpcs));
    CHECK(has(l.refusal(kPartNpcs), "keen::NpcResource.id is 8 bytes, not what Kiln reads there"));
    CHECK(!resolve_layout(with_field("keen::PlayerKnowledgeMap", "keys", 16, 8), &l));
    CHECK(l.ok == (kAll & ~kPartKnowledge));
    CHECK(has(l.refusal(kPartKnowledge), "keen::WorldKnowledgeMap and keen::PlayerKnowledgeMap differ"));
    CHECK(!resolve_layout(with_field("keen::JournalEntryResource", "knowledgeRequirement", 16, 16), &l));
    CHECK(l.ok == (kAll & ~kPartJournal));
    LayoutSource wide = quest_fixture::source();
    auto size = wide.size;
    wide.size = [size](std::string_view t) -> uint32_t { return t == "keen::KnowledgeId" ? 8 : size(t); };
    CHECK(!resolve_layout(wide, &l));
    CHECK(l.ok == (kAll & ~kPartKnowledge));
    CHECK(has(l.refusal(kPartKnowledge), "keen::KnowledgeId is not a u32"));
    LayoutSource bad_blob = quest_fixture::source();
    bad_blob.constant = [](std::string_view, int64_t* v) { *v = 0x40; return true; };
    CHECK(!resolve_layout(bad_blob, &l));
    CHECK(l.ok == kPartEvents);  // every part with a BlobArray is off; the dialogue events have none
    LayoutSource none;  // no kiln.types at all
    CHECK(!resolve_layout(none, &l));
    CHECK(l.ok == 0);
    CHECK(has(l.refusal(kPartJournal), "the game's type registry is not available"));
}

// Every value of the fixture lands where the builders read it (the build's own numbers, proven on 7 builds).
void fixture_values() {
    Layout l;
    CHECK(resolve_layout(quest_fixture::source(), &l));
    CHECK(l.ok == kAll);
    CHECK(l.blob_count == 4 && l.query_size == 12 && l.know_size == 72 && l.npc_size == 136 && l.npc_debug_name == 0x80);
    CHECK(l.know_player == 0x18 && l.world_obj == 12 && l.player_obj == 24 && l.obj_type == 7 && l.obj_skill_points == 0x14);
    CHECK(l.quest_size == 44 && l.step_size == 72 && l.reward_size == 24 && l.quest_rewards == 0x24 && l.step_level == 0x44);
    CHECK(l.dialog_size == 120 && l.dialog_resource == 0x14 && l.dlg_options == 0x4c && l.init_size == 68 && l.option_text == 0x40);
    CHECK(l.qres_size == 48 && l.qdb_queries == 0x10 && l.qres_knowledge == 0x20 && l.ev_size == 24 && l.ev_type == 0x14);
    CHECK(l.kt_flags == 2 && l.qt_flag == 3 && l.cmp_equals == 2 && l.cmp_greater == 0);
}

// Before the layout is read, and with a part off: the builders and readers refuse with the reason.
void refusals() {
    const Bytes res = knowledge();
    Bytes out;
    std::string err;
    uint32_t w = 0, p = 0;
    CHECK(!layout_set());
    CHECK(!rebuild_knowledge(res.data(), res.size(), {flags_def(7)}, &out, &err));
    CHECK(has(err, "the game's knowledge layout does not read on this build (not read yet)"));
    CHECK(!knowledge_counts(res.data(), res.size(), &w, &p));
    CHECK(knowledge_find(res.data(), res.size(), false, 1) == nullptr);
    CHECK(!rebuild_journal(res.data(), res.size(), {}, &out, &err));
    CHECK(has(err, "journal layout does not read"));

    Layout off;
    resolve_layout(quest_fixture::source("keen::NpcResource.debugName"), &off);
    set_layout(off);
    CHECK(layout_set());
    err.clear();
    CHECK(!rebuild_npcs(res.data(), res.size(), {}, &out, &err, kMaxNpcs));
    CHECK(err == off.refusal(kPartNpcs));
    CHECK(npc_count(res.data(), res.size()) == 0);
    CHECK(npc_ids(res.data(), res.size()).empty());
    CHECK(knowledge_counts(res.data(), res.size(), &w, &p) && w == 1 && p == 1);  // knowledge still reads
}

// The build's numbers for Kiln's kinds, by name: a build that renumbered keen::KnowledgeType gets its own numbers.
void enum_numbers_by_name() {
    const Bytes res = knowledge();
    LayoutSource renumbered = quest_fixture::source();
    auto value = renumbered.value;
    renumbered.value = [value](std::string_view t, std::string_view n) -> int64_t {
        const int64_t v = value(t, n);
        return t == "keen::KnowledgeType" ? v + 4 : v;
    };
    for (const auto& [src, want] : {std::pair<LayoutSource, uint8_t>{renumbered, 6}, {quest_fixture::source(), 2}}) {
        Layout l;
        CHECK(resolve_layout(src, &l));
        set_layout(l);
        Bytes out;
        std::string err;
        CHECK(rebuild_knowledge(res.data(), res.size(), {flags_def(7)}, &out, &err));
        const uint8_t* world = knowledge_find(out.data(), out.size(), false, 7);
        const uint8_t* player = knowledge_find(out.data(), out.size(), true, 7);
        CHECK(world && world[l.obj_type] == want);
        CHECK(player && player[l.obj_type] == want);
        CHECK(knowledge_find(out.data(), out.size(), false, 1) != nullptr);
    }
}
// A query in the game's data back in Kiln's kinds, by name; a number with no name is refused, not guessed.
void queries_by_name() {
    LayoutSource renumbered = quest_fixture::source();
    auto value = renumbered.value;
    renumbered.value = [value](std::string_view t, std::string_view n) -> int64_t {
        const int64_t v = value(t, n);
        return t == "keen::CompareOperator" ? 2 - v : t == "keen::KnowledgeQueryDataType" ? v + 8 : v;
    };
    Layout l;
    CHECK(resolve_layout(renumbered, &l));
    uint8_t raw[16] = {};
    std::memcpy(raw + l.q_id, "\x34\x12\x00\x00", 4);
    raw[l.q_value] = 5;
    raw[l.q_cmp] = l.cmp_equals;  // 0 on this "build"
    raw[l.q_type] = l.qt_count;   // 10
    raw[l.q_explicit] = 1;
    Query q;
    CHECK(decode_query(l, raw, &q) && q.id == 0x1234 && q.value == 5 && q.cmp == kCmpEquals && q.type == kQueryCount &&
          q.explicit_player == 1);
    raw[l.q_type] = 2;  // the fixture's SimpleCount: no name on this build
    CHECK(!decode_query(l, raw, &q));
    // kiln.knowledge's query(): Kiln's kinds into the game's numbers by name; a kind that is none of Kiln's is refused
    uint8_t enc[16] = {0xee, 0xee, 0xee, 0xee, 0xee, 0xee, 0xee, 0xee, 0xee, 0xee, 0xee, 0xee, 0xee, 0xee, 0xee, 0xee};
    CHECK(encode_query(l, Query{0x1234, 5, kCmpGreater, kQueryFlag, 1}, enc, sizeof enc));  // GreaterThan 2, SimpleFlag 11
    CHECK(enc[l.q_cmp] == 2 && enc[l.q_type] == 11 && enc[l.q_explicit] == 1 && enc[l.q_value] == 5 &&
          enc[l.query_size - 1] == 0);
    CHECK(decode_query(l, enc, &q) && q.id == 0x1234 && q.cmp == kCmpGreater && q.type == kQueryFlag);
    CHECK(!encode_query(l, Query{0x1234, 5, kCmpEquals + 1, kQueryBool, 0}, enc, sizeof enc));
    CHECK(!encode_query(l, Query{0x1234, 5, kCmpEquals, kQueryFlag + 1, 0}, enc, sizeof enc));
    CHECK(!encode_query(l, Query{0x1234, 5, kCmpEquals, kQueryBool, 0}, enc, l.query_size - 1));  // no room
    Layout off;
    resolve_layout(quest_fixture::source("keen::KnowledgeQueryData.compareOperator"), &off);
    CHECK(!off.query_ok() && !decode_query(off, raw, &q));
    CHECK(!encode_query(off, Query{0x1234, 5, kCmpEquals, kQueryBool, 0}, enc, sizeof enc));
}

// The query db and the GameKnowledgeResource by type: the game's own, never a mod's new resource of that type.
void game_resource_of_type() {
    size_t games = 9;
    const auto none_new = [](size_t) { return false; };
    CHECK(game_resource(1, none_new, &games) == 0 && games == 1);
    CHECK(game_resource(0, none_new, &games) == -1 && games == 0);
    CHECK(game_resource(2, none_new, &games) == -1 && games == 2);  // two of the game's: which? none
    // a mod added one (listed first or last): the game's is still found
    CHECK(game_resource(2, [](size_t i) { return i == 0; }, &games) == 1 && games == 1);
    CHECK(game_resource(3, [](size_t i) { return i != 1; }, &games) == 1 && games == 1);
    CHECK(game_resource(1, [](size_t) { return true; }, &games) == -1 && games == 0);  // only a mod's: not the game's
}

// "npc:<debugName>.unlock": the entry's unlockRequirement id, read with the layout; off, no name resolves.
void npc_unlock_names() {
    Layout l;
    CHECK(resolve_layout(quest_fixture::source(), &l));
    set_layout(l);
    Bytes b(8 + l.npc_size);
    put32(b, l.npcs_array, 8 - l.npcs_array);
    put32(b, l.npcs_array + l.blob_count, 1);
    const size_t e = 8;
    put32(b, e + l.npc_id, 77);
    put32(b, e + l.npc_unlock + l.q_id, 0xabc);
    const size_t name = b.size();
    b.insert(b.end(), {'F', 'i', 's', 'h', 'e', 'r'});
    put32(b, e + l.npc_debug_name, static_cast<uint32_t>(name - (e + l.npc_debug_name)));
    put32(b, e + l.npc_debug_name + l.blob_count, 6);
    uint32_t id = 0;
    CHECK(npc_unlock_by_name(b.data(), b.size(), "Fisher", &id) && id == 0xabc);
    CHECK(!npc_unlock_by_name(b.data(), b.size(), "Nobody", &id));
    CHECK(!npc_unlock_by_name(b.data(), b.size() - 1, "Fisher", &id));  // the name runs past the resource
    Layout off;
    resolve_layout(quest_fixture::source("keen::NpcResource.unlockRequirement"), &off);
    set_layout(off);
    CHECK(!npc_unlock_by_name(b.data(), b.size(), "Fisher", &id));
    set_layout(l);
}
}  // namespace

int main() {
    refusals();  // first: nothing has set the layout yet
    one_name_off();
    shapes_off();
    fixture_values();
    enum_numbers_by_name();
    queries_by_name();
    game_resource_of_type();
    npc_unlock_names();
    std::printf("quest_layout_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
