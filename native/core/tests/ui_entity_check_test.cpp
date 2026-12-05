// SPDX-License-Identifier: MIT
// Host tests of kiln.ui.entitycheck (src/services/ui_entity_check.cpp, abi/services/kiln_ui_entity_check.h) on fakes:
// the server world's components, templates and singletons are byte arrays in this process; the game's query update is
// the query hook called with a frame (rbp) holding the player id and permission byte; the game's candidate test is a
// fake that, like the real one, reaches its geometry site (Kiln's geometry hook) only when every rule passes, writes 6 at
// its refusal exit and 0x1e for the building spark; the press's helpers are fakes answering per lock; the sequence
// registry holds sequences built in the game's layout (self-relative tracks of 0x48 bytes, events of 12, OpenHudScreen
// payloads with the screen at +0x60). Checked: availability and its refusals (another build, the feature, a symbol, a
// twin, a constant, the client's evidence, the core's readers, a refused hook), each measured build with its own
// values (server 26430253 and 27054986, and hosting clients 26430625 and 27054636: the player slot and the iterator
// block moved; the builds and values are the sigdb qualification's data, sigdb::qualified faked here), the install order on the tick, the
// arguments, the yes, every refusal and its order, the bounded wait, faults turning it off, one done per check on the
// tick, revoked owners. Run by test-ui-values.sh (ASan/UBSan, host compiler).
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "../src/services/ui_entity_check.cpp"

