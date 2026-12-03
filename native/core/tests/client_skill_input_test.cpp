// SPDX-License-Identifier: MIT
// Host tests of kiln.client.skill_input (src/services/client_skill_input.cpp), run by test-client-skill-input.sh (asan,
// tsan). No game: a stand-in client frame and server with the game's rules, as read from client 26430625 / 27054636 /
// 27063612 (docs/re/abilities.md "The client side of a skill request"):
//  - the client frame: the step counter moves; the local input writer runs (kiln.client's observation, the producer);
//    the input message copies the record's unlockSkillAction; the input action writer writes the step's skill screen
//    event (the last one of the step), stamped with the step;
//  - the server: each message queued with its client step, delivered after a latency; per server step InputApply takes
//    the entry of that step, else the newest older one not applied (older ones are dropped), and player_skilltree runs
//    the action once when its version differs from the consumed one, storing the version even when it refuses;
//  - a host publishes the server world's consumed version to the producer; a joined client sees only the skill data the
//    server replicates (PlayerSkillsUi), a few steps late.
// What must hold: one request, one run of the game's handler (one consumed version); nothing Kiln wrote runs twice; the
// player's own action is never lost or run twice because of Kiln (a request waits while it may not have reached the
// server, and Kiln's version can never equal a version the game stamps); the layout only from the build's reflection,
// checked against sigdb's captures of the game's own stores; and the members' refusals, cancel, timeout, session end,
// revoked owners and the producer's thread rules.
#include "services/client_skill_input.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fstream>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "nlohmann/json.hpp"