namespace {
int failures = 0, passes = 0;
#define CHECK(cond, ...)                                    \
    do {                                                    \
        if (cond) {                                         \
            ++passes;                                       \
            std::printf("PASS ");                           \
        } else {                                            \
            ++failures;                                     \
            std::printf("FAIL ");                           \
        }                                                   \
        std::printf(__VA_ARGS__);                           \
        std::printf("\n");                                  \
    } while (0)

using namespace kiln::entitycheck;
constexpr const char* kServer = "f0d824be7fcd48ebfe2458ff5c28da26060c2074e3ec1fcac587e5a1d508aeb2";      // 26430253
constexpr const char* kServerNew = "d6037fd60049a7f4a596f8d5015441e27ffa8d607893ed57231d8cb1c08a3605";  // 27054986
constexpr const char* kClient = "5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77";     // 26430625
constexpr const char* kClientNew = "9dc2f50dbc4e1734e75bdfc1f76cba141e5013529fa2b6b3f1af04398470253c";  // 27054636
// What sigdb resolves on each measured build (ui_entity_check_sigdb_test.py checks these against the exes): the query
// update's player slot, permission byte and iterator block (the raw disp8 of lea rdx,[rbp+block]) moved in 27054986
// (and client 27054636, which carries its code). Since 0.2.0-dev.32.16 the lock helpers' enable flags, the candidate
// test's spark code and the sequence's track and event layout are sigdb's too (the same on every measured build);
// `g_moved` stands in for a build measured with other values (ec_moved).
std::map<std::string, int64_t> g_moved;
std::map<std::string, int64_t> measured_on(const std::string& build) {
    std::map<std::string, int64_t> v = {
        {"ui/entity_check.player", 0xf90},       {"ui/entity_check.perm", 0xf88},
        {"ui/entity_check.block", 0xa0},         {"ui/entity_check.offer_offered", 0x2d},
        {"ui/entity_check.offer_override", 0xc}, {"ui/entity_check.offer_default", 0x8},
        {"ui/entity_check.lock_item", 0x10},     {"ui/entity_check.dyn_used", 0x1},
        {"ui/entity_check.lock_permission", 0x14}, {"ui/entity_check.toggle_extinguished", 0x10},
        {"ui/entity_check.lock_water", 0x19},    {"ui/entity_check.lock_success", 0xe0},
        {"ui/entity_check.seq_tracks", 0x10},    {"ui/entity_check.seq_count", 0x14},
        {"ui/entity_check.buff_enable", 0x64},   {"ui/entity_check.daytime_enable", 0xa0},
        {"ui/entity_check.spark_out", 0x1e},     {"ui/entity_check.track_stride", 0x48},
        {"ui/entity_check.track_event_count", 4}, {"ui/entity_check.event_payload", 4},
        {"ui/entity_check.event_stride", 12}};
    if (build == kServerNew || build == kClientNew) {
        v["ui/entity_check.player"] = 0xf98;
        v["ui/entity_check.block"] = 0xe0;
    }
    if (build == kClient || build == kClientNew) {  // the client's own evidence of the screen a sequence opens
        v["ui/entity_check.open_hud"] = 0x30f29e01;
        v["ui/entity_check.open_hud_screen"] = 0x60;
    }
    for (const auto& [k, x] : g_moved) v[k] = x;
    return v;
}
constexpr uint32_t CHEST = KILN_UI_ENTITY_SCREEN_STORAGE_CHEST, FACTORY = KILN_UI_ENTITY_SCREEN_FACTORY,
                   ALTAR = KILN_UI_ENTITY_SCREEN_FLAME_ALTAR;
constexpr uint32_t kPlayer = 3, kOtherPlayer = 4, kChest = 5000, kStation = 5001, kAltar = 5002, kLoot = 5003;
constexpr uint32_t kSeqChest = 0x111, kSeqFactory = 0x222, kSeqAltar = 0x333, kSeqLoot = 0x444, kSeqNone = 0x555,
                   kSeqMixed = 0x666;

uint8_t code[64];  // stand-ins of the game's functions: their addresses only
uintptr_t at(int k) { return reinterpret_cast<uintptr_t>(&code[k]); }
const uintptr_t HOOK = at(1), CAND = at(2), GEO = at(3), REFUSAL = at(4), BUFF = at(5), TOGGLE = at(6), DAY = at(7),
                PERMS = at(8), GUID = at(9), SEQ = at(10), OFFERED = at(11);

std::string sha = kServer;
bool client = false, ticks_ok = true, hook_fails = false;
std::set<std::string> open_features;
std::map<std::string, uintptr_t> symbols;
std::map<std::string, int64_t> constants;
struct Mid {
    uintptr_t target;
    std::string label;
    KilnMidFn fn;
};
std::vector<Mid> mids;
void (*tick_fn)(void*) = nullptr;
std::set<KilnOwner> alive;
std::vector<std::string> logs;

// the server world
uint8_t world_obj[16];
bool have_world = true;
std::map<std::pair<uint32_t, uint32_t>, std::vector<uint8_t>> comps, templates;  // (hash, entity) -> bytes
std::map<std::string, std::vector<uint8_t>> singletons;
std::map<uint32_t, std::vector<uint8_t>> sequences;  // id -> resource bytes
uint8_t* comp(uint32_t hash, uint32_t e, size_t size) {
    auto& v = comps[{hash, e}];
    v.assign(size, 0);
    return v.data();
}
uint8_t* tmpl(uint32_t hash, uint32_t e, size_t size) {
    auto& v = templates[{hash, e}];
    v.assign(size, 0);
    return v.data();
}

// the game's code
enum class Rules { Pass, Refuse, Spark };
std::map<uint32_t, Rules> rules;  // the candidate test's rules per target (default Pass)
bool candidate_faults = false, buff_locked = false, day_locked = false, perms_fault = false;
uint8_t player_perms = 0xff;
struct Call {
    uintptr_t block;
    uint32_t target;
    uint8_t perm;
};
std::vector<Call> candidate_calls;
std::vector<uintptr_t> infos_seen;
uint8_t frame[0x2000];  // the query update's frame; rbp = frame + 0x100
constexpr uintptr_t kRbp = 0x100;
uint32_t player_slot = 0xf90;  // where this build's query update keeps the iterated player's id (rbp-relative)
uintptr_t rbp() { return reinterpret_cast<uintptr_t>(frame) + kRbp; }

struct Got {
    uint64_t id;
    uint32_t why;
    std::string reason;
    void* user;
};
std::vector<Got> got;
void KILN_CALL on_done(uint64_t id, uint32_t why, const char* reason, void* user) {
    got.push_back({id, why, reason ? reason : "<null>", user});
}

uint32_t fnv16(const uint8_t* g) {
    uint32_t h = 0x811c9dc5u;
    for (int i = 0; i < 16; ++i) h = (h ^ g[i]) * 0x1000193u;
    return h;
}

// The fake game's own layout of what ui.entity_check reads (measured_on's values unless a test moves them).
struct GameLayout {
    size_t track = 0x48, event = 12, count = 4, payload = 4;  // track stride, event stride, a track's count, payload
    size_t buff = 0x64, daytime = 0xa0;                        // the lock helpers' enable flags
    uint8_t spark = 0x1e;                                      // the candidate test's spark refusal
};
GameLayout gl;

// A sequence in the game's layout: +0x10 self-relative tracks, +0x14 count; a track (0x48) +0 self-relative events,
// +4 count; an event (12) +0 type, +4 self-relative payload; an OpenHudScreen payload has its screen at +0x60.
void make_sequence(uint32_t id, std::vector<std::vector<int>> tracks) {
    std::vector<uint8_t> b(0x10000, 0);
    auto put32 = [&](size_t at, uint32_t v) { std::memcpy(&b[at], &v, 4); };
    const size_t track0 = 0x40, events0 = 0x1000, payload0 = 0x4000;
    put32(0x10, static_cast<uint32_t>(track0 - 0x10));
    put32(0x14, static_cast<uint32_t>(tracks.size()));
    size_t ev = events0, pay = payload0;
    for (size_t k = 0; k < tracks.size(); ++k) {
        const size_t t = track0 + k * gl.track;
        put32(t, static_cast<uint32_t>(ev - t));
        put32(t + gl.count, static_cast<uint32_t>(tracks[k].size()));
        for (int screen : tracks[k]) {
            put32(ev, screen >= 0 ? 0x30f29e01u : 0x12345678u);  // another event type when < 0
            put32(ev + gl.payload, static_cast<uint32_t>(pay - (ev + gl.payload)));
            b[pay + 0x60] = static_cast<uint8_t>(screen >= 0 ? screen : 99);
            ev += gl.event;
            pay += 0x80;
        }
    }
    sequences[id] = std::move(b);
}

// A sequence of `tracks` tracks of one OpenHudScreen event each: 22 in all but the last, `last` there (a walk that stops
// early never sees it).
void make_long_sequence(uint32_t id, uint32_t tracks, int last) {
    const size_t track0 = 0x40, events0 = track0 + tracks * 0x48 + 0x40, payload0 = events0 + tracks * 12 + 0x40;
    std::vector<uint8_t> b(payload0 + tracks * 0x80 + 0x100, 0);
    auto put32 = [&](size_t at, uint32_t v) { std::memcpy(&b[at], &v, 4); };
    put32(0x10, static_cast<uint32_t>(track0 - 0x10));
    put32(0x14, tracks);
    for (uint32_t k = 0; k < tracks; ++k) {
        const size_t t = track0 + k * 0x48, ev = events0 + k * 12, pay = payload0 + k * 0x80;
        put32(t, static_cast<uint32_t>(ev - t));
        put32(t + 4, 1);
        put32(ev, 0x30f29e01u);
        put32(ev + 4, static_cast<uint32_t>(pay - (ev + 4)));
        b[pay + 0x60] = static_cast<uint8_t>(k + 1 == tracks ? last : 22);
    }
    sequences[id] = std::move(b);
}
// One track of `events` OpenHudScreen events: 22 in all but the last, `last` there.
void make_long_track(uint32_t id, uint32_t events, int last) {
    const size_t track0 = 0x40, events0 = 0x100, payload0 = events0 + events * 12 + 0x40;
    std::vector<uint8_t> b(payload0 + 0x100, 0);
    auto put32 = [&](size_t at, uint32_t v) { std::memcpy(&b[at], &v, 4); };
    put32(0x10, static_cast<uint32_t>(track0 - 0x10));
    put32(0x14, 1);
    put32(track0, static_cast<uint32_t>(events0 - track0));
    put32(track0 + 4, events);
    for (uint32_t j = 0; j < events; ++j) {
        const size_t ev = events0 + j * 12;
        put32(ev, 0x30f29e01u);
        put32(ev + 4, static_cast<uint32_t>(payload0 + (j + 1 == events ? 0x80 : 0) - (ev + 4)));
    }
    b[payload0 + 0x60] = 22;
    b[payload0 + 0x80 + 0x60] = static_cast<uint8_t>(last);
    sequences[id] = std::move(b);
}

KilnOwner owner(KilnOwner o) {
    alive.insert(o);
    return o;
}

// sigdb::qualified as the core answers it over the definitions' data (sigdb_problem_test.cpp tests the core's): the
// side's measured builds (server.d/ui-entity-check.json, client.d/... for a hosting client), each with its own values.
bool fake_qualified(const char* f, std::string* why) {
    if (std::string(f) != "ui.entity_check") return *why = std::string(f) + " names no build it was measured on", false;
    const std::vector<std::string> builds = client ? std::vector<std::string>{kClient, kClientNew}
                                                   : std::vector<std::string>{kServer, kServerNew};
    if (std::find(builds.begin(), builds.end(), sha) == builds.end())
        return *why = client ? "ui.entity_check is measured on game builds 26430625, 27054636 only; this game is another build"
                             : "ui.entity_check is measured on game builds 26430253, 27054986 only; this game is another build",
               false;
    for (const auto& [n, want] : measured_on(sha)) {
        const auto it = constants.find(n);
        if (it == constants.end()) return *why = n + " did not resolve", false;
        if (it->second != want) {
            char text[96];
            std::snprintf(text, sizeof text, " is %#llx, not the %#llx measured on this build",
                          static_cast<unsigned long long>(it->second), static_cast<unsigned long long>(want));
            return *why = n + text, false;
        }
    }
    return true;
}

void wire_fakes() {
    CheckEnv& e = env();
    e = CheckEnv{};
    e.qualified = [](const char* f, std::string* why) { return fake_qualified(f, why); };
    e.feature_open = [](const char* n) { return open_features.count(n) != 0; };
    e.symbol = [](const char* n, uintptr_t* out) {
        auto it = symbols.find(n);
        if (it == symbols.end()) return false;
        *out = it->second;
        return true;
    };
    e.constant = [](const char* n, int64_t* out) {
        auto it = constants.find(n);
        if (it == constants.end()) return false;
        *out = it->second;
        return true;
    };
    e.hook_mid = [](uintptr_t target, const char* label, KilnMidFn fn) -> KilnResult {
        if (hook_fails && target == HOOK) return KILN_ERR_UNAVAILABLE;
        mids.push_back({target, label, fn});
        return KILN_OK;
    };
    e.subscribe_tick = [](void (*fn)(void*), void*) {
        if (!ticks_ok) return false;
        tick_fn = fn;
        return true;
    };
    e.owner_alive = [](KilnOwner o) { return alive.count(o) != 0; };
    e.world = []() -> uintptr_t { return have_world ? reinterpret_cast<uintptr_t>(world_obj) : 0; };
    e.component = [](uintptr_t, uint32_t hash, uint32_t entity) -> uintptr_t {
        auto it = comps.find({hash, entity});
        return it == comps.end() ? 0 : reinterpret_cast<uintptr_t>(it->second.data());
    };
    e.template_component = [](uintptr_t, uint32_t hash, uint32_t entity) -> uintptr_t {
        auto it = templates.find({hash, entity});
        return it == templates.end() ? 0 : reinterpret_cast<uintptr_t>(it->second.data());
    };
    e.singleton = [](uintptr_t, const char* name) -> uintptr_t {
        auto it = singletons.find(name);
        return it == singletons.end() ? 0 : reinterpret_cast<uintptr_t>(it->second.data());
    };
    e.read = [](void* dst, uintptr_t src, size_t n) {
        if (!src) return false;
        std::memcpy(dst, reinterpret_cast<const void*>(src), n);
        return true;
    };
    e.call_candidate = [](uintptr_t fn, uint8_t* out, uintptr_t block, uint32_t target, uint8_t perm) {
        candidate_calls.push_back({block, target, perm});
        if (fn != CAND || candidate_faults) return false;
        // The real candidate first requires an offer runtime, then tests its isOffered byte before any other rule.
        // The Offered hook is on that conditional jump, after the compare; missing components still refuse before it.
        const auto offer = comps.find({0x78ee0f23u, target});
        if (offer == comps.end()) {
            out[0] = 6;
            return true;
        }
        KilnRegisters offered{};
        offered.rflags = 0x202 | (offer->second[0x2d] ? 0 : 0x40);
        for (const Mid& m : mids)
            if (m.target == OFFERED) m.fn(&offered, nullptr);
        if (offered.rflags & 0x40) {
            out[0] = 6;
            return true;
        }
        const auto it = rules.find(target);
        const Rules r = it == rules.end() ? Rules::Pass : it->second;
        if (r == Rules::Spark) {
            out[0] = gl.spark;
            return true;
        }
        if (r == Rules::Refuse) {
            out[0] = 6;
            return true;
        }
        // every rule passed: the game reaches its geometry site (Kiln's hook), which sends it to the refusal exit
        KilnRegisters regs{};
        regs.rip = 0xF00D;
        for (const Mid& m : mids)
            if (m.target == GEO) m.fn(&regs, nullptr);
        out[0] = regs.rip == REFUSAL ? 6 : 0;  // the refusal exit writes 6; geometry would have decided otherwise
        return true;
    };
    e.call_bool = [](uintptr_t fn, uintptr_t a, uintptr_t b, bool* out) {
        const uint8_t* lock = reinterpret_cast<const uint8_t*>(a);
        if (fn == BUFF) *out = lock[gl.buff] && buff_locked && b;
        else if (fn == DAY) *out = lock[gl.daytime] && day_locked && b;
        // as the game's helper (C 0x2a64d0): mode 0 locks while on, mode 1 while off, another mode never
        else if (fn == TOGGLE) *out = lock[0x3c] && (lock[0x40] == 0 ? b != 0 : lock[0x40] == 1 && b == 0);
        else return false;
        return true;
    };
    e.call_permissions = [](uintptr_t fn, uint32_t id, uintptr_t infos, uint8_t* out) {
        infos_seen.push_back(infos);
        if (fn != PERMS || perms_fault) return false;
        *out = id == kPlayer ? player_perms : 0;
        return true;
    };
    e.call_guid_to_seq = [](uintptr_t fn, uintptr_t guid, uint32_t* out) {
        if (fn != GUID) return false;
        *out = fnv16(reinterpret_cast<const uint8_t*>(guid));
        return true;
    };
    e.call_sequence = [](uintptr_t fn, uint32_t id, uintptr_t, uintptr_t* out) {
        if (fn != SEQ) return false;
        auto it = sequences.find(id);
        *out = it == sequences.end() ? 0 : reinterpret_cast<uintptr_t>(it->second.data());
        return true;
    };
    e.call_done = [](KilnUiEntityCheckDoneFn fn, uint64_t id, uint32_t why, const char* reason, void* user) {
        fn(id, why, reason, user);
        return true;
    };
    e.log = [](int, const char* text) { logs.push_back(text); };
}

void setup() {
    reset_for_tests();
    wire_fakes();
    sha = kServer;
    client = false;
    ticks_ok = true;
    hook_fails = false;
    open_features = {"ui.entity_check"};
    symbols = {{"ui/EntityCheckQueryHook", HOOK},   {"ui/EntityCheckCandidate", CAND},      {"ui/EntityCheckGeometry", GEO},
               {"ui/EntityCheckRefusal", REFUSAL},  {"ui/EntityCheckBuffLock", BUFF},        {"ui/EntityCheckToggleLock", TOGGLE},
               {"ui/EntityCheckDaytimeLock", DAY},  {"ui/EntityCheckPermissions", PERMS},    {"ui/EntityCheckGuidToSeq", GUID},
               {"ui/EntityCheckSequence", SEQ},     {"ui/EntityCheckBuffLockCall", BUFF},    {"ui/EntityCheckToggleLockCall", TOGGLE},
               {"ui/EntityCheckDaytimeLockCall", DAY}, {"ui/EntityCheckPermissionsCall", PERMS},
               {"ui/EntityCheckGuidToSeqCall", GUID}, {"ui/EntityCheckCandidateCallee", CAND},
               {"ui/EntityCheckGeometryExit", REFUSAL}, {"ui/EntityCheckOffered", OFFERED},
               {"ui/EntityCheckOfferRefusal", REFUSAL}};
    g_moved.clear();
    gl = GameLayout{};
    constants = measured_on(kServer);
    player_slot = 0xf90;
    mids.clear();
    tick_fn = nullptr;
    alive.clear();
    logs.clear();
    have_world = true;
    comps.clear();
    templates.clear();
    singletons = {{"BasicPlayerInfos", std::vector<uint8_t>(16 * 0xa0)},
                  {"g38_daytime::Daytime", std::vector<uint8_t>(0x80)},
                  {"ActionSequenceRegistry", std::vector<uint8_t>(0x100)}};
    sequences.clear();
    make_sequence(kSeqChest, {{-1, 22}, {-1}});
    make_sequence(kSeqFactory, {{28}});
    make_sequence(kSeqAltar, {{12, -1}});
    make_sequence(kSeqLoot, {{21}});
    make_sequence(kSeqNone, {{-1, -1}});
    make_sequence(kSeqMixed, {{22}, {21}});
    // offered entities: the offer runtime (isOffered +0x2d, override +0xc, default +8)
    for (auto [e, seq] : {std::pair{kChest, kSeqChest}, {kStation, kSeqFactory}, {kAltar, kSeqAltar}, {kLoot, kSeqLoot}}) {
        uint8_t* o = comp(0x78ee0f23u, e, 0x38);
        o[0x2d] = 1;
        std::memcpy(o + 8, &seq, 4);
    }
    comp(0x39b3d879u, kPlayer, 0x1d8);  // the player's BuffContainer
    rules.clear();
    candidate_faults = buff_locked = day_locked = perms_fault = false;
    player_perms = 0xff;
    candidate_calls.clear();
    infos_seen.clear();
    std::memset(frame, 0, sizeof frame);
    got.clear();
}

KilnUiEntityCheckStatus status_now() {
    KilnUiEntityCheckStatus s{};
    s.size = sizeof s;
    table()->status(&s);
    return s;
}
uint64_t ask(KilnOwner o, uint32_t target, uint32_t kind, uint32_t player = kPlayer, void* user = nullptr) {
    uint64_t id = 0;
    return table()->check(o, player, target, kind, &on_done, user, &id) == KILN_OK ? id : 0;
}
void tick() {
    if (tick_fn) tick_fn(nullptr);
}
// The game's query update iterates `player`: its hook after the permission byte.
void query(uint32_t player = kPlayer, uint8_t perm = 0x3f) {
    std::memcpy(frame + kRbp + player_slot, &player, 4);
    frame[kRbp + 0xf88] = perm;
    KilnRegisters r{};
    r.rbp = rbp();
    r.rip = 0xBEEF;
    for (const Mid& m : mids)
        if (m.target == HOOK) m.fn(&r, nullptr);
}
void step(uint32_t player = kPlayer) {  // a server step (the query) and the tick after it
    query(player);
    tick();
}
const Got* result_of(uint64_t id) {
    for (const auto& g2 : got)
        if (g2.id == id) return &g2;
    return nullptr;
}
bool ended(uint64_t id, uint32_t why) {
    size_t n = 0;
    for (const auto& g2 : got) n += g2.id == id;
    const Got* r = result_of(id);
    return n == 1 && r && r->why == why;
}
bool prepared() {
    const bool on = status_now().available == 1;
    tick();
    return on && g_on.load();
}

// ---------------------------------------------------------------------------------------------------------------------

void ec_install() {
    setup();
    CHECK(table()->header.size == sizeof(KilnUiEntityCheckApi) && table()->header.version == 1 && table()->status &&
              table()->check,
          "entity check: an independent table {%u, 1} with status and check", table()->header.size);
    CHECK(mids.empty() && !tick_fn, "entity check: nothing hooked or subscribed before the first call");
    const KilnUiEntityCheckStatus s = status_now();
    CHECK(s.available == 1 && s.reason[0] == 0 && mids.empty() && tick_fn,
          "entity check: the first status schedules the hooks for the server tick (none yet)");
    tick();
    CHECK(mids.size() == 3 && mids[0].target == GEO && mids[0].label == "ui.entity_check/Geometry" &&
              mids[1].target == OFFERED && mids[1].label == "ui.entity_check/Offered" &&
              mids[2].target == HOOK && mids[2].label == "ui.entity_check/QueryHook" && g_on.load(),
          "entity check: on the tick the geometry and offer hooks go in before the query hook");
    status_now();
    tick();
    CHECK(mids.size() == 3, "entity check: installed once");
    setup();
    client = true;
    sha = kClient;
    constants["ui/entity_check.open_hud"] = 0x30f29e01;
    constants["ui/entity_check.open_hud_screen"] = 0x60;
    CHECK(prepared(), "entity check: a hosting client on its measured build (with the client's evidence) is available");
}

void ec_unavailable() {
    struct Case {
        const char* name;
        std::function<void()> make;
        const char* part;
    };
    const Case cases[] = {
        {"another server build", [] { sha = std::string(64, '0'); }, "measured"},
        {"a client without its evidence", [] { client = true; sha = kClient; }, "open_hud"},
        {"a client of another build", [] { client = true; sha = kServer; }, "measured"},
        {"the feature", [] { open_features.clear(); }, "ui.entity_check"},
        {"a symbol", [] { symbols.erase("ui/EntityCheckDaytimeLock"); }, "EntityCheckDaytimeLock"},
        {"the offer hook", [] { symbols.erase("ui/EntityCheckOffered"); }, "EntityCheckOffered"},
        {"the offer refusal not the geometry's", [] { symbols["ui/EntityCheckOfferRefusal"] = at(31); }, "OfferRefusal"},
        {"a twin disagreeing", [] { symbols["ui/EntityCheckBuffLockCall"] = at(30); }, "BuffLockCall"},
        {"the refusal exit not the geometry's", [] { symbols["ui/EntityCheckGeometryExit"] = at(31); }, "GeometryExit"},
        {"a constant", [] { constants.erase("ui/entity_check.perm"); }, "entity_check.perm"},
        {"a constant not measured", [] { constants["ui/entity_check.lock_success"] = 0xe8; }, "lock_success"},
        {"the core's readers", [] { env().component = nullptr; }, "GetComponent"},
        {"no server tick", [] { ticks_ok = false; }, "tick"},
    };
    for (const auto& c : cases) {
        setup();
        c.make();
        const KilnUiEntityCheckStatus s = status_now();
        uint64_t id = 7;
        const KilnResult rc = table()->check(owner(1), kPlayer, kChest, CHEST, &on_done, nullptr, &id);
        tick();
        CHECK(s.available == 0 && std::strstr(s.reason, c.part) && rc == KILN_ERR_UNAVAILABLE && id == 0 && mids.empty() &&
                  got.empty(),
              "entity check unavailable: %s -> status 0 ('%s'), check UNAVAILABLE, nothing hooked", c.name, s.reason);
    }
    // a refused hook: the queued checks end NOT_CONFIRMED, off for the session
    setup();
    hook_fails = true;
    status_now();
    const uint64_t a = ask(owner(1), kChest, CHEST);
    tick();
    CHECK(a != 0 && ended(a, KILN_UI_ENTITY_SCREEN_WHY_NOT_CONFIRMED) && status_now().available == 0 && !g_on.load(),
          "entity check unavailable: a refused hook -> the queued check NOT_CONFIRMED, off");
}

void ec_arguments() {
    setup();
    prepared();
    uint64_t id = 9;
    CHECK(table()->check(owner(1), kPlayer, kChest, CHEST, &on_done, nullptr, nullptr) == KILN_ERR_INVALID_ARGUMENT,
          "entity check args: no id -> INVALID_ARGUMENT");
    CHECK(table()->check(0, kPlayer, kChest, CHEST, &on_done, nullptr, &id) == KILN_ERR_INVALID_ARGUMENT && id == 0 &&
              table()->check(owner(1), 0, kChest, CHEST, &on_done, nullptr, &id) == KILN_ERR_INVALID_ARGUMENT &&
              table()->check(owner(1), kPlayer, 0, CHEST, &on_done, nullptr, &id) == KILN_ERR_INVALID_ARGUMENT &&
              table()->check(owner(1), kPlayer, kChest, 0, &on_done, nullptr, &id) == KILN_ERR_INVALID_ARGUMENT &&
              table()->check(owner(1), kPlayer, kChest, CHEST, nullptr, nullptr, &id) == KILN_ERR_INVALID_ARGUMENT,
          "entity check args: owner, player, target, screen 0 or no done -> INVALID_ARGUMENT, id 0");
    CHECK(table()->check(owner(1), kPlayer, kChest, KILN_UI_ENTITY_SCREEN_ALTAR_ITEM_PICKUP + 1, &on_done, nullptr, &id) ==
                  KILN_ERR_UNAVAILABLE &&
              table()->check(owner(1), kPlayer, kChest, 32, &on_done, nullptr, &id) == KILN_ERR_UNAVAILABLE &&
              table()->check(owner(1), kPlayer, kChest, 0x80000003u, &on_done, nullptr, &id) == KILN_ERR_UNAVAILABLE &&
              id == 0,
          "entity check args: a kind it does not know (11, 32, 0x80000003) -> UNAVAILABLE");
    CHECK(table()->check(2, kPlayer, kChest, CHEST, &on_done, nullptr, &id) == KILN_ERR_REVOKED,
          "entity check args: a retired owner -> REVOKED");
    // one open check per player (a client asks one at a time): a second for the same player is refused at once and
    // runs nothing; another player's is taken
    const uint64_t first = ask(owner(1), kChest, CHEST);
    id = 9;
    const KilnResult again = table()->check(owner(1), kPlayer, kAltar, ALTAR, &on_done, nullptr, &id);
    const uint64_t other = ask(owner(1), kChest, CHEST, kOtherPlayer);
    CHECK(first != 0 && again == KILN_ERR_BUFFER_TOO_SMALL && id == 0 && other != 0 && status_now().pending == 2,
          "entity check args: a second open check for the same player -> BUFFER_TOO_SMALL (one per player); another "
          "player's is taken");
    query(kPlayer);
    CHECK(candidate_calls.size() == 1, "entity check args: one call of the game's test for the player per update");
    tick();
    CHECK(ended(first, KILN_UI_ENTITY_SCREEN_WHY_NONE) && ask(owner(1), kAltar, ALTAR) != 0,
          "entity check args: once decided, the player may ask again");
    // the process-wide bound, many players
    setup();
    prepared();
    for (uint32_t i = 0; i < KILN_UI_ENTITY_CHECK_WAITING; ++i) ask(owner(1), kChest, CHEST, 100 + i);
    CHECK(table()->check(owner(1), 100 + KILN_UI_ENTITY_CHECK_WAITING, kChest, CHEST, &on_done, nullptr, &id) ==
                  KILN_ERR_BUFFER_TOO_SMALL &&
              status_now().pending == KILN_UI_ENTITY_CHECK_WAITING,
          "entity check args: %u open -> BUFFER_TOO_SMALL", KILN_UI_ENTITY_CHECK_WAITING);
}

void ec_yes() {
    setup();
    prepared();
    int user = 5;
    const uint64_t a = ask(owner(1), kChest, CHEST, kPlayer, &user);
    tick();
    CHECK(got.empty() && candidate_calls.empty(), "entity check yes: nothing decided without the player's query");
    query(kOtherPlayer);
    CHECK(candidate_calls.empty(), "entity check yes: another player's query never runs it");
    query(kPlayer, 0x2a);
    CHECK(candidate_calls.size() == 1 && candidate_calls[0].block == rbp() - 0x60 && candidate_calls[0].target == kChest &&
              candidate_calls[0].perm == 0x2a && got.empty(),
          "entity check yes: the player's query calls the game's test with its own block [rbp-0x60], the entity and its "
          "permission byte; not decided inside the step");
    tick();
    const Got* r = result_of(a);
    CHECK(ended(a, KILN_UI_ENTITY_SCREEN_WHY_NONE) && r->reason.empty() && r->user == &user,
          "entity check yes: every rule passed, no lock, the sequence opens only 22 -> NONE on the tick");
    query(kPlayer);
    tick();
    CHECK(candidate_calls.size() == 1 && got.size() == 1, "entity check yes: decided once");
    // the game's own candidates: the geometry hook leaves them alone
    KilnRegisters regs{};
    regs.rip = 0x1234;
    on_geometry(&regs, nullptr);
    CHECK(regs.rip == 0x1234, "entity check yes: the geometry hook changes nothing for the game's own candidates");
    // the factory and the altar (two players, the same step)
    const uint64_t f = ask(owner(1), kStation, FACTORY), al = ask(owner(1), kAltar, ALTAR, kOtherPlayer);
    query(kPlayer);
    step(kOtherPlayer);
    CHECK(ended(f, KILN_UI_ENTITY_SCREEN_WHY_NONE) && ended(al, KILN_UI_ENTITY_SCREEN_WHY_NONE),
          "entity check yes: a factory (28) and an altar (12), both in the same step");
}

// Server 27054986 (d6037fd6): measured too, with its own query frame (the player's id at rbp+0xf98, the iterator block
// at rbp-0x20); every value is its own build's, never another's.
void ec_builds() {
    setup();
    sha = kServerNew;
    constants = measured_on(kServerNew);
    player_slot = 0xf98;
    CHECK(prepared(), "entity check builds: server 27054986 with its own measured values is available ('%s')",
          status_now().reason);
    const uint32_t stale = kOtherPlayer;  // what 26430253's player slot holds on 27054986: not the iterated player
    std::memcpy(frame + kRbp + 0xf90, &stale, 4);
    const uint64_t a = ask(owner(1), kChest, CHEST);
    query(kPlayer, 0x2a);
    CHECK(candidate_calls.size() == 1 && candidate_calls[0].block == rbp() - 0x20 &&
              candidate_calls[0].target == kChest && candidate_calls[0].perm == 0x2a,
          "entity check builds: on 27054986 the query hook reads the player at rbp+0xf98 and the permission byte at "
          "rbp+0xf88, and calls the game's test with that update's block rbp-0x20 (the raw disp8 0xe0, sign-extended)");
    tick();
    CHECK(ended(a, KILN_UI_ENTITY_SCREEN_WHY_NONE), "entity check builds: on 27054986 a chest every rule passes -> NONE");
    // client 27054636 (hosting): server 27054986's code, so its values; the client's evidence as on 26430625
    setup();
    client = true;
    sha = kClientNew;
    constants = measured_on(kClientNew);
    player_slot = 0xf98;
    CHECK(prepared(), "entity check builds: a hosting client 27054636 with its own measured values is available ('%s')",
          status_now().reason);
    std::memcpy(frame + kRbp + 0xf90, &stale, 4);
    const uint64_t c2 = ask(owner(1), kChest, CHEST);
    query(kPlayer, 0x2b);
    CHECK(candidate_calls.size() == 1 && candidate_calls[0].block == rbp() - 0x20 && candidate_calls[0].perm == 0x2b,
          "entity check builds: on client 27054636 the hook reads the player at rbp+0xf98 and passes the block rbp-0x20");
    tick();
    CHECK(ended(c2, KILN_UI_ENTITY_SCREEN_WHY_NONE), "entity check builds: on client 27054636 a chest every rule passes -> NONE");
    // 26430253's block is rbp-0x60 (0xa0)
    setup();
    prepared();
    ask(owner(1), kChest, CHEST);
    query(kPlayer);
    CHECK(candidate_calls.size() == 1 && candidate_calls[0].block == rbp() - 0x60,
          "entity check builds: on 26430253 the block is rbp-0x60 (the raw disp8 0xa0, sign-extended)");
    struct Case {
        const char* name;
        std::function<void()> make;
        const char* part;
    };
    const Case cases[] = {
        {"27054986 with 26430253's player slot",
         [] { sha = kServerNew; constants = measured_on(kServerNew); constants["ui/entity_check.player"] = 0xf90; },
         "ui/entity_check.player"},
        {"27054986 with 26430253's block",
         [] { sha = kServerNew; constants = measured_on(kServerNew); constants["ui/entity_check.block"] = 0xa0; },
         "ui/entity_check.block"},
        {"26430253 with 27054986's block", [] { constants["ui/entity_check.block"] = 0xe0; }, "ui/entity_check.block"},
        {"26430253 with 27054986's player slot", [] { constants["ui/entity_check.player"] = 0xf98; },
         "ui/entity_check.player"},
        {"no block", [] { constants.erase("ui/entity_check.block"); }, "ui/entity_check.block"},
        {"client 27054636 with 26430625's player slot",
         [] { client = true; sha = kClientNew; constants = measured_on(kClientNew); constants["ui/entity_check.player"] = 0xf90; },
         "ui/entity_check.player"},
        {"client 27054636 with 26430625's block",
         [] { client = true; sha = kClientNew; constants = measured_on(kClientNew); constants["ui/entity_check.block"] = 0xa0; },
         "ui/entity_check.block"},
        {"client 26430625 with 27054636's player slot",
         [] { client = true; sha = kClient; constants = measured_on(kClient); constants["ui/entity_check.player"] = 0xf98; },
         "ui/entity_check.player"},
        {"client 27054636 without the client's evidence",
         [] { client = true; sha = kClientNew; constants = measured_on(kClientNew); constants.erase("ui/entity_check.open_hud"); },
         "open_hud"},
        {"a hosting client of 27054986's code (not measured)",
         [] { client = true; sha = kServerNew; constants = measured_on(kServerNew);
              constants["ui/entity_check.open_hud"] = 0x30f29e01; constants["ui/entity_check.open_hud_screen"] = 0x60; },
         "measured"},
    };
    for (const auto& c : cases) {
        setup();
        c.make();
        const KilnUiEntityCheckStatus s = status_now();
        uint64_t id = 7;
        const KilnResult rc = table()->check(owner(1), kPlayer, kChest, CHEST, &on_done, nullptr, &id);
        tick();
        CHECK(s.available == 0 && std::strstr(s.reason, c.part) && rc == KILN_ERR_UNAVAILABLE && id == 0 && mids.empty(),
              "entity check builds: %s -> unavailable ('%s'), nothing hooked", c.name, s.reason);
    }
}

struct Refusal {
    const char* name;
    std::function<void()> make;
    uint32_t target, kind, why;
    const char* part;
};

void ec_refusals() {
    auto lock_on = [](uint32_t e) {
        uint8_t* l = tmpl(0xfba1f222u, e, 0x100);
        comp(0x7cd057a3u, e, 2);  // DynamicInteractionLock {destroy, itemUsed}
        return l;
    };
    const Refusal cases[] = {
        {"no offer runtime", [] { comps.erase({0x78ee0f23u, kChest}); }, kChest, CHEST,
         KILN_UI_ENTITY_SCREEN_WHY_NOT_OFFERED, "offers no interaction"},
        {"not offered now", [] { comps[{0x78ee0f23u, kChest}][0x2d] = 0; }, kChest, CHEST,
         KILN_UI_ENTITY_SCREEN_WHY_NOT_OFFERED, "now"},
        {"the target selection refuses", [] { rules[kChest] = Rules::Refuse; }, kChest, CHEST,
         KILN_UI_ENTITY_SCREEN_WHY_NOT_CONFIRMED, "knowledge"},
        {"the building spark", [] { rules[kChest] = Rules::Spark; }, kChest, CHEST, KILN_UI_ENTITY_SCREEN_WHY_NOT_CONFIRMED,
         "spark"},
        {"a required item never used", [=] { uint32_t i = 77; std::memcpy(lock_on(kChest) + 0x10, &i, 4); }, kChest, CHEST,
         KILN_UI_ENTITY_SCREEN_WHY_LOCKED, "item"},
        {"a buff lock", [=] { lock_on(kChest)[0x64] = 1; buff_locked = true; }, kChest, CHEST,
         KILN_UI_ENTITY_SCREEN_WHY_LOCKED, "buff"},
        {"a buff lock without a container", [=] { lock_on(kChest)[0x64] = 1; comps.erase({0x39b3d879u, kPlayer}); }, kChest,
         CHEST, KILN_UI_ENTITY_SCREEN_WHY_LOCKED, "buff"},
        {"a permission the group lacks", [=] { lock_on(kChest)[0x14] = 0x02; player_perms = 0x01; }, kChest, CHEST,
         KILN_UI_ENTITY_SCREEN_WHY_NO_PERMISSION, "permission"},
        {"a daytime lock", [=] { lock_on(kChest)[0xa0] = 1; day_locked = true; }, kChest, CHEST,
         KILN_UI_ENTITY_SCREEN_WHY_LOCKED, "daytime"},
        {"a toggle lock needing it on, off",
         [=] { uint8_t* l = lock_on(kChest); l[0x3c] = 1; l[0x40] = 1; comp(0xe996da6du, kChest, 0x18); }, kChest, CHEST,
         KILN_UI_ENTITY_SCREEN_WHY_LOCKED, "toggle"},
        {"a toggle lock needing it on, extinguished",
         [=] { uint8_t* l = lock_on(kChest); l[0x3c] = 1; l[0x40] = 1; uint8_t* t = comp(0xe996da6du, kChest, 0x18);
               t[0] = 1; t[0x10] = 1; }, kChest, CHEST, KILN_UI_ENTITY_SCREEN_WHY_LOCKED, "toggle"},
        {"a toggle lock needing it off, on",
         [=] { lock_on(kChest)[0x3c] = 1; comp(0xe996da6du, kChest, 0x18)[0] = 1; }, kChest, CHEST,
         KILN_UI_ENTITY_SCREEN_WHY_LOCKED, "toggle"},
        {"a water lock, no water check", [=] { lock_on(kChest)[0x19] = 1; }, kChest, CHEST,
         KILN_UI_ENTITY_SCREEN_WHY_LOCKED, "water"},
        {"a water lock, set", [=] { lock_on(kChest)[0x19] = 1; comp(0x3ac9045au, kChest, 4)[0] = 1; }, kChest, CHEST,
         KILN_UI_ENTITY_SCREEN_WHY_LOCKED, "water"},
        {"a loot container (opens 21)", [] {}, kLoot, CHEST, KILN_UI_ENTITY_SCREEN_WHY_NOT_OFFERED, "another screen (21"},
        {"a factory asked as a chest", [] {}, kStation, CHEST, KILN_UI_ENTITY_SCREEN_WHY_NOT_OFFERED, "28"},
        {"a chest asked as an altar", [] {}, kChest, ALTAR, KILN_UI_ENTITY_SCREEN_WHY_NOT_AN_ALTAR, "22, not 12"},
        {"a sequence opening two screens", [] { std::memcpy(comps[{0x78ee0f23u, kChest}].data() + 8, &kSeqMixed, 4); },
         kChest, CHEST, KILN_UI_ENTITY_SCREEN_WHY_NOT_OFFERED, "another screen"},
        {"a sequence opening none", [] { std::memcpy(comps[{0x78ee0f23u, kChest}].data() + 8, &kSeqNone, 4); }, kChest,
         CHEST, KILN_UI_ENTITY_SCREEN_WHY_NOT_OFFERED, "no screen"},
        {"no sequence the server knows", [] { uint32_t s = 0x999; std::memcpy(comps[{0x78ee0f23u, kChest}].data() + 8, &s, 4); },
         kChest, CHEST, KILN_UI_ENTITY_SCREEN_WHY_NOT_OFFERED, "no sequence"},
        {"the override sequence wins (a loot one)",
         [] { std::memcpy(comps[{0x78ee0f23u, kChest}].data() + 0xc, &kSeqLoot, 4); }, kChest, CHEST,
         KILN_UI_ENTITY_SCREEN_WHY_NOT_OFFERED, "21"},
        {"no server world", [] { have_world = false; }, kChest, CHEST, KILN_UI_ENTITY_SCREEN_WHY_NOT_CONFIRMED, "world"},
        // review-es2: a sequence longer than the walk's bound is refused, never judged on the part walked
        {"more tracks than the walk takes (the last opens 21)",
         [] {
             make_long_sequence(0x777, kTracksMax + 1, 21);
             const uint32_t seq = 0x777;
             std::memcpy(comps[{0x78ee0f23u, kChest}].data() + 8, &seq, 4);
         },
         kChest, CHEST, KILN_UI_ENTITY_SCREEN_WHY_NOT_CONFIRMED, "could not be read"},
        {"more events in a track than the walk takes (the last opens 21)",
         [] {
             make_long_track(0x778, kEventsMax + 1, 21);
             const uint32_t seq = 0x778;
             std::memcpy(comps[{0x78ee0f23u, kChest}].data() + 8, &seq, 4);
         },
         kChest, CHEST, KILN_UI_ENTITY_SCREEN_WHY_NOT_CONFIRMED, "could not be read"},
    };
    for (const auto& c : cases) {
        setup();
        prepared();
        c.make();
        const uint64_t a = ask(owner(1), c.target, c.kind);
        step();
        const Got* r = result_of(a);
        CHECK(ended(a, c.why) && r && std::strstr(r->reason.c_str(), c.part),
              "entity check refusal: %s -> %u ('%s')", c.name, r ? r->why : 0, r ? r->reason.c_str() : "");
    }
    // what passes: a used item lock, a destroyed lock, a lock without its dynamic part, a permission the group has, a
    // toggle that is on, water present and clear
    struct Pass {
        const char* name;
        std::function<void()> make;
    };
    const Pass passes_[] = {
        {"a used item lock", [=] { uint32_t i = 77; uint8_t* l = lock_on(kChest); std::memcpy(l + 0x10, &i, 4);
                                   comps[{0x7cd057a3u, kChest}][1] = 1; }},
        {"a destroyed lock (no rules, as the press)", [=] { uint8_t* l = lock_on(kChest); l[0x19] = 1; l[0x14] = 0x10;
                                                            player_perms = 0; comps[{0x7cd057a3u, kChest}][0] = 1; }},
        {"a lock template without its dynamic part", [=] { uint8_t* l = lock_on(kChest); l[0x19] = 1;
                                                           comps.erase({0x7cd057a3u, kChest}); }},
        {"a permission the group has", [=] { lock_on(kChest)[0x14] = 0x06; player_perms = 0x07; }},
        {"a toggle lock needing it on, on",
         [=] { uint8_t* l = lock_on(kChest); l[0x3c] = 1; l[0x40] = 1; comp(0xe996da6du, kChest, 0x18)[0] = 1; }},
        // the press tests the toggle lock only when the entity has a ServerToggleState (C 0x2c5644..0x2c564b)
        {"a toggle lock without a toggle state (the press skips it)",
         [=] { uint8_t* l = lock_on(kChest); l[0x3c] = 1; l[0x40] = 1; }},
        {"a water lock with water clear", [=] { lock_on(kChest)[0x19] = 1; comp(0x3ac9045au, kChest, 4)[0] = 0; }},
        {"a buff lock the player passes", [=] { lock_on(kChest)[0x64] = 1; buff_locked = false; }},
    };
    for (const auto& p : passes_) {
        setup();
        prepared();
        p.make();
        const uint64_t a = ask(owner(1), kChest, CHEST);
        step();
        const Got* r = result_of(a);
        CHECK(ended(a, KILN_UI_ENTITY_SCREEN_WHY_NONE), "entity check passes: %s (%u '%s')", p.name, r ? r->why : 0,
              r ? r->reason.c_str() : "");
    }
    // the permission test reads the server's BasicPlayerInfos
    setup();
    prepared();
    lock_on(kChest)[0x14] = 0x02;
    const uint64_t b = ask(owner(1), kChest, CHEST);
    step();
    CHECK(ended(b, KILN_UI_ENTITY_SCREEN_WHY_NONE) && infos_seen.size() == 1 &&
              infos_seen[0] == reinterpret_cast<uintptr_t>(singletons["BasicPlayerInfos"].data()),
          "entity check: the permission is PlayerPermissions(player, the server's BasicPlayerInfos)");
    // unlocked with a success sequence: the press plays that one
    setup();
    prepared();
    uint8_t* l = lock_on(kChest);
    for (int i = 0; i < 16; ++i) l[0xe0 + i] = static_cast<uint8_t>(i + 1);
    make_sequence(fnv16(l + 0xe0), {{21}});
    const uint64_t c = ask(owner(1), kChest, CHEST);
    step();
    const Got* rc = result_of(c);
    CHECK(ended(c, KILN_UI_ENTITY_SCREEN_WHY_NOT_OFFERED) && std::strstr(rc->reason.c_str(), "21"),
          "entity check: an unlocked lock's successfulAttempt is the sequence the press plays (GuidToSeq)");
    // an order: a lock refusal comes before the target selection's
    setup();
    prepared();
    lock_on(kChest)[0x19] = 1;
    rules[kChest] = Rules::Refuse;
    const uint64_t d = ask(owner(1), kChest, CHEST);
    step();
    CHECK(ended(d, KILN_UI_ENTITY_SCREEN_WHY_LOCKED), "entity check: the lock's reason before the target selection's");
}

void ec_wait_fault_delivery() {
    setup();
    prepared();
    const uint64_t a = ask(owner(1), kChest, CHEST);
    for (uint32_t i = 0; i + 1 < KILN_UI_ENTITY_CHECK_STEPS; ++i) tick();
    CHECK(got.empty(), "entity check wait: undecided before %u steps", KILN_UI_ENTITY_CHECK_STEPS);
    tick();
    CHECK(ended(a, KILN_UI_ENTITY_SCREEN_WHY_NOT_CONFIRMED) && std::strstr(result_of(a)->reason.c_str(), "wait"),
          "entity check wait: no query of the player in %u steps -> NOT_CONFIRMED", KILN_UI_ENTITY_CHECK_STEPS);
    // a faulting interaction test: off for the session, every open check NOT_CONFIRMED
    setup();
    prepared();
    const uint64_t b = ask(owner(1), kChest, CHEST), c = ask(owner(1), kAltar, ALTAR, kOtherPlayer);
    candidate_faults = true;
    query();
    CHECK(got.empty() && !g_on.load(), "entity check fault: off at once, nothing delivered inside the game's step");
    tick();
    CHECK(ended(b, KILN_UI_ENTITY_SCREEN_WHY_NOT_CONFIRMED) && ended(c, KILN_UI_ENTITY_SCREEN_WHY_NOT_CONFIRMED) &&
              !g_on.load() && status_now().available == 0 && std::strstr(status_now().reason, "faulted"),
          "entity check fault: the game's test faulting -> every check NOT_CONFIRMED, off for the session");
    uint64_t id = 1;
    CHECK(table()->check(owner(1), kPlayer, kChest, CHEST, &on_done, nullptr, &id) == KILN_ERR_UNAVAILABLE && id == 0,
          "entity check fault: no check after it");
    // a faulting helper
    setup();
    prepared();
    tmpl(0xfba1f222u, kChest, 0x100)[0x14] = 2;
    comp(0x7cd057a3u, kChest, 2);
    perms_fault = true;
    const uint64_t d = ask(owner(1), kChest, CHEST);
    step();
    CHECK(ended(d, KILN_UI_ENTITY_SCREEN_WHY_NOT_CONFIRMED) && !g_on.load(),
          "entity check fault: a faulting helper -> NOT_CONFIRMED, off for the session");
    // a revoked owner: no call; retired: its checks go
    setup();
    prepared();
    const uint64_t e = ask(owner(1), kChest, CHEST), f = ask(owner(6), kChest, CHEST, kOtherPlayer);
    alive.erase(1);
    owner_retired(6);
    step();
    CHECK(!result_of(e) && !result_of(f) && status_now().pending == 0,
          "entity check: a revoked owner's check goes without a call; a retired owner's checks are removed");
}
}  // namespace