namespace si = kiln::skill_input;
namespace {
int passed = 0, failed = 0;
void check(bool ok, const char* text, const std::string& detail = "") {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", text, detail.empty() ? "" : ": ", detail.c_str());
    ok ? ++passed : ++failed;
}

std::atomic<uint64_t> g_now{1000};
uint64_t fake_clock() { return g_now.load(std::memory_order_relaxed); }

// ---- a stand-in kiln.types: named structs with fields, sizes and type hashes ----
struct FField {
    std::string name, type;
    uint64_t offset;
};
struct FType {
    std::string qname, name;
    uint32_t size = 0, hash = 0;
    uint8_t kind = KILN_TYPE_STRUCT;
    std::vector<FField> fields;
    std::vector<std::pair<std::string, int64_t>> values;
};
struct Catalog {
    std::map<std::string, std::unique_ptr<FType>> types;
    FType& add(const std::string& q, uint32_t size, uint8_t kind, std::vector<FField> fields = {}, uint32_t hash = 0) {
        auto& t = types[q];
        t = std::make_unique<FType>();
        t->qname = q;
        t->name = q.substr(q.rfind(':') == std::string::npos ? 0 : q.rfind(':') + 1);
        t->size = size;
        t->kind = kind;
        t->fields = std::move(fields);
        t->hash = hash;
        return *t;
    }
};
Catalog* g_cat = nullptr;
const FType* of(const KilnType* t) {
    for (auto& [n, ty] : g_cat->types)
        if (reinterpret_cast<const KilnType*>(ty.get()) == t) return ty.get();
    return nullptr;
}
const KilnType* KILN_CALL by_name(KilnStr name) {
    auto it = g_cat->types.find(std::string(name.ptr, name.len));
    return it == g_cat->types.end() ? nullptr : reinterpret_cast<const KilnType*>(it->second.get());
}
KilnResult KILN_CALL info(const KilnType* type, KilnTypeInfo* out) {
    const FType* t = of(type);
    if (!t || !out || out->size < sizeof(KilnTypeInfo)) return KILN_ERR_NOT_FOUND;
    *out = KilnTypeInfo{};
    out->size = sizeof *out;
    out->name = {t->name.data(), t->name.size()};
    out->qualified_name = {t->qname.data(), t->qname.size()};
    out->type_size = t->size;
    out->kind = t->kind;
    out->hash = t->hash;
    out->field_count = static_cast<uint32_t>(t->kind == KILN_TYPE_STRUCT ? t->fields.size() : t->values.size());
    return KILN_OK;
}
KilnResult KILN_CALL field(const KilnType* type, uint32_t i, KilnTypeField* out) {
    const FType* t = of(type);
    if (!t || !out || t->kind != KILN_TYPE_STRUCT || i >= t->fields.size()) return KILN_ERR_NOT_FOUND;
    const FField& f = t->fields[i];
    auto it = g_cat->types.find(f.type);
    if (it == g_cat->types.end()) return KILN_ERR_NOT_FOUND;
    out->name = {f.name.data(), f.name.size()};
    out->type = reinterpret_cast<const KilnType*>(it->second.get());
    out->offset = f.offset;
    return KILN_OK;
}
KilnResult KILN_CALL enum_value(const KilnType* type, uint32_t i, KilnStr* name, int64_t* value) {
    const FType* t = of(type);
    if (!t || i >= t->values.size()) return KILN_ERR_NOT_FOUND;
    *name = {t->values[i].first.data(), t->values[i].first.size()};
    *value = t->values[i].second;
    return KILN_OK;
}
KilnTypesApi api_of(Catalog* c) {
    g_cat = c;
    KilnTypesApi a{};
    a.header = {sizeof a, KILN_TYPES_VERSION};
    a.type_by_name = &by_name;
    a.type_info = &info;
    a.type_field = &field;
    a.type_enum = &enum_value;
    return a;
}

// client 26430625 (ClientPlayerInput 1536, ClientPlayerInputData 952) or 27054636 / 27063612 (1544, 960): the action
// at data +376 on all three; ServerConsumedPlayerInput 224 (consumedUnlockSkillAction +88); PlayerSkillsUi 136.
struct Shape {
    uint32_t record = 1544, data = 960, action = 376;
    bool consumed = true, skills = true;
    const char* action_name = "unlockSkillAction";
};
Catalog catalog(const Shape& s) {
    Catalog c;
    c.add("keen::bool", 1, KILN_TYPE_BOOL);
    c.add("keen::uint8", 1, KILN_TYPE_U8);
    c.add("keen::SkillNodeId", 4, KILN_TYPE_U32);
    c.add("keen::VersionedDataVersion", 4, KILN_TYPE_U32);
    c.add("keen::VersionedData", 4, KILN_TYPE_STRUCT, {{"version", "keen::VersionedDataVersion", 0}});
    c.add("keen::ecs::UnlockSkillAction", 12, KILN_TYPE_STRUCT,
          {{"skillId", "keen::SkillNodeId", 0}, {"unlearnSkill", "keen::bool", 4}, {"resetAllSkills", "keen::bool", 5},
           {"versionData", "keen::VersionedData", 8}});
    c.add("keen::ecs::ClientPlayerInputData", s.data, KILN_TYPE_STRUCT, {{s.action_name, "keen::ecs::UnlockSkillAction", s.action}});
    c.add("keen::ecs::ClientPlayerInput", s.record, KILN_TYPE_STRUCT, {{"data", "keen::ecs::ClientPlayerInputData", 0}}, 0x9621E4C3);
    if (s.consumed)
        c.add("keen::ecs::ServerConsumedPlayerInput", 224, KILN_TYPE_STRUCT,
              {{"consumedTeleportAction", "keen::VersionedData", 84}, {"consumedUnlockSkillAction", "keen::VersionedData", 88}}, 0xEFF8ED59);
    c.add("keen::ecs::SkillLevelArray", 100, KILN_TYPE_STATIC_ARRAY);
    if (s.skills)
        c.add("keen::ecs::PlayerSkillsUi", 136, KILN_TYPE_STRUCT,
              {{"unlockLevel", "keen::ecs::SkillLevelArray", 32}, {"changeCount", "keen::uint8", 132}}, 0x075026BE);
    c.add("keen::actor::StateMask", 8, KILN_TYPE_U64);
    c.add("keen::ecs::NetworkActor", 208, KILN_TYPE_STRUCT,
          {{"currentState", "keen::actor::StateMask", 32}}, 0x1a146dec);
    c.add("keen::ecs::Teleport", 80, KILN_TYPE_STRUCT, {}, 0x23384d40);
    c.add("keen::actor::StateFlag", 1, KILN_TYPE_ENUM).values = {{"Dead", 7}, {"Spawning", 12}, {"IsReadyForGameplay", 50}};
    c.add("keen::HudScreenType", 1, KILN_TYPE_ENUM).values = {{"InGame", 1}};
    return c;
}
constexpr si::Sites kSites{0x178, 0x17c, 0x17d, 0x180, 0x9c4040, 0x9c4040};

// The game's own type table of a build, as committed in sigdb/types/client/<sha>.json (what kiln.types reads at run time).
bool load_dump(const std::string& path, Catalog* c) {
    std::ifstream f(path);
    if (!f) return false;
    const auto d = nlohmann::json::parse(f, nullptr, false);
    if (d.is_discarded() || !d.contains("types")) return false;
    for (const auto& t : d["types"]) {
        std::vector<FField> fields;
        if (t.contains("fields"))
            for (const auto& x : t["fields"]) fields.push_back({x.value("name", ""), x.value("type", ""), x.value("offset", 0ull)});
        uint8_t kind = t.value("kind", 0);
        const uint32_t size = t.value("size", 0u);
        // the fake has no typedef targets: a typedef becomes a primitive of its size (only structs are followed by name)
        if (kind == KILN_TYPE_TYPEDEF) kind = size == 1 ? KILN_TYPE_U8 : size == 2 ? KILN_TYPE_U16 : size == 4 ? KILN_TYPE_U32 : KILN_TYPE_U64;
        auto& added = c->add(t.value("qualifiedName", ""), size, kind, std::move(fields),
                            static_cast<uint32_t>(std::stoul(t.value("hash", std::string("0")), nullptr, 16)));
        for (const auto& v : t.value("values", nlohmann::json::array()))
            added.values.push_back({v.value("name", ""), v.value("value", int64_t{0})});
    }
    return true;
}

void layouts(const std::string& repo) {
    std::string cw, sw;
    for (const Shape& s : {Shape{1536, 952, 376}, Shape{}}) {
        Catalog c = catalog(s);
        KilnTypesApi t = api_of(&c);
        si::Layout l{};
        const char* why = si::resolve(&t, kSites, &l, &cw, &sw);
        check(!why && l.record == s.record && l.skill == 0x178 && l.unlearn == 0x17c && l.reset == 0x17d && l.version == 0x180,
              s.record == 1536 ? "client 26430625 shape: the action from the reflection (+0x178, +0x17c, +0x17d, version +0x180)"
                               : "client 27054636 / 27063612 shape (ClientPlayerInput 1544): the same offsets",
              why ? why : "");
        check(l.consumed_hash == 0xEFF8ED59 && l.consumed_at == 88 && l.consumed_size == 224 && cw.empty(),
              "the hosted world's consumed version: ServerConsumedPlayerInput.consumedUnlockSkillAction +88, by its type hash");
        check(l.skills_hash == 0x075026BE && l.skills_size == 136 && sw.empty(), "the replicated skill data: PlayerSkillsUi, 136 B");
    }
    Catalog c = catalog(Shape{});
    KilnTypesApi t = api_of(&c);
    si::Layout l{}, untouched{};
    si::Sites moved = kSites;
    moved.version = 0x184;
    const char* why = si::resolve(&t, moved, &l, &cw, &sw);
    check(why && std::strstr(why, "version") && std::memcmp(&l, &untouched, sizeof l) == 0,
          "a game store elsewhere than the reflection says (version +0x184 vs +0x180): refused, nothing resolved", why ? why : "");
    si::Sites stamp = kSites;
    stamp.stamp = 0x9c40d0;
    why = si::resolve(&t, stamp, &l, &cw, &sw);
    check(why && std::strstr(why, "step"), "the game stamps with another getter than the observation reads: refused", why ? why : "");
    stamp.stamp = stamp.step_of = 0;
    why = si::resolve(&t, stamp, &l, &cw, &sw);
    check(why != nullptr, "no observation getter (client/WorldStepOf unresolved): refused", why ? why : "");
    why = si::resolve(nullptr, kSites, &l, &cw, &sw);
    check(why && std::strstr(why, "kiln.types"), "no kiln.types: refused, never an assumed layout", why ? why : "");
    Shape renamed{};
    renamed.action_name = "skillAction";
    c = catalog(renamed);
    t = api_of(&c);
    why = si::resolve(&t, kSites, &l, &cw, &sw);
    check(why && std::strstr(why, "unlockSkillAction"), "a build without ClientPlayerInputData.unlockSkillAction: refused, named", why ? why : "");
    Shape outside{};
    outside.record = 0x170;
    outside.data = 0x170;
    outside.action = 0x100;
    c = catalog(outside);
    t = api_of(&c);
    why = si::resolve(&t, kSites, &l, &cw, &sw);
    check(why != nullptr, "an action outside the reflected record: refused", why ? why : "");
    Shape bare{};
    bare.consumed = bare.skills = false;
    c = catalog(bare);
    t = api_of(&c);
    l = {};
    why = si::resolve(&t, kSites, &l, &cw, &sw);
    check(why && std::strstr(why, "ServerConsumedPlayerInput"),
          "without the hosted consumed-version layout the write path refuses rather than timing out silently");
    c = catalog(Shape{});
    c.types["keen::ecs::NetworkActor"]->fields[0].offset = 40;
    c.types["keen::actor::StateFlag"]->values = {{"Dead", 9}, {"Spawning", 14}, {"IsReadyForGameplay", 52}};
    c.types["keen::HudScreenType"]->values = {{"InGame", 3}};
    t = api_of(&c);
    why = si::resolve(&t, kSites, &l, &cw, &sw);
    check(!why && l.actor_state == 40 && l.blocked_states == ((uint64_t{1} << 9) | (uint64_t{1} << 14)) &&
              l.ready_state == (uint64_t{1} << 52) && l.hud_in_game == 3,
          "the write gate follows moved NetworkActor.currentState and renumbered actor/HUD enums");
    c.types.erase("keen::ecs::NetworkActor");
    check(si::resolve(&t, kSites, &l, &cw, &sw) != nullptr, "missing life-state reflection disables only skill input");
    c = catalog(Shape{});
    c.types["keen::actor::StateFlag"]->values.clear();
    t = api_of(&c);
    check(si::resolve(&t, kSites, &l, &cw, &sw) != nullptr, "missing actor-state names refuse rather than guessing bits");
    // the measured builds' own type tables
    const char* const dumps[][2] = {{"26430625", "5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77"},
                                    {"27054636", "9dc2f50dbc4e1734e75bdfc1f76cba141e5013529fa2b6b3f1af04398470253c"},
                                    {"27063612", "20f1d447dffba3f027295ce8923296305b3ca7cd3db7e582c6030b958c306e9d"},
                                    {"27093864", "12360f808cd3116e4169269e7f8ffd012cdb37ed38956c8dbfebf3bc0bb4bc33"}};
    for (const auto& d : dumps) {
        Catalog real;
        if (!load_dump(repo + "/sigdb/types/client/" + d[1] + ".json", &real)) {
            check(false, "the build's type table loads", d[0]);
            continue;
        }
        t = api_of(&real);
        l = {};
        why = si::resolve(&t, kSites, &l, &cw, &sw);
        check(!why && l.skill == 0x178 && l.unlearn == 0x17c && l.reset == 0x17d && l.version == 0x180 && l.consumed_at == 88 &&
                  l.consumed_hash == 0xEFF8ED59 && l.skills_hash == 0x075026BE && l.skills_size == 136,
              (std::string("client ") + d[0] + ": its own reflection gives sigdb's captured offsets, the consumed version and the skill data")
                  .c_str(),
              why ? why : ("record " + std::to_string(l.record)));
    }
}

// ---- the stand-in game ----
constexpr si::Layout kLayout{1544, 0x178, 0x17c, 0x17d, 0x180, 0xEFF8ED59, 224, 88, 0x075026BE, 136};
struct Action {
    uint32_t skill = 0;
    uint8_t unlearn = 0, reset = 0;
    uint32_t version = 0;
    bool operator==(const Action&) const = default;
};
struct Run {
    Action a;
    int server_step;
};

struct World {
    bool host = true;
    int latency = 2;           // server steps from a message to its arrival
    double skip = 0.0;         // chance that a server step falls behind (the next one takes only the newest entry)
    int replicate = 3;         // client steps until a server skill change shows in the client's PlayerSkillsUi
    bool refuse = false;       // the server's handler refuses (no Runes): no skill change
    std::mt19937 rng{7};
    // client
    alignas(8) uint8_t record[1544] = {};
    uint32_t step = 100;
    KilnEntity entity = 72;
    uint32_t session = 3;
    std::vector<Action> ui_events;  // this frame's skill screen events (the action writer takes the last)
    std::vector<Action> ui_written; // every action the game's action writer wrote
    // server
    std::deque<std::pair<int, std::pair<uint32_t, Action>>> wire;  // arrival step, {client step, action}
    std::vector<std::pair<uint32_t, Action>> queue;                 // InputApply's per-slot buffer
    uint32_t applied_tick = 0;
    int server_step = 0;
    uint32_t consumed = 0;
    std::vector<Run> runs;
    uint8_t server_skills[136] = {};
    std::deque<std::pair<int, std::vector<uint8_t>>> to_client;
    uint8_t client_skills[136] = {};
    bool fault_write = false;
    bool gameplay_ready = true;

    Action in_record() const {
        Action a;
        std::memcpy(&a.skill, record + kLayout.skill, 4);
        a.unlearn = record[kLayout.unlearn];
        a.reset = record[kLayout.reset];
        std::memcpy(&a.version, record + kLayout.version, 4);
        return a;
    }
    void put(const Action& a) {
        std::memcpy(record + kLayout.version, &a.version, 4);
        std::memcpy(record + kLayout.skill, &a.skill, 4);
        record[kLayout.unlearn] = a.unlearn;
        record[kLayout.reset] = a.reset;
    }
    static bool read(void* ctx, void* dst, uintptr_t src, size_t n) {
        (void)ctx;
        std::memcpy(dst, reinterpret_cast<const void*>(src), n);
        return true;
    }
    static bool write(void* ctx, uintptr_t dst, const void* src, size_t n) {
        if (static_cast<World*>(ctx)->fault_write) return false;
        std::memcpy(reinterpret_cast<void*>(dst), src, n);
        return true;
    }
    static bool skills(void* ctx, uintptr_t, KilnEntity, void* dst, size_t n) {
        if (n != 136) return false;
        std::memcpy(dst, static_cast<World*>(ctx)->client_skills, n);
        return true;
    }
    static bool ready(void* ctx, uintptr_t, KilnEntity) { return static_cast<World*>(ctx)->gameplay_ready; }
    si::Game game() { return {&read, &write, &skills, this, &ready}; }