// A build measured with another layout (0.2.0-dev.32.16): the lock helpers' enable flags, the spark code and the
// sequence's track and event layout are each the build's own sigdb value, never a number compiled into Kiln.
void ec_moved() {
    auto moved_build = [] {
        setup();
        g_moved = {{"ui/entity_check.buff_enable", 0x68},    {"ui/entity_check.daytime_enable", 0xa4},
                   {"ui/entity_check.spark_out", 0x1f},      {"ui/entity_check.track_stride", 0x50},
                   {"ui/entity_check.track_event_count", 8}, {"ui/entity_check.event_payload", 8},
                   {"ui/entity_check.event_stride", 16}};
        gl.buff = 0x68;
        gl.daytime = 0xa4;
        gl.spark = 0x1f;
        gl.track = 0x50;
        gl.count = 8;
        gl.payload = 8;
        gl.event = 16;
        constants = measured_on(sha);
        sequences.clear();
        make_sequence(kSeqChest, {{-1, 22}, {-1}});
        make_sequence(kSeqFactory, {{28}});
        make_sequence(kSeqAltar, {{12, -1}});
    };
    auto lock_on = [](uint32_t e) {
        uint8_t* l = tmpl(0xfba1f222u, e, 0x100);
        comp(0x7cd057a3u, e, 2);
        return l;
    };
    moved_build();
    CHECK(prepared(), "entity check moved: a build measured with another layout is available");
    const uint64_t a = ask(owner(1), kChest, CHEST), al = ask(owner(1), kAltar, ALTAR, kOtherPlayer);
    query(kPlayer);
    step(kOtherPlayer);
    const uint64_t f = ask(owner(1), kStation, FACTORY);  // one open check per player: the factory after the chest
    step();
    CHECK(ended(a, KILN_UI_ENTITY_SCREEN_WHY_NONE) && ended(f, KILN_UI_ENTITY_SCREEN_WHY_NONE) &&
              ended(al, KILN_UI_ENTITY_SCREEN_WHY_NONE),
          "entity check moved: the sequences' tracks (stride 0x50, count +8) and events (stride 16, payload +8) are "
          "walked in the build's layout (22, 28, 12)");
    struct Case {
        const char* name;
        std::function<void()> make;
        uint32_t why;
        const char* part;
    };
    const Case cases[] = {
        {"a buff lock without a container, its flag at +0x68",
         [=] { lock_on(kChest)[0x68] = 1; comps.erase({0x39b3d879u, kPlayer}); }, KILN_UI_ENTITY_SCREEN_WHY_LOCKED, "buff"},
        {"a daytime lock without the Daytime singleton, its flag at +0xa4",
         [=] { lock_on(kChest)[0xa4] = 1; singletons.erase("g38_daytime::Daytime"); }, KILN_UI_ENTITY_SCREEN_WHY_LOCKED,
         "daytime"},
        {"the building spark (0x1f on this build)", [] { rules[kChest] = Rules::Spark; },
         KILN_UI_ENTITY_SCREEN_WHY_NOT_CONFIRMED, "spark"},
    };
    for (const auto& c : cases) {
        moved_build();
        prepared();
        c.make();
        const uint64_t id = ask(owner(1), kChest, CHEST);
        step();
        const Got* r = result_of(id);
        CHECK(ended(id, c.why) && r && std::strstr(r->reason.c_str(), c.part), "entity check moved: %s -> %u ('%s')",
              c.name, r ? r->why : 0, r ? r->reason.c_str() : "");
    }
    // the old flags on the moved build are not the game's: a set byte at +0x64 / +0xa0 locks nothing there
    moved_build();
    prepared();
    {
        uint8_t* l = lock_on(kChest);
        l[0x64] = 1;
        l[0xa0] = 1;
        comps.erase({0x39b3d879u, kPlayer});
        singletons.erase("g38_daytime::Daytime");
    }
    const uint64_t old = ask(owner(1), kChest, CHEST);
    step();
    CHECK(ended(old, KILN_UI_ENTITY_SCREEN_WHY_NONE),
          "entity check moved: bytes at 0.2.0-dev.32.13's compiled-in flags (+0x64, +0xa0) lock nothing on this build");
    // a measured layout that cannot be the walk's refuses (the qualification agrees: only the layout check stops it)
    struct Bad {
        const char* name;
        std::map<std::string, int64_t> values;
    };
    const Bad bad[] = {
        {"an event smaller than its payload offset", {{"ui/entity_check.event_payload", 12}}},
        {"a track smaller than its count", {{"ui/entity_check.track_event_count", 0x48}}},
        {"no event stride", {{"ui/entity_check.event_stride", 0}}},
        {"a track stride past the walk's bound", {{"ui/entity_check.track_stride", int64_t{1} << 40}}},
        {"an event stride past the walk's bound", {{"ui/entity_check.event_stride", 0x1001}}},
        {"a negative flag", {{"ui/entity_check.buff_enable", -1}}},
        {"a spark code wider than a byte", {{"ui/entity_check.spark_out", 0x11e}}},
    };
    for (const auto& b : bad) {
        setup();
        g_moved = b.values;
        constants = measured_on(sha);
        const KilnUiEntityCheckStatus s = status_now();
        CHECK(s.available == 0 && std::strstr(s.reason, "layout") && mids.empty(),
              "entity check moved: %s -> unavailable ('%s')", b.name, s.reason);
    }
    // each new value missing: off, naming it
    for (const char* n : {"ui/entity_check.buff_enable", "ui/entity_check.daytime_enable", "ui/entity_check.spark_out",
                          "ui/entity_check.track_stride", "ui/entity_check.track_event_count",
                          "ui/entity_check.event_payload", "ui/entity_check.event_stride"}) {
        setup();
        constants.erase(n);
        const KilnUiEntityCheckStatus s = status_now();
        CHECK(s.available == 0 && std::strstr(s.reason, n) && mids.empty(), "entity check moved: no %s -> unavailable",
              n);
    }
}