    // One client frame (and one server step: both run at 60 Hz here).
    void frame(bool visit = true) {
        ++step;
        if (visit) si::observe({reinterpret_cast<uintptr_t>(record), 0x5000, entity, session, step, host}, game());
        wire.push_back({server_step + latency, {step, in_record()}});  // the input message copies the record
        if (!ui_events.empty()) {                                    // the input action writer, after the message
            Action a = ui_events.back();
            a.version = step;
            put(a);
            ui_written.push_back(a);
            ui_events.clear();
        }
        server();
        while (!to_client.empty() && to_client.front().first <= server_step) {
            std::memcpy(client_skills, to_client.front().second.data(), 136);
            to_client.pop_front();
        }
        g_now.fetch_add(16, std::memory_order_relaxed);
    }
    void server() {
        ++server_step;
        while (!wire.empty() && wire.front().first <= server_step) {
            queue.push_back(wire.front().second);
            wire.pop_front();
        }
        if (host && consumed_known) {
            KilnEntity e = 0;
            if (si::wanted(&e) && e == entity) si::publish_consumed(entity, consumed, session);
        }
        if (skip > 0 && std::uniform_real_distribution<>(0, 1)(rng) < skip) return;  // this step falls behind
        // InputApply: the newest entry not applied yet (the one of this tick when it is there: the same, in order)
        int best = -1;
        for (size_t i = 0; i < queue.size(); ++i)
            if (queue[i].first > applied_tick && (best < 0 || queue[i].first > queue[best].first)) best = static_cast<int>(i);
        if (best < 0) return;
        const auto [tick, a] = queue[best];
        applied_tick = tick;
        queue.clear();
        if (a.version != consumed) {  // player_skilltree
            runs.push_back({a, server_step});
            consumed = a.version;  // stored whether the action succeeds or not
            if (!refuse) {
                ++server_skills[132];
                to_client.push_back({server_step + replicate, std::vector<uint8_t>(server_skills, server_skills + 136)});
            }
        }
    }
    bool consumed_known = true;
    int runs_of(const Action& a) const {
        int n = 0;
        for (const Run& r : runs) n += r.a == a;
        return n;
    }
};

uint32_t g_owner_alive_answer = 1;
bool owner_alive_now(KilnOwner) { return g_owner_alive_answer != 0; }
si::Env env(uint32_t session = 3, bool alive = true) { return {true, true, alive, session, &owner_alive_now}; }

uint32_t submit(uint32_t op, uint32_t node, KilnOwner owner = 11, KilnResult* rc_out = nullptr) {
    KilnSkillInputRequest r{sizeof r, op, node, 0};
    uint32_t id = 0;
    const KilnResult rc = si::submit(env(), owner, 0, &r, &id);
    if (rc_out) *rc_out = rc;
    return rc == KILN_OK ? id : 0;
}
KilnSkillInputStatus status(uint32_t id, KilnOwner owner = 11) {
    KilnSkillInputStatus s{};
    s.size = sizeof s;
    si::status(env(), owner, id, &s);
    return s;
}
bool final_state(uint32_t s) { return s >= KILN_SKILL_INPUT_CONSUMED; }
const char* name(uint32_t s) {
    static const char* const n[] = {"UNKNOWN", "QUEUED", "SENT", "CONSUMED", "APPLIED", "DELIVERED", "SUPERSEDED", "TIMEOUT", "CANCELLED"};
    return s < 9 ? n[s] : "?";
}
uint32_t run_until_final(World& w, uint32_t id, int limit = 400) {
    for (int i = 0; i < limit; ++i) {
        w.frame();
        if (final_state(status(id).state)) break;
    }
    return status(id).state;
}
void fresh() {
    si::reset_for_tests();
    si::set_clock_for_tests(&fake_clock);
    si::bind(&kLayout);
}

void one_request() {
    // a host: CONSUMED from the hosted world's consumed version; the handler ran once; nothing runs again
    fresh();
    World w;
    for (int i = 0; i < 5; ++i) w.frame();
    const uint32_t id = submit(KILN_SKILL_INPUT_UNLOCK, 0xc01ee111);
    w.frame();
    check(status(id).state == KILN_SKILL_INPUT_QUEUED && w.in_record().version == 0,
          "the first visit after a submit only looks (the record's history before it is unknown)");
    w.frame();
    const KilnSkillInputStatus sent = status(id);
    check(sent.state == KILN_SKILL_INPUT_SENT && sent.version == w.step - 1 && w.in_record() == Action{0xc01ee111, 0, 0, w.step - 1},
          "written at the second visit: skillId, unlearn 0, reset 0, version = the visit's step - 1",
          std::string(name(sent.state)) + " v" + std::to_string(sent.version) + " step " + std::to_string(w.step));
    const uint32_t state = run_until_final(w, id);
    check(state == KILN_SKILL_INPUT_CONSUMED && (status(id).flags & KILN_SKILL_INPUT_HOST),
          "a host: CONSUMED once the hosted world's consumed version is the request's", name(state));
    for (int i = 0; i < 600; ++i) w.frame();
    check(w.runs.size() == 1 && w.runs[0].a == Action{0xc01ee111, 0, 0, sent.version} && w.consumed == sent.version,
          "one request, one run of the game's handler, one consumed version; 600 messages later nothing ran again",
          std::to_string(w.runs.size()) + " runs");
    check(w.in_record().version == sent.version && si::stats().written == 1, "Kiln wrote it once and never again");

    // A joined session cannot send safely without a per-action acknowledgement. Refuse before installing/writing.
    auto joined_env = env();
    joined_env.remote = true;
    KilnSkillInputRequest q{sizeof q, KILN_SKILL_INPUT_RESET, 0, 0};
    uint32_t joined_id = 42;
    check(si::submit(joined_env, 11, 0, &q, &joined_id) == KILN_ERR_UNAVAILABLE && joined_id == 0,
          "joined requests are unavailable rather than guessing delivery from local observation counts");

}

void the_players_action() {
    // the player's own action is still on its way when a request comes: the request waits for it
    for (bool host : {true, false}) {
        fresh();
        World w;
        w.host = host;
        w.consumed_known = host;
        w.latency = 6;
        for (int i = 0; i < 5; ++i) w.frame();
        w.ui_events.push_back({0xaaaa, 0, 0, 0});
        w.frame();  // the action writer wrote the player's unlock after this frame's message
        const uint32_t ui_at = static_cast<uint32_t>(w.server_step);
        const uint32_t id = submit(KILN_SKILL_INPUT_UNLOCK, 0xbbbb);
        uint32_t written_at = 0;
        for (int i = 0; i < 300 && !written_at; ++i) {
            w.frame();
            if (status(id).state != KILN_SKILL_INPUT_QUEUED) written_at = w.server_step;
        }
        const Action ui = w.ui_written.back();
        if (!host) {
            check(status(id).state == KILN_SKILL_INPUT_QUEUED && w.runs_of(ui) == 1 && si::stats().written == 0,
                  "a joined client preserves the player's action without a per-action acknowledgement");
            g_now.fetch_add(si::kQueueMs + 1);
            check(status(id).state == KILN_SKILL_INPUT_TIMEOUT, "an unacknowledged joined action times out without overwriting input");
            continue;
        }
        const bool ui_ran_first = w.runs.size() >= 1 && w.runs[0].a == ui && w.runs[0].server_step <= static_cast<int>(written_at);
        check(ui_ran_first, host ? "a host: the request waits until the hosted world consumed the player's own action"
                                 : "a joined client: the request waits while the player's own action stands less than the hold",
              "written at " + std::to_string(written_at) + ", player's ran at " + (w.runs.empty() ? std::string("never") : std::to_string(w.runs[0].server_step)));
        if (!host) check(status(id).state == KILN_SKILL_INPUT_SENT && written_at >= ui_at + si::kHoldSteps,
                         "a joined client: written no sooner than KILN_SKILL_INPUT_HOLD_STEPS visits after the player's action",
                         std::to_string(written_at - ui_at));
        else check(written_at < ui_at + si::kHoldSteps, "a host: written as soon as the hosted world consumed it, before the hold",
                   std::to_string(written_at - ui_at));
        const uint32_t end = run_until_final(w, id);
        std::string runs;
        for (const Run& run : w.runs) runs += " " + std::to_string(run.a.skill) + "@v" + std::to_string(run.a.version);
        check(w.runs_of(ui) == 1 && w.runs.size() == 2 && w.runs[1].a.skill == 0xbbbb, "both ran once, the player's first",
              std::string(name(end)) + runs);
    }

    // the player clicks in the same frame, after Kiln wrote: the game stamps the step, Kiln the step before: both versions
    // differ, so the server runs each it receives once, and the player's action is never dropped as "already consumed"
    for (double skip : {0.0, 0.5}) {
        fresh();
        World w;
        w.skip = skip;
        for (int i = 0; i < 5; ++i) w.frame();
        const uint32_t id = submit(KILN_SKILL_INPUT_UNLOCK, 0xcccc);
        w.frame();
        w.ui_events.push_back({0xdddd, 0, 0, 0});  // this frame: Kiln writes at the observation, the player's click after
        w.frame();
        const KilnSkillInputStatus st = status(id);
        const Action ui = w.ui_written.back();
        check(st.version + 1 == ui.version, "Kiln's version is the step before the one the game stamps in the same frame",
              std::to_string(st.version) + " / " + std::to_string(ui.version));
        const uint32_t end = run_until_final(w, id);
        for (int i = 0; i < 200; ++i) w.frame();
        check(w.runs_of(ui) == 1 && w.runs.size() <= 2 && (end == KILN_SKILL_INPUT_CONSUMED) == (w.runs.size() == 2) &&
                  (end == KILN_SKILL_INPUT_CONSUMED || end == KILN_SKILL_INPUT_SUPERSEDED),
              skip > 0 ? "a click right after Kiln's write, the server falling behind: the player's ran once; Kiln's at most once (CONSUMED or SUPERSEDED)"
                       : "a click right after Kiln's write: the player's ran once; Kiln's once (CONSUMED)",
              std::string(name(end)) + ", " + std::to_string(w.runs.size()) + " runs");
    }
}

void review_regressions() {
    // A fixed number of local visits proves nothing about a paused/lagging server. InputApply may drop all but
    // the newest input on resumption. Kiln must not erase an unacknowledged player action, even after 60 visits.
    for (bool host : {false, true}) {
        fresh();
        World w;
        w.host = host;
        w.consumed_known = false;
        w.skip = 1.0;
        w.ui_events.push_back({0xaabb, 0, 0, 0});
        w.frame();
        const Action ui = w.in_record();
        const uint32_t id = submit(KILN_SKILL_INPUT_UNLOCK, 0xccdd);
        for (uint32_t i = 0; i < si::kHoldSteps + 10; ++i) w.frame();
        check(status(id).state == KILN_SKILL_INPUT_QUEUED && w.in_record() == ui && si::stats().written == 0,
              host ? "a host without a fresh consumed sample never falls back to the joined 60-visit guess"
                   : "a joined client's 60 local visits cannot erase an unacknowledged player click");
        w.skip = 0;
        for (int i = 0; i < 20; ++i) w.frame();
        check(w.runs_of(ui) == 1, "after a server stall the player's original action still runs exactly once");
    }
    fresh();
    World joined;
    joined.skip = 1.0;
    const uint32_t first = submit(KILN_SKILL_INPUT_UNLOCK, 0x1122);
    joined.frame();
    joined.frame();
    joined.consumed_known = false;
    check(run_until_final(joined, first, 700) == KILN_SKILL_INPUT_DELIVERED, "an unconfirmed sent request eventually frees the caller's slot");
    const Action sent = joined.in_record();
    const uint32_t next = submit(KILN_SKILL_INPUT_UNLOCK, 0x3344);
    for (int i = 0; i < 70; ++i) joined.frame();
    check(status(next).state == KILN_SKILL_INPUT_QUEUED && joined.in_record() == sent && si::stats().written == 1,
          "DELIVERED is not an acknowledgement: the next unconfirmed host request cannot erase the first");
    joined.skip = 0;
    for (int i = 0; i < 20; ++i) joined.frame();
    check(joined.runs_of(sent) == 1, "the delayed first hosted request still reaches the server once");

    fresh();
    World rebuilt;
    rebuilt.consumed_known = false;
    const uint32_t rebuilt_id = submit(KILN_SKILL_INPUT_UNLOCK, 0x5566);
    rebuilt.frame();
    si::publish_consumed(rebuilt.entity, rebuilt.step, rebuilt.session);
    rebuilt.frame();  // a rebuilt record can be zero while the hosted server still has an older record's consumed version
    check(status(rebuilt_id).state == KILN_SKILL_INPUT_QUEUED && si::stats().written == 0,
          "a rebuilt zero-version record cannot reuse a version the hosted server already consumed");

    // An old hosted world's publication must not confirm an equal version in a new session with reused entity ids.
    fresh();
    si::session_ended(3);
    World changed;
    changed.session = 4;
    changed.consumed_known = false;
    KilnSkillInputRequest q{sizeof q, KILN_SKILL_INPUT_UNLOCK, 0x7788, 0};
    uint32_t changed_id = 0;
    si::submit(env(4), 11, 0, &q, &changed_id);
    changed.frame();
    si::publish_consumed(changed.entity, 0, 4);
    changed.frame();
    si::publish_consumed(changed.entity, status(changed_id).version, 3);
    changed.frame();
    check(status(changed_id).state == KILN_SKILL_INPUT_SENT,
          "an old session's consumed version cannot confirm a new request with the same entity and version");

    fresh();
    World no_sample;
    no_sample.consumed_known = false;
    const uint32_t empty_id = submit(KILN_SKILL_INPUT_UNLOCK, 0x8899);
    no_sample.frame();
    no_sample.frame();
    check(status(empty_id).state == KILN_SKILL_INPUT_QUEUED && si::stats().written == 0,
          "even an empty hosted record waits for a fresh consumed sample before choosing a version");
    fresh();
    auto remote = env();
    remote.remote = true;
    uint32_t refused_id = 0;
    check(si::submit(remote, 11, 0, &q, &refused_id) == KILN_ERR_UNAVAILABLE && refused_id == 0,
          "a joined session without a proven acknowledgement path refuses before writing or installing");

    // No writing in a menu, dead, loading, teleporting, or when those facts are unknown. The service supplies the
    // readiness check from live session/UI/component facts; a closed gate also invalidates the record's idle history.
    fresh();
    World w;
    w.gameplay_ready = false;
    const uint32_t id = submit(KILN_SKILL_INPUT_RESET, 0);
    for (int i = 0; i < 4; ++i) w.frame();
    check(status(id).state == KILN_SKILL_INPUT_QUEUED && si::stats().written == 0,
          "a closed gameplay gate (menu/dead/load/teleport/unknown) writes nothing");
    w.gameplay_ready = true;
    w.frame();
    check(status(id).state == KILN_SKILL_INPUT_QUEUED, "the first safe visit only observes after the gameplay gate reopens");
    w.frame();
    check(status(id).state == KILN_SKILL_INPUT_SENT, "the second safe visit may send after the gate reopens");
}

void loadout_chain() {
    // a talent loadout: reset, then five unlocks, each submitted when the one before is final; a host and a joined client,
    // a server that falls behind now and then, and a player who clicks now and then
    for (bool host : {true}) {
        for (double skip : {0.0, 0.3}) {
            fresh();
            World w;
            w.host = host;
            w.consumed_known = host;
            w.skip = skip;
            w.latency = 4;
            for (int i = 0; i < 5; ++i) w.frame();
            std::vector<std::pair<uint32_t, uint32_t>> plan = {{KILN_SKILL_INPUT_RESET, 0}};
            for (uint32_t n = 1; n <= 5; ++n) plan.push_back({KILN_SKILL_INPUT_UNLOCK, 0x100 + n});
            std::vector<Action> sent;
            bool all_final = true;
            for (const auto& [op, node] : plan) {
                const uint32_t id = submit(op, node);
                const uint32_t end = run_until_final(w, id);
                all_final &= final_state(end) && end != KILN_SKILL_INPUT_SUPERSEDED && end != KILN_SKILL_INPUT_TIMEOUT;
                sent.push_back({node, 0, static_cast<uint8_t>(op == KILN_SKILL_INPUT_RESET), status(id).version});
            }
            for (int i = 0; i < 300; ++i) w.frame();
            bool once = true;
            for (const Action& a : sent) once &= w.runs_of(a) == 1;
            bool order = w.runs.size() == sent.size();
            for (size_t i = 0; order && i < sent.size(); ++i) order = w.runs[i].a == sent[i];
            check(all_final && once && order,
                  (std::string(host ? "a host" : "a joined client") + (skip > 0 ? ", the server falling behind 30% of its steps" : "") +
                   ": reset + 5 unlocks, each run once, in order")
                      .c_str(),
                  std::to_string(w.runs.size()) + " runs");
        }
    }
}

void random_worlds() {
    // 300 random worlds: latency 0-12, the server behind 0-40% of its steps, the player clicking every 100-400 frames,
    // requests one after another. Invariants: no version runs twice; every player action runs once; every request ends,
    // and a CONSUMED / APPLIED / DELIVERED one ran once, a SUPERSEDED one at most once; Kiln never writes a version the
    // game stamped or will stamp.
    int bad = 0;
    std::string why;
    for (int seed = 1; seed <= 300 && bad < 3; ++seed) {
        fresh();
        World w;
        w.rng.seed(seed);
        std::mt19937 r(seed * 31);
        w.host = true;
        w.consumed_known = true;
        w.latency = static_cast<int>(r() % 13);
        w.skip = (r() % 41) / 100.0;
        w.refuse = seed % 5 == 0;
        int next_click = 50 + static_cast<int>(r() % 300);
        uint32_t id = 0;
        std::vector<std::pair<Action, uint32_t>> requests;  // what Kiln wrote, how it ended
        for (int f = 0; f < 3000; ++f) {
            if (--next_click == 0) {
                w.ui_events.push_back({static_cast<uint32_t>(0x9000 + f), 0, 0, 0});
                next_click = 100 + static_cast<int>(r() % 300);
            }
            if (!id || final_state(status(id).state)) {
                if (id) {
                    const KilnSkillInputStatus s = status(id);
                    if (s.version) requests.push_back({{s.node, static_cast<uint8_t>(s.op == 1), static_cast<uint8_t>(s.op == 2), s.version}, s.state});
                }
                const uint32_t op = r() % 3;
                id = submit(op, op == KILN_SKILL_INPUT_RESET ? 0 : 0x500 + (r() % 50));
            }
            w.frame();
        }
        for (int f = 0; f < 600; ++f) w.frame();
        std::map<uint32_t, int> versions;
        for (const Run& run : w.runs) ++versions[run.a.version];
        for (auto& [v, n] : versions)
            if (n > 1) { ++bad; why = "seed " + std::to_string(seed) + ": version " + std::to_string(v) + " ran " + std::to_string(n) + "x"; }
        for (const Action& ui : w.ui_written)
            if (w.runs_of(ui) != 1) { ++bad; why = "seed " + std::to_string(seed) + ": the player's action v" + std::to_string(ui.version) + " ran " + std::to_string(w.runs_of(ui)) + "x"; }
        for (const auto& [a, end] : requests) {
            const int n = w.runs_of(a);
            const bool ok = end == KILN_SKILL_INPUT_SUPERSEDED ? n <= 1 : n == 1;
            if (!ok) { ++bad; why = "seed " + std::to_string(seed) + ": a request ended " + name(end) + " ran " + std::to_string(n) + "x"; }
            for (const Action& ui : w.ui_written)
                if (ui.version == a.version) { ++bad; why = "seed " + std::to_string(seed) + ": Kiln wrote a version the game stamped"; }
        }
        if (requests.size() < 5) { ++bad; why = "seed " + std::to_string(seed) + ": only " + std::to_string(requests.size()) + " requests ended"; }
    }
    check(bad == 0, "300 random worlds: no version runs twice, every player action runs once, every request ran as its end says", why);
}

void members() {
    fresh();
    KilnSkillInputRequest r{sizeof r, KILN_SKILL_INPUT_UNLOCK, 5, 0};
    uint32_t id = 7;
    check(si::submit(env(), 0, 0, &r, &id) == KILN_ERR_INVALID_ARGUMENT && id == 0, "owner 0: invalid argument, id 0");
    KilnSkillInputRequest shortr = r;
    shortr.size = 8;
    check(si::submit(env(), 11, 0, &shortr, &id) == KILN_ERR_INVALID_ARGUMENT, "a short record: invalid argument");
    check(si::submit(env(3, false), 11, 0, &r, &id) == KILN_ERR_REVOKED, "a revoked owner: revoked");
    si::Env server = env();
    server.client_side = false;
    check(si::submit(server, 11, 0, &r, &id) == KILN_ERR_UNAVAILABLE, "a dedicated server: unavailable");
    si::Env idle = env();
    idle.hooks = false;
    check(si::submit(idle, 11, 0, &r, &id) == KILN_ERR_UNAVAILABLE, "safe idle: unavailable");
    for (const KilnSkillInputRequest bad : {KilnSkillInputRequest{16, 3, 5, 0}, KilnSkillInputRequest{16, 0, 0, 0},
                                            KilnSkillInputRequest{16, 1, 0, 0}, KilnSkillInputRequest{16, 2, 5, 0},
                                            KilnSkillInputRequest{16, 0, 5, 1}})
        check(si::submit(env(), 11, 0, &bad, &id) == KILN_ERR_INVALID_ARGUMENT, "op above 2, unlock/unlearn without a node, reset with one, reserved: invalid");
    check(si::submit(env(0), 11, 0, &r, &id) == KILN_SKILL_INPUT_ERR_STALE, "no live client world: stale");
    check(si::submit(env(3), 11, 4, &r, &id) == KILN_SKILL_INPUT_ERR_STALE, "expected_session names another: stale");
    const uint32_t first = submit(KILN_SKILL_INPUT_UNLOCK, 5);
    KilnResult rc = KILN_OK;
    submit(KILN_SKILL_INPUT_UNLOCK, 6, 12, &rc);
    check(first && rc == KILN_SKILL_INPUT_ERR_BUSY, "a second request (any owner) while one is open: busy");
    check(status(first, 12).state == KILN_SKILL_INPUT_UNKNOWN && status(first + 1).state == KILN_SKILL_INPUT_UNKNOWN,
          "another owner, another id: UNKNOWN");
    uint32_t cancelled = 0;
    check(si::cancel(env(), 11, first, &cancelled) == KILN_OK && cancelled == 1 && status(first).state == KILN_SKILL_INPUT_CANCELLED,
          "cancel while queued: CANCELLED");
    // timeout while queued (the input never visits: blocked input, a paused game)
    const uint32_t t = submit(KILN_SKILL_INPUT_UNLOCK, 5);
    g_now.fetch_add(si::kQueueMs + 1);
    check(status(t).state == KILN_SKILL_INPUT_TIMEOUT, "queued longer than KILN_SKILL_INPUT_QUEUE_MS without a visit: TIMEOUT");
    // a sent request cannot be called back; the session's end cancels it; a revoked owner's queued one ends
    World w;
    for (int i = 0; i < 3; ++i) w.frame();
    const uint32_t s = submit(KILN_SKILL_INPUT_UNLOCK, 9);
    w.frame();
    w.frame();
    cancelled = 7;
    check(status(s).state == KILN_SKILL_INPUT_SENT && si::cancel(env(), 11, s, &cancelled) == KILN_OK && cancelled == 0 &&
              status(s).state == KILN_SKILL_INPUT_SENT,
          "cancel after SENT: 0, it stays sent");
    si::session_ended(3);
    check(status(s).state == KILN_SKILL_INPUT_CANCELLED, "the client world's STOPPING: CANCELLED");
    KilnSkillInputRequest rr{sizeof rr, KILN_SKILL_INPUT_UNLOCK, 1, 0};
    check(si::submit(env(3), 11, 0, &rr, &id) == KILN_SKILL_INPUT_ERR_STALE, "no submit binds to a stopped session");
    w.session = 4;
    KilnSkillInputRequest q{sizeof q, KILN_SKILL_INPUT_UNLOCK, 1, 0};
    uint32_t qid = 0;
    si::submit(env(4), 11, 0, &q, &qid);
    si::owner_gone(11);
    KilnSkillInputStatus qs{};
    qs.size = sizeof qs;
    si::status(env(4), 11, qid, &qs);
    check(qs.state == KILN_SKILL_INPUT_CANCELLED, "a revoked owner's queued request: CANCELLED");
    // an owner revoked while its submit ran
    g_owner_alive_answer = 0;
    check(si::submit(env(4), 13, 0, &q, &qid) == KILN_ERR_REVOKED, "revoked while the submit ran: revoked, the request cancelled");
    g_owner_alive_answer = 1;
    // a faulting write: CANCELLED, counted, nothing half written stays sent
    fresh();
    World f;
    for (int i = 0; i < 3; ++i) f.frame();
    const uint32_t fid = submit(KILN_SKILL_INPUT_UNLOCK, 3);
    f.fault_write = true;
    f.frame();
    f.frame();
    check(status(fid).state == KILN_SKILL_INPUT_CANCELLED && si::stats().faults == 1, "a guarded write that faults: CANCELLED, counted");
    // the record changes while sent (a respawn: another ClientPlayerInput): SUPERSEDED
    fresh();
    World a, b;
    for (int i = 0; i < 3; ++i) a.frame();
    const uint32_t aid = submit(KILN_SKILL_INPUT_UNLOCK, 3);
    a.frame();
    a.frame();
    b.step = a.step;
    b.frame();
    check(status(aid).state == KILN_SKILL_INPUT_SUPERSEDED, "the local player's record changed while sent: SUPERSEDED");
    // rebinding the producer cancels an open request; unbound: unavailable with the reason
    const uint32_t open = submit(KILN_SKILL_INPUT_UNLOCK, 3);
    si::bind(nullptr);
    check(status(open).state == KILN_SKILL_INPUT_CANCELLED, "the producer unbound: an open request ends CANCELLED");
    si::unbound_reason("not proven on this build");
    const char* why = nullptr;
    bool installed = true;
    check(!si::usable(&why, &installed) && !installed && why && std::strcmp(why, "not proven on this build") == 0 &&
              si::submit(env(), 11, 0, &r, &id) == KILN_ERR_UNAVAILABLE,
          "no proven path: every submit unavailable, the reason kept for kiln.caps");
}

std::atomic<int> g_installs{0};
si::Install install_ok(si::Layout* l, const char**) {
    g_installs.fetch_add(1);
    *l = kLayout;
    return si::Install::Bound;
}
si::Install install_again(si::Layout*, const char** why) {
    g_installs.fetch_add(1);
    *why = "threads not checked";
    return si::Install::Again;
}

void lazy_install() {
    si::reset_for_tests();
    si::set_clock_for_tests(&fake_clock);
    g_installs = 0;
    si::set_installer(&install_again);
    KilnSkillInputRequest r{sizeof r, KILN_SKILL_INPUT_UNLOCK, 5, 0};
    uint32_t id = 0;
    for (int i = 0; i < 3; ++i) si::submit(env(), 11, 0, &r, &id);
    check(g_installs == 3 && si::install_failed() && si::submit(env(), 11, 0, &r, &id) == KILN_ERR_UNAVAILABLE && g_installs == 3,
          "an install refused three times is final (as building input's)");
    si::reset_for_tests();
    g_installs = 0;
    si::set_installer(&install_ok);
    bool installed = true;
    check(si::usable(nullptr, &installed) && !installed, "ready, nothing hooked before the first submit");
    std::vector<std::thread> ts;
    std::atomic<int> ok{0};
    for (int i = 0; i < 8; ++i)
        ts.emplace_back([&, i] {
            KilnSkillInputRequest q{sizeof q, KILN_SKILL_INPUT_UNLOCK, static_cast<uint32_t>(5 + i), 0};
            uint32_t qid = 0;
            ok += si::submit(env(), static_cast<KilnOwner>(20 + i), 0, &q, &qid) == KILN_OK;
        });
    for (auto& t : ts) t.join();
    check(g_installs == 1 && ok == 1 && si::usable(nullptr, &installed) && installed,
          "eight concurrent first submits: one install, one request queued, the others busy");
}

void threads() {
    // callers on four threads while the producer visits: the producer never waits (a held slot skips the visit)
    fresh();
    World w;
    std::atomic<bool> stop{false};
    std::vector<std::thread> callers;
    for (int t = 0; t < 4; ++t)
        callers.emplace_back([&, t] {
            uint32_t id = 0;
            while (!stop.load()) {
                KilnSkillInputRequest q{sizeof q, KILN_SKILL_INPUT_UNLOCK, 0x700u + static_cast<uint32_t>(t), 0};
                uint32_t nid = 0;
                if (si::submit(env(), static_cast<KilnOwner>(30 + t), 0, &q, &nid) == KILN_OK) id = nid;
                KilnSkillInputStatus s{};
                s.size = sizeof s;
                si::status(env(), static_cast<KilnOwner>(30 + t), id, &s);
                uint32_t c = 0;
                if (s.state == KILN_SKILL_INPUT_QUEUED) si::cancel(env(), static_cast<KilnOwner>(30 + t), id, &c);
            }
        });
    {
        std::lock_guard hold(si::mutex_for_tests());
        const uint64_t before = si::stats().skipped;
        w.frame();
        check(si::stats().skipped == before + 1, "a visit while a caller holds the slot is skipped, not waited for");
    }
    for (int i = 0; i < 3000; ++i) w.frame();
    stop = true;
    for (auto& t : callers) t.join();
    std::map<uint32_t, int> versions;
    bool twice = false;
    for (const Run& r : w.runs) twice |= ++versions[r.a.version] > 1;
    check(!twice && si::stats().written > 0, "four threads submitting, asking and cancelling against 3000 visits: no version ran twice",
          std::to_string(si::stats().written) + " written");
}

}  // namespace

int main(int argc, char** argv) {
    const std::string repo = argc > 1 ? argv[1] : ".";
    layouts(repo);
    one_request();
    the_players_action();
    review_regressions();
    loadout_chain();
    random_worlds();
    members();
    lazy_install();
    threads();
    std::printf("client skill input: %d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