// ---- since 0.2.0-dev.32.17: the crafting kinds, the altar's pages, Kiln's protection, status().screens ----
namespace {
constexpr uint32_t NPC = KILN_UI_ENTITY_SCREEN_NPC_CRAFTING, STATION_CRAFT = KILN_UI_ENTITY_SCREEN_STATION_CRAFTING;
constexpr uint32_t kNpc = 5010, kBench = 5011;
struct Denied {
    uint32_t player, target;
};
std::vector<Denied> protect_asked;
uint32_t deny_object = 0, deny_zone = 0;  // what kiln.gameplay.protect answers (both 0: allowed)
bool fake_protect(uint32_t player, uint32_t target, uint32_t* object, uint32_t* zone) {
    protect_asked.push_back({player, target});
    *object = deny_object;
    *zone = deny_zone;
    return deny_object || deny_zone;
}
void setup17(bool with_protect = true) {
    setup();
    // an NPC whose press opens its dialog (no OpenHudScreen of a crafting screen), a bench with no sequence at all
    make_sequence(0x777, {{26}});
    for (auto [e, seq] : {std::pair{kNpc, 0x777u}, {kBench, 0u}}) {
        uint8_t* o = comp(0x78ee0f23u, e, 0x38);
        o[0x2d] = 1;
        std::memcpy(o + 8, &seq, 4);
    }
    protect_asked.clear();
    deny_object = deny_zone = 0;
    env().protect_denies = with_protect ? &fake_protect : nullptr;
}

void ec17_kinds_and_screens() {
    setup17();
    KilnUiEntityCheckStatus s{};
    s.size = sizeof s;
    s.screens = 0xdead;
    CHECK(table()->status(&s) == KILN_OK && s.available == 1 && s.screens == 0x7FEu,
          "entity check 32.17: status().screens lists kinds 1..10 (%#x)", s.screens);
    setup17();
    open_features.clear();  // the feature off: unavailable, no kinds
    s = status_now();
    CHECK(s.available == 0 && s.screens == 0, "entity check 32.17: unavailable -> screens 0 (%#x)", s.screens);
    // the crafting kinds: the game's offer, lock and target selection; no screen test (an NPC's press opens its dialog)
    setup17();
    prepared();
    const uint64_t a = ask(owner(1), kNpc, NPC), b = ask(owner(1), kBench, STATION_CRAFT, kOtherPlayer);
    query(kPlayer);
    step(kOtherPlayer);
    CHECK(ended(a, KILN_UI_ENTITY_SCREEN_WHY_NONE) && ended(b, KILN_UI_ENTITY_SCREEN_WHY_NONE),
          "entity check 32.17: an NPC (its press opens its dialog) and a station (no sequence) -> yes, no screen test");
    setup17();
    prepared();
    uint8_t* l = tmpl(0xfba1f222u, kBench, 0x100);
    comp(0x7cd057a3u, kBench, 2);
    l[0x14] = 0x02;
    player_perms = 0x01;
    const uint64_t d = ask(owner(1), kBench, STATION_CRAFT);
    step();
    CHECK(ended(d, KILN_UI_ENTITY_SCREEN_WHY_NO_PERMISSION),
          "entity check 32.17: a station whose lock needs a permission the group lacks -> NO_PERMISSION");
    setup17();
    prepared();
    rules[kNpc] = Rules::Refuse;
    const uint64_t e = ask(owner(1), kNpc, NPC);
    step();
    CHECK(ended(e, KILN_UI_ENTITY_SCREEN_WHY_NOT_CONFIRMED),
          "entity check 32.17: the game's target selection refuses an NPC (its dialogue condition) -> NOT_CONFIRMED");
    // the altar's pages: the altar's own checks (its press opens 12)
    setup17();
    prepared();
    uint64_t pages[5] = {};
    for (uint32_t k = KILN_UI_ENTITY_SCREEN_ALTAR_UPGRADE; k <= KILN_UI_ENTITY_SCREEN_ALTAR_ITEM_PICKUP; ++k) {
        pages[k - KILN_UI_ENTITY_SCREEN_ALTAR_UPGRADE] = ask(owner(1), kAltar, k);
        step();
    }
    bool all = true;
    for (uint64_t id : pages) all &= ended(id, KILN_UI_ENTITY_SCREEN_WHY_NONE);
    CHECK(all, "entity check 32.17: each altar page about an altar -> yes (the press opens 12)");
    setup17();
    prepared();
    const uint64_t f = ask(owner(1), kChest, KILN_UI_ENTITY_SCREEN_ALTAR_RESKILL);
    step();
    CHECK(ended(f, KILN_UI_ENTITY_SCREEN_WHY_NOT_AN_ALTAR) && std::strstr(result_of(f)->reason.c_str(), "22, not 12"),
          "entity check 32.17: an altar page about a chest -> NOT_AN_ALTAR");
}

// kiln#181: isOffered belongs to the interaction prompt, not to the crafting menu. Exercise both its candidate-test
// branch and the later decision: bypassing just decide() still refuses at the candidate's branch on the real game.
void ec_crafting_remote() {
    for (auto [target, kind] : {std::pair{kNpc, NPC}, {kBench, STATION_CRAFT}}) {
        setup17();
        prepared();
        comps[{0x78ee0f23u, target}][0x2d] = 0;  // loaded, otherwise eligible, outside the prompt's range
        const uint64_t id = ask(owner(1), target, kind);
        step();
        const Got* r = result_of(id);
        CHECK((ended(id, KILN_UI_ENTITY_SCREEN_WHY_NONE) && r->reason.empty() && candidate_calls.size() == 1 &&
                   protect_asked.size() == 1 && comps[{0x78ee0f23u, target}][0x2d] == 0),
              "entity check remote crafting: kind %u, not offered -> NONE, rules/protection checked, byte unchanged (%u '%s')",
              kind, r ? r->why : 0, r ? r->reason.c_str() : "");
        const Refusal cases[] = {
            {"gone/no offer", [=] { comps.erase({0x78ee0f23u, target}); }, target, kind,
             KILN_UI_ENTITY_SCREEN_WHY_NOT_OFFERED, "offers no interaction"},
            {"candidate rule refuses", [=] { rules[target] = Rules::Refuse; }, target, kind,
             KILN_UI_ENTITY_SCREEN_WHY_NOT_CONFIRMED, "knowledge"},
            {"building spark", [=] { rules[target] = Rules::Spark; }, target, kind,
             KILN_UI_ENTITY_SCREEN_WHY_NOT_CONFIRMED, "spark"},
            {"daytime lock", [=] { tmpl(0xfba1f222u, target, 0x100)[0xa0] = 1;
                                   comp(0x7cd057a3u, target, 2); day_locked = true; }, target, kind,
             KILN_UI_ENTITY_SCREEN_WHY_LOCKED, "daytime"},
            {"permission lock", [=] { tmpl(0xfba1f222u, target, 0x100)[0x14] = 2;
                                      comp(0x7cd057a3u, target, 2); player_perms = 1; }, target, kind,
             KILN_UI_ENTITY_SCREEN_WHY_NO_PERMISSION, "permission"},
            {"protection", [] { deny_zone = 5; }, target, kind, KILN_UI_ENTITY_SCREEN_WHY_PROTECTED, "zone 5"},
        };
        for (const Refusal& c : cases) {
            setup17();
            prepared();
            comps[{0x78ee0f23u, target}][0x2d] = 0;
            c.make();
            const uint64_t refused = ask(owner(1), c.target, c.kind);
            step();
            const Got* result = result_of(refused);
            CHECK(ended(refused, c.why) && result && std::strstr(result->reason.c_str(), c.part),
                  "entity check remote crafting: kind %u, %s still refuses (%u '%s')", kind, c.name,
                  result ? result->why : 0, result ? result->reason.c_str() : "");
        }
    }
    // A normal press and the non-crafting kinds must keep the offer branch and every other flag as they were.
    setup17();
    prepared();
    KilnRegisters regs{};
    regs.rflags = 0x246;
    for (const Mid& m : mids)
        if (m.target == OFFERED) m.fn(&regs, nullptr);
    CHECK(regs.rflags == 0x246, "entity check remote crafting: the game's own offer test is unchanged");
    t_kiln = true;
    on_offered(&regs, nullptr);
    CHECK(regs.rflags == 0x246, "entity check remote crafting: a non-crafting Kiln call keeps the offer branch");
    t_crafting = true;
    on_offered(&regs, nullptr);
    CHECK(regs.rflags == 0x206, "entity check remote crafting: a crafting call clears only the CPU's ZF");
    t_kiln = t_crafting = false;
    comps[{0x78ee0f23u, kChest}][0x2d] = 0;
    const uint64_t chest = ask(owner(1), kChest, CHEST);
    step();
    CHECK(ended(chest, KILN_UI_ENTITY_SCREEN_WHY_NOT_OFFERED),
          "entity check remote crafting: a chest still needs the interaction offer");
}

void ec17_protection() {
    // a protected object, then a zone: PROTECTED with the refusal's id; asked with the player and the entity
    setup17();
    prepared();
    deny_object = 41;
    const uint64_t a = ask(owner(1), kChest, CHEST);
    step();
    CHECK(ended(a, KILN_UI_ENTITY_SCREEN_WHY_PROTECTED) && std::strstr(result_of(a)->reason.c_str(), "protected object 41") &&
              protect_asked.size() == 1 && protect_asked[0].player == kPlayer && protect_asked[0].target == kChest,
          "entity check 32.17: a protected object denies the player -> PROTECTED ('%s')",
          result_of(a) ? result_of(a)->reason.c_str() : "");
    setup17();
    prepared();
    deny_zone = 5;
    const uint64_t b = ask(owner(1), kNpc, NPC);
    step();
    CHECK(ended(b, KILN_UI_ENTITY_SCREEN_WHY_PROTECTED) && std::strstr(result_of(b)->reason.c_str(), "zone 5"),
          "entity check 32.17: a zone denies Interact at an NPC -> PROTECTED ('%s')",
          result_of(b) ? result_of(b)->reason.c_str() : "");
    setup17();
    prepared();
    deny_zone = 5;
    const uint64_t c = ask(owner(1), kAltar, KILN_UI_ENTITY_SCREEN_ALTAR_DEACTIVATE);
    step();
    CHECK(ended(c, KILN_UI_ENTITY_SCREEN_WHY_PROTECTED), "entity check 32.17: a zone denies an altar's page -> PROTECTED");
    // the game's own refusal first: protection is not asked
    setup17();
    prepared();
    deny_object = 41;
    comps[{0x78ee0f23u, kChest}][0x2d] = 0;
    const uint64_t d = ask(owner(1), kChest, CHEST);
    step();
    CHECK(ended(d, KILN_UI_ENTITY_SCREEN_WHY_NOT_OFFERED) && protect_asked.empty(),
          "entity check 32.17: the game refuses first (NOT_OFFERED), protection not asked");
    // nothing denies, or no kiln.gameplay: yes, as before
    setup17();
    prepared();
    const uint64_t e = ask(owner(1), kChest, CHEST);
    step();
    CHECK(ended(e, KILN_UI_ENTITY_SCREEN_WHY_NONE) && protect_asked.size() == 1,
          "entity check 32.17: protection asked, nothing denies -> yes");
    setup17(false);
    prepared();
    const uint64_t f = ask(owner(1), kChest, CHEST);
    step();
    CHECK(ended(f, KILN_UI_ENTITY_SCREEN_WHY_NONE) && protect_asked.empty(),
          "entity check 32.17: without kiln.gameplay -> yes, as before");
}
}  // namespace

int main() {
    ec_install();
    ec_unavailable();
    ec_arguments();
    ec_yes();
    ec_builds();
    ec_refusals();
    ec_moved();
    ec_wait_fault_delivery();
    ec17_kinds_and_screens();
    ec_crafting_remote();
    ec17_protection();
    std::printf("%d passed, %d failed\n", passes, failures);
    return failures ? 1 : 0;
}
